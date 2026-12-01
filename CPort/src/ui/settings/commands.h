#pragma once
// Commands from the command line or from a second launch (main.cpp's
// single-instance channel), run by the settings module once App is up:
//   "settings" (+ optional message shown at the top), "show" (Now Playing panel),
//   "quit".

#include <QString>

namespace mrpc::settingsui {

// False when the UI is not started yet or the command is unknown.
bool dispatch(const QString& command, const QString& message = {});

}  // namespace mrpc::settingsui
