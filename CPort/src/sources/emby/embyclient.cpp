#include "embyclient.h"

#include "app/config.h"
#include "app/log.h"
#include "app/processwatcher.h"
#include "metadata/metadata.h"
#include "sources/source.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

#include <windows.h>
#include <tlhelp32.h>

namespace mrpc {

namespace {
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

constexpr int ITEM_TIMEOUT_MS = 10000;

const QStringList EMBY_PROCESS_NAMES{QStringLiteral("emby.client.winui.exe"), QStringLiteral("emby theater.exe"),
                                     QStringLiteral("embytheater.exe"), QStringLiteral("emby.exe"),
                                     QStringLiteral("emby server.exe")};
}  // namespace

std::shared_ptr<EmbyClient> EmbyClient::shared() {
    static std::weak_ptr<EmbyClient> weak;
    auto p = weak.lock();
    if (!p) {
        p = std::shared_ptr<EmbyClient>(new EmbyClient);
        weak = p;
    }
    return p;
}

QString EmbyClient::providerId(const QJsonObject& providers, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        const QJsonValue v = providers.value(QLatin1StringView(k));
        const QString s = v.isString() ? v.toString() : v.isDouble() ? QString::number(v.toInteger()) : QString();
        if (!s.isEmpty()) return s;
    }
    return {};
}

// --- lifecycle ---------------------------------------------------------------

void EmbyClient::start(const SourceContext& ctx) {
    if (m_started) return;
    m_started = true;
    m_nam = ctx.nam;
    m_metadata = ctx.metadata;

    const Config& c = cfg();
    m_server = c.str(QStringLiteral("EMBY_SERVER"));
    while (m_server.endsWith(u'/')) m_server.chop(1);
    m_token = c.str(QStringLiteral("TOKEN"));
    m_userId = c.str(QStringLiteral("EMBY_USER_ID"));
    m_enabled = c.flag(QStringLiteral("EMBY_ENABLED"), true);
    m_autoPause = c.flag(QStringLiteral("AUTO_PAUSE_WHEN_CLOSED"), true);
    m_interval = std::max(1, c.integer(QStringLiteral("UPDATE_INTERVAL"), 15));
    m_reconcileIntervalS = std::clamp(m_interval, 5, 15);
    m_reconcileTimeoutS = std::max(1, c.integer(QStringLiteral("RECONCILE_TIMEOUT"), 4));
    m_holdS = c.integer(QStringLiteral("PAUSED_SESSION_HOLD"), 8);
    m_nullTtlMs = c.integer(QStringLiteral("POSTER_NULL_TTL"), 300) * 1000LL;
    m_cacheMax = std::max(1, c.integer(QStringLiteral("CACHE_MAX_SIZE"), 300));

    if (m_enabled && (m_server.isEmpty() || m_token.isEmpty() || m_userId.isEmpty())) {
        mrpcLog() << "Emby source: DISABLED (EMBY_SERVER, TOKEN and EMBY_USER_ID must all be set)";
        m_enabled = false;
    } else {
        mrpcLog() << "Emby source:" << (m_enabled ? "ENABLED" : "DISABLED (via .env)");
    }
    if (!m_enabled) return;

    if (m_autoPause) {
        mrpcLog() << "Auto-pause when Emby closes: ENABLED";
        if (processRunning()) mrpcLog() << "Emby app is running";
        else mrpcLog() << "Emby app NOT detected - Emby RPC paused until the app opens";
    } else {
        mrpcLog() << "Auto-pause when Emby closes: DISABLED (via .env)";
    }

#ifdef MRPC_HAVE_WEBSOCKETS
    m_feed = std::make_unique<WebSocketSessionFeed>(m_server, m_token);
#else
    m_feed = std::make_unique<PollingSessionFeed>(m_nam, m_server, m_token);
#endif
    connect(m_feed.get(), &SessionFeed::updated, this, [this] { setSessions(m_feed->sessions()); });
}

void EmbyClient::stop() {
    if (m_feed) m_feed->stop();
}

// --- sessions (get_reconciled_sessions) -----------------------------------------

void EmbyClient::update() {
    if (!m_started) return;

    bool allowed = m_enabled;
    if (allowed && m_autoPause) {
        const bool running = processRunning();
        if (running && !m_wasRunning) mrpcLog() << "Emby app detected";
        else if (!running && m_wasRunning) mrpcLog() << "Emby app closed";
        m_wasRunning = running;
        allowed = running;
    }
    if (allowed != m_allowed) {
        m_allowed = allowed;
        Q_EMIT changed();
    }

    // Only hit Emby when its source can be shown: no /Sessions while Emby is
    // disabled or the local app is closed.
    if (!allowed) {
        if (m_feed && m_feed->running()) m_feed->stop();
        return;
    }
    if (!m_feed->running()) m_feed->start();

    const qint64 now = nowMs();
    const bool feedFresh =
        m_feed->connected() && now - m_feed->lastMessageMs() <= std::max(10, m_interval * 2) * 1000LL;

    if (feedFresh) {
        // The feed keeps m_sessions current. A push feed gets an HTTP confirmation
        // now and then (Emby can miss a pause / item change / stop transition).
        if (m_feed->needsReconcile() && now - m_lastReconcileMs >= m_reconcileIntervalS * 1000LL) {
            m_lastReconcileMs = now;
            fetchSessions(m_reconcileTimeoutS * 1000);
        }
        return;
    }

    // No live feed: HTTP is the only source, throttled to UPDATE_INTERVAL.
    if (now - m_lastReconcileMs >= m_interval * 1000LL) {
        m_lastReconcileMs = now;
        fetchSessions(ITEM_TIMEOUT_MS);
    }
}

void EmbyClient::fetchSessions(int timeoutMs) {
    if (m_fetching) return;
    m_fetching = true;
    get(QStringLiteral("/Sessions"), timeoutMs, [this](bool ok, const QJsonDocument& doc) {
        m_fetching = false;
        if (ok && doc.isArray()) {
            m_httpOk = true;
            setSessions(doc.array());
            return;
        }
        m_httpOk = false;
        // A failed confirmation keeps the feed's sessions; with no feed there is nothing.
        if (!(m_feed && m_feed->connected())) setSessions({});
    });
}

QString EmbyClient::sessionKey() const {
    // Only what changes the picture: my sessions, their item and pause state.
    // (Position moves every second; the 2 s tick picks that up without a signal.)
    QStringList parts;
    for (const QJsonValue& v : m_sessions) {
        const QJsonObject s = v.toObject();
        if (s.value(QStringLiteral("UserId")).toString() != m_userId) continue;
        const QJsonObject item = s.value(QStringLiteral("NowPlayingItem")).toObject();
        parts << QStringLiteral("%1:%2:%3")
                     .arg(s.contains(QStringLiteral("NowPlayingItem")))
                     .arg(item.value(QStringLiteral("Id")).toString())
                     .arg(s.value(QStringLiteral("PlayState")).toObject().value(QStringLiteral("IsPaused")).toBool());
    }
    return parts.join(u'|');
}

void EmbyClient::setSessions(const QJsonArray& sessions) {
    m_sessions = sessions;
    const QString key = sessionKey();
    if (key != m_lastKey) {
        m_lastKey = key;
        Q_EMIT changed();
    }
}

QJsonObject EmbyClient::playingSession() {
    if (!m_allowed) return {};
    for (const QJsonValue& v : m_sessions) {
        const QJsonObject s = v.toObject();
        if (s.value(QStringLiteral("UserId")).toString() == m_userId && s.contains(QStringLiteral("NowPlayingItem")))
            return s;
    }
    if (!m_heldSession.isEmpty()) {
        const QJsonObject item = m_heldSession.value(QStringLiteral("NowPlayingItem")).toObject();
        const QJsonObject play = m_heldSession.value(QStringLiteral("PlayState")).toObject();
        const double runtime = ticksToSec(item.value(QStringLiteral("RunTimeTicks")));
        const double position = ticksToSec(play.value(QStringLiteral("PositionTicks")));
        const bool nearEnd = runtime > 0 && position >= std::max(0.0, runtime - 5);
        if (!nearEnd && nowMs() - m_heldSinceMs < m_holdS * 1000LL) {
            mrpcDebug() << "No live Emby session - holding last paused state";
            return m_heldSession;
        }
        m_heldSession = {};
        m_heldSinceMs = 0;
    }
    return {};
}

QJsonObject EmbyClient::browsingSession() const {
    if (!m_allowed) return {};
    for (const QJsonValue& v : m_sessions) {
        const QJsonObject s = v.toObject();
        if (s.value(QStringLiteral("UserId")).toString() == m_userId && !s.contains(QStringLiteral("NowPlayingItem")))
            return s;
    }
    return {};
}

void EmbyClient::notePlayed(const QJsonObject& session, bool paused) {
    // Only reset the timestamp on the pause transition so PAUSED_SESSION_HOLD
    // really expires after the configured time.
    if (paused) {
        if (m_heldSession.isEmpty()) m_heldSinceMs = nowMs();
        m_heldSession = session;
    } else {
        m_heldSession = {};
        m_heldSinceMs = 0;
    }
}

// --- Emby app process (is_emby_app_running) -------------------------------------

bool EmbyClient::processRunning() {
    // Shared, cached process scan (5 s while a watched app runs, 10 s otherwise).
    const QStringList found = ProcessWatcher::instance().find(EMBY_PROCESS_NAMES);
    m_procRunning = !found.isEmpty();
    if (m_procRunning && !m_procLogged) mrpcLog() << "Detected Emby process:" << found.join(QStringLiteral(", "));
    m_procLogged = m_procRunning;
    return m_procRunning;
}

// --- HTTP + caches ----------------------------------------------------------------

void EmbyClient::get(const QString& pathAndQuery, int timeoutMs, JsonHandler done) {
    QNetworkRequest req(QUrl(m_server + pathAndQuery));
    req.setRawHeader("X-Emby-Token", m_token.toUtf8());
    req.setTransferTimeout(timeoutMs);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool ok = reply->error() == QNetworkReply::NoError && status == 200;
        if (!ok) mrpcDebug() << "Emby GET" << reply->url().path() << "failed:" << status << reply->errorString();
        done(ok, ok ? QJsonDocument::fromJson(body) : QJsonDocument());
    });
}

template <typename T>
void EmbyClient::store(Cache<T>& cache, const QString& key, T value, qint64 ttlMs) {
    if (!cache.contains(key) && cache.size() >= m_cacheMax) {
        auto oldest = cache.begin();
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (it->at < oldest->at) oldest = it;
        cache.erase(oldest);
    }
    cache.insert(key, Entry<T>{std::move(value), nowMs(), ttlMs});
}

template <typename T>
std::optional<T> EmbyClient::cachedItem(Cache<T>& cache, const QString& kind, const QString& id, const QString& fields,
                                        std::function<T(const QJsonObject&)> parse) {
    if (id.isEmpty()) return T{};
    const auto it = cache.constFind(id);
    const bool have = it != cache.cend();
    const bool fresh = have && nowMs() - it->at < it->ttlMs;
    const QString flightKey = kind + u':' + id;
    if (!fresh && !m_inflight.contains(flightKey)) {
        m_inflight.insert(flightKey);
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("Fields"), fields);
        get(QStringLiteral("/Items/%1?%2").arg(id, q.toString(QUrl::FullyEncoded)), ITEM_TIMEOUT_MS,
            [this, &cache, kind, id, flightKey, parse](bool ok, const QJsonDocument& doc) {
                m_inflight.remove(flightKey);
                if (ok && doc.isObject()) {
                    store(cache, id, parse(doc.object()), m_posterTtlMs);
                } else {
                    mrpcLog() << kind << "fetch error for" << id;
                    // Keep a stale value if there is one; else remember "nothing" briefly.
                    const auto old = cache.constFind(id);
                    store(cache, id, old != cache.cend() ? old->value : T{}, m_nullTtlMs);
                }
                Q_EMIT changed();
            });
    }
    if (have) return it->value;
    return std::nullopt;
}

std::optional<EmbySeriesInfo> EmbyClient::seriesInfo(const QString& seriesId) {
    return cachedItem<EmbySeriesInfo>(
        m_series, QStringLiteral("Series info"), seriesId,
        QStringLiteral("Genres,CommunityRating,OfficialRating,CriticRating,ProviderIds,ProductionYear"),
        [](const QJsonObject& d) {
            const QJsonObject providers = d.value(QStringLiteral("ProviderIds")).toObject();
            EmbySeriesInfo info;
            for (const QJsonValue& g : d.value(QStringLiteral("Genres")).toArray()) info.genres << g.toString();
            info.community = optNumber(d.value(QStringLiteral("CommunityRating")));
            info.official = d.value(QStringLiteral("OfficialRating")).toString();
            info.critic = optNumber(d.value(QStringLiteral("CriticRating")));
            info.year = d.value(QStringLiteral("ProductionYear")).toInt();
            info.imdbId = providerId(providers, {"Imdb", "IMDB", "imdb"});
            info.tmdbId = providerId(providers, {"Tmdb", "TheMovieDb", "tmdb"});
            mrpcLog() << QStringLiteral("Series info: community=%1, official=%2, critic=%3, year=%4, imdb=%5, tmdb=%6")
                             .arg(info.community ? QString::number(*info.community) : QStringLiteral("None"),
                                  info.official, info.critic ? QString::number(*info.critic) : QStringLiteral("None"))
                             .arg(info.year)
                             .arg(info.imdbId, info.tmdbId);
            return info;
        });
}

std::optional<EmbySeasonRating> EmbyClient::seasonRating(const QString& seasonId) {
    return cachedItem<EmbySeasonRating>(m_seasons, QStringLiteral("Season rating"), seasonId,
                                        QStringLiteral("CommunityRating,CriticRating"), [seasonId](const QJsonObject& d) {
                                            EmbySeasonRating r{optNumber(d.value(QStringLiteral("CommunityRating"))),
                                                               optNumber(d.value(QStringLiteral("CriticRating")))};
                                            mrpcLog() << "Season rating" << seasonId << "community="
                                                      << (r.community ? *r.community : -1) << "critic="
                                                      << (r.critic ? *r.critic : -1);
                                            return r;
                                        });
}

std::optional<EmbyItemRating> EmbyClient::itemRating(const QString& itemId) {
    return cachedItem<EmbyItemRating>(
        m_items, QStringLiteral("Item rating"), itemId,
        QStringLiteral("CommunityRating,OfficialRating,CriticRating,ProviderIds"), [](const QJsonObject& d) {
            const QJsonObject providers = d.value(QStringLiteral("ProviderIds")).toObject();
            EmbyItemRating r;
            r.community = optNumber(d.value(QStringLiteral("CommunityRating")));
            r.official = d.value(QStringLiteral("OfficialRating")).toString();
            r.critic = optNumber(d.value(QStringLiteral("CriticRating")));
            r.imdbId = providerId(providers, {"Imdb", "IMDB", "imdb"});
            r.tmdbId = providerId(providers, {"Tmdb", "TheMovieDb", "tmdb"});
            mrpcLog() << "Item rating fetch: community=" << (r.community ? *r.community : -1) << "official=" << r.official
                      << "imdb=" << r.imdbId << "tmdb=" << r.tmdbId;
            return r;
        });
}

std::optional<QString> EmbyClient::poster(const QJsonObject& item) {
    const QString type = item.value(QStringLiteral("Type")).toString();
    QString posterId = item.value(QStringLiteral("Id")).toString();
    if (type == QStringLiteral("Episode")) {
        const QString seriesId = item.value(QStringLiteral("SeriesId")).toString();
        if (!seriesId.isEmpty()) posterId = seriesId;
    }
    if (posterId.isEmpty()) return QString();

    // A failed lookup caches "" for POSTER_NULL_TTL so a hiccup does not pin the
    // fallback icon for the full 6 h.
    const auto it = m_posters.constFind(posterId);
    if (it != m_posters.cend() && nowMs() - it->at < it->ttlMs) return it->value;
    const std::optional<QString> stale = it != m_posters.cend() ? std::optional<QString>(it->value) : std::nullopt;

    const QString embyUrl = m_server + QStringLiteral("/Items/%1/Images/Primary?maxWidth=900").arg(posterId);

    if (Metadata::uploadEnabled() && m_metadata) {
        const auto hosted = m_metadata->hostedImage(embyUrl, {{QByteArrayLiteral("X-Emby-Token"), m_token.toUtf8()}}, true);
        if (!hosted) return stale;   // still uploading (Metadata::updated re-renders)
        if (!hosted->isEmpty()) {
            store(m_posters, posterId, *hosted, m_posterTtlMs);
            return *hosted;
        }
        mrpcLog() << "Image upload failed for" << posterId << "- trying direct Emby URL";
    }

    // Direct Emby URL only when https: Discord rejects plain http, which would kill
    // the whole assets block including the small icons.
    if (embyUrl.startsWith(QStringLiteral("https://"))) {
        store(m_posters, posterId, embyUrl, m_posterTtlMs);
        return embyUrl;
    }
    store(m_posters, posterId, QString(), m_nullTtlMs);
    return QString();
}

}  // namespace mrpc
