#pragma once
// Start with Windows through the per-user Run key (autostart.py). No admin rights.
// HKCU\Software\Microsoft\Windows\CurrentVersion\Run, value "MediaRPC" = "<quoted exe path>".
// The Python build uses the same value, so whichever build saved last owns it.

#include <QString>

namespace mrpc::autostart {

QString command();          // "\"C:\\...\\MediaRPC.exe\"" for this exe
QString currentCommand();   // what the Run value holds now ("" when absent)
bool isEnabled();           // the value exists (any target)
bool pointsHere();          // the value runs this exe
bool setEnabled(bool on);   // false on a registry error

}  // namespace mrpc::autostart
