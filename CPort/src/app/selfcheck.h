#pragma once
// Startup checks (app.py validate_config + _api_selftest).

#include <QStringList>

class QNetworkAccessManager;

namespace mrpc::selfcheck {

// Logs which keys are set. Returns the missing *required* keys (empty = OK).
// Unlike Python it does not exit: the tray stays up and Settings opens instead.
QStringList validateConfig();

// Pings TMDB and OMDB once in the background to confirm the keys work. Async;
// results only go to the log. Never logs the keys themselves.
void apiSelfTest(QNetworkAccessManager* nam);

}  // namespace mrpc::selfcheck
