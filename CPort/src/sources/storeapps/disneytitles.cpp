#include "disneytitles.h"

#include "app/log.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

namespace mrpc {

namespace {
constexpr qint64 kRetryMs = 60'000;
constexpr qint64 kMaxPageBytes = 6 * 1024 * 1024;

// "Not Dead Yet | Watch Full Episodes | Disney+" -> "Not Dead Yet"
QString cleanName(QString n) {
    const int bar = n.indexOf(QStringLiteral(" | "));
    if (bar > 0) n = n.left(bar);
    static const QRegularExpression watch(QStringLiteral(R"(^Watch\s+)"), QRegularExpression::CaseInsensitiveOption);
    return n.remove(watch).trimmed();
}

QString jsonUnescape(QString s) {
    // Page data is JSON: \uXXXX, \", \\, \/ are all that occur in titles.
    static const QRegularExpression u(QStringLiteral(R"(\\u([0-9a-fA-F]{4}))"));
    QString out;
    qsizetype last = 0;
    for (auto it = u.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        out += QChar(m.captured(1).toUShort(nullptr, 16));
        last = m.capturedEnd();
    }
    out += s.mid(last);
    out.replace(QStringLiteral("\\\""), QStringLiteral("\""));
    out.replace(QStringLiteral("\\/"), QStringLiteral("/"));
    out.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    return out;
}
}  // namespace

StoreTitle parseDisneyTitlePage(const QString& html, const QString& playId) {
    StoreTitle t;
    static const QRegularExpression typeRe(QStringLiteral(R"x("@type":"(TVSeries|Movie)")x"));
    const auto tm = typeRe.match(html);
    if (!tm.hasMatch()) return t;
    t.found = true;
    t.show = tm.captured(1) == QStringLiteral("TVSeries");

    // The JSON-LD object's own fields follow its @type.
    const QString ld = html.mid(tm.capturedStart(), 4000);
    static const QRegularExpression nameRe(QStringLiteral(R"x("name":"((?:[^"\\]|\\.)*)")x"));
    static const QRegularExpression yearRe(QStringLiteral(R"x("datePublished":"(\d{4}))x"));
    if (const auto m = nameRe.match(ld); m.hasMatch()) t.name = cleanName(jsonUnescape(m.captured(1)));
    if (const auto m = yearRe.match(ld); m.hasMatch()) t.year = m.captured(1).toInt();
    if (t.name.isEmpty()) {
        static const QRegularExpression titleRe(QStringLiteral(R"(<title[^>]*>([^<]*)</title>)"));
        if (const auto m = titleRe.match(html); m.hasMatch()) t.name = cleanName(m.captured(1));
    }
    if (!t.show) return t;

    const QRegularExpression epRe(QStringLiteral(R"x("_id":"%1","title":"S(\d+):E(\d+)\s*((?:[^"\\]|\\.)*)")x")
                                      .arg(QRegularExpression::escape(playId)));
    if (const auto m = epRe.match(html); m.hasMatch()) {
        t.season = m.captured(1).toInt();
        t.episode = m.captured(2).toInt();
        t.episodeTitle = jsonUnescape(m.captured(3)).trimmed();
    }
    return t;
}

std::optional<StoreTitle> DisneyTitles::lookup(const QString& playId, const QString& appLocale) {
    if (const auto it = m_cache.constFind(playId); it != m_cache.constEnd()) return *it;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = m_inFlight.constFind(playId); it != m_inFlight.constEnd() && now - *it < kRetryMs) return std::nullopt;
    m_inFlight.insert(playId, now);
    // English names first, whatever the app's language; then the user's own region.
    QStringList locales{QStringLiteral("en-us"), QStringLiteral("en-gb")};
    if (!appLocale.isEmpty() && !locales.contains(appLocale.toLower())) locales << appLocale.toLower();
    fetch(playId, locales);
    return std::nullopt;
}

void DisneyTitles::fetch(const QString& playId, QStringList locales) {
    const QString locale = locales.takeFirst();
    QNetworkRequest req(QUrl(QStringLiteral("https://www.disneyplus.com/%1/play/%2").arg(locale, playId)));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                                 "Chrome/143.0 Safari/537.36"));
    req.setRawHeader("Accept-Language", "en-US,en");
    req.setTransferTimeout(15'000);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, playId, locale, locales] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            mrpcLog() << "[disney-app] title lookup failed for" << playId << reply->errorString();
            return;   // stays in m_inFlight: retried after kRetryMs
        }
        const StoreTitle t = parseDisneyTitlePage(QString::fromUtf8(reply->read(kMaxPageBytes)), playId);
        if (!t.found && !locales.isEmpty()) {
            fetch(playId, locales);   // not in this region's catalogue: next locale
            return;
        }
        mrpcLog() << QStringLiteral("[disney-app] %1 (%2) -> %3 '%4' (%5) S%6 E%7 '%8'")
                         .arg(playId, locale,
                              t.found ? (t.show ? QStringLiteral("show") : QStringLiteral("movie")) : QStringLiteral("not found"),
                              t.name)
                         .arg(t.year)
                         .arg(t.season)
                         .arg(t.episode)
                         .arg(t.episodeTitle);
        m_cache.insert(playId, t);
        m_inFlight.remove(playId);
        Q_EMIT resolved(playId);
    });
}

}  // namespace mrpc
