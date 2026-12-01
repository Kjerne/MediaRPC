#include "envfile.h"

#include "app/config.h"
#include "app/log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSaveFile>

namespace mrpc::envfile {

namespace {

// Same pattern as config.py _LINE: optional "#", KEY, "=", value.
const QRegularExpression& lineRe() {
    static const QRegularExpression re(QStringLiteral(R"(^\s*(#\s*)?([A-Z][A-Z0-9_]*)\s*=(.*)$)"));
    return re;
}

QString unquote(QString v) {
    v = v.trimmed();
    if (v.size() >= 2 && (v.front() == u'"' || v.front() == u'\'') && v.back() == v.front()) v = v.mid(1, v.size() - 2);
    return v;
}

QString resolve(const QString& path) { return path.isEmpty() ? cfg().envPath() : path; }

// One physical line: its text without the terminator, and the terminator itself
// ("\r\n", "\n" or "" for a last line without one).
struct Line {
    QByteArray text;
    QByteArray eol;
};

}  // namespace

QByteArray defaultTemplate() {
    return QByteArrayLiteral(
        "# MediaRPC settings. Edit them from the tray menu: Settings.\n"
        "DISCORD_CLIENT_ID=\n"
        "EMBY_SERVER=\n"
        "TOKEN=\n"
        "EMBY_USER_ID=\n");
}

QMap<QString, QString> read(const QString& path) {
    QMap<QString, QString> vals;
    QFile f(resolve(path));
    if (!f.open(QIODevice::ReadOnly)) return vals;
    QByteArray data = f.readAll();
    if (data.startsWith("\xEF\xBB\xBF")) data.remove(0, 3);
    for (QByteArray raw : data.split('\n')) {
        if (raw.endsWith('\r')) raw.chop(1);
        const auto m = lineRe().match(QString::fromUtf8(raw));
        if (m.hasMatch() && m.captured(1).isEmpty()) vals.insert(m.captured(2), unquote(m.captured(3)));
    }
    return vals;
}

bool write(const Updates& updates, const QString& path, QString* error) {
    const QString file = resolve(path);
    QByteArray data;
    {
        QFile f(file);
        if (f.exists()) {
            if (!f.open(QIODevice::ReadOnly)) {
                if (error) *error = f.errorString();
                return false;
            }
            data = f.readAll();
        }
    }
    const bool bom = data.startsWith("\xEF\xBB\xBF");
    if (bom) data.remove(0, 3);

    // Split keeping each line's own terminator, so untouched lines come back as is.
    QList<Line> lines;
    qsizetype pos = 0, crlf = 0, lf = 0;
    while (pos < data.size()) {
        const qsizetype nl = data.indexOf('\n', pos);
        if (nl < 0) {
            lines.append({data.mid(pos), {}});
            break;
        }
        QByteArray text = data.mid(pos, nl - pos);
        if (text.endsWith('\r')) {
            text.chop(1);
            lines.append({text, QByteArrayLiteral("\r\n")});
            ++crlf;
        } else {
            lines.append({text, QByteArrayLiteral("\n")});
            ++lf;
        }
        pos = nl + 1;
    }
#ifdef Q_OS_WIN
    const QByteArray eol = (crlf > lf || (crlf == 0 && lf == 0)) ? QByteArrayLiteral("\r\n") : QByteArrayLiteral("\n");
#else
    const QByteArray eol = crlf > lf ? QByteArrayLiteral("\r\n") : QByteArrayLiteral("\n");
#endif

    // First active and first commented line per key (config.py setdefault).
    QHash<QString, qsizetype> active, commented;
    QHash<QString, QString> activeValue;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto m = lineRe().match(QString::fromUtf8(lines[i].text));
        if (!m.hasMatch()) continue;
        const QString key = m.captured(2);
        if (m.captured(1).isEmpty()) {
            if (!active.contains(key)) {
                active.insert(key, i);
                activeValue.insert(key, unquote(m.captured(3)));
            }
        } else if (!commented.contains(key)) {
            commented.insert(key, i);
        }
    }

    bool changed = false;
    Updates extra;
    for (const auto& [key, val] : updates) {
        if (!val) {
            if (active.contains(key)) {   // comment it out; an already-commented line stays as written
                Line& l = lines[active.value(key)];
                qsizetype k = 0;   // "#" + line.lstrip()
                while (k < l.text.size() && (l.text[k] == ' ' || l.text[k] == '\t')) ++k;
                l.text = '#' + l.text.mid(k);
                active.remove(key);
                changed = true;
            }
            continue;
        }
        if (active.contains(key)) {
            if (activeValue.value(key) == *val) continue;   // same value: keep the line byte for byte
            lines[active.value(key)].text = (key + u'=' + *val).toUtf8();
            activeValue.insert(key, *val);
            changed = true;
            continue;
        }
        if (commented.contains(key)) {
            const qsizetype i = commented.take(key);
            lines[i].text = (key + u'=' + *val).toUtf8();
            active.insert(key, i);
            activeValue.insert(key, *val);
            changed = true;
            continue;
        }
        extra.append({key, val});
    }
    if (!extra.isEmpty()) {
        if (!lines.isEmpty() && lines.last().eol.isEmpty()) lines.last().eol = eol;
        lines.append({{}, eol});
        for (const auto& [key, val] : extra) {
            lines.append({(key + u'=' + *val).toUtf8(), eol});
            activeValue.insert(key, *val);
        }
        changed = true;
    }
    if (!changed && QFileInfo::exists(file)) return true;   // nothing to do: leave the file alone

    QByteArray out;
    if (bom) out += "\xEF\xBB\xBF";
    for (const Line& l : lines) out += l.text + l.eol;

    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile sf(file);
    if (!sf.open(QIODevice::WriteOnly) || sf.write(out) != out.size() || !sf.commit()) {
        if (error) *error = sf.errorString();
        return false;
    }
    QStringList keys;
    for (const auto& u : updates) keys << u.first;
    mrpcLog() << "Settings: wrote" << QDir::toNativeSeparators(file) << "keys:" << keys.join(u',');   // names only
    return true;
}

}  // namespace mrpc::envfile
