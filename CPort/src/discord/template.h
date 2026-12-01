#pragma once
// Presence text templates and "hide from Discord" per service.
//
// Templates (.env, empty = the built-in text each source makes today):
//   TPL_DETAILS / TPL_STATE                       default for every source
//   TPL_<SOURCE>_DETAILS / TPL_<SOURCE>_STATE     override, SOURCE = EMBY | PLEZY | SILAGE | BROWSER
// Tokens: {title} {year} {episode} (S1E2) {episode_title} {season} {series}
//         {rating} (8.7) {official_rating} {genres} (first 3, ", ") {runtime} (1h 5min)
//         {service} (Netflix, Emby, ...) {state} (Playing / Paused)
// Unknown or empty tokens render as nothing; leftover separators (" • ", " - ", ", ",
// "()" ...) around them are tidied so "{title} ({year})" with no year gives "Title".
//
// Hide from Discord (.env DISCORD_HIDE, comma list of service keys below): the item
// still shows in the Now Playing panel and pill, but Discord gets nothing (cleared).

#include <QHash>
#include <QString>
#include <QStringList>

namespace mrpc::tpl {

// Service keys used by DISCORD_HIDE and Activity::serviceKey.
inline const QStringList SERVICE_KEYS{
    QStringLiteral("emby"),   QStringLiteral("plex"),   QStringLiteral("plezy-emby"), QStringLiteral("silage"),
    QStringLiteral("netflix"), QStringLiteral("disney"), QStringLiteral("tv2"),       QStringLiteral("silo")};
QString serviceLabel(const QString& key);          // "plezy-emby" -> "Plezy (Emby)"

using Tokens = QHash<QString, QString>;            // "title" -> "Severance", ...
inline const QStringList TOKEN_NAMES{
    QStringLiteral("title"),  QStringLiteral("year"),     QStringLiteral("episode"),
    QStringLiteral("episode_title"), QStringLiteral("season"), QStringLiteral("series"),
    QStringLiteral("rating"), QStringLiteral("official_rating"), QStringLiteral("genres"),
    QStringLiteral("runtime"), QStringLiteral("service"),  QStringLiteral("state")};

// Fill a template. Pure function, used by sources and by the settings preview.
QString render(const QString& tmpl, const Tokens& tokens);

// The configured template for a source line ("details" | "state"); empty = built-in.
// source = "emby" | "plezy" | "silage" | "browser" (emby-browsing uses none).
QString configured(const QString& source, const QString& line);

// True when DISCORD_HIDE lists this service key.
bool hidden(const QString& serviceKey);

// --- helpers for the sources (additions; the API above is unchanged) -------------

// Split an episode subtitle: "S1 E2 - Name", "S1:E2 Name", "S1E2 Name", "E21 - Name",
// "Season 1: Episode 2 Name". No marker: episode empty, title = the whole subtitle.
struct EpisodeParts {
    int season = 0;       // 0 = unknown
    QString episode;      // "S1E2" / "E21" / ""
    QString title;        // episode name
};
EpisodeParts parseEpisode(const QString& subtitle);

// Rating token text: 8.7 -> "8.7"; <= 0 -> "".
QString ratingText(double rating);

// Replace details/state with the configured templates for `source`, if any. A line
// with no template keeps its built-in text. Returns true when either line changed.
bool apply(const QString& source, const Tokens& tokens, QString& details, QString& state);

}  // namespace mrpc::tpl
