#pragma once
// One shared process scan for every source (Emby app, Silage, ...), instead of each
// source walking the process list on its own timer.
//
// The snapshot is reused until it is stale: 5 s while any app someone asked about
// is running (react quickly when it closes), 10 s while none are (nothing to do but
// notice one starting).

#include <QSet>
#include <QString>
#include <QStringList>

namespace mrpc {

class ProcessWatcher {
public:
    static ProcessWatcher& instance();

    // Running processes whose exe name contains any of these (case-insensitive,
    // e.g. "silage.exe"); empty = none. Names come back lower-case.
    QStringList find(const QStringList& needles);
    bool running(const QStringList& needles) { return !find(needles).isEmpty(); }

private:
    void rescanIfStale();
    QStringList matches(const QStringList& needles) const;

    QSet<QString> m_names;          // lower-case exe names from the last scan
    qint64 m_scannedMs = 0;
    bool m_anyWatchedRunning = false;
    QSet<QString> m_watched;        // every name ever asked about
    bool m_scanFailed = false;
};

}  // namespace mrpc
