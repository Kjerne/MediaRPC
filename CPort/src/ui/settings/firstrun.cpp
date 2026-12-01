#include "firstrun.h"

#include "app/config.h"
#include "autostart.h"
#include "envfile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>

namespace mrpc::firstrun {

namespace {
QString key(const QString& dir) { return QDir::cleanPath(QFileInfo(dir).absoluteFilePath()).toLower(); }
}  // namespace

QStringList legacyCandidates() {
    const QString home = QDir::homePath();
    const QString desktop = home + QStringLiteral("/Desktop");
    QString autostartDir;
    QString cmd = autostart::currentCommand().trimmed();
    if (!cmd.isEmpty()) {
        const QString exe = cmd.startsWith(u'"') ? cmd.mid(1, cmd.indexOf(u'"', 1) - 1) : cmd.section(u' ', 0, 0);
        if (exe.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) autostartDir = QFileInfo(exe).absolutePath();
    }
    const QStringList dirs = {
        autostartDir,
        QCoreApplication::applicationDirPath(),
        QDir::currentPath(),
        desktop + QStringLiteral("/MediaRPC/dist"),
        desktop + QStringLiteral("/MediaRPC/mediarpc"),
        desktop + QStringLiteral("/MediaRPC"),
        desktop + QStringLiteral("/Emby-RPC/dist"),
        desktop + QStringLiteral("/Emby-RPC"),
        home + QStringLiteral("/Downloads/MediaRPC"),
        qEnvironmentVariable("APPDATA", home) + QStringLiteral("/MediaRPC"),
    };
    QStringList out;
    QSet<QString> seen{key(cfg().settingsDir())};
    for (const QString& d : dirs) {
        if (d.isEmpty() || seen.contains(key(d))) continue;
        seen.insert(key(d));
        if (QFileInfo(QDir(d).filePath(QStringLiteral(".env"))).isFile())
            out << QDir::toNativeSeparators(QFileInfo(d).absoluteFilePath());
    }
    return out;
}

namespace {

bool looksLikeMediaRpc(const QString& envFile) {
    QFile f(envFile);
    if (f.size() > 256 * 1024 || !f.open(QIODevice::ReadOnly)) return false;
    const QByteArray d = f.readAll();
    return d.contains("DISCORD_CLIENT_ID") || d.contains("EMBY_USER_ID") || d.contains("BRIDGE_PORT");
}

void scan(const QString& dir, int depth, QStringList& out, QSet<QString>& seen) {
    const QString envFile = QDir(dir).filePath(QStringLiteral(".env"));
    if (QFileInfo(envFile).isFile() && !seen.contains(key(dir)) && looksLikeMediaRpc(envFile)) {
        seen.insert(key(dir));
        out << QDir::toNativeSeparators(QFileInfo(dir).absoluteFilePath());
    }
    if (depth <= 0) return;
    static const QStringList skip = {QStringLiteral("node_modules"), QStringLiteral("$recycle.bin"), QStringLiteral("windows"),
                                     QStringLiteral("program files"), QStringLiteral("program files (x86)"), QStringLiteral(".git"),
                                     QStringLiteral("__pycache__"), QStringLiteral("packages"), QStringLiteral("cache")};
    const QFileInfoList subs = QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo& sub : subs)
        if (!skip.contains(sub.fileName().toLower())) scan(sub.absoluteFilePath(), depth - 1, out, seen);
}

}  // namespace

QStringList searchDeep(int depth) {
    QStringList out = legacyCandidates();
    QSet<QString> seen{key(cfg().settingsDir())};
    for (const QString& d : out) seen.insert(key(d));
    const QString home = QDir::homePath();
    const QStringList roots = {home + QStringLiteral("/Desktop"), home + QStringLiteral("/Documents"),
                               home + QStringLiteral("/Downloads"), home + QStringLiteral("/OneDrive/Desktop"),
                               qEnvironmentVariable("APPDATA"), qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs")};
    for (const QString& r : roots)
        if (!r.isEmpty() && QFileInfo(r).isDir()) scan(r, depth, out, seen);
    return out;
}

QStringList importFrom(const QString& srcDir) {
    QDir().mkpath(cfg().settingsDir());
    QStringList copied;
    for (const QString name : {QStringLiteral(".env"), QStringLiteral("silage_auth.json"), QStringLiteral("image_cache.json")}) {
        const QString src = QDir(srcDir).filePath(name), dst = QDir(cfg().settingsDir()).filePath(name);
        if (QFileInfo(src).isFile() && !QFile::exists(dst) && QFile::copy(src, dst)) copied << name;
    }
    return copied;
}

bool createDefault() {
    const QString path = cfg().envPath();
    if (QFile::exists(path)) return true;
    QDir().mkpath(cfg().settingsDir());
    QByteArray tpl = envfile::defaultTemplate();
    tpl.replace("\n", "\r\n");   // like Python's text mode on Windows
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(tpl) == tpl.size() && f.commit();
}

}  // namespace mrpc::firstrun
