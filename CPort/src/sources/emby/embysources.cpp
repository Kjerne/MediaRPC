// Emby sources (source_emby.py): playing (update_rpc, priority EmbyPlaying) and
// browsing (update_rpc_browsing, priority EmbyBrowsing). Both share one EmbyClient.

#include "app/config.h"
#include "app/log.h"
#include "app/tray.h"
#include "discord/presence.h"
#include "discord/template.h"
#include "embyclient.h"
#include "metadata/metadata.h"
#include "sources/source.h"

#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>

namespace mrpc {

namespace {
const QString EMBY_ASSET = QStringLiteral("emby");   // bundled Discord app asset

// A brand-new item waits this long for its Emby/TMDB lookups before it is shown
// with whatever is known (Python blocked on them; this keeps the first push complete).
constexpr qint64 LOOKUP_GRACE_MS = 4000;

QString str(const QJsonObject& o, const char* key) { return o.value(QLatin1StringView(key)).toString(); }
}  // namespace

// ---------------------------------------------------------------------------------
// Playing
// ---------------------------------------------------------------------------------

class EmbyPlayingSource : public Source {
public:
    QString id() const override { return QStringLiteral("emby"); }
    int priority() const override { return EmbyPlaying; }

    void start() override {
        m_client = EmbyClient::shared();
        m_client->start(ctx);
        // Only this source forwards, so one client change is one App tick.
        connect(m_client.get(), &EmbyClient::changed, this, &Source::changed);
    }

    void stop() override {
        if (m_client) m_client->stop();
    }

    bool active() override {
        if (!m_client) return false;
        m_client->update();
        m_session = m_client->playingSession();
        return !m_session.isEmpty();
    }

    // Idle tooltip (app.py idle branch + tooltip_heartbeat).
    QString idleStatus() const override {
        if (!m_client || !m_client->enabled()) return {};
        if (!m_client->allowed()) return QStringLiteral("App not running");
        if (!m_client->feedConnected()) return QStringLiteral("Server unreachable (retrying...)");
        return {};
    }

    void reset() override {
        m_lastItemId.reset();
        m_lastPosition = 0;
        m_lastPaused = false;
        m_lastStart.reset();
        m_lastEnd.reset();
        m_gateItem.clear();
    }

    void render() override;

private:
    std::shared_ptr<EmbyClient> m_client;
    QJsonObject m_session;

    std::optional<QString> m_lastItemId;
    double m_lastPosition = 0;
    bool m_lastPaused = false;
    std::optional<qint64> m_lastStart, m_lastEnd;

    QString m_gateItem;
    qint64 m_gateStartMs = 0;
};

void EmbyPlayingSource::render() {
    if (m_session.isEmpty()) return;
    Presence& presence = *ctx.presence;
    EmbyClient& emby = *m_client;

    const QJsonObject item = m_session.value(QStringLiteral("NowPlayingItem")).toObject();
    const QJsonObject play = m_session.value(QStringLiteral("PlayState")).toObject();
    const bool paused = play.value(QStringLiteral("IsPaused")).toBool(false);
    const double runtime = EmbyClient::ticksToSec(item.value(QStringLiteral("RunTimeTicks")));
    const double position = EmbyClient::ticksToSec(play.value(QStringLiteral("PositionTicks")));
    const QString itemId = str(item, "Id");
    const QString title = str(item, "Name");
    const QString mediaType = str(item, "Type");

    // --- metadata (all async; `pending` while a first lookup is in flight) -------
    bool pending = false;
    QString details, state, largeText, tooltip, rpcName;
    ButtonContext btn;
    double rating = 0;
    tpl::Tokens tokens;   // TPL_* template tokens; rating/runtime/state added below

    if (mediaType == QStringLiteral("Episode")) {
        const QString seriesName = item.value(QStringLiteral("SeriesName")).toString(QStringLiteral("TV Show"));
        const int year = item.value(QStringLiteral("ProductionYear")).toInt();   // episode year, display only
        // Some libraries bake the year into SeriesName ("Yellowstone (2018)"): don't double it.
        static const QRegularExpression hasYear(QStringLiteral(R"(\(\d{4}\)\s*$)"));
        const QString yearStr = hasYear.match(seriesName).hasMatch() || !year ? QString() : QStringLiteral(" (%1)").arg(year);

        const auto seriesOpt = emby.seriesInfo(str(item, "SeriesId"));
        if (!seriesOpt) pending = true;
        const EmbySeriesInfo series = seriesOpt.value_or(EmbySeriesInfo{});
        const QString genreStr = series.genres.mid(0, 3).join(QStringLiteral(", "));
        details = genreStr.isEmpty() ? seriesName + yearStr : QStringLiteral("%1%2 • %3").arg(seriesName, yearStr, genreStr);

        const QJsonValue seasonV = item.value(QStringLiteral("ParentIndexNumber"));
        const QJsonValue episodeV = item.value(QStringLiteral("IndexNumber"));
        const QString season = seasonV.isDouble() ? QString::number(seasonV.toInt()) : QStringLiteral("?");
        const QString episode = episodeV.isDouble() ? QString::number(episodeV.toInt()) : QStringLiteral("?");
        state = QStringLiteral("S%1E%2 %3").arg(season, episode, title);

        // Rating fallback: Episode -> Season -> Series.
        const auto epCommunity = EmbyClient::optNumber(item.value(QStringLiteral("CommunityRating")));
        const auto epCritic = EmbyClient::optNumber(item.value(QStringLiteral("CriticRating")));
        EmbySeasonRating seasonR;
        if (!epCommunity) {
            const auto s = emby.seasonRating(str(item, "SeasonId"));
            if (!s) pending = true;
            seasonR = s.value_or(EmbySeasonRating{});
        }
        const auto community = epCommunity ? epCommunity : seasonR.community ? seasonR.community : series.community;
        const auto critic = epCritic ? epCritic : seasonR.critic ? seasonR.critic : series.critic;
        mrpcDebug() << "Episode rating chain: ep=" << epCommunity.value_or(-1) << "season=" << seasonR.community.value_or(-1)
                    << "series=" << series.community.value_or(-1);

        // Series premiere year (not the episode's) for TMDB/OMDB title searches.
        const auto r = ctx.metadata->resolveRating(
            {community, critic, series.tmdbId, series.imdbId, seriesName, series.year, QStringLiteral("tv")});
        if (!r) pending = true;
        rating = r.value_or(0);
        largeText = buildLargeText(rating, series.official, runtime);
        tooltip = QStringLiteral("%1 %2 - S%3E%4").arg(paused ? QStringLiteral("⏸") : QStringLiteral("▶"), seriesName, season, episode);
        rpcName = seriesName;
        btn = {series.imdbId, series.tmdbId, QStringLiteral("tv")};
        tokens = {{QStringLiteral("title"), seriesName},
                  {QStringLiteral("series"), seriesName},
                  {QStringLiteral("year"), yearStr.isEmpty() ? QString() : QString::number(year)},
                  {QStringLiteral("season"), seasonV.isDouble() ? season : QString()},
                  {QStringLiteral("episode"), seasonV.isDouble() && episodeV.isDouble() ? QStringLiteral("S%1E%2").arg(season, episode)
                                              : episodeV.isDouble() ? QStringLiteral("E%1").arg(episode) : QString()},
                  {QStringLiteral("episode_title"), title},
                  {QStringLiteral("official_rating"), series.official},
                  {QStringLiteral("genres"), genreStr}};
    } else {
        const int year = item.value(QStringLiteral("ProductionYear")).toInt();
        const QString yearStr = year ? QStringLiteral(" (%1)").arg(year) : QString();
        details = title + yearStr;

        QStringList genres;
        for (const QJsonValue& g : item.value(QStringLiteral("Genres")).toArray()) genres << g.toString();
        const QString genreStr = genres.mid(0, 3).join(QStringLiteral(", "));
        state = genreStr.isEmpty() ? QStringLiteral("Movie") : genreStr;

        auto community = EmbyClient::optNumber(item.value(QStringLiteral("CommunityRating")));
        QString official = str(item, "OfficialRating");
        auto critic = EmbyClient::optNumber(item.value(QStringLiteral("CriticRating")));
        const QJsonObject providers = item.value(QStringLiteral("ProviderIds")).toObject();
        QString imdb = EmbyClient::providerId(providers, {"Imdb", "IMDB", "imdb"});
        QString tmdb = EmbyClient::providerId(providers, {"Tmdb", "TheMovieDb", "tmdb"});
        if (!community) {
            const auto f = emby.itemRating(itemId);
            if (!f) pending = true;
            const EmbyItemRating fetched = f.value_or(EmbyItemRating{});
            community = fetched.community;
            if (official.isEmpty()) official = fetched.official;
            if (!critic) critic = fetched.critic;
            if (imdb.isEmpty()) imdb = fetched.imdbId;
            if (tmdb.isEmpty()) tmdb = fetched.tmdbId;
        }
        const auto r = ctx.metadata->resolveRating({community, critic, tmdb, imdb, title, year, QStringLiteral("movie")});
        if (!r) pending = true;
        rating = r.value_or(0);
        largeText = buildLargeText(rating, official, runtime);
        tooltip = QStringLiteral("%1 %2%3").arg(paused ? QStringLiteral("⏸") : QStringLiteral("▶"), title, yearStr);
        rpcName = title;
        btn = {imdb, tmdb, QStringLiteral("movie")};
        tokens = {{QStringLiteral("title"), title},
                  {QStringLiteral("year"), year ? QString::number(year) : QString()},
                  {QStringLiteral("official_rating"), official},
                  {QStringLiteral("genres"), genreStr}};
    }

    const auto posterOpt = emby.poster(item);
    if (!posterOpt) pending = true;
    const QString poster = posterOpt.value_or(QString());

    // A new item waits briefly for its lookups so the first push is complete;
    // late data re-renders through EmbyClient::changed / Metadata::updated.
    const qint64 nowMsVal = QDateTime::currentMSecsSinceEpoch();
    if (pending && (!m_lastItemId || *m_lastItemId != itemId)) {
        if (m_gateItem != itemId) {
            m_gateItem = itemId;
            m_gateStartMs = nowMsVal;
        }
        if (nowMsVal - m_gateStartMs < LOOKUP_GRACE_MS) return;
    }

    // --- timer anchoring --------------------------------------------------------
    // Clear on item switch or pause toggle so Discord drops stale timestamps.
    const bool itemChanged = m_lastItemId && itemId != *m_lastItemId;
    const bool pauseChanged = paused != m_lastPaused;
    if (itemChanged) mrpcLog() << "Item changed, forcing Discord refresh...";
    if (pauseChanged) mrpcLog() << "Pause state changed:" << (paused ? "PAUSED" : "PLAYING");
    presence.clearForChange(itemChanged || pauseChanged);

    const bool positionJump = std::abs(position - m_lastPosition) > (emby.interval() + 2);
    const bool nearEnd = runtime > 0 && position >= runtime - 5;
    const bool needsTimer = !m_lastItemId || itemId != *m_lastItemId || pauseChanged || positionJump ||
                            nearEnd;   // nearEnd: a stale end would pin the bar at 100%

    // Near the end of an episode, reconcile now so the next one arrives fast.
    if (nearEnd && !paused) emby.forceReconcile();

    const double nowS = nowMsVal / 1000.0;
    std::optional<qint64> start, end;
    if (needsTimer || !m_lastStart) {
        if (!paused) {
            start = static_cast<qint64>(nowS - position);
            end = std::max(static_cast<qint64>(nowS) + 5, static_cast<qint64>(nowS + (runtime - position)));
            mrpcDebug() << "Timer: Playing - start=" << *start << "end=" << *end;
        } else {
            mrpcDebug() << "Timer: PAUSED - no timestamps (timer hidden)";
        }
        m_lastStart = start;
        m_lastEnd = end;
    } else if (!paused) {
        start = m_lastStart;
        end = m_lastEnd;
    }

    m_lastItemId = itemId;
    m_lastPosition = position;
    m_lastPaused = paused;

    // --- push -------------------------------------------------------------------
    const QString smallImg = paused ? kStatusIconPause : kStatusIconPlay;
    const QString smallTxt = paused ? QStringLiteral("Paused") : QStringLiteral("Playing");

    // Watching (type 3) shows only two text lines (no large_text row), so fold the
    // rating onto the state line, like the browser path.
    if (rating > 0)
        state = state.isEmpty() ? QStringLiteral("⭐ %1").arg(rating, 0, 'f', 1)
                                : QStringLiteral("%1 • ⭐ %2").arg(state).arg(rating, 0, 'f', 1);

    const QString largeImage = poster.isEmpty() ? EMBY_ASSET : poster;

    tokens.insert(QStringLiteral("rating"), tpl::ratingText(rating));
    tokens.insert(QStringLiteral("runtime"), formatRuntime(runtime));
    tokens.insert(QStringLiteral("service"), QStringLiteral("Emby"));
    tokens.insert(QStringLiteral("state"), smallTxt);
    tpl::apply(QStringLiteral("emby"), tokens, details, state);

    Activity act;
    act.name = rpcName;
    act.type = 3;   // "Watching <name>"
    act.details = details;
    act.state = state;
    act.largeImage = largeImage;
    act.largeText = largeText;
    act.smallImage = smallImg;
    act.smallText = smallTxt;
    act.serviceKey = QStringLiteral("emby");
    act.tokens = tokens;
    act.paused = paused;
    act.positionS = position;
    act.durationS = runtime > 0 ? runtime : -1;
    act.uiStampMs = nowMsVal;
    act.start = start;
    act.end = end;
    act.buttons = presence.buttons(btn);

    const QString sig = Presence::signature({rpcName, details, state, largeImage, largeText, smallImg, smallTxt,
                                             start ? QVariant(*start) : QVariant(), end ? QVariant(*end) : QVariant(), paused});
    if (presence.push(sig, act)) mrpcDebug() << "[Emby] RPC.update OK";

    ctx.tray->setIcon(paused);
    ctx.tray->setTooltip(tooltip);

    // Remember the session while paused so it can be held if NowPlayingItem vanishes.
    emby.notePlayed(m_session, paused);
}

// ---------------------------------------------------------------------------------
// Browsing
// ---------------------------------------------------------------------------------

class EmbyBrowsingSource : public Source {
public:
    QString id() const override { return QStringLiteral("emby-browsing"); }
    int priority() const override { return EmbyBrowsing; }

    void start() override {
        m_client = EmbyClient::shared();
        m_client->start(ctx);
        m_enabled = cfg().flag(QStringLiteral("BROWSING_ENABLED"), true);
    }

    bool active() override {
        if (!m_client || !m_enabled) return false;
        m_client->update();
        m_session = m_client->browsingSession();
        return !m_session.isEmpty();
    }

    void render() override {
        if (m_session.isEmpty()) return;
        const QString client = m_session.value(QStringLiteral("Client")).toString(QStringLiteral("Unknown"));
        const QString largeImage = kEmbyLogoUrl;

        Activity act;
        act.name = QStringLiteral("Emby");
        act.type = 3;   // "Watching Emby"
        act.details = QStringLiteral("Browsing Emby Library");
        act.state = QStringLiteral("Using %1").arg(client);
        act.largeImage = largeImage;
        act.largeText = QStringLiteral("Browsing Emby");
        act.buttons = ctx.presence->buttons();
        act.serviceKey = QStringLiteral("emby");
        // Static payload: pushes once, then only on the heartbeat.
        ctx.presence->push(Presence::signature({QStringLiteral("emby-browsing"), client, largeImage}), act);

        ctx.tray->setIcon(false);
        ctx.tray->setTooltip(QStringLiteral("Browsing Emby Library"));
    }

private:
    std::shared_ptr<EmbyClient> m_client;
    QJsonObject m_session;
    bool m_enabled = true;
};

}  // namespace mrpc

using mrpc::EmbyBrowsingSource;
using mrpc::EmbyPlayingSource;
MRPC_REGISTER_SOURCE(EmbyPlayingSource)
MRPC_REGISTER_SOURCE(EmbyBrowsingSource)
