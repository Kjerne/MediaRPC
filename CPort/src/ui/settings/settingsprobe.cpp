#include "settingsprobe.h"

#include "version.h"

#include <QBuffer>
#include <QDateTime>
#include <QHttpMultiPart>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>

namespace mrpc::ui::probe {

namespace {

QString trimUrl(QString u) {
    u = u.trimmed();
    while (u.endsWith(u'/')) u.chop(1);
    return u;
}

using Finished = std::function<void(int status, const QByteArray& body, const QString& error)>;

// Runs `req` and calls back once (status 0 = no HTTP answer). Bodies are capped.
void run(QNetworkReply* reply, QObject* ctx, Finished done) {
    QPointer<QObject> guard(ctx);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, guard, done] {
        reply->deleteLater();
        if (!guard) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->read(512 * 1024);
        QString err;
        if (reply->error() != QNetworkReply::NoError && status == 0) {
            err = reply->error() == QNetworkReply::OperationCanceledError ? QStringLiteral("timed out") : reply->errorString();
            // errorString can carry the URL (and so a key in the query): keep it short.
            if (err.contains(u'?')) err = QStringLiteral("network error %1").arg(int(reply->error()));
        }
        done(status, body, err);
    });
}

QNetworkRequest request(const QUrl& url, int timeoutMs) {
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(USER_AGENT));
    return req;
}

bool httpUrl(const QString& u) {
    return u.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || u.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
}

QString failed(int status, const QString& error) {
    return status ? QStringLiteral("HTTP %1").arg(status) : (error.isEmpty() ? QStringLiteral("no answer") : error);
}

}  // namespace

QString deviceId() {
    QSettings s(QStringLiteral("Kjerne"), QStringLiteral("MediaRPC"));
    QString id = s.value(QStringLiteral("settings/embyDeviceId")).toString();
    if (id.isEmpty()) {
        id = QStringLiteral("mediarpc-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.setValue(QStringLiteral("settings/embyDeviceId"), id);
    }
    return id;
}

void emby(QNetworkAccessManager* nam, QObject* ctx, const QString& server, const QString& token, Done done) {
    const QString base = trimUrl(server);
    if (!httpUrl(base)) return done(false, QStringLiteral("Enter the server URL (http://...) first."));
    const bool withToken = !token.trimmed().isEmpty();
    QNetworkRequest req = request(QUrl(base + (withToken ? QStringLiteral("/System/Info") : QStringLiteral("/System/Info/Public"))), 8000);
    if (withToken) req.setRawHeader("X-Emby-Token", token.trimmed().toUtf8());
    run(nam->get(req), ctx, [done, withToken](int status, const QByteArray& body, const QString& err) {
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        if (status == 200) {
            QString name = o.value(QStringLiteral("ServerName")).toString();
            const QString ver = o.value(QStringLiteral("Version")).toString();
            if (name.isEmpty()) name = QStringLiteral("Emby");
            done(withToken, withToken ? QStringLiteral("Connected to %1 %2, token accepted.").arg(name, ver).trimmed()
                                      : QStringLiteral("Server %1 answers, but you are not signed in.").arg(name));
        } else if (status == 401 || status == 403) {
            done(false, QStringLiteral("The server rejected the token (HTTP %1). Sign in again.").arg(status));
        } else {
            done(false, QStringLiteral("Could not reach the server: %1.").arg(failed(status, err)));
        }
    });
}

void embySignIn(QNetworkAccessManager* nam, QObject* ctx, const QString& server, const QString& user, const QString& password,
                std::function<void(const EmbyLogin&)> done) {
    const QString base = trimUrl(server);
    if (!httpUrl(base)) return done({false, QStringLiteral("Enter the server URL (http://...) first."), {}, {}, {}});
    QNetworkRequest req = request(QUrl(base + QStringLiteral("/Users/AuthenticateByName")), 12000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QString auth = QStringLiteral(R"(MediaBrowser Client="MediaRPC", Device="Windows", DeviceId="%1", Version="%2")")
                             .arg(deviceId(), QLatin1StringView(VERSION));
    req.setRawHeader("X-Emby-Authorization", auth.toUtf8());
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("Username"), user}, {QStringLiteral("Pw"), password}})
                                .toJson(QJsonDocument::Compact);
    run(nam->post(req, body), ctx, [done](int status, const QByteArray& reply, const QString& err) {
        EmbyLogin out;
        if (status == 200) {
            const QJsonObject o = QJsonDocument::fromJson(reply).object();
            const QJsonObject u = o.value(QStringLiteral("User")).toObject();
            out.token = o.value(QStringLiteral("AccessToken")).toString();
            out.userId = u.value(QStringLiteral("Id")).toString();
            out.userName = u.value(QStringLiteral("Name")).toString();
            out.ok = !out.token.isEmpty() && !out.userId.isEmpty();
            out.message = out.ok ? QStringLiteral("Signed in as %1.").arg(out.userName)
                                 : QStringLiteral("The server answered without a token.");
        } else if (status == 401 || status == 403) {
            out.message = QStringLiteral("Wrong user name or password.");
        } else {
            out.message = QStringLiteral("Sign-in failed: %1.").arg(failed(status, err));
        }
        done(out);
    });
}

void pipe(QObject* ctx, const QString& name, Done done) {
    QString n = name.trimmed();
    if (n.isEmpty()) n = QStringLiteral(R"(\\.\pipe\plezympv)");
    auto* sock = new QLocalSocket(ctx);
    auto finished = std::make_shared<bool>(false);
    auto finish = [sock, finished, done](bool ok, const QString& msg) {
        if (*finished) return;
        *finished = true;
        sock->abort();
        sock->deleteLater();
        done(ok, msg);
    };
    QObject::connect(sock, &QLocalSocket::connected, sock, [finish] {
        finish(true, QStringLiteral("Plezy's player is running and answers on the pipe."));
    });
    QObject::connect(sock, &QLocalSocket::errorOccurred, sock, [finish](QLocalSocket::LocalSocketError e) {
        finish(false, e == QLocalSocket::ServerNotFoundError
                          ? QStringLiteral("Nothing on the pipe. Start a video in Plezy, then test again.")
                          : QStringLiteral("Could not open the pipe (error %1).").arg(int(e)));
    });
    QTimer::singleShot(2000, sock, [finish] { finish(false, QStringLiteral("The pipe did not answer in time.")); });
    sock->connectToServer(n);
}

void reachable(QNetworkAccessManager* nam, QObject* ctx, const QString& url, Done done) {
    const QString base = trimUrl(url);
    if (!httpUrl(base)) return done(false, QStringLiteral("No server address to test."));
    run(nam->get(request(QUrl(base + u'/'), 8000)), ctx, [done, base](int status, const QByteArray&, const QString& err) {
        if (status) done(true, QStringLiteral("%1 answers (HTTP %2).").arg(base).arg(status));
        else done(false, QStringLiteral("%1 does not answer: %2.").arg(base, err.isEmpty() ? QStringLiteral("no answer") : err));
    });
}

void bridge(QNetworkAccessManager* nam, QObject* ctx, const QString& host, int port, Done done) {
    const QString h = host.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : host.trimmed();
    const QUrl url(QStringLiteral("http://%1:%2/status").arg(h).arg(port));
    run(nam->get(request(url, 3000)), ctx, [done, port](int status, const QByteArray& body, const QString& err) {
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        if (status == 200 && o.value(QStringLiteral("ok")).toBool()) {
            const bool on = o.value(QStringLiteral("bridgeEnabled")).toBool(true);
            const bool act = o.value(QStringLiteral("hasActivity")).toBool();
            done(on, on ? (act ? QStringLiteral("The bridge answers on port %1 and has something playing.").arg(port)
                               : QStringLiteral("The bridge answers on port %1. Play something in Firefox to see it.").arg(port))
                        : QStringLiteral("MediaRPC answers on port %1, but the bridge is off there.").arg(port));
        } else if (status) {
            done(false, QStringLiteral("Port %1 answers, but not as MediaRPC (HTTP %2).").arg(port).arg(status));
        } else {
            done(false, QStringLiteral("Nothing answers on port %1 (%2). A changed port applies after Save & restart.")
                            .arg(port).arg(err.isEmpty() ? QStringLiteral("no answer") : err));
        }
    });
}

void tmdb(QNetworkAccessManager* nam, QObject* ctx, const QString& key, Done done) {
    if (key.trimmed().isEmpty()) return done(false, QStringLiteral("Enter a key first."));
    QUrl url(QStringLiteral("https://api.themoviedb.org/3/configuration"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("api_key"), key.trimmed());
    url.setQuery(q);
    run(nam->get(request(url, 10000)), ctx, [done](int status, const QByteArray&, const QString& err) {
        if (status == 200) done(true, QStringLiteral("TMDB accepted the key."));
        else if (status == 401) done(false, QStringLiteral("TMDB rejected the key (HTTP 401)."));
        else done(false, QStringLiteral("TMDB test failed: %1.").arg(failed(status, err)));
    });
}

void omdb(QNetworkAccessManager* nam, QObject* ctx, const QString& key, Done done) {
    if (key.trimmed().isEmpty()) return done(false, QStringLiteral("Enter a key first."));
    QUrl url(QStringLiteral("https://www.omdbapi.com/"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("apikey"), key.trimmed());
    q.addQueryItem(QStringLiteral("i"), QStringLiteral("tt0111161"));
    url.setQuery(q);
    run(nam->get(request(url, 10000)), ctx, [done](int status, const QByteArray& body, const QString& err) {
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        if (status == 200 && o.value(QStringLiteral("Response")).toString() == u"True") done(true, QStringLiteral("OMDB accepted the key."));
        else if (status == 401 || o.value(QStringLiteral("Response")).toString() == u"False")
            done(false, QStringLiteral("OMDB rejected the key: %1").arg(o.value(QStringLiteral("Error")).toString(QStringLiteral("HTTP 401"))));
        else done(false, QStringLiteral("OMDB test failed: %1.").arg(failed(status, err)));
    });
}

void upload(QNetworkAccessManager* nam, QObject* ctx, const QString& ziplineUrl, const QString& ziplineToken,
            const QString& imgbbKey, Done done) {
    QImage img(16, 16, QImage::Format_ARGB32);
    img.fill(QColor(0xBC, 0xC2, 0xFF));
    QByteArray png;
    {
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
    }
    auto filePart = [&png](const char* field) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"%1\"; filename=\"mediarpc-test.png\"").arg(QLatin1StringView(field)));
        part.setBody(png);
        return part;
    };
    const QString zurl = trimUrl(ziplineUrl);
    if (!zurl.isEmpty() && !ziplineToken.trimmed().isEmpty()) {
        if (!httpUrl(zurl)) return done(false, QStringLiteral("The Zipline URL must start with http:// or https://."));
        QNetworkRequest req = request(QUrl(zurl + QStringLiteral("/api/upload")), 20000);
        req.setRawHeader("Authorization", ziplineToken.trimmed().toUtf8());
        const QString deletes = QDateTime::currentDateTimeUtc().addSecs(3600).toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss'.000Z'"));
        req.setRawHeader("x-zipline-deletes-at", QByteArrayLiteral("date=") + deletes.toLatin1());
        auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        multi->append(filePart("file"));
        QNetworkReply* reply = nam->post(req, multi);
        multi->setParent(reply);
        run(reply, ctx, [done](int status, const QByteArray& body, const QString& err) {
            if (status == 200 || status == 201) {
                const QJsonValue f0 = QJsonDocument::fromJson(body).object().value(QStringLiteral("files")).toArray().at(0);
                const QString url = f0.isObject() ? f0.toObject().value(QStringLiteral("url")).toString() : f0.toString();
                done(!url.isEmpty(), url.isEmpty() ? QStringLiteral("Zipline answered without a URL.") : url);
            } else {
                done(false, QStringLiteral("Zipline upload failed: %1.").arg(failed(status, err)));
            }
        });
        return;
    }
    if (imgbbKey.trimmed().isEmpty()) return done(false, QStringLiteral("Fill in Zipline URL and token, or an ImgBB key."));
    QUrl url(QStringLiteral("https://api.imgbb.com/1/upload"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("key"), imgbbKey.trimmed());
    q.addQueryItem(QStringLiteral("expiration"), QStringLiteral("600"));
    url.setQuery(q);
    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    multi->append(filePart("image"));
    QNetworkReply* reply = nam->post(request(url, 20000), multi);
    multi->setParent(reply);
    run(reply, ctx, [done](int status, const QByteArray& body, const QString& err) {
        if (status == 200) {
            const QString u = QJsonDocument::fromJson(body).object().value(QStringLiteral("data")).toObject().value(QStringLiteral("url")).toString();
            done(!u.isEmpty(), u.isEmpty() ? QStringLiteral("ImgBB answered without a URL.") : u);
        } else {
            done(false, QStringLiteral("ImgBB upload failed: %1.").arg(failed(status, err)));
        }
    });
}

}  // namespace mrpc::ui::probe
