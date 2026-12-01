#include "update_rules.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QList>
#include <QRegularExpression>
#include <QSet>

namespace mrpc::update {

namespace {

// A JSON string field, or empty for anything else (missing, null, number, object).
QString str(const QJsonObject& o, const char* key) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    return v.isString() ? v.toString() : QString();
}

bool truthy(const QJsonObject& o, const char* key) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    if (v.isBool()) return v.toBool();
    if (v.isString()) return !v.toString().isEmpty();
    if (v.isDouble()) return v.toDouble() != 0.0;
    return v.isObject() || v.isArray();
}

qint64 size(const QJsonObject& o) {
    const QJsonValue v = o.value(QLatin1StringView("size"));
    return v.isDouble() && v.toDouble() > 0 ? static_cast<qint64>(v.toDouble()) : 0;
}

QJsonArray assets(const QJsonObject& release) { return release.value(QLatin1StringView("assets")).toArray(); }

QString repo() { return QString::fromLatin1(mrpc::REPO); }

}  // namespace

QString apiReleases() { return QStringLiteral("https://api.github.com/repos/%1/releases?per_page=30").arg(repo()); }
QString releasesPage() { return QStringLiteral("https://github.com/%1/releases").arg(repo()); }

QString Version::text() const { return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch); }

std::optional<Version> parseVersion(const QString& text) {
    static const QRegularExpression re(QStringLiteral("^[vV]?(\\d{1,4})\\.(\\d{1,4})\\.(\\d{1,4})$"));
    const auto m = re.match(text.trimmed());
    if (!m.hasMatch()) return std::nullopt;
    return Version{m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()};
}

bool isNewer(const QString& remote, const QString& local) {
    const auto r = parseVersion(remote), l = parseVersion(local);
    return r && l && *r > *l;
}

QString installKind(const QString& exePath, const QString& localAppData) {
    const QFileInfo exe(exePath);
    if (QFileInfo::exists(exe.dir().filePath(QStringLiteral("unins000.exe")))) return QStringLiteral("installed");
    if (!localAppData.isEmpty()) {
        const QString programs =
            QDir::cleanPath(QDir(localAppData).filePath(QStringLiteral("Programs/MediaRPC"))).toLower() + u'/';
        if (QDir::cleanPath(exe.absoluteFilePath()).toLower().startsWith(programs)) return QStringLiteral("installed");
    }
    return QStringLiteral("other");
}

std::optional<Asset> pickAsset(const QJsonObject& release, const QString& kind) {
    if (kind != u"installed") return std::nullopt;
    const auto ver = parseVersion(str(release, "tag_name"));
    if (!ver) return std::nullopt;
    // The file must carry the release's own version, otherwise the "new" app would report an
    // older version and the update would be offered forever.
    const QString expected = QStringLiteral("MediaRPC-") + ver->text() + QStringLiteral("-setup.exe");
    static const QRegularExpression hex64(QStringLiteral("^[0-9a-f]{64}$"));
    for (const QJsonValue& v : assets(release)) {
        if (!v.isObject()) continue;
        const QJsonObject a = v.toObject();
        if (str(a, "name") != expected) continue;
        const QString digest = str(a, "digest");
        const QString sha = digest.startsWith(QStringLiteral("sha256:")) ? digest.mid(7).toLower() : QString();
        const QString url = str(a, "browser_download_url");
        if (!hex64.match(sha).hasMatch() || !url.startsWith(QStringLiteral("https://github.com/"))) return std::nullopt;
        return Asset{expected, url, sha, size(a)};
    }
    return std::nullopt;
}

QHash<QString, QString> parseSums(const QByteArray& text) {
    static const QRegularExpression line(QStringLiteral("^([0-9a-fA-F]{64}) [ *](.+?)\\r?$"));
    QHash<QString, QString> sums;
    QSet<QString> twice;
    for (const QByteArray& raw : text.split('\n')) {
        const auto m = line.match(QString::fromUtf8(raw));
        if (!m.hasMatch()) continue;
        const QString name = m.captured(2);
        if (sums.contains(name)) twice.insert(name);
        sums.insert(name, m.captured(1).toLower());
    }
    for (const QString& n : twice) sums.remove(n);
    return sums;
}

std::optional<Asset> namedAsset(const QJsonObject& release, const QString& name) {
    for (const QJsonValue& v : assets(release)) {
        if (!v.isObject()) continue;
        const QJsonObject a = v.toObject();
        if (str(a, "name") != name) continue;
        const QString url = str(a, "browser_download_url");
        if (!url.startsWith(QStringLiteral("https://github.com/"))) return std::nullopt;
        return Asset{name, url, QString(), size(a)};
    }
    return std::nullopt;
}

std::optional<Release> parseRelease(const QJsonValue& data) {
    if (!data.isObject()) return std::nullopt;
    const QJsonObject d = data.toObject();
    if (truthy(d, "draft") || truthy(d, "prerelease")) return std::nullopt;
    const QString tag = str(d, "tag_name");
    const auto ver = parseVersion(tag);
    if (!ver) return std::nullopt;
    Release r;
    r.version = ver->text();
    r.tag = safeText(tag, 20);
    r.name = safeText(str(d, "name").isEmpty() ? tag : str(d, "name"), 80);
    r.notes = safeText(str(d, "body").remove(u'\r'), 1500);
    const QString html = str(d, "html_url");
    r.url = html.startsWith(QStringLiteral("https://github.com/") + repo() + u'/') ? html : releasesPage();
    r.raw = d;
    return r;
}

std::optional<Release> newestRelease(const QJsonValue& list, const QString& local) {
    std::optional<Release> best;
    for (const QJsonValue& v : list.toArray()) {
        auto r = parseRelease(v);
        if (!r || !isNewer(r->version, local)) continue;
        if (!best || isNewer(r->version, best->version)) best = std::move(r);
    }
    return best;
}

std::optional<QString> signatureProblem(const Signature& current, const Signature& update) {
    if (current.status == u"Valid") {
        if (update.status != u"Valid") return QStringLiteral("the update is not validly signed (%1)").arg(update.status);
        if (update.subject != current.subject) return QStringLiteral("the update is signed by a different publisher");
        return std::nullopt;
    }
    if (update.status != u"Valid" && update.status != u"NotSigned")
        return QStringLiteral("the update has a broken signature (%1)").arg(update.status);
    return std::nullopt;
}

bool hostAllowed(const QString& host, const QStringList& hosts) {
    const QString h = host.toLower();
    for (const QString& allowed : hosts)
        if (h == allowed || h.endsWith(u'.' + allowed)) return true;
    return false;
}

QString safeText(const QString& value, int limit) {
    QList<uint> cps = value.toUcs4();
    for (uint& c : cps) {
        // C0/C1 controls (newlines kept), DEL, zero-width and bidi controls, BOM.
        const bool strip = (c <= 0x1F && c != u'\n') || (c >= 0x7F && c <= 0x9F) || c == 0x061C ||
                           (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) ||
                           (c >= 0x2060 && c <= 0x2064) || (c >= 0x2066 && c <= 0x206F) || c == 0xFEFF;
        if (strip) c = 0x20;
    }
    if (cps.size() > limit) {
        cps.resize(limit);
        cps.append(0x2026);
    }
    return QString::fromUcs4(reinterpret_cast<const char32_t*>(cps.constData()), cps.size()).trimmed();
}

}  // namespace mrpc::update
