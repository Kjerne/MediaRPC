#include "mediarenderer.h"

#include "app/config.h"
#include "app/log.h"
#include "app/tray.h"
#include "discord/presence.h"
#include "discord/template.h"
#include "metadata/metadata.h"

#include <QDateTime>
#include <QRegularExpression>
#include <cmath>

namespace mrpc {

namespace {
const QString NETFLIX_LOGO = QStringLiteral(
    "https://upload.wikimedia.org/wikipedia/commons/thumb/0/08/Netflix_2015_logo.svg/512px-Netflix_2015_logo.svg.png");
const QString LIVE = QStringLiteral("🔴 LIVE");
}  // namespace

QString MediaRenderer::serviceLabel(const QString& service) {
    static const QHash<QString, QString> labels{{QStringLiteral("netflix"), QStringLiteral("Netflix")},
                                                {QStringLiteral("disney"), QStringLiteral("Disney+")},
                                                {QStringLiteral("tv2"), QStringLiteral("TV 2 Play")},
                                                {QStringLiteral("silo"), QStringLiteral("Silo")}};
    return labels.value(service, QStringLiteral("Netflix"));
}

QString MediaRenderer::serviceLogo(const QString& service) {
    // Disney / TV 2 / Silo intentionally have no logo: TMDB poster or nothing.
    return (service == QStringLiteral("netflix") || !QStringList{QStringLiteral("disney"), QStringLiteral("tv2"), QStringLiteral("silo")}.contains(service))
               ? NETFLIX_LOGO
               : QString();
}

void MediaRenderer::reset() {
    m_lastTitle.reset();
    m_lastSubtitle.reset();
    m_lastPaused = false;
    m_start.reset();
    m_end.reset();
    m_browsingHidden = false;
}

void MediaRenderer::render(const MediaActivity& a, const SourceContext& ctx) {
    Presence& presence = *ctx.presence;
    Tray& tray = *ctx.tray;

    const QString service = a.service.isEmpty() ? QStringLiteral("netflix") : a.service.toLower();
    const QString label = serviceLabel(service);
    const QString logo = serviceLogo(service);
    const QString mode = a.mode.isEmpty() ? QStringLiteral("playing") : a.mode;
    // DISCORD_HIDE key: the Silage app has its own; the browser uses the site.
    const QString serviceKey = m_source == QStringLiteral("silage") ? m_source : service;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const double nowS = nowMs / 1000.0;

    QString title = a.title, subtitle = a.subtitle;
    const bool paused = a.paused, live = a.live;
    double position = a.position;
    const double duration = a.duration;
    // Each payload's position is accurate as of when it was sent; advance it by the
    // time since receipt (the extension posts on change + a 5 s heartbeat).
    const double age = std::max(0.0, (nowMs - (a.receivedAtMs ? a.receivedAtMs : nowMs)) / 1000.0);
    if (!paused && duration > 0) position = std::min(duration, position + age);

    mrpcDebug() << QStringLiteral("[%1] mode=%2 title='%3' subtitle='%4' paused=%5 pos=%6 dur=%7")
                       .arg(label, mode, title, subtitle)
                       .arg(paused)
                       .arg(position, 0, 'f', 0)
                       .arg(duration, 0, 'f', 0);

    if (mode == QStringLiteral("browsing")) {
        if (!cfg().flag(QStringLiteral("BROWSING_ENABLED"), true)) {
            if (!m_browsingHidden) {
                presence.safeClear();
                presence.forgetSignature();
                m_browsingHidden = true;
            }
            tray.setIcon(true);
            tray.setTooltip(QStringLiteral("MediaRPC"));
            return;
        }
        m_browsingHidden = false;
        Activity act;
        act.name = label;
        act.type = 3;
        act.details = QStringLiteral("Browsing %1").arg(label);
        act.state = QStringLiteral("Choosing something to watch");
        act.largeImage = logo;
        act.largeText = label;
        act.buttons = presence.buttons();
        act.serviceLabel = label;
        act.serviceKey = serviceKey;
        act.uiStampMs = nowMs;
        presence.push(Presence::signature({QStringLiteral("browsing"), service, label, logo}), act);
        tray.setIcon(false);
        tray.setTooltip(QStringLiteral("Browsing %1").arg(label));
        return;
    }
    m_browsingHidden = false;

    // --- metadata ---------------------------------------------------------
    MediaMeta meta;
    QString mediaType;
    if (isGenericTitle(title)) {
        title = label;
        subtitle.clear();
        mediaType = QStringLiteral("movie");
    } else {
        static const QRegularExpression epRe(QStringLiteral(R"(\bS?\d*E\d+\b)"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression seasonRe(QStringLiteral(R"(\bS(\d+)\s*E\d+\b)"), QRegularExpression::CaseInsensitiveOption);
        const bool looksEpisode = !subtitle.isEmpty() &&
                                  (subtitle.contains(QStringLiteral("episode"), Qt::CaseInsensitive) || epRe.match(subtitle).hasMatch());
        const auto sm = seasonRe.match(subtitle);
        const int season = sm.hasMatch() ? sm.captured(1).toInt() : 0;
        mediaType = !a.mediaType.isEmpty() ? a.mediaType : looksEpisode ? QStringLiteral("tv") : QStringLiteral("movie");
        const auto first = ctx.metadata->tmdb(title, mediaType, season, a.year);
        if (first) meta = *first;
        // Fall back to TV only once the movie search has ANSWERED "not found". While it
        // is still running (nullopt) a TV hit could land first and win the race.
        if (mediaType == QStringLiteral("movie") && first && !first->found) {
            if (const auto m = ctx.metadata->tmdb(title, QStringLiteral("tv"), season, a.year); m && m->found) {
                meta = *m;
                mediaType = QStringLiteral("tv");
            }
        }
    }

    const QString displayTitle = meta.year ? QStringLiteral("%1 (%2)").arg(title).arg(meta.year) : title;

    QString state;
    if (!subtitle.isEmpty()) state = subtitle;
    else if (!meta.genres.isEmpty()) state = meta.genres.mid(0, 3).join(QStringLiteral(", "));
    else state = paused ? QStringLiteral("Paused") : live ? LIVE : QStringLiteral("Watching %1").arg(label);

    // --- timer anchoring --------------------------------------------------
    const bool titleChanged = !m_lastTitle || title != *m_lastTitle;
    const bool subtitleChanged = !m_lastSubtitle || subtitle != *m_lastSubtitle;
    const bool pausedChanged = paused != m_lastPaused;
    // Seek: the cached start implies a position; >5 s off means the user seeked.
    const bool seeked = !paused && m_start && std::abs((nowS - *m_start) - position) > 5;
    if (seeked) mrpcDebug() << QStringLiteral("[%1] seek detected - re-anchoring timer").arg(label);
    const bool needsTimer = titleChanged || subtitleChanged || pausedChanged || seeked || (!paused && !m_start);

    // Clear on pause toggle / episode change so Discord drops stale timestamps
    // (skipped on the very first push).
    const bool episodeChanged = (subtitleChanged && m_lastSubtitle) || (titleChanged && m_lastTitle);
    presence.clearForChange(pausedChanged || episodeChanged);

    std::optional<qint64> start, end;
    if (needsTimer) {
        if (!paused && duration > 0) {
            start = static_cast<qint64>(nowS - position);
            end = static_cast<qint64>(nowS + std::max(10.0, duration - position));
        } else if (!paused && position > 0) {
            start = static_cast<qint64>(nowS - position);   // no duration (Disney): elapsed only
        }
        m_start = start;
        m_end = end;
        m_lastTitle = title;
        m_lastSubtitle = subtitle;
        m_lastPaused = paused;
    } else if (!paused) {
        start = m_start;
        end = m_end;
    }

    QString largeText = buildLargeText(meta.rating, meta.officialRating, duration > 0 ? duration : meta.runtimeS);
    if (largeText == QStringLiteral("Emby")) largeText = label;

    // Watching (type 3) doesn't show large_text as a line, so fold the rating into state.
    if (meta.rating > 0)
        state = state.isEmpty() ? QStringLiteral("⭐ %1").arg(meta.rating, 0, 'f', 1)
                                : QStringLiteral("%1 • ⭐ %2").arg(state).arg(meta.rating, 0, 'f', 1);
    else if (!meta.officialRating.isEmpty() && !state.isEmpty())
        state = QStringLiteral("%1 • %2").arg(state, meta.officialRating);

    const QString poster = !meta.poster.isEmpty() ? meta.poster : logo;
    const QString smallImg = paused ? kStatusIconPause : kStatusIconPlay;
    const QString smallTxt = paused ? QStringLiteral("Paused") : live ? LIVE : QStringLiteral("Playing");

    // --- templates (TPL_*): built-in text above stays when none is set ----------
    tpl::Tokens tokens{{QStringLiteral("title"), title},
                       {QStringLiteral("year"), meta.year ? QString::number(meta.year) : QString()},
                       {QStringLiteral("rating"), tpl::ratingText(meta.rating)},
                       {QStringLiteral("official_rating"), meta.officialRating},
                       {QStringLiteral("genres"), meta.genres.mid(0, 3).join(QStringLiteral(", "))},
                       {QStringLiteral("runtime"), formatRuntime(duration > 0 ? duration : meta.runtimeS)},
                       {QStringLiteral("service"), label},
                       {QStringLiteral("state"), smallTxt}};
    if (mediaType == QStringLiteral("tv")) {
        const tpl::EpisodeParts ep = tpl::parseEpisode(subtitle);
        tokens.insert(QStringLiteral("series"), title);
        tokens.insert(QStringLiteral("episode"), ep.episode);
        tokens.insert(QStringLiteral("episode_title"), ep.title);
        tokens.insert(QStringLiteral("season"), ep.season ? QString::number(ep.season) : QString());
    }
    QString details = displayTitle;
    tpl::apply(m_source, tokens, details, state);

    Activity act;
    act.name = title.isEmpty() ? label : title;
    act.type = 3;
    act.details = details;
    act.state = state;
    act.largeImage = poster;
    act.largeText = largeText;
    act.smallImage = smallImg;
    act.smallText = smallTxt;
    act.serviceLabel = label;
    act.serviceKey = serviceKey;
    act.tokens = tokens;
    act.paused = paused;
    act.positionS = position;
    act.durationS = duration > 0 ? duration : -1;
    act.uiStampMs = nowMs;
    act.start = start;
    act.end = end;
    act.buttons = presence.buttons({meta.imdbId, meta.tmdbId, mediaType});

    const QString sig = Presence::signature({title, details, state, poster, largeText, smallImg, smallTxt,
                                             start ? QVariant(*start) : QVariant(), end ? QVariant(*end) : QVariant(), paused});
    if (presence.push(sig, act)) mrpcDebug() << QStringLiteral("[%1] RPC.update OK").arg(label);

    tray.setIcon(paused);
    tray.setTooltip(QStringLiteral("%1 %2 - %3").arg(paused ? QStringLiteral("Paused") : QStringLiteral("Watching"), label, title));
}

}  // namespace mrpc
