#pragma once
// Settings: the same .env file the Python build uses, found the same way
// (portable .env next to the exe, else %APPDATA%\MediaRPC\.env). Read-only here;
// the settings dialog (later) writes it back keeping comments and order.

#include <QHash>
#include <QString>

namespace mrpc {

class Config {
public:
    static Config& instance();

    void load();
    QString settingsDir() const { return m_dir; }
    QString envPath() const;

    QString str(const QString& key, const QString& def = {}) const;
    bool flag(const QString& key, bool def) const;
    int integer(const QString& key, int def) const;
    double number(const QString& key, double def) const;
    bool has(const QString& key) const { return !str(key).isEmpty(); }

private:
    QString m_dir;
    QHash<QString, QString> m_env;
};

inline Config& cfg() { return Config::instance(); }

}  // namespace mrpc
