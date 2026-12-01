#pragma once
// Disney+ play id (the uuid in /play/<id>) -> what it is, from Disney+'s public pages
// (no login): https://www.disneyplus.com/en-us/play/<id> redirects to the movie or
// show page. Its schema.org JSON-LD gives type, name, year; a show page also lists
// every episode as {"_id":"<play id>","title":"S1:E2 Not a Tiger Yet"}.

#include "storetitle.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

// Pure parser, separated for tests: page HTML + the play id we asked for.
StoreTitle parseDisneyTitlePage(const QString& html, const QString& playId);

class DisneyTitles : public QObject {
    Q_OBJECT
public:
    explicit DisneyTitles(QNetworkAccessManager* nam, QObject* parent = nullptr) : QObject(parent), m_nam(nam) {}

    // appLocale: the app's own path locale ("da-dk"), tried after en-us and en-gb:
    // a title missing from a region's catalogue gets an empty page there.
    std::optional<StoreTitle> lookup(const QString& playId, const QString& appLocale = {});

Q_SIGNALS:
    void resolved(const QString& playId);

private:
    void fetch(const QString& playId, QStringList locales);

    QNetworkAccessManager* m_nam;
    QHash<QString, StoreTitle> m_cache;
    QHash<QString, qint64> m_inFlight;
};

}  // namespace mrpc
