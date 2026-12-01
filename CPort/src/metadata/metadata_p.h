#pragma once
// Internal state of Metadata: TTL/LRU caches, in-flight sets, HTTP helpers and
// the image-host state. Not part of the public API.

#include "metadata.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <functional>
#include <vector>

class QNetworkReply;
class QNetworkRequest;

namespace mrpc {

inline double nowSecs() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

// Settings (rt.py), read on use so a reloaded .env applies.
namespace mdcfg {
constexpr int kPosterCacheTtl = 21600;   // POSTER_CACHE_TTL: 6 h
constexpr int kOmdbCacheTtl = 86400;     // OMDB_CACHE_TTL: 24 h (TMDB ratings too)
constexpr int kExtApiTimeoutMs = 5000;   // EXT_API_TIMEOUT
int posterNullTtl();                     // POSTER_NULL_TTL (300)
int cacheMaxSize();                      // CACHE_MAX_SIZE (300)
int imgCacheSaveInterval();              // IMG_CACHE_SAVE_INTERVAL (15)
int uploadExpiry();                      // _parse_duration(ZIPLINE_EXPIRES)
int imgCacheTtl();                       // max(3600, expiry - 6 h)
}  // namespace mdcfg

// OrderedDict-style LRU cache with timestamps (rt._evict_oldest + _cache_store).
template <class V>
class TtlCache {
public:
    const V* get(const QString& key, double ttl) {
        auto it = m_map.find(key);
        if (it == m_map.end() || nowSecs() - it->ts >= ttl) return nullptr;
        it->use = ++m_tick;
        return &it->value;
    }
    // A failed lookup is back-dated so it expires after POSTER_NULL_TTL.
    void store(const QString& key, V value, double ttl, bool failed) {
        double ts = nowSecs();
        if (failed) ts -= std::max(0.0, ttl - mdcfg::posterNullTtl());
        if (!m_map.contains(key) && m_map.size() >= mdcfg::cacheMaxSize()) evictOldest();
        m_map.insert(key, Entry{std::move(value), ts, ++m_tick});
    }

private:
    struct Entry {
        V value;
        double ts = 0;
        quint64 use = 0;
    };
    void evictOldest() {
        auto oldest = m_map.end();
        for (auto it = m_map.begin(); it != m_map.end(); ++it)
            if (oldest == m_map.end() || it->use < oldest->use) oldest = it;
        if (oldest != m_map.end()) m_map.erase(oldest);
    }
    QHash<QString, Entry> m_map;
    quint64 m_tick = 0;
};

struct MetadataPrivate {
    // status 0 = network error / timeout.
    using Done = std::function<void(int status, const QByteArray& body)>;

    explicit MetadataPrivate(Metadata* q) : q(q) {}

    Metadata* q;

    // --- HTTP ---------------------------------------------------------------
    void get(const QUrl& url, int timeoutMs, Done done, const QHash<QByteArray, QByteArray>& headers = {});
    void finish(QNetworkReply* reply, Done done);
    void notify();   // emit updated() once per event-loop pass

    bool notifyQueued = false;

    // --- metadata.py ----------------------------------------------------------
    TtlCache<MediaMeta> metaCache;            // netflix_meta_cache
    TtlCache<double> tmdbCache;               // tmdb_cache (0 = none)
    TtlCache<double> omdbCache;               // omdb_cache (0 = none)
    QSet<QString> inflight;                   // cache keys being fetched

    void fetchMeta(const QString& key, const QString& title, const QString& type, int season, int year = 0);
    void fetchTmdbRating(const QString& key, const QString& tmdbId, const QString& title, int year,
                         const QString& type);
    void fetchOmdbRating(const QString& key, const QString& imdbId, const QString& title, int year,
                         const QString& type);

    // --- images.py ------------------------------------------------------------
    struct ImgEntry {
        QString hosted;
        double ts = 0;
    };
    QHash<QString, ImgEntry> imgCache;        // _img_cache, mirrors image_cache.json
    bool imgCacheLoaded = false;
    double imgCacheLastSave = 0;
    QTimer* imgSaveTimer = nullptr;
    QHash<QString, double> imgFailed;         // key -> failure time (in memory only)
    QSet<QString> imgInflight;

    QString ziplineFolderId;                  // resolved folder id ("" = none yet)
    bool ziplineFolderResolving = false;
    std::vector<std::function<void()>> ziplineFolderWaiters;

    static QString imgCacheKey(const QString& url, bool square);
    QString imgCachePath() const;
    void imgCacheLoad();
    void imgCacheSave(bool force = false);
    void startUpload(const QString& key, const QString& url, const QHash<QByteArray, QByteArray>& headers,
                     bool square);
    void uploadBytes(const QByteArray& jpeg, std::function<void(QString)> done);
    void ziplineUpload(const QByteArray& jpeg, std::function<void(QString)> done);
    void imgbbUpload(const QByteArray& jpeg, std::function<void(QString)> done);
    void ziplineFolder(std::function<void()> then);
};

}  // namespace mrpc
