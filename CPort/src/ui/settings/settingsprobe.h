#pragma once
// Test buttons in Settings: probes that use the values typed in the form (not the
// saved .env). All async; the callback runs on the GUI thread unless `ctx` died.
// Never logs keys, tokens or passwords.

#include <QString>
#include <functional>

class QNetworkAccessManager;
class QObject;

namespace mrpc::ui::probe {

using Done = std::function<void(bool ok, const QString& message)>;

// GET <server>/System/Info with the token (or /System/Info/Public without one).
void emby(QNetworkAccessManager* nam, QObject* ctx, const QString& server, const QString& token, Done done);

struct EmbyLogin {
    bool ok = false;
    QString message, token, userId, userName;
};
// POST <server>/Users/AuthenticateByName. The password is only sent, never kept.
void embySignIn(QNetworkAccessManager* nam, QObject* ctx, const QString& server, const QString& user,
                const QString& password, std::function<void(const EmbyLogin&)> done);

// Whether something listens on the mpv IPC pipe.
void pipe(QObject* ctx, const QString& name, Done done);
// Any HTTP answer from <url> counts as reachable.
void reachable(QNetworkAccessManager* nam, QObject* ctx, const QString& url, Done done);
// GET http://host:port/status of the browser bridge.
void bridge(QNetworkAccessManager* nam, QObject* ctx, const QString& host, int port, Done done);
void tmdb(QNetworkAccessManager* nam, QObject* ctx, const QString& key, Done done);
void omdb(QNetworkAccessManager* nam, QObject* ctx, const QString& key, Done done);

// Uploads a tiny generated PNG to Zipline (if url + token) else ImgBB. On success
// `message` is the hosted URL. Short expiry so the test file goes away.
void upload(QNetworkAccessManager* nam, QObject* ctx, const QString& ziplineUrl, const QString& ziplineToken,
            const QString& imgbbKey, Done done);

// Stable per-install device id for Emby sign-in (QSettings).
QString deviceId();

}  // namespace mrpc::ui::probe
