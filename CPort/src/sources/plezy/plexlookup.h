#pragma once
// Resolve a Plex Part id (from the mpv stream URL) to its Plex metadata item.
// Port of _plezy_metadata_for_part / _plezy_api_cache_lookup / _plex_server_lookup.
//
// partMeta() answers from the cache at once; on a miss it first checks Plezy's
// local api_cache (SQLite, synchronous, needs Qt Sql), then asks the Plex server
// the stream comes from (async). resolved() fires when an async lookup lands.
// Misses are retried on each mpv poll a few times, then every PART_MISS_TTL s.

#include <QCache>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

class PlexLookup : public QObject {
    Q_OBJECT
public:
    explicit PlexLookup(QObject* parent = nullptr);
    void setNam(QNetworkAccessManager* nam) { m_nam = nam; }
    void setPollInterval(int seconds) { m_pollS = seconds; }

    std::optional<QJsonObject> partMeta(const QString& base, const QString& token, const QString& part);

Q_SIGNALS:
    void resolved();

private:
    struct Miss {
        qint64 atMs = 0;
        int attempts = 0;
    };
    struct Section {
        QString key;
        int type = 1;   // 1 movie, 4 show
    };

    std::optional<QJsonObject> apiCacheLookup(const QString& part);
    void serverLookup(const QString& base, const QString& token, const QString& part, const QString& cacheKey);
    void searchSections(const QString& base, const QString& token, const QString& part, const QString& cacheKey,
                        QList<Section> sections, qsizetype index);
    void store(const QString& cacheKey, const QJsonObject& meta);
    void recordMiss(const QString& cacheKey, const QString& part);

    QNetworkAccessManager* m_nam = nullptr;
    int m_pollS = 3;
    QCache<QString, QJsonObject> m_parts;          // (base, part) -> metadata item
    QHash<QString, Miss> m_miss;                   // negative cache
    QSet<QString> m_inFlight;
    QHash<QString, std::pair<QList<Section>, qint64>> m_sections;   // base -> sections, fetched at (ms)
    bool m_sqlWarned = false;
};

// Does this Plex metadata item own the given Part id?
bool plexItemHasPart(const QJsonObject& item, const QString& part);

}  // namespace mrpc
