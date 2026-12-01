#include "plexlookup.h"

#include "app/config.h"
#include "app/log.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QUrlQuery>
#include <cmath>

#ifdef QT_SQL_LIB
#include <QSqlDatabase>
#include <QSqlQuery>
#endif

namespace mrpc {

namespace {

constexpr int PART_MISS_TTL_S = 15;      // between lookups of an unresolved part, after the fast retries
constexpr int PART_FAST_RETRIES = 3;     // misses retried on every mpv poll before backing off
constexpr int SECTIONS_TTL_S = 600;

QString jsonToStr(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) ? QString::number(static_cast<qint64>(d)) : QString::number(d);
    }
    return {};
}

void getJson(QNetworkAccessManager* nam, const QUrl& url, const QString& token, QObject* ctx,
             std::function<void(int status, const QJsonObject& body)> done) {
    QNetworkRequest req(url);
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("X-Plex-Token", token.toUtf8());
    req.setTransferTimeout(8000);
    QNetworkReply* reply = nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, ctx, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status == 0) {
            done(-1, {});
            return;
        }
        done(status, QJsonDocument::fromJson(reply->readAll()).object());
    });
}

QString plezyDbPath() {
    // %LOCALAPPDATA%\Packages\edde746.Plezy_*\LocalCache\Roaming\com.edde746\Plezy\plezy_downloads.db
    const QDir packages(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Packages"));
    const QStringList dirs = packages.entryList({QStringLiteral("edde746.Plezy_*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& d : dirs) {
        const QString p = packages.filePath(d + QStringLiteral("/LocalCache/Roaming/com.edde746/Plezy/plezy_downloads.db"));
        if (QFile::exists(p)) return p;
    }
    return {};
}

}  // namespace

bool plexItemHasPart(const QJsonObject& item, const QString& part) {
    for (const QJsonValue& md : item.value(QStringLiteral("Media")).toArray())
        for (const QJsonValue& pt : md.toObject().value(QStringLiteral("Part")).toArray())
            if (jsonToStr(pt.toObject().value(QStringLiteral("id"))) == part) return true;
    return false;
}

PlexLookup::PlexLookup(QObject* parent) : QObject(parent) {
    m_parts.setMaxCost(std::max(1, cfg().integer(QStringLiteral("CACHE_MAX_SIZE"), 300)));
}

std::optional<QJsonObject> PlexLookup::partMeta(const QString& base, const QString& token, const QString& part) {
    if (part.isEmpty()) return std::nullopt;
    const QString key = base + u'\n' + part;
    if (const QJsonObject* hit = m_parts.object(key)) return *hit;
    if (m_inFlight.contains(key)) return std::nullopt;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = m_miss.constFind(key); it != m_miss.cend()) {
        const int waitS = it->attempts < PART_FAST_RETRIES ? m_pollS : PART_MISS_TTL_S;
        if (now - it->atMs < waitS * 1000LL) return std::nullopt;
    }

    if (auto local = apiCacheLookup(part)) {
        store(key, *local);
        return local;
    }
    if (base.isEmpty() || token.isEmpty() || !m_nam) {
        recordMiss(key, part);
        return std::nullopt;
    }
    serverLookup(base, token, part, key);
    return std::nullopt;
}

void PlexLookup::store(const QString& cacheKey, const QJsonObject& meta) {
    m_parts.insert(cacheKey, new QJsonObject(meta));
    m_miss.remove(cacheKey);
}

void PlexLookup::recordMiss(const QString& cacheKey, const QString& part) {
    Miss& m = m_miss[cacheKey];
    m.attempts += 1;
    m.atMs = QDateTime::currentMSecsSinceEpoch();
    if (m.attempts == PART_FAST_RETRIES)
        mrpcLog() << QStringLiteral("[Plex] part %1 unresolved after %2 tries; retrying every %3s")
                         .arg(part)
                         .arg(m.attempts)
                         .arg(PART_MISS_TTL_S);
    if (m_miss.size() > m_parts.maxCost()) m_miss.erase(m_miss.begin());
}

// ---- Plex server -----------------------------------------------------------

void PlexLookup::serverLookup(const QString& base, const QString& token, const QString& part, const QString& cacheKey) {
    m_inFlight.insert(cacheKey);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = m_sections.constFind(base); it != m_sections.cend() && now - it->second < SECTIONS_TTL_S * 1000LL) {
        searchSections(base, token, part, cacheKey, it->first, 0);
        return;
    }
    getJson(m_nam, QUrl(base + QStringLiteral("/library/sections")), token, this,
            [this, base, token, part, cacheKey](int status, const QJsonObject& body) {
                if (status != 200) {
                    mrpcLog() << QStringLiteral("[Plex] server lookup for part %1 failed: sections HTTP %2").arg(part).arg(status);
                    m_inFlight.remove(cacheKey);
                    recordMiss(cacheKey, part);
                    return;
                }
                QList<Section> secs;
                const QJsonArray dirs = body.value(QStringLiteral("MediaContainer")).toObject().value(QStringLiteral("Directory")).toArray();
                for (const QJsonValue& v : dirs) {
                    const QJsonObject d = v.toObject();
                    const QString type = d.value(QStringLiteral("type")).toString();
                    if (type == QStringLiteral("movie") || type == QStringLiteral("show"))
                        secs.append({jsonToStr(d.value(QStringLiteral("key"))), type == QStringLiteral("movie") ? 1 : 4});
                }
                m_sections.insert(base, {secs, QDateTime::currentMSecsSinceEpoch()});
                searchSections(base, token, part, cacheKey, secs, 0);
            });
}

void PlexLookup::searchSections(const QString& base, const QString& token, const QString& part, const QString& cacheKey,
                                QList<Section> sections, qsizetype index) {
    if (index >= sections.size()) {
        m_inFlight.remove(cacheKey);
        recordMiss(cacheKey, part);
        return;
    }
    const Section sec = sections.at(index);
    QUrl url(base + QStringLiteral("/library/sections/%1/all").arg(sec.key));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("type"), QString::number(sec.type));
    q.addQueryItem(QStringLiteral("media.part.id"), part);
    url.setQuery(q);
    getJson(m_nam, url, token, this,
            [this, base, token, part, cacheKey, sections = std::move(sections), index](int status, const QJsonObject& body) {
                if (status == 200) {
                    const QJsonArray items = body.value(QStringLiteral("MediaContainer")).toObject().value(QStringLiteral("Metadata")).toArray();
                    for (const QJsonValue& v : items) {
                        const QJsonObject it = v.toObject();
                        if (plexItemHasPart(it, part)) {
                            m_inFlight.remove(cacheKey);
                            store(cacheKey, it);
                            Q_EMIT resolved();
                            return;
                        }
                    }
                } else if (status < 0) {
                    mrpcLog() << QStringLiteral("[Plex] server lookup for part %1 failed: network error").arg(part);
                    m_inFlight.remove(cacheKey);
                    recordMiss(cacheKey, part);
                    return;
                }
                searchSections(base, token, part, cacheKey, sections, index + 1);
            });
}

// ---- Plezy's local api_cache (SQLite) ----------------------------------------

std::optional<QJsonObject> PlexLookup::apiCacheLookup(const QString& part) {
#ifdef QT_SQL_LIB
    const QString db = plezyDbPath();
    if (db.isEmpty()) return std::nullopt;
    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        if (!m_sqlWarned) mrpcLog() << "[Plex] QSQLITE driver missing - Plezy api_cache lookup off";
        m_sqlWarned = true;
        return std::nullopt;
    }

    // Copy db + WAL + SHM so we see Plezy's newest (still in-WAL) api_cache writes.
    // A stale -wal from an earlier copy must not survive when Plezy has none now.
    const QString tmp = QDir::temp().filePath(QStringLiteral("mediarpc_cport_plezy_cache.db"));
    for (const QString& suf : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        QFile::remove(tmp + suf);
        if (QFile::exists(db + suf)) QFile::copy(db + suf, tmp + suf);
    }
    if (!QFile::exists(tmp)) return std::nullopt;

    static const QString conn = QStringLiteral("mrpc_plezy_api_cache");
    std::optional<QJsonObject> meta;
    {
        QSqlDatabase sql = QSqlDatabase::contains(conn) ? QSqlDatabase::database(conn, false)
                                                        : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        sql.setDatabaseName(tmp);
        sql.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=2000"));
        if (!sql.open()) {
            mrpcLog() << "[Plex] api_cache lookup failed: cannot open copy of" << db;
            return std::nullopt;
        }
        {
            // part is all digits (regex-extracted), so it needs no LIKE escaping.
            QSqlQuery q(sql);
            q.setForwardOnly(true);
            q.prepare(QStringLiteral("SELECT data FROM api_cache WHERE data LIKE ? ORDER BY cached_at DESC"));
            q.addBindValue(QStringLiteral("%") + part + QStringLiteral("%"));
            if (!q.exec()) {
                mrpcDebug() << "[Plex] api_cache query failed";
            }
            while (!meta && q.next()) {
                const QByteArray data = q.value(0).toByteArray();
                if (data.isEmpty()) continue;
                const QJsonArray items = QJsonDocument::fromJson(data).object()
                                             .value(QStringLiteral("MediaContainer")).toObject()
                                             .value(QStringLiteral("Metadata")).toArray();
                for (const QJsonValue& v : items) {
                    if (plexItemHasPart(v.toObject(), part)) {
                        meta = v.toObject();
                        break;
                    }
                }
            }
        }
        sql.close();
    }
    return meta;
#else
    Q_UNUSED(part);
    if (!m_sqlWarned && !plezyDbPath().isEmpty())
        mrpcLog() << "[Plex] built without Qt Sql - Plezy api_cache lookup off (Plex server lookup still works)";
    m_sqlWarned = true;
    return std::nullopt;
#endif
}

}  // namespace mrpc
