#include "netflixtitles.h"

#include "app/log.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

namespace mrpc {

namespace {

constexpr qint64 kRetryMs = 60'000;
constexpr qint64 kMaxPageBytes = 4 * 1024 * 1024;

// Netflix embeds its data as a JS object literal: strings use \xHH and \uHHHH.
QString unescapeJs(const QString& s) {
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c != QLatin1Char('\\') || i + 1 >= s.size()) {
            out += c;
            continue;
        }
        const QChar n = s[++i];
        bool ok = false;
        if (n == QLatin1Char('x') && i + 2 < s.size()) {
            const ushort v = s.mid(i + 1, 2).toUShort(&ok, 16);
            if (ok) { out += QChar(v); i += 2; continue; }
        } else if (n == QLatin1Char('u') && i + 4 < s.size()) {
            const ushort v = s.mid(i + 1, 4).toUShort(&ok, 16);
            if (ok) { out += QChar(v); i += 4; continue; }
        }
        switch (n.unicode()) {
        case 'n': out += QLatin1Char('\n'); break;
        case 't': out += QLatin1Char('\t'); break;
        default: out += n; break;   // \" \\ \/ \'
        }
    }
    return out;
}

struct Episode {
    qint64 id = 0;
    int number = 0, runtime = 0;
    qsizetype pos = 0;
};

}  // namespace

NetflixTitle parseNetflixTitlePage(const QString& html, qint64 videoId) {
    NetflixTitle t;

    // --- JSON-LD: type and name ------------------------------------------------
    static const QRegularExpression ldRe(QStringLiteral(R"(<script[^>]*application/ld\+json[^>]*>(.*?)</script>)"),
                                         QRegularExpression::DotMatchesEverythingOption);
    for (auto it = ldRe.globalMatch(html); it.hasNext();) {
        const QJsonObject o = QJsonDocument::fromJson(it.next().captured(1).toUtf8()).object();
        const QString type = o.value(QStringLiteral("@type")).toString();
        if (type == QStringLiteral("Movie") || type == QStringLiteral("TVSeries")) {
            t.found = true;
            t.show = type == QStringLiteral("TVSeries");
            t.name = o.value(QStringLiteral("name")).toString().trimmed();
            break;
        }
    }
    if (!t.found || !t.show) return t;

    // --- episodes, grouped by season (seasons appear in order) ---------------------
    static const QRegularExpression seasonRe(QStringLiteral(R"("__typename":"Season")"));
    static const QRegularExpression epRe(QStringLiteral(R"("__typename":"Episode","videoId":(\d+),"number":(\d+),"runtimeSec":(\d+))"));
    QList<qsizetype> seasonStarts;
    for (auto it = seasonRe.globalMatch(html); it.hasNext();) seasonStarts << it.next().capturedStart();
    if (seasonStarts.isEmpty()) return t;

    QList<QList<Episode>> seasons(seasonStarts.size());
    for (auto it = epRe.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        Episode e{m.captured(1).toLongLong(), m.captured(2).toInt(), m.captured(3).toInt(), m.capturedStart()};
        // Season = last season marker before this episode.
        qsizetype s = -1;
        for (qsizetype i = 0; i < seasonStarts.size() && seasonStarts[i] < e.pos; ++i) s = i;
        if (s >= 0) seasons[s] << e;
    }

    // Listed on the page?
    for (qsizetype s = 0; s < seasons.size(); ++s) {
        for (const Episode& e : seasons[s]) {
            if (e.id != videoId) continue;
            t.season = static_cast<int>(s) + 1;
            t.episode = e.number;
            t.runtimeS = e.runtime;
            static const QRegularExpression titleRe(QStringLiteral(R"x("title":"((?:[^"\\]|\\.)*)")x"));
            const auto tm = titleRe.match(html, e.pos);
            // Only within this episode's node (before the next episode starts).
            const qsizetype nextEp = html.indexOf(QStringLiteral("\"__typename\":\"Episode\""), e.pos + 10);
            if (tm.hasMatch() && (nextEp < 0 || tm.capturedStart() < nextEp)) t.episodeTitle = unescapeJs(tm.captured(1)).trimmed();
            return t;
        }
    }

    // Not listed (episode 11+): Netflix numbers a season's episodes with consecutive
    // ids. Use it only where the listed part of the season proves that.
    for (qsizetype s = seasons.size() - 1; s >= 0; --s) {
        const auto& eps = seasons[s];
        if (eps.isEmpty() || eps.first().number != 1 || eps.first().id > videoId) continue;
        bool consecutive = true;
        for (qsizetype i = 0; i < eps.size(); ++i)
            if (eps[i].id != eps.first().id + i || eps[i].number != i + 1) consecutive = false;
        const qint64 ep = videoId - eps.first().id + 1;
        qint64 nextFirst = 0;
        for (qsizetype n = s + 1; n < seasons.size(); ++n)
            if (!seasons[n].isEmpty()) { nextFirst = seasons[n].first().id; break; }
        if (consecutive && ep > eps.size() && ep <= 60 && (!nextFirst || videoId < nextFirst)) {
            t.season = static_cast<int>(s) + 1;
            t.episode = static_cast<int>(ep);
            t.guessed = true;
        }
        break;
    }
    return t;
}

std::optional<NetflixTitle> NetflixTitles::lookup(qint64 videoId) {
    if (const auto it = m_cache.constFind(videoId); it != m_cache.constEnd()) return *it;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = m_inFlight.constFind(videoId); it != m_inFlight.constEnd() && now - *it < kRetryMs) return std::nullopt;
    m_inFlight.insert(videoId, now);

    QNetworkRequest req(QUrl(QStringLiteral("https://www.netflix.com/title/%1").arg(videoId)));
    // The page is the same as for any visitor; a browser UA gets the full HTML.
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                                 "Chrome/143.0 Safari/537.36"));
    req.setRawHeader("Accept-Language", "en");
    req.setTransferTimeout(15'000);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, videoId] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            mrpcLog() << "[netflix-app] title lookup failed for" << videoId << reply->errorString();
            return;   // stays in m_inFlight: retried after kRetryMs
        }
        const QString html = QString::fromUtf8(reply->read(kMaxPageBytes));
        NetflixTitle t = parseNetflixTitlePage(html, videoId);
        mrpcLog() << QStringLiteral("[netflix-app] %1 -> %2 '%3' S%4 E%5 '%6'%7")
                         .arg(videoId)
                         .arg(t.found ? (t.show ? QStringLiteral("show") : QStringLiteral("movie")) : QStringLiteral("not found"))
                         .arg(t.name)
                         .arg(t.season)
                         .arg(t.episode)
                         .arg(t.episodeTitle, t.guessed ? QStringLiteral(" (from id order)") : QString());
        m_cache.insert(videoId, t);
        m_inFlight.remove(videoId);
        Q_EMIT resolved(videoId);
    });
    return std::nullopt;
}

}  // namespace mrpc
