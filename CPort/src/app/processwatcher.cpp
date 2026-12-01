#include "processwatcher.h"

#include "log.h"

#include <QDateTime>

#include <windows.h>
#include <tlhelp32.h>

namespace mrpc {

namespace {
constexpr qint64 TTL_ACTIVE_MS = 5'000;   // a watched app runs
constexpr qint64 TTL_IDLE_MS = 10'000;    // none run
}  // namespace

ProcessWatcher& ProcessWatcher::instance() {
    static ProcessWatcher w;
    return w;
}

void ProcessWatcher::rescanIfStale() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 ttl = m_anyWatchedRunning ? TTL_ACTIVE_MS : TTL_IDLE_MS;
    if (m_scannedMs && now - m_scannedMs < ttl) return;
    m_scannedMs = now;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        if (!m_scanFailed) mrpcLog() << "Process scan failed: CreateToolhelp32Snapshot" << GetLastError();
        m_scanFailed = true;
        return;   // keep the last answer
    }
    m_scanFailed = false;
    QSet<QString> names;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        names.insert(QString::fromWCharArray(pe.szExeFile).toLower());
    CloseHandle(snap);
    m_names = std::move(names);

    m_anyWatchedRunning = !matches(QStringList(m_watched.cbegin(), m_watched.cend())).isEmpty();
}

QStringList ProcessWatcher::matches(const QStringList& needles) const {
    QStringList found;
    for (const QString& name : m_names)
        for (const QString& n : needles)
            if (name.contains(n)) {
                found << name;
                break;
            }
    return found;
}

QStringList ProcessWatcher::find(const QStringList& needles) {
    QStringList lower;
    bool newName = false;
    for (const QString& n : needles) {
        lower << n.toLower();
        if (!m_watched.contains(lower.last())) {
            m_watched.insert(lower.last());
            newName = true;
        }
    }
    if (newName) m_scannedMs = 0;   // first question about this app: answer fresh
    rescanIfStale();
    return matches(lower);
}

}  // namespace mrpc
