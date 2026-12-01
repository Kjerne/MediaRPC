// Silage desktop app source (native Silo client, Kotlin + embedded libmpv).
// Port of source_silage.py.
//
// Silage exposes no local IPC, so playback is read from the Silo server it streams
// from: GET /api/v2/profiles/household/sessions lists the account's live sessions.
// Silage's own State/playback-v2/requests.json names the server, profile and the
// current session id, so we pick exactly the session this PC is playing. The result
// is a MediaActivity (service "silo") rendered by MediaRenderer, so it looks the
// same as Silo in Firefox.

#include "app/config.h"
#include "app/log.h"
#include "app/processwatcher.h"
#include "silageauth.h"
#include "sources/browser/mediarenderer.h"
#include "sources/source.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <cmath>
#include <optional>

#include <windows.h>
#include <tlhelp32.h>

namespace mrpc {

namespace {

QString jstr(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) ? QString::number(static_cast<qint64>(d)) : QString::number(d);
    }
    if (v.isBool()) return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    return {};
}

bool present(const QJsonValue& v) { return !v.isNull() && !v.isUndefined(); }

// float(x or 0), with the TypeError/ValueError fallback to 0.
double jnum(const QJsonValue& v) {
    if (v.isDouble()) return v.toDouble();
    if (v.isString()) return v.toString().toDouble();
    return 0;
}

// datetime.fromisoformat(s.replace("Z", "+00:00")).timestamp(). Qt only takes
// milliseconds, so longer fractions are cut to 3 digits; no offset = local time.
std::optional<double> isoTs(const QJsonValue& v) {
    QString s = v.toString().trimmed();
    if (s.isEmpty()) return std::nullopt;
    static const QRegularExpression frac(QStringLiteral(R"((\.\d{3})\d+)"));
    s.replace(frac, QStringLiteral("\\1"));
    QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!dt.isValid()) dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid()) return std::nullopt;
    return dt.toMSecsSinceEpoch() / 1000.0;
}

struct LocalRequest {
    QString origin, profileId, sessionId;
};

QStringList silageHomes() {
    QStringList homes;
    const QString env = cfg().str(QStringLiteral("SILAGE_HOME"));
    if (!env.isEmpty()) homes << env;
    homes << QDir::homePath() + QStringLiteral("/Documents/Silage");   // portable build
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    if (!local.isEmpty()) homes << local + QStringLiteral("/Silage");   // installed build
    return homes;
}

// Silage's in-flight playback request (last entry of requests.json).
std::optional<LocalRequest> localRequest() {
    for (const QString& home : silageHomes()) {
        QString p = home + QStringLiteral("/userdata/State/playback-v2/requests.json");
        if (!QFile::exists(p)) p = home + QStringLiteral("/State/playback-v2/requests.json");
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError) continue;
        const QJsonArray reqs = doc.array();
        if (reqs.isEmpty()) continue;
        const QJsonObject r = reqs.last().toObject();
        QString origin = r.value(QStringLiteral("origin")).toString();
        while (origin.endsWith(u'/')) origin.chop(1);
        return LocalRequest{origin, jstr(r.value(QStringLiteral("profileId"))), jstr(r.value(QStringLiteral("sessionId")))};
    }
    return std::nullopt;
}

// _pick: the session this PC is playing.
std::optional<QJsonObject> pickSession(const QJsonArray& sessions, const std::optional<LocalRequest>& req) {
    const QString sid = req ? req->sessionId : QString();
    const QString pid = req ? req->profileId : QString();
    if (!sid.isEmpty()) {
        for (const QJsonValue& v : sessions)
            if (jstr(v.toObject().value(QStringLiteral("id"))) == sid) return v.toObject();
    }
    std::optional<QJsonObject> best;
    double bestTs = 0;
    for (const QJsonValue& v : sessions) {
        const QJsonObject s = v.toObject();
        QStringList client;
        for (const char* k : {"client_name", "client_label", "client_label_full", "client_user_agent"})
            client << jstr(s.value(QLatin1StringView(k)));
        if (!client.join(u' ').contains(QStringLiteral("silage"), Qt::CaseInsensitive)) continue;
        if (!pid.isEmpty() && jstr(s.value(QStringLiteral("profile_id"))) != pid) continue;
        const double ts = isoTs(s.value(QStringLiteral("updated_at"))).value_or(0);
        if (!best || ts > bestTs) {   // max(): first of equal keys wins
            best = s;
            bestTs = ts;
        }
    }
    return best;
}

// _to_activity: a PlaybackSession as a browser-bridge payload (service=silo).
MediaActivity toActivity(const QJsonObject& s) {
    // Silo calls it series_title; for an episode, media_title is the episode's own
    // title (never the series name: "New Blood" -> TMDB "Dexter: New Blood").
    QString series = jstr(s.value(QStringLiteral("series_title")));
    if (series.isEmpty()) series = jstr(s.value(QStringLiteral("series_name")));
    const QString mtype = jstr(s.value(QStringLiteral("media_type"))).toLower();
    QString title, subtitle;
    if (!series.isEmpty() || mtype == QStringLiteral("episode")) {
        title = series.isEmpty() ? QStringLiteral("Silo") : series;
        const QJsonValue se = s.value(QStringLiteral("season_number"));
        const QJsonValue ep = s.value(QStringLiteral("episode_number"));
        const QString marker = present(se) && present(ep) ? QStringLiteral("S%1 E%2").arg(jstr(se), jstr(ep)) : QString();
        QString name = jstr(s.value(QStringLiteral("episode_name")));
        if (name.isEmpty()) name = jstr(s.value(QStringLiteral("media_title")));
        subtitle = QStringLiteral("%1 - %2").arg(marker, name);
        // strip(" -")
        auto junk = [](QChar c) { return c == u' ' || c == u'-'; };
        while (!subtitle.isEmpty() && junk(subtitle.front())) subtitle.remove(0, 1);
        while (!subtitle.isEmpty() && junk(subtitle.back())) subtitle.chop(1);
    } else {
        title = jstr(s.value(QStringLiteral("media_title")));
        if (title.isEmpty()) title = QStringLiteral("Silo");
    }
    // Drop a trailing " (2026)": TMDB matches better without it and the renderer
    // re-appends the year from TMDB (same as silo.js).
    // Keep that year for the TMDB lookup though: without it "Spirited" (2022) matched
    // "Spirited Away" (2001).
    static const QRegularExpression yearRe(QStringLiteral(R"(\s*\((\d{4})\)\s*$)"));
    int year = 0;
    if (const auto ym = yearRe.match(title); ym.hasMatch()) year = ym.captured(1).toInt();
    const QString stripped = QString(title).remove(yearRe).trimmed();
    if (!stripped.isEmpty()) title = stripped;
    // Silo sessions may also carry the year as a field.
    for (const char* k : {"year", "production_year", "release_year", "series_year"}) {
        if (year) break;
        year = static_cast<int>(jnum(s.value(QLatin1StringView(k))));
    }
    if (year < 1870 || year > 2100) year = 0;

    double duration = jnum(s.value(QStringLiteral("file_duration")));
    if (duration > 7 * 86400) duration /= 1000.0;   // milliseconds

    // position_seconds is as of updated_at; the renderer extrapolates from receivedAt.
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto updated = isoTs(s.value(QStringLiteral("updated_at")));
    const qint64 received = updated ? std::min(static_cast<qint64>(*updated * 1000.0), nowMs) : nowMs;

    MediaActivity a;
    a.active = true;
    a.service = QStringLiteral("silo");
    a.mode = QStringLiteral("playing");
    a.title = title;
    a.subtitle = subtitle;
    a.paused = s.value(QStringLiteral("is_paused")).toBool(jnum(s.value(QStringLiteral("is_paused"))) != 0);
    a.position = jnum(s.value(QStringLiteral("position_seconds")));
    a.duration = duration;
    a.year = year;
    a.receivedAtMs = received;
    return a;
}

}  // namespace

class SilageSource : public Source {
public:
    QString id() const override { return QStringLiteral("silage"); }
    int priority() const override { return Silage; }

    void start() override {
        m_enabled = cfg().flag(QStringLiteral("SILAGE_ENABLED"), true);
        if (!m_enabled) return;
        m_server = cfg().str(QStringLiteral("SILAGE_SERVER"));
        while (m_server.endsWith(u'/')) m_server.chop(1);
        m_auth.setNam(ctx.nam);
        m_auth.load();
        connect(&m_auth, &SilageAuth::signedIn, this, [this] { poll(); });

        m_poll.setInterval(std::max(1, cfg().integer(QStringLiteral("SILAGE_POLL_INTERVAL"), 5)) * 1000);
        connect(&m_poll, &QTimer::timeout, this, &SilageSource::poll);
        m_poll.start();
        mrpcLog() << "[Silage] source enabled (Silo server sessions API)";
        poll();
    }

    bool active() override { return m_enabled && m_cached.has_value(); }

    void render() override {
        if (m_cached) m_renderer.render(*m_cached, ctx);
    }

    void reset() override { m_renderer.reset(); }

    // A higher-priority source is showing: Silage can't, so stop asking the Silo
    // server. Drop the cache so a stale session can't win the moment it ends; poll
    // straight away when we are back in front.
    void setBackground(bool on) override {
        if (on == m_background) return;
        m_background = on;
        if (on) m_cached.reset();
        else poll();
    }

    void stop() override {
        m_poll.stop();
        m_auth.stop();
    }

private:
    // Shared, cached process scan (5 s while a watched app runs, 10 s otherwise).
    static bool running() { return ProcessWatcher::instance().running({QStringLiteral("silage.exe")}); }

    void warnOnce(const QString& key, const QString& msg) {
        if (m_warned.contains(key)) return;
        m_warned.insert(key);
        mrpcLog() << msg;
    }

    void setCached(std::optional<MediaActivity> a) {
        const bool had = m_cached.has_value();
        const bool changedNow = had != a.has_value() ||
                                (a && (a->title != m_cached->title || a->subtitle != m_cached->subtitle || a->paused != m_cached->paused));
        m_cached = std::move(a);
        if (changedNow) Q_EMIT changed();
    }

    void poll();
    void fetchSessions(const QString& origin, const std::optional<LocalRequest>& req, bool retried);

    bool m_enabled = true;
    QString m_server;
    SilageAuth m_auth;
    MediaRenderer m_renderer{QStringLiteral("silage")};
    QTimer m_poll;
    std::optional<MediaActivity> m_cached;
    bool m_inFlight = false;
    bool m_background = false;
    QSet<QString> m_warned;
};

void SilageSource::poll() {
    if (!m_enabled || m_background) return;
    if (!running()) {
        setCached(std::nullopt);
        return;
    }
    if (m_inFlight) return;
    const auto req = localRequest();
    QString origin = m_server;
    if (origin.isEmpty() && req) origin = req->origin;
    if (origin.isEmpty()) origin = m_auth.origin();   // paired earlier
    if (origin.isEmpty()) {
        warnOnce(QStringLiteral("noserver"), QStringLiteral("[Silage] no Silo server known - set SILAGE_SERVER in .env"));
        setCached(std::nullopt);
        return;
    }
    fetchSessions(origin, req, false);
}

void SilageSource::fetchSessions(const QString& origin, const std::optional<LocalRequest>& req, bool retried) {
    const QString token = m_auth.token(origin);
    if (token.isEmpty()) {   // pairing runs in the background
        setCached(std::nullopt);
        return;
    }
    QNetworkRequest r(QUrl(origin + QStringLiteral("/api/v2/profiles/household/sessions")));
    r.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    r.setRawHeader("Accept", "application/json");
    if (req && !req->profileId.isEmpty()) r.setRawHeader("X-Profile-Id", req->profileId.toUtf8());
    r.setTransferTimeout(8000);
    m_inFlight = true;
    QNetworkReply* reply = ctx.nam->get(r);
    connect(reply, &QNetworkReply::finished, this, [this, reply, origin, req, retried] {
        reply->deleteLater();
        m_inFlight = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 0) {
            mrpcDebug() << "[Silage] sessions fetch failed:" << reply->errorString();
            return;   // keep the last state through a network blip
        }
        const QByteArray body = reply->readAll();
        if (status == 401 && !retried && !m_auth.usingApiKey()) {
            m_inFlight = true;
            m_auth.refresh(origin, [this, origin, req](bool ok) {
                m_inFlight = false;
                if (ok) fetchSessions(origin, req, true);
                else setCached(std::nullopt);
            });
            return;
        }
        if (status != 200) {
            warnOnce(QStringLiteral("http%1").arg(status),
                     QStringLiteral("[Silage] sessions HTTP %1: %2").arg(status).arg(QString::fromUtf8(body.left(200))));
            setCached(std::nullopt);
            return;
        }
        const QJsonArray items = QJsonDocument::fromJson(body).object().value(QStringLiteral("items")).toArray();
        const auto s = pickSession(items, req);
        setCached(s ? std::optional<MediaActivity>(toActivity(*s)) : std::nullopt);
    });
}

}  // namespace mrpc

using mrpc::SilageSource;
MRPC_REGISTER_SOURCE(SilageSource)
