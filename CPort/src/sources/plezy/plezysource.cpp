// Plezy player source: reads live playback from Plezy's mpv over its IPC pipe.
// Port of source_plezy.py. The stream URL is classified per play: Plex streams are
// resolved against Plezy's api_cache / the Plex server, Emby streams against the
// Emby API. Either way the presence is branded Plezy (the app being watched in).
//
// Needs this line in Plezy's mpv config: input-ipc-server=\\.\pipe\plezympv

#include "app/config.h"
#include "app/log.h"
#include "app/tray.h"
#include "discord/presence.h"
#include "discord/template.h"
#include "metadata/metadata.h"
#include "mpvipc.h"
#include "plexlookup.h"
#include "plezyemby.h"
#include "sources/source.h"

#include <QCache>
#include <QDateTime>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

namespace mrpc {

namespace {

constexpr qint64 POSTER_TTL_MS = 21'600'000;   // 6 h

QString jstr(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) ? QString::number(static_cast<qint64>(d)) : QString::number(d);
    }
    return {};
}

// Python's float(x or 0): numbers, numeric strings; anything else 0.
double jnum(const QJsonValue& v) {
    if (v.isDouble()) return v.toDouble();
    if (v.isString()) return v.toString().toDouble();
    return 0;
}

// Python truthiness of a JSON value (for "a or b" chains).
bool truthy(const QJsonValue& v) {
    if (v.isString()) return !v.toString().isEmpty();
    if (v.isDouble()) return v.toDouble() != 0;
    if (v.isBool()) return v.toBool();
    if (v.isArray()) return !v.toArray().isEmpty();
    if (v.isObject()) return !v.toObject().isEmpty();
    return false;
}

QString firstStr(const QJsonObject& o, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        const QJsonValue v = o.value(QLatin1StringView(k));
        if (truthy(v)) return jstr(v);
    }
    return {};
}

// str.strip(" -")
QString stripDash(QString s) {
    auto junk = [](QChar c) { return c == u' ' || c == u'-'; };
    while (!s.isEmpty() && junk(s.front())) s.remove(0, 1);
    while (!s.isEmpty() && junk(s.back())) s.chop(1);
    return s;
}

struct StreamSource {
    QString kind;   // "plex" | "emby" | ""
    QString base, id;
};

// _parse_stream_source
StreamSource parseStreamSource(const QString& path) {
    if (!path.startsWith(QStringLiteral("http"))) return {};
    const QUrl u(path);
    if (!u.isValid()) return {};
    const QString base = QStringLiteral("%1://%2").arg(u.scheme(), u.authority());
    const QUrlQuery q(u);
    static const QRegularExpression embyRe(QStringLiteral("/(?:Videos|Items)/([0-9A-Fa-f]+)"));
    static const QRegularExpression plexRe(QStringLiteral(R"(/library/parts/(\d+))"));
    const auto m = embyRe.match(u.path());
    if (m.hasMatch() && (q.hasQueryItem(QStringLiteral("api_key")) || q.hasQueryItem(QStringLiteral("X-Emby-Token")) ||
                         q.hasQueryItem(QStringLiteral("MediaSourceId"))))
        return {QStringLiteral("emby"), base, m.captured(1)};
    const auto mp = plexRe.match(u.path());
    if (mp.hasMatch()) return {QStringLiteral("plex"), base, mp.captured(1)};
    return {};
}

struct PlexPath {
    QString base, token, part;
};

// _plezy_parse_path
PlexPath parsePlexPath(const QString& path) {
    if (path.isEmpty()) return {};
    const QUrl u(path);
    if (!u.isValid()) return {};
    static const QRegularExpression re(QStringLiteral(R"(/library/parts/(\d+))"));
    const auto m = re.match(u.path());
    return {QStringLiteral("%1://%2").arg(u.scheme(), u.authority()),
            QUrlQuery(u).queryItemValue(QStringLiteral("X-Plex-Token"), QUrl::FullyDecoded),
            m.hasMatch() ? m.captured(1) : QString()};
}

}  // namespace

class PlezySource : public Source {
public:
    QString id() const override { return QStringLiteral("plezy"); }
    int priority() const override { return Plezy; }

    void start() override {
        // Old PLEX_* keys are still honoured as fallbacks.
        auto withFallback = [](const char* key, const char* old) {
            const QString k = QString::fromLatin1(key);
            return cfg().has(k) ? k : QString::fromLatin1(old);
        };
        m_enabled = cfg().flag(withFallback("PLEZY_ENABLED", "PLEX_ENABLED"), true);
        m_plexEnabled = cfg().flag(QStringLiteral("PLEZY_PLEX_ENABLED"), true);
        m_embyEnabled = cfg().flag(QStringLiteral("PLEZY_EMBY_ENABLED"), true);
        m_pollS = std::max(1, cfg().integer(withFallback("PLEZY_POLL_INTERVAL", "PLEX_POLL_INTERVAL"), 3));
        const QString pipe = cfg().str(withFallback("PLEZY_MPV_PIPE", "PLEX_MPV_PIPE"), QStringLiteral(R"(\\.\pipe\plezympv)"));
        if (!m_enabled) return;

        m_posters.setMaxCost(std::max(1, cfg().integer(QStringLiteral("CACHE_MAX_SIZE"), 300)));
        m_plex.setNam(ctx.nam);
        m_plex.setPollInterval(m_pollS);
        m_emby.setup(ctx.nam, ctx.metadata);
        m_mpv.setPipe(pipe);

        connect(&m_mpv, &MpvIpc::finished, this, [this](bool ok, const QJsonObject& props) {
            m_props = ok ? std::optional<QJsonObject>(props) : std::nullopt;
            m_polledAtMs = QDateTime::currentMSecsSinceEpoch();
            // No pipe (Plezy closed or idle without a player): check every 10 s
            // instead of every PLEZY_POLL_INTERVAL; back to normal once it answers.
            const int want = (ok ? m_pollS : std::max(m_pollS, IDLE_POLL_S)) * 1000;
            if (m_poll.interval() != want) m_poll.setInterval(want);
            if (m_background) return;
            process();
        });
        // An async lookup landed: rebuild from the last mpv answer and render now.
        connect(&m_plex, &PlexLookup::resolved, this, [this] { process(true); });
        connect(&m_emby, &PlezyEmby::fetched, this, [this] { process(true); });

        m_poll.setInterval(m_pollS * 1000);
        connect(&m_poll, &QTimer::timeout, this, [this] { m_mpv.poll(PROPS); });
        m_poll.start();
        m_mpv.poll(PROPS);

        mrpcLog() << QStringLiteral("[Plex] mpv-IPC source enabled. If nothing shows, add this to Plezy's "
                                    "mpv config: input-ipc-server=%1").arg(pipe);
    }

    bool active() override { return m_enabled && m_item.has_value(); }

    void render() override;

    void reset() override {
        m_lastRatingKey.reset();
        m_lastPaused.reset();
        m_lastStart.reset();
        m_lastEnd.reset();
    }

    // Emby (higher priority) is showing: stop polling mpv; drop the item so a stale
    // one can't win when Emby ends, and poll at once when we are back in front.
    void setBackground(bool on) override {
        if (!m_enabled || on == m_background) return;
        m_background = on;
        if (on) {
            m_poll.stop();
            m_item.reset();
        } else {
            m_mpv.poll(PROPS);
            m_poll.start();
        }
    }

    void stop() override {
        m_poll.stop();
        m_mpv.close();
    }

private:
    // get_plezy_activity's dict, minus the TMDB part (looked up per render so a
    // late TMDB answer shows without waiting for the next mpv poll).
    struct Item {
        bool emby = false;
        QString type;                 // plex: episode|movie|""; emby: tv|movie (button media type)
        QString name, subtitle;
        bool paused = false;
        double position = 0, duration = 0;
        std::optional<double> ownRating;   // Plex audience rating / Emby community rating
        double runtime = 0;
        QString thumb;                // Plex art path (needs the server token)
        QString poster;               // Emby: public poster URL
        QString ratingKey, imdbId, tmdbId;
        bool lookupTmdb = false;
        QString tmdbType;             // movie | tv
        int season = 0;
        qint64 polledAtMs = 0;
    };

    void process(bool fromLookup = false);
    std::optional<Item> buildEmby(const QJsonObject& item, const QJsonObject& props) ;
    Item buildPlex(const QJsonObject& props, const QString& path);
    QString pickPoster(const QString& ratingKey, const QString& tmdbPoster, const QString& thumb);

    static inline const QStringList PROPS{QStringLiteral("pause"), QStringLiteral("time-pos"), QStringLiteral("duration"),
                                          QStringLiteral("path"), QStringLiteral("idle-active")};

    bool m_enabled = true, m_plexEnabled = true, m_embyEnabled = true;
    bool m_background = false;
    static constexpr int IDLE_POLL_S = 10;
    int m_pollS = 3;
    MpvIpc m_mpv;
    PlexLookup m_plex;
    PlezyEmby m_emby;
    QTimer m_poll;
    std::optional<QJsonObject> m_props;
    qint64 m_polledAtMs = 0;
    std::optional<Item> m_item;
    QString m_serverUri, m_serverToken;
    QCache<QString, std::pair<QString, qint64>> m_posters;   // rating key -> (square url, ts)

    // update_plezy_rpc timer state
    std::optional<QString> m_lastRatingKey;
    std::optional<bool> m_lastPaused;
    std::optional<qint64> m_lastStart, m_lastEnd;
};

void PlezySource::process(bool fromLookup) {
    const bool had = m_item.has_value();
    const QString hadKey = had ? m_item->ratingKey : QString();
    const bool hadPaused = had && m_item->paused;
    auto done = [&] {
        const bool has = m_item.has_value();
        if (fromLookup || has != had || (has && (m_item->ratingKey != hadKey || m_item->paused != hadPaused)))
            Q_EMIT changed();
    };

    if (!m_props) {
        m_item.reset();
        return done();
    }
    const QJsonObject& props = *m_props;
    const QString path = jstr(props.value(QStringLiteral("path")));
    if (truthy(props.value(QStringLiteral("idle-active"))) || !path.startsWith(QStringLiteral("http"))) {
        m_item.reset();
        return done();
    }

    // Plezy can play Emby content too: the stream points at the Emby server.
    const StreamSource src = parseStreamSource(path);
    if (src.kind == QStringLiteral("emby")) {
        if (!m_embyEnabled) {
            m_item.reset();
            return done();
        }
        QJsonObject item;
        switch (m_emby.item(src.id, &item)) {
        case PlezyEmby::State::Hit:
            m_item = buildEmby(item, props);
            return done();
        case PlezyEmby::State::Pending:
            return;   // keep what we show; fetched() re-runs this
        case PlezyEmby::State::Failed:
            break;    // metadata unavailable: generic Plex handling below
        }
    }

    // Everything else (classified Plex, or unresolved) is shown Plex-branded.
    if (!m_plexEnabled) {
        m_item.reset();
        return done();
    }
    m_item = buildPlex(props, path);
    done();
}

std::optional<PlezySource::Item> PlezySource::buildEmby(const QJsonObject& it, const QJsonObject& props) {
    Item a;
    a.emby = true;
    a.paused = truthy(props.value(QStringLiteral("pause")));
    a.position = jnum(props.value(QStringLiteral("time-pos")));
    const double runtime = jnum(it.value(QStringLiteral("RunTimeTicks"))) / 10'000'000.0;
    a.duration = jnum(props.value(QStringLiteral("duration")));
    if (a.duration <= 0) a.duration = runtime;
    a.runtime = runtime;
    a.polledAtMs = m_polledAtMs;

    const QJsonValue community = it.value(QStringLiteral("CommunityRating"));
    if (it.value(QStringLiteral("Type")).toString().toLower() == QStringLiteral("episode")) {
        a.name = firstStr(it, {"SeriesName", "Name"});
        if (a.name.isEmpty()) a.name = QStringLiteral("Emby");
        const QJsonValue season = it.value(QStringLiteral("ParentIndexNumber"));
        const QJsonValue episode = it.value(QStringLiteral("IndexNumber"));
        const QString se = (!season.isNull() && !season.isUndefined() && !episode.isNull() && !episode.isUndefined())
                               ? QStringLiteral("S%1E%2").arg(jstr(season), jstr(episode))
                               : QString();
        a.subtitle = QStringLiteral("%1 %2").arg(se, it.value(QStringLiteral("Name")).toString()).trimmed();
        a.type = QStringLiteral("tv");
        if (community.isDouble()) a.ownRating = community.toDouble();
        else a.ownRating = m_emby.seriesRating(it.value(QStringLiteral("SeriesId")).toString());
    } else {
        a.name = firstStr(it, {"Name"});
        if (a.name.isEmpty()) a.name = QStringLiteral("Emby");
        const QJsonValue year = it.value(QStringLiteral("ProductionYear"));
        a.subtitle = truthy(year) ? QStringLiteral("(%1)").arg(jstr(year)) : QString();
        a.type = QStringLiteral("movie");
        if (community.isDouble()) a.ownRating = community.toDouble();
    }

    const QJsonObject providers = it.value(QStringLiteral("ProviderIds")).toObject();
    a.imdbId = firstStr(providers, {"Imdb", "IMDB", "imdb"});
    a.tmdbId = firstStr(providers, {"Tmdb", "TheMovieDb", "tmdb"});
    a.ratingKey = it.value(QStringLiteral("Id")).toString();
    a.poster = m_emby.poster(it);
    return a;
}

PlezySource::Item PlezySource::buildPlex(const QJsonObject& props, const QString& path) {
    const PlexPath pp = parsePlexPath(path);
    if (!pp.base.isEmpty() && !pp.token.isEmpty()) {
        m_serverUri = pp.base;
        m_serverToken = pp.token;
    }
    const QJsonObject md = m_plex.partMeta(pp.base, pp.token, pp.part).value_or(QJsonObject{});
    const QString mtype = md.value(QStringLiteral("type")).toString();

    Item a;
    a.type = mtype;
    a.paused = truthy(props.value(QStringLiteral("pause")));
    a.position = jnum(props.value(QStringLiteral("time-pos")));
    a.duration = jnum(props.value(QStringLiteral("duration")));
    if (a.duration <= 0) a.duration = jnum(md.value(QStringLiteral("duration"))) / 1000.0;
    a.polledAtMs = m_polledAtMs;

    const QJsonValue pr = truthy(md.value(QStringLiteral("audienceRating"))) ? md.value(QStringLiteral("audienceRating"))
                                                                              : md.value(QStringLiteral("rating"));
    if (truthy(pr)) {
        bool ok = true;
        const double r = pr.isDouble() ? pr.toDouble() : pr.toString().toDouble(&ok);
        if (ok) a.ownRating = r;
    }

    if (mtype == QStringLiteral("episode")) {
        a.name = firstStr(md, {"grandparentTitle", "title"});
        if (a.name.isEmpty()) a.name = QStringLiteral("Plex");
        const QJsonValue season = md.value(QStringLiteral("parentIndex"));
        const QJsonValue episode = md.value(QStringLiteral("index"));
        const QString epTitle = md.value(QStringLiteral("title")).toString();
        const bool haveSe = !season.isNull() && !season.isUndefined() && !episode.isNull() && !episode.isUndefined();
        const QString se = haveSe ? QStringLiteral("S%1 E%2").arg(jstr(season), jstr(episode)) : QString();
        a.subtitle = (!se.isEmpty() || !epTitle.isEmpty()) ? stripDash(QStringLiteral("%1 - %2").arg(se, epTitle)) : QString();
        a.thumb = firstStr(md, {"grandparentThumb", "art", "thumb"});
        a.tmdbType = QStringLiteral("tv");
        bool ok = false;
        const int s = jstr(season).toInt(&ok);
        a.season = ok && s >= 0 ? s : 0;
    } else if (mtype == QStringLiteral("movie")) {
        a.name = firstStr(md, {"title"});
        if (a.name.isEmpty()) a.name = QStringLiteral("Plex");
        const QJsonValue year = md.value(QStringLiteral("year"));
        a.subtitle = truthy(year) ? QStringLiteral("(%1)").arg(jstr(year)) : md.value(QStringLiteral("tagline")).toString();
        a.thumb = firstStr(md, {"thumb", "art"});
        a.tmdbType = QStringLiteral("movie");
    } else {
        // Not resolved yet (cache miss): still show live progress with a generic title.
        a.name = QStringLiteral("Plex");
        a.tmdbType = QStringLiteral("movie");
    }
    a.lookupTmdb = !a.name.isEmpty() && a.name != QStringLiteral("Plex");
    a.ratingKey = truthy(md.value(QStringLiteral("ratingKey"))) ? jstr(md.value(QStringLiteral("ratingKey"))) : pp.part;
    return a;
}

// _plezy_pick_poster: always a square, Discord-safe image (or the fallback logo).
QString PlezySource::pickPoster(const QString& ratingKey, const QString& tmdbPoster, const QString& thumb) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!ratingKey.isEmpty()) {
        if (const auto* hit = m_posters.object(ratingKey); hit && now - hit->second < POSTER_TTL_MS && !hit->first.isEmpty())
            return hit->first;
    }

    QString url;
    if (!tmdbPoster.isEmpty() && !tmdbPoster.contains(QStringLiteral("image.tmdb.org"))) {
        url = tmdbPoster;   // already a squared, public URL
    } else if (!tmdbPoster.isEmpty()) {
        url = ctx.metadata->hostedImage(tmdbPoster, {}, true).value_or(QString());   // raw TMDB portrait -> square it
    }
    if (url.isEmpty() && !thumb.isEmpty() && !m_serverUri.isEmpty() && !m_serverToken.isEmpty()) {
        // Plex art needs the token, so it can't go to Discord directly: re-host it squared.
        const QString src = QStringLiteral("%1%2?X-Plex-Token=%3").arg(m_serverUri, thumb, m_serverToken);
        url = ctx.metadata->hostedImage(src, {}, true).value_or(QString());
    }

    if (!ratingKey.isEmpty() && !url.isEmpty()) m_posters.insert(ratingKey, new std::pair<QString, qint64>(url, now));
    return url.isEmpty() ? QStringLiteral("emby") : url;
}

void PlezySource::render() {
    if (!m_item) return;
    Presence& presence = *ctx.presence;
    const Item& a = *m_item;
    const QString svc = QStringLiteral("Plezy");   // always Plezy, whatever the backend

    // TMDB rating + poster first, the server's own as fallback (Plex path only;
    // the Emby path already carries Emby's rating and poster).
    std::optional<double> rating = a.ownRating;
    double runtime = a.runtime;
    QString tmdbPoster = a.poster, tmdbId = a.tmdbId;
    if (!a.emby && a.lookupTmdb) {
        if (const auto meta = ctx.metadata->tmdb(a.name, a.tmdbType, a.season); meta && meta->found) {
            if (meta->rating > 0) rating = meta->rating;
            runtime = meta->runtimeS;
            tmdbPoster = meta->poster;
            tmdbId = meta->tmdbId;
        }
    }
    if (rating && *rating <= 0) rating.reset();

    const bool paused = a.paused;
    double position = a.position;
    const double duration = a.duration;
    const QString& name = a.name;

    mrpcDebug() << QStringLiteral("[%1] name='%2' sub='%3' paused=%4 pos=%5 dur=%6")
                       .arg(svc, name, a.subtitle)
                       .arg(paused)
                       .arg(position, 0, 'f', 0)
                       .arg(duration, 0, 'f', 0);

    QString state = !a.subtitle.isEmpty() ? a.subtitle : paused ? QStringLiteral("Paused") : QStringLiteral("Watching");
    if (rating) state = QStringLiteral("%1 • ⭐ %2").arg(state).arg(*rating, 0, 'f', 1);

    // Item change or pause toggle: clear so Discord drops the old timestamps.
    const bool itemChanged = m_lastRatingKey && a.ratingKey != *m_lastRatingKey;
    const bool pauseChanged = m_lastPaused && paused != *m_lastPaused;
    presence.clearForChange(itemChanged || pauseChanged);
    m_lastRatingKey = a.ratingKey;
    m_lastPaused = paused;

    // mpv is polled every PLEZY_POLL_INTERVAL but this runs every 2 s tick, so
    // extrapolate from the poll time, then keep the previous start/end unless the
    // item/pause changed or playback drifted (seek). Recomputing each tick made
    // start wobble 1-2 s and flooded Discord's rate limit.
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const double now = nowMs / 1000.0;
    if (!paused) position += std::max(0.0, (nowMs - (a.polledAtMs ? a.polledAtMs : nowMs)) / 1000.0);
    std::optional<qint64> start, end;
    if (!paused && duration > 0) {
        const bool drifted = !m_lastStart || std::abs((now - static_cast<double>(*m_lastStart)) - position) > 3;
        if (itemChanged || pauseChanged || drifted) {
            m_lastStart = static_cast<qint64>(now - position);
            m_lastEnd = static_cast<qint64>(now + std::max(10.0, duration - position));
        }
        start = m_lastStart;
        end = m_lastEnd;
    } else {
        m_lastStart.reset();
        m_lastEnd.reset();
    }

    const QString poster = pickPoster(a.ratingKey, tmdbPoster, a.thumb);
    const QString smallImg = paused ? kStatusIconPause : kStatusIconPlay;
    const QString smallTxt = paused ? QStringLiteral("Paused") : QStringLiteral("Playing");

    QString largeText = buildLargeText(rating.value_or(0), QString(), duration > 0 ? duration : runtime);
    if (largeText == QStringLiteral("Emby")) largeText = svc;

    // --- templates (TPL_*): built-in text above stays when none is set ----------
    // Item::subtitle is "S1 E2 - Name" / "S1E2 Name" for episodes, "(2020)" or a
    // tagline for movies.
    QString details = name;
    tpl::Tokens tokens{{QStringLiteral("title"), name},
                       {QStringLiteral("rating"), tpl::ratingText(rating.value_or(0))},
                       {QStringLiteral("runtime"), formatRuntime(duration > 0 ? duration : runtime)},
                       {QStringLiteral("service"), svc},
                       {QStringLiteral("state"), smallTxt}};
    const bool episode = a.emby ? a.type == QStringLiteral("tv") : a.type == QStringLiteral("episode");
    if (episode) {
        const tpl::EpisodeParts ep = tpl::parseEpisode(a.subtitle);
        tokens.insert(QStringLiteral("series"), name);
        tokens.insert(QStringLiteral("episode"), ep.episode);
        tokens.insert(QStringLiteral("episode_title"), ep.title);
        tokens.insert(QStringLiteral("season"), ep.season ? QString::number(ep.season) : QString());
    } else {
        static const QRegularExpression yearRe(QStringLiteral(R"(^\((\d{4})\)$)"));
        const auto ym = yearRe.match(a.subtitle);
        if (ym.hasMatch()) tokens.insert(QStringLiteral("year"), ym.captured(1));
    }
    tpl::apply(QStringLiteral("plezy"), tokens, details, state);

    Activity act;
    act.name = name.isEmpty() ? svc : name;
    act.type = 3;   // "Watching <name>"
    act.details = details;
    act.state = state;
    act.largeImage = poster;
    act.largeText = largeText;
    act.smallImage = smallImg;
    act.smallText = smallTxt;
    act.serviceLabel = svc;
    act.serviceKey = a.emby ? QStringLiteral("plezy-emby") : QStringLiteral("plex");
    act.tokens = tokens;
    act.paused = paused;
    act.positionS = position;
    act.durationS = duration > 0 ? duration : (runtime > 0 ? runtime : -1);
    act.uiStampMs = nowMs;
    act.start = start;
    act.end = end;
    act.buttons = presence.buttons({a.imdbId, tmdbId, a.type});

    const QString sig = Presence::signature({name, details, state, poster, smallImg, smallTxt,
                                             start ? QVariant(*start) : QVariant(), end ? QVariant(*end) : QVariant(), paused});
    if (presence.push(sig, act)) mrpcDebug() << QStringLiteral("[%1] RPC.update OK").arg(svc);

    ctx.tray->setIcon(paused);
    ctx.tray->setTooltip(QStringLiteral("%1 %2 - %3").arg(paused ? QStringLiteral("Paused") : QStringLiteral("Watching"), svc, name));
}

}  // namespace mrpc

using mrpc::PlezySource;
MRPC_REGISTER_SOURCE(PlezySource)
