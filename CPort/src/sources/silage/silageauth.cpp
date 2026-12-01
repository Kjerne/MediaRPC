#include "silageauth.h"

#include "app/config.h"
#include "app/log.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QUrl>

namespace mrpc {

namespace {

QString authPath() { return QDir(cfg().settingsDir()).filePath(QStringLiteral("silage_auth.json")); }

void postJson(QNetworkAccessManager* nam, const QString& url, const QJsonObject& body, int timeoutMs, QObject* ctx,
              std::function<void(int status, const QByteArray& data)> done) {
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(timeoutMs);
    QNetworkReply* reply = nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(reply, &QNetworkReply::finished, ctx, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(status ? status : -1, reply->readAll());   // -1 = network error, no HTTP answer
    });
}

int toInt(const QJsonValue& v, int def) {
    if (v.isDouble()) return static_cast<int>(v.toDouble());
    if (v.isString()) {
        bool ok = false;
        const int i = v.toString().toInt(&ok);
        if (ok) return i;
    }
    return def;
}

}  // namespace

SilageAuth::SilageAuth(QObject* parent) : QObject(parent) {
    m_pairTimer.setSingleShot(true);
    connect(&m_pairTimer, &QTimer::timeout, this, &SilageAuth::pollPairing);
}

void SilageAuth::load() {
    m_apiKey = cfg().str(QStringLiteral("SILAGE_API_KEY"));
    m_origin.clear();
    m_access.clear();
    m_refresh.clear();
    QFile f(authPath());
    if (!f.exists()) return;
    if (!f.open(QIODevice::ReadOnly)) {
        mrpcLog() << "[Silage] auth file unreadable:" << f.errorString();
        return;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError) {
        mrpcLog() << "[Silage] auth file unreadable:" << err.errorString();
        return;
    }
    const QJsonObject o = doc.object();
    m_origin = o.value(QStringLiteral("origin")).toString();
    m_access = o.value(QStringLiteral("access_token")).toString();
    m_refresh = o.value(QStringLiteral("refresh_token")).toString();
}

void SilageAuth::save() {
    QJsonObject o;
    if (!m_origin.isEmpty()) o.insert(QStringLiteral("origin"), m_origin);
    if (!m_access.isEmpty()) o.insert(QStringLiteral("access_token"), m_access);
    if (!m_access.isEmpty()) o.insert(QStringLiteral("refresh_token"), m_refresh.isEmpty() ? QJsonValue() : QJsonValue(m_refresh));
    QSaveFile f(authPath());
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) < 0 || !f.commit())
        mrpcLog() << "[Silage] could not save auth file:" << f.errorString();
}

QString SilageAuth::token(const QString& origin) {
    if (!m_apiKey.isEmpty()) return m_apiKey;
    if (!m_origin.isEmpty() && m_origin != origin) {
        // Different server than the one we paired with.
        m_origin.clear();
        m_access.clear();
        m_refresh.clear();
    }
    if (!m_access.isEmpty()) return m_access;
    if (!m_pairing) startPairing(origin);
    return {};
}

void SilageAuth::refresh(const QString& origin, std::function<void(bool)> done) {
    if (m_refresh.isEmpty() || !m_nam || m_refreshing) {
        done(false);
        return;
    }
    m_refreshing = true;
    const QString rtok = m_refresh;
    postJson(m_nam, origin + QStringLiteral("/api/v2/auth/refresh"), {{QStringLiteral("refresh_token"), rtok}}, 8000, this,
             [this, rtok, done = std::move(done)](int status, const QByteArray& data) {
                 m_refreshing = false;
                 if (status < 0) {
                     mrpcLog() << "[Silage] token refresh failed: network error";
                     done(false);   // blip: keep the tokens, retry next poll
                     return;
                 }
                 if (status == 200) {
                     const QJsonObject j = QJsonDocument::fromJson(data).object();
                     m_access = j.value(QStringLiteral("access_token")).toString();
                     const QString nr = j.value(QStringLiteral("refresh_token")).toString();
                     m_refresh = nr.isEmpty() ? rtok : nr;
                     save();
                     done(!m_access.isEmpty());
                     return;
                 }
                 mrpcLog() << QStringLiteral("[Silage] token refresh HTTP %1 - pairing again").arg(status);
                 m_origin.clear();
                 m_access.clear();
                 m_refresh.clear();
                 save();
                 done(false);
             });
}

void SilageAuth::startPairing(const QString& origin) {
    if (!m_nam) return;
    m_pairing = true;
    m_pairOrigin = origin;
    const QJsonObject body{{QStringLiteral("client_purpose"), QStringLiteral("device_login")},
                           {QStringLiteral("device_name"), QStringLiteral("MediaRPC")},
                           {QStringLiteral("device_platform"), QStringLiteral("windows")},
                           {QStringLiteral("temporary"), false}};
    postJson(m_nam, origin + QStringLiteral("/api/v2/auth/device/start"), body, 10000, this,
             [this](int status, const QByteArray& data) {
                 if (!m_pairing) return;   // stopped meanwhile
                 if (status != 200 && status != 201) {
                     mrpcLog() << QStringLiteral("[Silage] pairing start HTTP %1: %2").arg(status).arg(QString::fromUtf8(data.left(200)));
                     m_pairing = false;
                     return;
                 }
                 const QJsonObject j = QJsonDocument::fromJson(data).object();
                 m_deviceCode = j.value(QStringLiteral("device_code")).toString();
                 QString url = j.value(QStringLiteral("verification_uri_complete")).toString();
                 if (url.isEmpty()) url = j.value(QStringLiteral("verification_uri")).toString();
                 const int interval = std::max(2, toInt(j.value(QStringLiteral("interval")), 5));
                 int expires = toInt(j.value(QStringLiteral("expires_in")), 600);
                 if (expires <= 0) expires = 600;
                 m_pairDeadlineMs = QDateTime::currentMSecsSinceEpoch() + expires * 1000LL;
                 mrpcLog() << QStringLiteral("[Silage] Sign-in needed: approve code %1 at %2")
                                  .arg(j.value(QStringLiteral("user_code")).toVariant().toString(), url);
                 if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
                 m_pairTimer.start(interval * 1000);
             });
}

void SilageAuth::pollPairing() {
    if (!m_pairing) return;
    if (QDateTime::currentMSecsSinceEpoch() >= m_pairDeadlineMs) {
        endPairing(QStringLiteral("[Silage] pairing timed out"));
        return;
    }
    const int interval = m_pairTimer.interval();
    postJson(m_nam, m_pairOrigin + QStringLiteral("/api/v2/auth/device/poll"), {{QStringLiteral("device_code"), m_deviceCode}},
             10000, this, [this, interval](int status, const QByteArray& data) {
                 if (!m_pairing) return;
                 if (status != 200) {
                     if (status == 400 || status == 404) {
                         endPairing(QStringLiteral("[Silage] pairing ended (HTTP %1)").arg(status));
                         return;
                     }
                     m_pairTimer.start(interval);
                     return;
                 }
                 const QJsonObject pj = QJsonDocument::fromJson(data).object();
                 const QJsonObject toks = pj.value(QStringLiteral("tokens")).toObject();
                 const QString access = toks.value(QStringLiteral("access_token")).toString();
                 if (!access.isEmpty()) {
                     m_origin = m_pairOrigin;
                     m_access = access;
                     m_refresh = toks.value(QStringLiteral("refresh_token")).toString();
                     save();
                     endPairing(QStringLiteral("[Silage] ✓ signed in to Silo"));
                     Q_EMIT signedIn();
                     return;
                 }
                 const QString st = pj.value(QStringLiteral("status")).toString().toLower();
                 if (st == QStringLiteral("denied") || st == QStringLiteral("expired") || st == QStringLiteral("cancelled") ||
                     st == QStringLiteral("canceled")) {
                     endPairing(QStringLiteral("[Silage] pairing %1").arg(st));
                     return;
                 }
                 m_pairTimer.start(std::max(interval, toInt(pj.value(QStringLiteral("poll_after")), 0) * 1000));
             });
}

void SilageAuth::endPairing(const QString& why) {
    mrpcLog() << why;
    m_pairing = false;
    m_pairTimer.stop();
    m_deviceCode.clear();
}

void SilageAuth::stop() {
    m_pairing = false;
    m_pairTimer.stop();
}

}  // namespace mrpc
