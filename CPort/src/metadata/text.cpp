#include "metadata.h"

namespace mrpc {

bool isGenericTitle(const QString& title) {
    static const QStringList generic{
        QString(), QStringLiteral("netflix"), QStringLiteral("watching netflix"), QStringLiteral("now playing"),
        QStringLiteral("disney+"), QStringLiteral("disney plus"), QStringLiteral("disneyplus"),
        QStringLiteral("watching disney+"), QStringLiteral("tv 2 play"), QStringLiteral("tv2 play"),
        QStringLiteral("tv 2"), QStringLiteral("tv2")};
    return generic.contains(title.trimmed().toLower());
}

QString formatRuntime(double seconds) {
    if (seconds <= 0) return {};
    const int totalMin = static_cast<int>(seconds / 60);
    if (totalMin < 60) return QStringLiteral("%1 min").arg(totalMin);
    const int h = totalMin / 60, m = totalMin % 60;
    return m ? QStringLiteral("%1h %2min").arg(h).arg(m) : QStringLiteral("%1h").arg(h);
}

QString buildLargeText(double rating, const QString& officialRating, double runtimeS) {
    const QString runtime = formatRuntime(runtimeS);
    QString r;
    if (rating > 0) r = QStringLiteral("⭐ %1").arg(rating, 0, 'f', 1);
    else if (!officialRating.isEmpty()) r = officialRating;
    if (!r.isEmpty() && !runtime.isEmpty()) return r + QStringLiteral(" • ") + runtime;
    if (!r.isEmpty()) return r;
    if (!runtime.isEmpty()) return runtime;
    return QStringLiteral("Emby");
}

}  // namespace mrpc

#include <QJsonObject>
#include <QRegularExpression>

namespace mrpc {

QString normalizeLookupTitle(const QString& value) {
    static const QRegularExpression nonAlnum(QStringLiteral("[^a-z0-9]+"));
    return value.toLower().remove(nonAlnum);
}

bool tmdbTitleMatches(const QString& query, const QJsonObject& candidate) {
    const QString q = normalizeLookupTitle(query);
    const bool longEnough = q.size() > 7;
    for (const char* field : {"name", "original_name", "title", "original_title"}) {
        const QString n = normalizeLookupTitle(candidate.value(QLatin1String(field)).toString());
        if (n.isEmpty()) continue;
        if (n == q || (longEnough && (n.contains(q) || q.contains(n)))) return true;
    }
    return false;
}

}  // namespace mrpc
