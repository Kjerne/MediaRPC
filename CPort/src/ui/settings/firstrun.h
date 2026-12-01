#pragma once
// First-run helpers (config.py): find an older MediaRPC .env and copy it over.

#include <QString>
#include <QStringList>

namespace mrpc::firstrun {

// Folders holding an older MediaRPC .env, most likely first, without the
// current settings folder.
QStringList legacyCandidates();

// Deeper search (the Search button): Desktop, Documents, Downloads, AppData and
// LocalAppData\Programs, up to `depth` levels, for a .env with MediaRPC keys.
QStringList searchDeep(int depth = 3);

// Copies .env, silage_auth.json and image_cache.json from srcDir into the
// settings folder. Never overwrites. Returns the copied file names.
QStringList importFrom(const QString& srcDir);

// Writes the starter .env when there is none yet.
bool createDefault();

}  // namespace mrpc::firstrun
