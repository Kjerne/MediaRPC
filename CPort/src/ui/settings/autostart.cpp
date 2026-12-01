#include "autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace mrpc::autostart {

namespace {
const QString kRunKey = QStringLiteral(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)");
const QString kValue = QStringLiteral("MediaRPC");

// The exe a Run command starts: the quoted part, else the first word.
QString exeOf(const QString& cmd) {
    const QString c = cmd.trimmed();
    if (c.startsWith(u'"')) return c.mid(1, c.indexOf(u'"', 1) - 1);
    return c.section(u' ', 0, 0);
}
}  // namespace

QString command() {
    return u'"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + u'"';
}

QString currentCommand() {
    QSettings run(kRunKey, QSettings::NativeFormat);
    return run.value(kValue).toString();
}

bool isEnabled() {
    QSettings run(kRunKey, QSettings::NativeFormat);
    return run.contains(kValue);
}

bool pointsHere() {
    const QString exe = exeOf(currentCommand());
    return !exe.isEmpty() &&
           QFileInfo(exe).absoluteFilePath().compare(QCoreApplication::applicationFilePath(), Qt::CaseInsensitive) == 0;
}

bool setEnabled(bool on) {
    QSettings run(kRunKey, QSettings::NativeFormat);
    if (on) run.setValue(kValue, command());
    else run.remove(kValue);
    run.sync();
    return run.status() == QSettings::NoError;
}

}  // namespace mrpc::autostart
