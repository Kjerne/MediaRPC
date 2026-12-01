#pragma once
// Logging: qInfo/qWarning go to <settingsDir>/mediarpc-cport.log (rotated at 1 MB),
// to the debugger, and to the live console when it is open. mrpcDebug() is dropped
// unless DEBUG=true in .env or "Debug logging" is ticked in the tray menu.

#include <QDebug>

namespace mrpc::log {
void install();          // call after Config::load()
bool debugEnabled();
void setDebug(bool on);  // runtime only, not saved to .env

// Tray "Toggle console" (tray.py toggle_console): first call opens a console
// window showing the recent log, later calls hide/show it. Its close button is
// removed and Ctrl+C is ignored, so closing it can never kill the app.
void toggleConsole();
bool consoleVisible();
}  // namespace mrpc::log

#define mrpcDebug() if (!mrpc::log::debugEnabled()) {} else qDebug().noquote()
#define mrpcLog() qInfo().noquote()
