#include "log.h"

#include "config.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mrpc::log {

namespace {
QFile g_file;
QMutex g_mutex;
bool g_debug = false;
constexpr qint64 MAX_LOG = 1024 * 1024;
constexpr qint64 CONSOLE_REPLAY = 32 * 1024;   // recent log shown when the console opens
#ifdef Q_OS_WIN
HANDLE g_conout = INVALID_HANDLE_VALUE;

void writeConsole(const QString& text) {
    if (g_conout == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteConsoleW(g_conout, reinterpret_cast<const wchar_t*>(text.utf16()), static_cast<DWORD>(text.size()), &written, nullptr);
}
#endif

void handler(QtMsgType type, const QMessageLogContext&, const QString& msg) {
    const char* lvl = type == QtDebugMsg ? "DEBUG" : type == QtInfoMsg ? "INFO" : type == QtWarningMsg ? "WARN" : "ERROR";
    const QString line = QStringLiteral("%1 [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                  QLatin1StringView(lvl), msg);
    QMutexLocker lock(&g_mutex);
#ifdef Q_OS_WIN
    OutputDebugStringW(reinterpret_cast<LPCWSTR>(line.utf16()));
    writeConsole(line);
#endif
    if (g_file.isOpen()) {
        if (g_file.size() > MAX_LOG) {
            const QString path = g_file.fileName();
            g_file.close();
            QFile::remove(path + QStringLiteral(".1"));
            QFile::rename(path, path + QStringLiteral(".1"));
            g_file.setFileName(path);
            g_file.open(QIODevice::Append | QIODevice::Text);
        }
        g_file.write(line.toUtf8());
        g_file.flush();
    }
}
}  // namespace

void install() {
    g_debug = cfg().flag(QStringLiteral("DEBUG"), false);
    g_file.setFileName(QDir(cfg().settingsDir()).filePath(QStringLiteral("mediarpc-cport.log")));
    g_file.open(QIODevice::Append | QIODevice::Text);
    qInstallMessageHandler(handler);
}

bool debugEnabled() { return g_debug; }

void setDebug(bool on) {
    if (on == g_debug) return;
    g_debug = on;
    qInfo().noquote() << (on ? "Debug logging ON" : "Debug logging OFF");
}

void toggleConsole() {
#ifdef Q_OS_WIN
    if (HWND hwnd = GetConsoleWindow()) {
        ShowWindow(hwnd, IsWindowVisible(hwnd) ? SW_HIDE : SW_SHOW);
        return;
    }
    if (!AllocConsole()) return;
    SetConsoleTitleW(L"MediaRPC console");
    SetConsoleOutputCP(CP_UTF8);
    // Ctrl+C / Ctrl+Break in the console must not end the app.
    SetConsoleCtrlHandler(nullptr, TRUE);
    // CTRL_CLOSE_EVENT ends the process even when handled, so remove the X button
    // (same fix as the Python build).
    if (HWND hwnd = GetConsoleWindow())
        if (HMENU menu = GetSystemMenu(hwnd, FALSE)) DeleteMenu(menu, SC_CLOSE, MF_BYCOMMAND);

    QMutexLocker lock(&g_mutex);
    g_conout = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    // Replay the tail of the log file so the console starts with context.
    QFile f(g_file.fileName());
    if (f.open(QIODevice::ReadOnly)) {
        if (f.size() > CONSOLE_REPLAY) {
            f.seek(f.size() - CONSOLE_REPLAY);
            f.readLine();   // drop the partial first line
        }
        writeConsole(QString::fromUtf8(f.readAll()));
    }
    writeConsole(QStringLiteral("---- live log (hide with the tray menu; closing is disabled) ----\n"));
#endif
}

bool consoleVisible() {
#ifdef Q_OS_WIN
    HWND hwnd = GetConsoleWindow();
    return hwnd && IsWindowVisible(hwnd);
#else
    return false;
#endif
}

}  // namespace mrpc::log
