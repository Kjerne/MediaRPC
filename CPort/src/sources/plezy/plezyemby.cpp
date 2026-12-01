#include "plezyemby.h"

#include "app/config.h"
#include "app/log.h"
#include "metadata/metadata.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>

namespace mrpc {

namespace {
constexpr qint64 ITEM_TTL_MS = 30'000;
constexpr qint64 SERIES_TTL_MS = 21'600'000;   // POSTER_CACHE_TTL, 6 h
constexpr qint64 RETRY_MS = 3'000;              // failed item fetch: retry on the next mpv poll
}  // namespace

PlezyEmby::PlezyEmby(QObject* parent) : QObject(parent) {
    m_items.setMaxCost(std::max(1, cfg().integer(QStringLiteral("CACHE_MAX_SIZE"), 300)));
}

void PlezyEmby::setup(QNetworkAccessManager* nam, Metadata* metadata) {
    m_nam = nam;
    m_metadata = metadata;
    m_server = cfg().str(QStringLiteral("EMBY_SERVER"));
    while (m_server.endsWith(u'/')) m_server.chop(1);
    m_token = cfg().str(QStringLiteral("TOKEN"));
    m_userId = cfg().str(QStringLiteral("EMBY_USER_ID"));
}

void PlezyEmby::fetch(const QString& path, const QString& fields, std::function<void(int, const QJsonObject&)> done) {
    QUrl url(m_server + path);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("Fields"), fields);
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setRawHeader("X-Emby-Token", m_token.toUtf8());
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(8000);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(status ? status : -1, QJsonDocument::fromJson(reply->readAll()).object());
    });
}

PlezyEmby::State PlezyEmby::item(const QString& itemId, QJsonObject* out) {
    if (itemId.isEmpty() || !configured() || !m_nam) return State::Failed;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto* hit = m_items.object(itemId); hit && now - hit->second < ITEM_TTL_MS) {
        *out = hit->first;
        return State::Hit;
    }
    if (m_itemsInFlight.contains(itemId)) return State::Pending;
    if (now - m_itemFailedAt.value(itemId, 0) < RETRY_MS) return State::Failed;

    m_itemsInFlight.insert(itemId);
    const QString path = m_userId.isEmpty() ? QStringLiteral("/Items/%1").arg(itemId)
                                            : QStringLiteral("/Users/%1/Items/%2").arg(m_userId, itemId);
    fetch(path,
          QStringLiteral("ProviderIds,Genres,CommunityRating,OfficialRating,CriticRating,ProductionYear,RunTimeTicks"),
          [this, itemId](int status, const QJsonObject& body) {
              m_itemsInFlight.remove(itemId);
              if (status == 200 && !body.isEmpty()) {
                  m_items.insert(itemId, new std::pair<QJsonObject, qint64>(body, QDateTime::currentMSecsSinceEpoch()));
                  m_itemFailedAt.remove(itemId);
              } else {
                  mrpcLog() << QStringLiteral("[Plezy/Emby] item %1 fetch HTTP %2").arg(itemId).arg(status);
                  m_itemFailedAt.insert(itemId, QDateTime::currentMSecsSinceEpoch());
              }
              Q_EMIT fetched();
          });
    return State::Pending;
}

std::optional<double> PlezyEmby::seriesRating(const QString& seriesId) {
    if (seriesId.isEmpty() || !configured() || !m_nam) return std::nullopt;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = m_series.constFind(seriesId); it != m_series.cend() && now - it->second < SERIES_TTL_MS)
        return it->first;
    if (m_seriesInFlight.contains(seriesId)) return std::nullopt;
    m_seriesInFlight.insert(seriesId);
    fetch(QStringLiteral("/Items/%1").arg(seriesId),
          QStringLiteral("Genres,CommunityRating,OfficialRating,CriticRating,ProviderIds,ProductionYear"),
          [this, seriesId](int status, const QJsonObject& body) {
              m_seriesInFlight.remove(seriesId);
              std::optional<double> rating;
              if (status == 200 && body.value(QStringLiteral("CommunityRating")).isDouble())
                  rating = body.value(QStringLiteral("CommunityRating")).toDouble();
              // A failure is cached too, but expires on the same TTL as a hit would;
              // the item's own rating usually covers it anyway.
              const qint64 at = status == 200 ? QDateTime::currentMSecsSinceEpoch()
                                              : QDateTime::currentMSecsSinceEpoch() - SERIES_TTL_MS + 60'000;
              if (m_series.size() >= m_items.maxCost()) m_series.erase(m_series.begin());
              m_series.insert(seriesId, {rating, at});
              if (rating) Q_EMIT fetched();
          });
    return std::nullopt;
}

QString PlezyEmby::poster(const QJsonObject& item) {
    const bool episode = item.value(QStringLiteral("Type")).toString() == QStringLiteral("Episode");
    QString posterId = episode ? item.value(QStringLiteral("SeriesId")).toString() : QString();
    if (posterId.isEmpty()) posterId = item.value(QStringLiteral("Id")).toString();
    if (posterId.isEmpty() || m_server.isEmpty()) return {};

    const QString embyUrl = QStringLiteral("%1/Items/%2/Images/Primary?maxWidth=900").arg(m_server, posterId);
    if (m_metadata) {
        const auto hosted = m_metadata->hostedImage(embyUrl, {{QByteArrayLiteral("X-Emby-Token"), m_token.toUtf8()}}, true);
        if (!hosted) return {};                       // still uploading
        if (!hosted->isEmpty()) return *hosted;
    }
    // Direct Emby URL only works over https (Discord rejects http and would drop the
    // whole assets block, small icons included).
    return embyUrl.startsWith(QStringLiteral("https://")) ? embyUrl : QString();
}

}  // namespace mrpc
