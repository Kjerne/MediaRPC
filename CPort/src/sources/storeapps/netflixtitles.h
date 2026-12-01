#pragma once
// Netflix video id -> what it is, from Netflix's public title page (no login):
//   https://www.netflix.com/title/<id>
// A movie id serves the movie page; an episode id redirects to its show's page.
// Both carry schema.org JSON-LD (@type Movie / TVSeries, name, rating, genre), and a
// show page embeds the first 10 episodes of every season (videoId, number, runtime,
// title). Episodes past 10 are worked out from the ids, which Netflix hands out in
// sequence per show; when that does not hold the show is shown without S/E.

#include "storetitle.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

using NetflixTitle = StoreTitle;

// Pure parser, separated for tests: page HTML + the id we asked for.
NetflixTitle parseNetflixTitlePage(const QString& html, qint64 videoId);

class NetflixTitles : public QObject {
    Q_OBJECT
public:
    explicit NetflixTitles(QNetworkAccessManager* nam, QObject* parent = nullptr) : QObject(parent), m_nam(nam) {}

    // Cached answer, or nullopt while the page is being fetched (resolved() follows).
    std::optional<NetflixTitle> lookup(qint64 videoId);

Q_SIGNALS:
    void resolved(qint64 videoId);

private:
    QNetworkAccessManager* m_nam;
    QHash<qint64, NetflixTitle> m_cache;
    QHash<qint64, qint64> m_inFlight;   // id -> started (ms); failed ids retry after a minute
};

}  // namespace mrpc
