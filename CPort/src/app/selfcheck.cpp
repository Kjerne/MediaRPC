#include "selfcheck.h"

#include "config.h"
#include "log.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>
#include <functional>

namespace mrpc::selfcheck {

namespace {
bool on(const char* key, bool def) { return cfg().flag(QLatin1String(key), def); }
bool set(const char* key) { return cfg().has(QLatin1String(key)); }

void get(QNetworkAccessManager* nam, QUrl url, std::function<void(int, const QJsonObject&, const QString&)> done) {
    QNetworkRequest req(url);
    req.setTransferTimeout(10'000);
    req.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("MediaRPC"));
    QNetworkReply* reply = nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, done = std::move(done)] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // errorString() can contain the request URL (with the key): report the code only.
        const QString err = reply->error() == QNetworkReply::NoError ? QString()
                                                                     : QStringLiteral("network error %1").arg(int(reply->error()));
        done(status, QJsonDocument::fromJson(reply->readAll()).object(), err);
        reply->deleteLater();
    });
}
}  // namespace

QStringList validateConfig() {
    QStringList required{QStringLiteral("DISCORD_CLIENT_ID")};
    const QStringList embyKeys{QStringLiteral("EMBY_SERVER"), QStringLiteral("TOKEN"), QStringLiteral("EMBY_USER_ID")};
    const bool plezyOn = cfg().flag(QStringLiteral("PLEZY_ENABLED"), cfg().flag(QStringLiteral("PLEX_ENABLED"), true));
    if (on("EMBY_ENABLED", true)) {
        required += embyKeys;
    } else if (plezyOn && on("PLEZY_EMBY_ENABLED", true)) {
        for (const QString& k : embyKeys)
            if (!cfg().has(k)) {
                mrpcLog() << "  ⚠ Emby keys incomplete - Plezy's Emby backend will show without metadata";
                break;
            }
    }

    QStringList missing;
    for (const QString& k : required)
        if (!cfg().has(k)) missing << k;

    if (!missing.isEmpty()) {
        mrpcLog() << "Missing required keys in .env:";
        for (const QString& k : missing) mrpcLog() << "  ✗" << k;
        mrpcLog() << "Opening Settings; sources that need them stay idle until saved.";
    } else {
        mrpcLog() << "Config OK:";
        for (const QString& k : required) mrpcLog() << "  ✓" << k;
    }
    for (const char* k : {"IMGBB_KEY", "OMDB_KEY", "TMDB_KEY"}) {
        if (set(k)) mrpcLog() << "  ✓" << k;
        else mrpcLog() << "  ⚠" << k << "not set - optional feature disabled";
    }
    return missing;
}

void apiSelfTest(QNetworkAccessManager* nam) {
    const QString tmdb = cfg().str(QStringLiteral("TMDB_KEY"));
    const QString omdb = cfg().str(QStringLiteral("OMDB_KEY"));
    mrpcLog() << "TMDB key:" << (tmdb.isEmpty() ? "✗ MISSING (check .env)" : "✓ loaded");
    mrpcLog() << "OMDB key:" << (omdb.isEmpty() ? "✗ MISSING (check .env)" : "✓ loaded");

    if (!tmdb.isEmpty()) {
        QUrl url(QStringLiteral("https://api.themoviedb.org/3/search/tv"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("api_key"), tmdb);
        q.addQueryItem(QStringLiteral("query"), QStringLiteral("Better Call Saul"));
        q.addQueryItem(QStringLiteral("language"), QStringLiteral("en-US"));
        url.setQuery(q);
        get(nam, url, [](int status, const QJsonObject& o, const QString& err) {
            if (status == 200) {
                const QJsonArray results = o.value(QStringLiteral("results")).toArray();
                if (results.isEmpty()) mrpcLog() << "TMDB test: no results returned (unexpected)";
                else mrpcLog() << "TMDB test OK - Better Call Saul vote_average="
                               << results.first().toObject().value(QStringLiteral("vote_average")).toDouble();
            } else if (status == 401) {
                mrpcLog() << "TMDB test FAILED - 401 Unauthorized (invalid key)";
            } else if (status) {
                mrpcLog() << "TMDB test FAILED - HTTP" << status;
            } else {
                mrpcLog() << "TMDB test ERROR -" << err;
            }
        });
    }
    if (!omdb.isEmpty()) {
        QUrl url(QStringLiteral("https://www.omdbapi.com/"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("apikey"), omdb);
        q.addQueryItem(QStringLiteral("t"), QStringLiteral("Better Call Saul"));
        q.addQueryItem(QStringLiteral("type"), QStringLiteral("series"));
        url.setQuery(q);
        get(nam, url, [](int status, const QJsonObject& o, const QString& err) {
            if (status == 200) {
                if (o.value(QStringLiteral("Response")).toString() == QStringLiteral("True"))
                    mrpcLog() << "OMDB test OK - Better Call Saul imdbRating=" << o.value(QStringLiteral("imdbRating")).toString();
                else
                    mrpcLog() << "OMDB test FAILED -" << o.value(QStringLiteral("Error")).toString();
            } else if (status) {
                mrpcLog() << "OMDB test FAILED - HTTP" << status;
            } else {
                mrpcLog() << "OMDB test ERROR -" << err;
            }
        });
    }
}

}  // namespace mrpc::selfcheck
