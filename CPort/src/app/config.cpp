#include "config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace mrpc {

Config& Config::instance() {
    static Config c;
    return c;
}

QString Config::envPath() const { return QDir(m_dir).filePath(QStringLiteral(".env")); }

void Config::load() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString appData = qEnvironmentVariable("APPDATA", QDir::homePath()) + QStringLiteral("/MediaRPC");
    m_dir = QFile::exists(exeDir + QStringLiteral("/.env")) ? exeDir : appData;
    QDir().mkpath(m_dir);

    m_env.clear();
    QFile f(envPath());
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) continue;
        if (line.startsWith(QStringLiteral("export "))) line = line.mid(7).trimmed();
        const qsizetype eq = line.indexOf(u'=');
        if (eq <= 0) continue;
        const QString key = line.left(eq).trimmed();
        QString val = line.mid(eq + 1).trimmed();
        if (val.size() >= 2 && (val.front() == u'"' || val.front() == u'\'') && val.back() == val.front())
            val = val.mid(1, val.size() - 2);
        m_env.insert(key, val);
    }
}

QString Config::str(const QString& key, const QString& def) const {
    // Real environment wins, like python-dotenv (override=False).
    const QString envVal = qEnvironmentVariable(key.toUtf8().constData());
    if (!envVal.isEmpty()) return envVal;
    auto it = m_env.constFind(key);
    return (it == m_env.cend() || it->isEmpty()) ? def : *it;
}

bool Config::flag(const QString& key, bool def) const {
    const QString v = str(key);
    return v.isEmpty() ? def : v.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
}

int Config::integer(const QString& key, int def) const {
    bool ok = false;
    const int v = str(key).toInt(&ok);
    return ok ? v : def;
}

double Config::number(const QString& key, double def) const {
    bool ok = false;
    const double v = str(key).toDouble(&ok);
    return ok ? v : def;
}

}  // namespace mrpc
