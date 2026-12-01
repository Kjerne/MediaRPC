#pragma once
// TMDB/OMDB metadata (port of metadata.py) and image re-hosting (images.py).
// Async with a cache: lookups return what is known now and fetch in the
// background; updated() fires when new data lands so the active source re-renders.
//
// Return convention: std::nullopt = still fetching (call again after updated()).
// A value = final answer for now (cached with Python's TTLs; failures expire
// after POSTER_NULL_TTL so a transient outage is retried).

#include <QHash>
#include <QObject>
#include <QStringList>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QJsonObject;

namespace mrpc {

struct MediaMeta {
    bool found = false;
    int year = 0;
    QStringList genres;
    double rating = 0;          // community / TMDB / IMDb rating (0 = none)
    QString officialRating;     // PG-13, TV-MA, ...
    QString poster;             // https URL usable as a Discord large_image
    QString tmdbId, imdbId;
    double runtimeS = 0;
};

// Inputs for resolveRating (metadata.resolve_rating). Unset optionals = unknown.
struct RatingInputs {
    std::optional<double> community;   // Emby/Plex community rating
    std::optional<double> critic;      // 0..100 critic score (shown as /10)
    QString tmdbId, imdbId, title;
    int year = 0;
    QString mediaType = QStringLiteral("tv");   // "tv" | "movie"
};

struct MetadataPrivate;

class Metadata : public QObject {
    Q_OBJECT
public:
    explicit Metadata(QNetworkAccessManager* nam, QObject* parent = nullptr);
    ~Metadata() override;

    // get_tmdb_media_info. mediaType "movie" | "tv"; season 0 = unknown.
    // nullopt = still fetching. found=false = no (strict) TMDB match / no key.
    // With uploads on, the poster is the squared, re-hosted copy.
    // year > 0 (when the source knows it) ranks the matching release first.
    std::optional<MediaMeta> tmdb(const QString& title, const QString& mediaType, int season = 0, int year = 0);

    // Ratings (get_tmdb_rating / get_omdb_rating). nullopt = still fetching; 0 = none.
    // mediaType accepts "tv"/"series" or "movie".
    std::optional<double> tmdbRating(const QString& tmdbId, const QString& title, int year, const QString& mediaType);
    std::optional<double> omdbRating(const QString& imdbId, const QString& title, int year, const QString& mediaType);

    // resolve_rating: walk RATING_ORDER (emby/community, tmdb, omdb/imdb, critic)
    // and return the first rating found. nullopt = a source in the order is still
    // fetching (render without a rating; updated() follows). 0 = none anywhere.
    std::optional<double> resolveRating(const RatingInputs& in);

    // images.upload_image: re-host an image on Zipline/ImgBB so Discord can show
    // it; square=true pads posters to 1:1. Cached on disk (image_cache.json).
    // nullopt = still uploading; empty string = upload off/failed (use a fallback).
    std::optional<QString> hostedImage(const QString& url, const QHash<QByteArray, QByteArray>& headers = {},
                                       bool square = true);

    // rt.UPLOAD_ENABLED: Zipline (URL + token) or ImgBB key configured.
    static bool uploadEnabled();

Q_SIGNALS:
    void updated();

private:
    friend struct MetadataPrivate;
    QNetworkAccessManager* m_nam;
    std::unique_ptr<MetadataPrivate> d;
};

// Permanent status icons (images.load_status_icons).
inline const QString kStatusIconPlay = QStringLiteral("https://i.imgur.com/wDhrODz.png");
inline const QString kStatusIconPause = QStringLiteral("https://i.imgur.com/4ZnvVao.png");
inline const QString kEmbyLogoUrl = QStringLiteral("https://i.imgur.com/W9Wtkdn.png");

// Pure helpers (metadata.py / images.py).
bool isGenericTitle(const QString& title);
QString formatRuntime(double seconds);
QString buildLargeText(double rating, const QString& officialRating, double runtimeS);
QString normalizeLookupTitle(const QString& value);
bool tmdbTitleMatches(const QString& query, const QJsonObject& candidate);
// square_poster_bytes: 512x512 JPEG, blurred cover background + centered poster.
// Empty result = the bytes were not a decodable image.
QByteArray squarePosterJpeg(const QByteArray& raw);

}  // namespace mrpc
