#pragma once
// Read and edit the .env file in place (config.py read_env / write_env).
//
// write() keeps the user's comments, blank lines, order, line endings and BOM.
// A key that already has an active line with the same value is left untouched,
// so writing back unchanged values gives a byte-identical file. A key with no
// active line reuses its commented example line ("#KEY=...") so it lands next to
// its documentation; anything else is appended at the end. A value of
// std::nullopt comments the key out (back to its default).
//
// Reusable by any UI module: mrpc::envfile::write({{"PILL_STYLE", "compact"}}).

#include <QList>
#include <QMap>
#include <QString>
#include <optional>
#include <utility>

namespace mrpc::envfile {

using Update = std::pair<QString, std::optional<QString>>;
using Updates = QList<Update>;

// {KEY: value} for active (uncommented) lines; surrounding quotes stripped.
// Empty path = cfg().envPath().
QMap<QString, QString> read(const QString& path = {});

// Applies `updates` in order. Creates the file (and folder) if missing. Atomic
// (QSaveFile). Returns false and fills *error on failure. Never logs values.
bool write(const Updates& updates, const QString& path = {}, QString* error = nullptr);

// The starter file a fresh install gets (config.py ENV_TEMPLATE).
QByteArray defaultTemplate();

}  // namespace mrpc::envfile
