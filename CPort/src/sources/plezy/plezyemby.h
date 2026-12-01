#pragma once
// The few Emby calls Plezy needs when it streams from an Emby server
// (_emby_item_for_plezy, metadata.get_series_info's community rating,
// images.get_poster). Kept local to Plezy; the Emby source has its own client.
// Uses EMBY_SERVER / TOKEN / EMBY_USER_ID from .env, like the Python build.

#include <QCache>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

class Metadata;

class PlezyEmby : public QObject {
    Q_OBJECT
public:
    enum class State { Hit, Pending, Failed };

    explicit PlezyEmby(QObject* parent = nullptr);
    void setup(QNetworkAccessManager* nam, Metadata* metadata);
    bool configured() const { return !m_server.isEmpty() && !m_token.isEmpty(); }

    // Full item (cached 30 s). Pending = fetch running, Failed = last fetch failed recently.
    State item(const QString& itemId, QJsonObject* out);
    // Series CommunityRating for an episode without its own (cached 6 h). nullopt = unknown yet / none.
    std::optional<double> seriesRating(const QString& seriesId);
    // Square public poster (re-hosted, or the direct https Emby URL). Empty = none (yet).
    QString poster(const QJsonObject& item);

Q_SIGNALS:
    void fetched();

private:
    void fetch(const QString& path, const QString& fields, std::function<void(int, const QJsonObject&)> done);

    QNetworkAccessManager* m_nam = nullptr;
    Metadata* m_metadata = nullptr;
    QString m_server, m_token, m_userId;
    QCache<QString, std::pair<QJsonObject, qint64>> m_items;
    QHash<QString, qint64> m_itemFailedAt;
    QSet<QString> m_itemsInFlight;
    QHash<QString, std::pair<std::optional<double>, qint64>> m_series;
    QSet<QString> m_seriesInFlight;
};

}  // namespace mrpc
