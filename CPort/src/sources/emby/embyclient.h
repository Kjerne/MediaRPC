#pragma once
// Shared Emby state for the two Emby sources (playing + browsing): the session
// list (source_emby.get_reconciled_sessions), Emby app process detection
// (is_emby_app_running), the paused-session hold from app.py's rpc_loop, and the
// Emby item lookups from metadata.py (get_series_info / get_season_rating /
// get_item_rating) plus images.get_poster. resolve_rating itself is
// Metadata::resolveRating, fed with the Emby community/critic ratings from here.
//
// Everything is async: lookups return nullopt while a request is in flight and
// emit changed() when it lands, so the App re-renders. Cached values are served
// stale while they refresh, so only the very first lookup of an item is pending.

#include "sessionfeed.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

class Metadata;
struct SourceContext;

struct EmbySeriesInfo {
    QStringList genres;
    std::optional<double> community, critic;
    QString official, imdbId, tmdbId;
    int year = 0;
};

struct EmbySeasonRating {
    std::optional<double> community, critic;
};

struct EmbyItemRating {
    std::optional<double> community, critic;
    QString official, imdbId, tmdbId;
};

class EmbyClient : public QObject {
    Q_OBJECT
public:
    // One instance shared by both Emby sources; lives as long as either holds it.
    static std::shared_ptr<EmbyClient> shared();

    void start(const SourceContext& ctx);   // idempotent (both sources call it)
    void stop();

    // Call once per tick from active(): checks the Emby app, starts/stops the feed,
    // and kicks an HTTP fetch when one is due. Cheap when called twice.
    void update();

    bool enabled() const { return m_enabled; }
    bool allowed() const { return m_allowed; }   // enabled and (auto-pause off or app running)
    bool feedConnected() const { return m_feed && m_feed->connected(); }
    QString userId() const { return m_userId; }

    // My session with a NowPlayingItem, or the held paused one (PAUSED_SESSION_HOLD).
    QJsonObject playingSession();
    // My session without a NowPlayingItem (browsing the library).
    QJsonObject browsingSession() const;
    // update_rpc's bookkeeping for the hold: remember the session while paused.
    void notePlayed(const QJsonObject& session, bool paused);
    // update_rpc forces a reconcile near the end of an episode so the next one shows fast.
    void forceReconcile() { m_lastReconcileMs = 0; }

    // --- lookups (nullopt = still fetching) ---------------------------------
    std::optional<EmbySeriesInfo> seriesInfo(const QString& seriesId);
    std::optional<EmbySeasonRating> seasonRating(const QString& seasonId);
    std::optional<EmbyItemRating> itemRating(const QString& itemId);
    // images.get_poster: hosted (Zipline/ImgBB) poster, else the direct Emby URL when
    // it is https, else empty (caller uses the "emby" asset).
    std::optional<QString> poster(const QJsonObject& item);
    static double ticksToSec(const QJsonValue& v) { return v.toDouble() / 10'000'000.0; }
    static std::optional<double> optNumber(const QJsonValue& v) {
        return v.isDouble() ? std::optional<double>(v.toDouble()) : std::nullopt;
    }
    static QString providerId(const QJsonObject& providers, std::initializer_list<const char*> keys);

    int interval() const { return m_interval; }

Q_SIGNALS:
    void changed();   // sessions changed in a way that matters, or a lookup landed

private:
    EmbyClient() = default;

    template <typename T>
    struct Entry {
        T value;
        qint64 at = 0;
        qint64 ttlMs = 0;
    };
    template <typename T>
    using Cache = QHash<QString, Entry<T>>;
    template <typename T>
    void store(Cache<T>& cache, const QString& key, T value, qint64 ttlMs);

    // Cached GET /Items/<id>?Fields=...: value now (stale while refreshing) or
    // nullopt while the first fetch runs. A failed fetch caches `fallback` briefly.
    template <typename T>
    std::optional<T> cachedItem(Cache<T>& cache, const QString& kind, const QString& id, const QString& fields,
                                std::function<T(const QJsonObject&)> parse);

    using JsonHandler = std::function<void(bool ok, const QJsonDocument& doc)>;
    void get(const QString& pathAndQuery, int timeoutMs, JsonHandler done);

    bool processRunning();
    void fetchSessions(int timeoutMs);
    void setSessions(const QJsonArray& sessions);
    QString sessionKey() const;

    QNetworkAccessManager* m_nam = nullptr;
    Metadata* m_metadata = nullptr;
    std::unique_ptr<SessionFeed> m_feed;
    bool m_started = false;

    // config
    bool m_enabled = true, m_autoPause = true;
    QString m_server, m_token, m_userId;
    int m_interval = 15, m_reconcileIntervalS = 15, m_reconcileTimeoutS = 4, m_holdS = 8;
    qint64 m_posterTtlMs = 21600'000, m_nullTtlMs = 300'000;
    int m_cacheMax = 300;

    // sessions
    QJsonArray m_sessions;          // rt.current_sessions
    bool m_httpOk = false;          // rt.http_sessions is not None
    qint64 m_lastReconcileMs = 0;
    bool m_fetching = false;
    QString m_lastKey;              // what changed() compares

    // allowed / process detection
    bool m_allowed = false;
    bool m_wasRunning = true;
    qint64 m_procCheckedMs = 0;
    bool m_procRunning = true;
    bool m_procLogged = false;

    // paused-session hold
    QJsonObject m_heldSession;
    qint64 m_heldSinceMs = 0;

    // lookup caches
    Cache<EmbySeriesInfo> m_series;
    Cache<EmbySeasonRating> m_seasons;
    Cache<EmbyItemRating> m_items;
    Cache<QString> m_posters;
    QSet<QString> m_inflight;
};

}  // namespace mrpc
