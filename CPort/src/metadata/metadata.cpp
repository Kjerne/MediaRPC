// TMDB / OMDB lookups and rating resolution (port of metadata.py).
#include "metadata.h"
#include "metadata_p.h"

#include "app/config.h"
#include "app/log.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <cmath>
#include <memory>

namespace mrpc {

// --- settings ----------------------------------------------------------------

namespace mdcfg {
int posterNullTtl() { return cfg().integer(QStringLiteral("POSTER_NULL_TTL"), 300); }
int cacheMaxSize() { return std::max(1, cfg().integer(QStringLiteral("CACHE_MAX_SIZE"), 300)); }
int imgCacheSaveInterval() { return cfg().integer(QStringLiteral("IMG_CACHE_SAVE_INTERVAL"), 15); }

int uploadExpiry() {
    // rt._parse_duration: "never"/"0"/"" -> 30 d, "<n>h" / "<n>d", else 7 d.
    const QString s = cfg().str(QStringLiteral("ZIPLINE_EXPIRES"), QStringLiteral("7d")).trimmed().toLower();
    if (s.isEmpty() || s == QStringLiteral("never") || s == QStringLiteral("0")) return 30 * 86400;
    static const QRegularExpression re(QStringLiteral(R"(^(\d+)\s*([hd]))"));
    const auto m = re.match(s);
    if (!m.hasMatch()) return 7 * 86400;
    const int n = m.captured(1).toInt();
    return m.captured(2) == QStringLiteral("h") ? n * 3600 : n * 86400;
}

int imgCacheTtl() { return std::max(3600, uploadExpiry() - 6 * 3600); }
}  // namespace mdcfg

namespace {

QString tmdbKey() { return cfg().str(QStringLiteral("TMDB_KEY")); }
QString omdbKey() { return cfg().str(QStringLiteral("OMDB_KEY")); }

QString tmdbType(const QString& mediaType) {
    const QString t = mediaType.toLower();
    return (t == QStringLiteral("tv") || t == QStringLiteral("series") || t == QStringLiteral("episode"))
               ? QStringLiteral("tv")
               : QStringLiteral("movie");
}

// QUrlQuery leaves '+' alone, which servers read as a space ("Love+Death").
void addItem(QUrlQuery& q, const QString& k, QString v) { q.addQueryItem(k, v.replace(QLatin1Char('+'), QStringLiteral("%2B"))); }

QUrl tmdbUrl(const QString& path, const QList<QPair<QString, QString>>& extra = {}) {
    QUrl url(QStringLiteral("https://api.themoviedb.org/3/") + path);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("api_key"), tmdbKey());
    q.addQueryItem(QStringLiteral("language"), QStringLiteral("en-US"));
    for (const auto& [k, v] : extra) addItem(q, k, v);
    url.setQuery(q);
    return url;
}

QJsonObject jsonObject(const QByteArray& body) { return QJsonDocument::fromJson(body).object(); }

QString yearText(int year) { return year ? QString::number(year) : QStringLiteral("None"); }

// vote_average / imdbRating -> double, 0 = none.
double voteAverage(const QJsonObject& o) { return o.value(QStringLiteral("vote_average")).toDouble(0); }

}  // namespace

// --- Metadata ----------------------------------------------------------------

Metadata::Metadata(QNetworkAccessManager* nam, QObject* parent)
    : QObject(parent), m_nam(nam), d(std::make_unique<MetadataPrivate>(this)) {}

Metadata::~Metadata() {
    if (d->imgCacheLoaded) d->imgCacheSave(true);
}

bool Metadata::uploadEnabled() {
    const bool zipline = cfg().has(QStringLiteral("ZIPLINE_URL")) && cfg().has(QStringLiteral("ZIPLINE_TOKEN"));
    return zipline || cfg().has(QStringLiteral("IMGBB_KEY"));
}

// --- HTTP helpers --------------------------------------------------------------

void MetadataPrivate::get(const QUrl& url, int timeoutMs, Done done, const QHash<QByteArray, QByteArray>& headers) {
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("MediaRPC"));
    for (auto it = headers.cbegin(); it != headers.cend(); ++it) req.setRawHeader(it.key(), it.value());
    finish(q->m_nam->get(req), std::move(done));
}

void MetadataPrivate::finish(QNetworkReply* reply, Done done) {
    // Context object q: if Metadata dies first the callback is dropped.
    QObject::connect(reply, &QNetworkReply::finished, q, [reply, done = std::move(done)] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        reply->deleteLater();
        done(status, body);
    });
}

void MetadataPrivate::notify() {
    if (notifyQueued) return;
    notifyQueued = true;
    QTimer::singleShot(0, q, [this] {
        notifyQueued = false;
        Q_EMIT q->updated();
    });
}

// --- get_tmdb_media_info -------------------------------------------------------

std::optional<MediaMeta> Metadata::tmdb(const QString& title, const QString& mediaType, int season, int year) {
    if (tmdbKey().isEmpty() || title.trimmed().isEmpty() || isGenericTitle(title)) return MediaMeta{};

    const QString type = tmdbType(mediaType);
    QString key = QStringLiteral("netflix:%1:%2:s%3")
                      .arg(type, title.toLower(), season > 0 ? QString::number(season) : QStringLiteral("None"));
    if (year > 0) key += QStringLiteral(":y%1").arg(year);
    const MediaMeta* cached = d->metaCache.get(key, mdcfg::kPosterCacheTtl);
    if (!cached) {
        d->fetchMeta(key, title, type, season, year);
        return std::nullopt;
    }
    MediaMeta meta = *cached;
    // Python uploads before returning, so the raw TMDB poster never shows first.
    if (meta.found && !meta.poster.isEmpty() && uploadEnabled()) {
        const auto hosted = hostedImage(meta.poster, {}, true);
        if (!hosted) return std::nullopt;
        if (!hosted->isEmpty()) meta.poster = *hosted;
    }
    return meta;
}

void MetadataPrivate::fetchMeta(const QString& key, const QString& title, const QString& type, int season, int year) {
    if (inflight.contains(key)) return;
    inflight.insert(key);

    struct State {
        MediaMeta meta;
        QJsonObject result, details;
        QString posterPath;
    };
    auto st = std::make_shared<State>();
    const QString label = season > 0 ? QStringLiteral("'%1' S%2").arg(title).arg(season) : QStringLiteral("'%1'").arg(title);

    auto done = [this, key](const MediaMeta& meta, bool failed) {
        metaCache.store(key, meta, mdcfg::kPosterCacheTtl, failed && !meta.found);
        inflight.remove(key);
        notify();
    };

    auto build = [st, type, label, done] {
        const QJsonObject& r = st->result;
        const QJsonObject& det = st->details;
        MediaMeta& m = st->meta;
        m.found = true;
        m.tmdbId = QString::number(r.value(QStringLiteral("id")).toInteger());
        m.rating = voteAverage(r);
        for (const QJsonValue g : det.value(QStringLiteral("genres")).toArray()) {
            const QString name = g.toObject().value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) m.genres << name;
        }
        QString date;
        if (type == QStringLiteral("tv")) {
            const QJsonArray rts = det.value(QStringLiteral("episode_run_time")).toArray();
            if (!rts.isEmpty()) m.runtimeS = rts.first().toDouble() * 60;
            date = det.value(QStringLiteral("first_air_date")).toString();
            if (date.isEmpty()) date = r.value(QStringLiteral("first_air_date")).toString();
        } else {
            m.runtimeS = det.value(QStringLiteral("runtime")).toDouble() * 60;
            date = det.value(QStringLiteral("release_date")).toString();
            if (date.isEmpty()) date = r.value(QStringLiteral("release_date")).toString();
        }
        bool ok = false;
        const int year = date.left(4).toInt(&ok);
        m.year = ok ? year : 0;
        if (!st->posterPath.isEmpty()) m.poster = QStringLiteral("https://image.tmdb.org/t/p/w500") + st->posterPath;
        mrpcLog() << QStringLiteral("TMDB %1 search %2 -> poster=%3 rating=%4")
                         .arg(type, label, m.poster.isEmpty() ? QStringLiteral("no") : QStringLiteral("yes"))
                         .arg(m.rating);
        done(m, false);
    };

    get(tmdbUrl(QStringLiteral("search/") + type, {{QStringLiteral("query"), title}}), mdcfg::kExtApiTimeoutMs,
        [this, st, title, type, season, year, label, done, build](int status, const QByteArray& body) {
            if (status != 200) {
                mrpcLog() << QStringLiteral("TMDB %1 search %2 failed (HTTP %3)").arg(type, label).arg(status);
                done(MediaMeta{}, true);
                return;
            }
            const QJsonArray results = jsonObject(body).value(QStringLiteral("results")).toArray();
            if (results.isEmpty()) {
                mrpcDebug() << QStringLiteral("TMDB %1 search %2: no results").arg(type, label);
                done(MediaMeta{}, false);
                return;
            }
            // Among the acceptable matches, prefer an exact title and the known year.
            // Taking the first loose match picked "Spirited Away" (2001) for "Spirited"
            // (2022): "spirited" is contained in "spiritedaway". TMDB's order (by
            // relevance) breaks ties.
            const QString want = normalizeLookupTitle(title);
            int bestScore = -1;
            for (const QJsonValue v : results) {
                const QJsonObject c = v.toObject();
                if (!tmdbTitleMatches(title, c)) continue;
                int score = 0;
                for (const char* f : {"name", "original_name", "title", "original_title"})
                    if (normalizeLookupTitle(c.value(QLatin1String(f)).toString()) == want) score = 2;
                if (year > 0) {
                    const QString date = c.value(type == QStringLiteral("tv") ? QStringLiteral("first_air_date")
                                                                             : QStringLiteral("release_date")).toString();
                    const int y = date.left(4).toInt();
                    if (y == year) score += 4;
                    else if (y && std::abs(y - year) == 1) score += 2;   // festival vs release year
                }
                if (score > bestScore) {
                    bestScore = score;
                    st->result = c;
                }
            }
            const bool matched = bestScore >= 0;
            if (!matched) {
                mrpcLog() << QStringLiteral("TMDB %1 search rejected loose matches for %2").arg(type, label);
                done(MediaMeta{}, false);
                return;
            }
            st->posterPath = st->result.value(QStringLiteral("poster_path")).toString();
            const qint64 id = st->result.value(QStringLiteral("id")).toInteger();
            if (!id) {
                build();
                return;
            }
            get(tmdbUrl(QStringLiteral("%1/%2").arg(type).arg(id)), mdcfg::kExtApiTimeoutMs,
                [this, st, type, season, id, build](int dStatus, const QByteArray& dBody) {
                    if (dStatus == 200) st->details = jsonObject(dBody);
                    if (st->posterPath.isEmpty())
                        st->posterPath = st->details.value(QStringLiteral("poster_path")).toString();
                    if (type != QStringLiteral("tv") || season <= 0) {
                        build();
                        return;
                    }
                    // Prefer the season-specific poster when the season is known.
                    get(tmdbUrl(QStringLiteral("tv/%1/season/%2").arg(id).arg(season)), mdcfg::kExtApiTimeoutMs,
                        [st, build](int sStatus, const QByteArray& sBody) {
                            if (sStatus == 200) {
                                const QString sp = jsonObject(sBody).value(QStringLiteral("poster_path")).toString();
                                if (!sp.isEmpty()) st->posterPath = sp;
                            }
                            build();
                        });
                });
        });
}

// --- get_tmdb_rating -----------------------------------------------------------

std::optional<double> Metadata::tmdbRating(const QString& tmdbId, const QString& title, int year,
                                           const QString& mediaType) {
    if (tmdbKey().isEmpty() || (tmdbId.isEmpty() && title.isEmpty())) return 0.0;
    const QString type = tmdbType(mediaType);
    const QString key = QStringLiteral("tmdb:%1:%2")
                            .arg(type, !tmdbId.isEmpty() ? tmdbId : title + QLatin1Char(':') + yearText(year));
    if (const double* r = d->tmdbCache.get(key, mdcfg::kOmdbCacheTtl)) return *r;
    d->fetchTmdbRating(key, tmdbId, title, year, type);
    return std::nullopt;
}

void MetadataPrivate::fetchTmdbRating(const QString& key, const QString& tmdbId, const QString& title, int year,
                                      const QString& type) {
    if (inflight.contains(key)) return;
    inflight.insert(key);

    auto done = [this, key](double rating, bool failed) {
        tmdbCache.store(key, rating, mdcfg::kOmdbCacheTtl, failed && rating <= 0);
        inflight.remove(key);
        notify();
    };

    auto byTitle = [this, title, year, type, done](double rating, bool failed) {
        if (rating > 0 || title.isEmpty()) {
            done(rating, failed);
            return;
        }
        QList<QPair<QString, QString>> extra{{QStringLiteral("query"), title}};
        if (year) extra.append({type == QStringLiteral("tv") ? QStringLiteral("first_air_date_year") : QStringLiteral("year"),
                                QString::number(year)});
        get(tmdbUrl(QStringLiteral("search/") + type, extra), mdcfg::kExtApiTimeoutMs,
            [title, year, done](int status, const QByteArray& body) {
                double r = 0;
                if (status == 200) {
                    const QJsonArray results = jsonObject(body).value(QStringLiteral("results")).toArray();
                    if (!results.isEmpty()) {
                        r = voteAverage(results.first().toObject());
                        mrpcLog() << QStringLiteral("TMDB rating search '%1' (%2) -> %3").arg(title, yearText(year)).arg(r);
                    } else {
                        mrpcLog() << QStringLiteral("TMDB rating search: no results for '%1'").arg(title);
                    }
                }
                done(r, status != 200);
            });
    };

    if (tmdbId.isEmpty()) {
        byTitle(0, false);
        return;
    }
    get(tmdbUrl(QStringLiteral("%1/%2").arg(type, tmdbId)), mdcfg::kExtApiTimeoutMs,
        [tmdbId, type, byTitle](int status, const QByteArray& body) {
            double r = 0;
            if (status == 200) {
                r = voteAverage(jsonObject(body));
                mrpcLog() << QStringLiteral("TMDB rating by ID %1 (%2) -> %3").arg(tmdbId, type).arg(r);
            }
            byTitle(r, status != 200);
        });
}

// --- get_omdb_rating -----------------------------------------------------------

namespace {

QUrl omdbUrl(const QList<QPair<QString, QString>>& params) {
    QUrl url(QStringLiteral("https://www.omdbapi.com/"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("apikey"), omdbKey());
    for (const auto& [k, v] : params) addItem(q, k, v);
    url.setQuery(q);
    return url;
}

// Response=True + imdbRating -> rating; "N/A" -> 0.
double omdbParse(const QJsonObject& o) {
    if (o.value(QStringLiteral("Response")).toString() != QStringLiteral("True")) return 0;
    bool ok = false;
    const double r = o.value(QStringLiteral("imdbRating")).toString().toDouble(&ok);
    return ok ? r : 0;
}

}  // namespace

std::optional<double> Metadata::omdbRating(const QString& imdbId, const QString& title, int year,
                                           const QString& mediaType) {
    if (omdbKey().isEmpty() || (imdbId.isEmpty() && title.isEmpty())) return 0.0;
    const QString type = tmdbType(mediaType) == QStringLiteral("tv") ? QStringLiteral("series") : QStringLiteral("movie");
    const QString key = !imdbId.isEmpty() ? imdbId : title + QLatin1Char(':') + yearText(year);
    if (const double* r = d->omdbCache.get(key, mdcfg::kOmdbCacheTtl)) return *r;
    d->fetchOmdbRating(key, imdbId, title, year, type);
    return std::nullopt;
}

void MetadataPrivate::fetchOmdbRating(const QString& key, const QString& imdbId, const QString& title, int year,
                                      const QString& type) {
    if (inflight.contains(key)) return;
    inflight.insert(key);

    auto done = [this, key](double rating, bool failed) {
        omdbCache.store(key, rating, mdcfg::kOmdbCacheTtl, failed && rating <= 0);
        inflight.remove(key);
        notify();
    };

    auto byTitle = [this, title, year, type, done](double rating, bool failed) {
        if (rating > 0 || title.isEmpty()) {
            done(rating, failed);
            return;
        }
        QList<QPair<QString, QString>> params{{QStringLiteral("t"), title}, {QStringLiteral("type"), type}};
        if (year) params.append({QStringLiteral("y"), QString::number(year)});
        get(omdbUrl(params), mdcfg::kExtApiTimeoutMs, [title, year, done](int status, const QByteArray& body) {
            double r = 0;
            if (status == 200) {
                const QJsonObject o = jsonObject(body);
                r = omdbParse(o);
                if (o.value(QStringLiteral("Response")).toString() == QStringLiteral("True"))
                    mrpcLog() << QStringLiteral("OMDB by title '%1' (%2) -> %3").arg(title, yearText(year)).arg(r);
                else
                    mrpcLog() << QStringLiteral("OMDB title search failed: %1 for '%2'")
                                     .arg(o.value(QStringLiteral("Error")).toString(), title);
            }
            done(r, status != 200);
        });
    };

    if (imdbId.isEmpty()) {
        byTitle(0, false);
        return;
    }
    get(omdbUrl({{QStringLiteral("i"), imdbId}}), mdcfg::kExtApiTimeoutMs,
        [imdbId, byTitle](int status, const QByteArray& body) {
            double r = 0;
            if (status == 200) {
                r = omdbParse(jsonObject(body));
                mrpcLog() << QStringLiteral("OMDB by ID %1 -> %2").arg(imdbId).arg(r);
            }
            byTitle(r, status != 200);
        });
}

// --- resolve_rating ------------------------------------------------------------

std::optional<double> Metadata::resolveRating(const RatingInputs& in) {
    const QStringList order = cfg()
                                  .str(QStringLiteral("RATING_ORDER"), QStringLiteral("emby,tmdb,omdb,critic"))
                                  .toLower()
                                  .split(QLatin1Char(','), Qt::SkipEmptyParts);
    mrpcDebug() << QStringLiteral("resolveRating: title='%1' year=%2 type=%3 tmdb_id=%4 imdb_id=%5 order=%6")
                       .arg(in.title)
                       .arg(in.year)
                       .arg(in.mediaType, in.tmdbId, in.imdbId, order.join(QLatin1Char(',')));
    for (const QString& raw : order) {
        const QString src = raw.trimmed();
        std::optional<double> r = 0.0;
        if (src == QStringLiteral("emby") || src == QStringLiteral("community")) {
            // Python stops at any non-None community rating, even 0.
            if (in.community) return *in.community;
            continue;
        } else if (src == QStringLiteral("tmdb")) {
            r = tmdbRating(in.tmdbId, in.title, in.year, in.mediaType);
        } else if (src == QStringLiteral("omdb") || src == QStringLiteral("imdb")) {
            r = omdbRating(in.imdbId, in.title, in.year, in.mediaType);
        } else if (src == QStringLiteral("critic")) {
            if (in.critic && *in.critic > 0) return std::round(*in.critic) / 10.0;
            continue;
        } else {
            continue;
        }
        if (!r) return std::nullopt;   // still fetching: don't skip ahead to a lower-priority source
        if (*r > 0) {
            mrpcDebug() << QStringLiteral("  -> using %1 rating: %2").arg(src).arg(*r);
            return r;
        }
    }
    mrpcDebug() << QStringLiteral("  -> no rating found from any source");
    return 0.0;
}

}  // namespace mrpc
