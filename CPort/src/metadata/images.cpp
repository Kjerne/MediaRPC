// Image re-hosting: square poster padding, Zipline / ImgBB upload and the on-disk
// dedupe cache image_cache.json (port of images.py).
#include "metadata.h"
#include "metadata_p.h"

#include "app/config.h"
#include "app/log.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QHttpMultiPart>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QSaveFile>

namespace mrpc {

namespace {

QString ziplineUrl() {
    QString u = cfg().str(QStringLiteral("ZIPLINE_URL")).trimmed();
    while (u.endsWith(QLatin1Char('/'))) u.chop(1);
    return u;
}
QByteArray ziplineToken() { return cfg().str(QStringLiteral("ZIPLINE_TOKEN")).toUtf8(); }
QString ziplineFolderName() { return cfg().str(QStringLiteral("ZIPLINE_FOLDER"), QStringLiteral("MediaRPC")); }
bool ziplineEnabled() { return !ziplineUrl().isEmpty() && !ziplineToken().isEmpty(); }
QString imgbbKey() { return cfg().str(QStringLiteral("IMGBB_KEY")); }

// One pass of a horizontal or vertical box blur over 0xAARRGGBB pixels.
// Three passes approximate PIL's GaussianBlur.
void boxBlurPass(QImage& img, int radius, bool horizontal) {
    const int w = img.width(), h = img.height();
    const int lines = horizontal ? h : w;
    const int len = horizontal ? w : h;
    const qsizetype lineStride = img.bytesPerLine() / 4;
    auto* base = reinterpret_cast<QRgb*>(img.bits());
    std::vector<QRgb> buf(static_cast<size_t>(len));
    const int win = 2 * radius + 1;
    for (int l = 0; l < lines; ++l) {
        QRgb* first = horizontal ? base + l * lineStride : base + l;
        const qsizetype step = horizontal ? 1 : lineStride;
        auto px = [&](int i) { return first[std::clamp(i, 0, len - 1) * step]; };
        for (int i = 0; i < len; ++i) buf[static_cast<size_t>(i)] = px(i);
        auto at = [&](int i) { return buf[static_cast<size_t>(std::clamp(i, 0, len - 1))]; };
        int sr = 0, sg = 0, sb = 0;
        for (int i = -radius; i <= radius; ++i) {
            const QRgb p = at(i);
            sr += qRed(p);
            sg += qGreen(p);
            sb += qBlue(p);
        }
        for (int i = 0; i < len; ++i) {
            first[i * step] = qRgb(sr / win, sg / win, sb / win);
            const QRgb out = at(i - radius), in = at(i + radius + 1);
            sr += qRed(in) - qRed(out);
            sg += qGreen(in) - qGreen(out);
            sb += qBlue(in) - qBlue(out);
        }
    }
}

}  // namespace

QByteArray squarePosterJpeg(const QByteArray& raw) {
    constexpr int S = 512;
    QImage src = QImage::fromData(raw);
    if (src.isNull()) return {};
    src = src.convertToFormat(QImage::Format_RGB32);

    // Background: cover-fit to 512x512, blur (sigma ~18), darken 35% toward (18,18,20).
    QImage bg = src.scaled(S, S, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    bg = bg.copy((bg.width() - S) / 2, (bg.height() - S) / 2, S, S).convertToFormat(QImage::Format_RGB32);
    for (int pass = 0; pass < 3; ++pass) {
        boxBlurPass(bg, 17, true);
        boxBlurPass(bg, 17, false);
    }
    {
        QPainter p(&bg);
        p.setOpacity(0.35);
        p.fillRect(bg.rect(), QColor(18, 18, 20));
        p.setOpacity(1.0);
        // Poster: contain within 360x500, centered.
        const QImage poster = src.scaled(360, 500, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.drawImage((S - poster.width()) / 2, (S - poster.height()) / 2, poster);
    }

    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    if (!bg.save(&buffer, "JPEG", 92)) return {};
    return out;
}

// --- image_cache.json ----------------------------------------------------------

QString MetadataPrivate::imgCacheKey(const QString& url, bool square) {
    // Drop the query (tokens / versions) so the same image dedupes.
    const QUrl u(url);
    const QString base = u.isValid() && !u.scheme().isEmpty()
                             ? u.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment | QUrl::RemoveUserInfo).toString()
                             : url;
    return (square ? QStringLiteral("sq:") : QStringLiteral("raw:")) + base;
}

QString MetadataPrivate::imgCachePath() const {
    return QDir(cfg().settingsDir()).filePath(QStringLiteral("image_cache.json"));
}

void MetadataPrivate::imgCacheLoad() {
    if (imgCacheLoaded) return;
    imgCacheLoaded = true;
    QFile f(imgCachePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    // Python format: {"sq:<url>": ["<hosted url>", <unix time float>], ...}
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const double now = nowSecs();
    const int ttl = mdcfg::imgCacheTtl();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() < 2) continue;
        const QString hosted = a.at(0).toString();
        const double ts = a.at(1).toDouble();
        if (!hosted.isEmpty() && now - ts < ttl) imgCache.insert(it.key(), ImgEntry{hosted, ts});
    }
}

void MetadataPrivate::imgCacheSave(bool force) {
    // Throttled: a first-watch burst adds many posters back to back. A skipped
    // write is flushed by a timer instead of waiting for the next upload.
    const double now = nowSecs();
    const int interval = mdcfg::imgCacheSaveInterval();
    if (!force && now - imgCacheLastSave < interval) {
        if (!imgSaveTimer) {
            imgSaveTimer = new QTimer(q);
            imgSaveTimer->setSingleShot(true);
            QObject::connect(imgSaveTimer, &QTimer::timeout, q, [this] { imgCacheSave(true); });
        }
        if (!imgSaveTimer->isActive())
            imgSaveTimer->start(static_cast<int>((interval - (now - imgCacheLastSave)) * 1000) + 50);
        return;
    }
    if (imgSaveTimer) imgSaveTimer->stop();

    QJsonObject o;
    for (auto it = imgCache.cbegin(); it != imgCache.cend(); ++it)
        o.insert(it.key(), QJsonArray{it->hosted, it->ts});
    QDir().mkpath(cfg().settingsDir());
    QSaveFile f(imgCachePath());
    if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) >= 0 && f.commit())
        imgCacheLastSave = now;
    else
        mrpcLog() << QStringLiteral("Image cache save failed: %1").arg(f.errorString());
}

// --- upload_image --------------------------------------------------------------

std::optional<QString> Metadata::hostedImage(const QString& url, const QHash<QByteArray, QByteArray>& headers,
                                             bool square) {
    if (url.isEmpty() || !uploadEnabled()) return QString();
    d->imgCacheLoad();
    const QString key = MetadataPrivate::imgCacheKey(url, square);
    if (auto it = d->imgCache.constFind(key); it != d->imgCache.cend() && nowSecs() - it->ts < mdcfg::imgCacheTtl())
        return it->hosted;
    // Python retried a failed upload every tick; back off for POSTER_NULL_TTL instead.
    if (auto it = d->imgFailed.constFind(key); it != d->imgFailed.cend()) {
        if (nowSecs() - *it < mdcfg::posterNullTtl()) return QString();
        d->imgFailed.erase(it);
    }
    if (!d->imgInflight.contains(key)) d->startUpload(key, url, headers, square);
    return std::nullopt;
}

void MetadataPrivate::startUpload(const QString& key, const QString& url, const QHash<QByteArray, QByteArray>& headers,
                                  bool square) {
    imgInflight.insert(key);
    auto fail = [this, key] {
        imgFailed.insert(key, nowSecs());
        imgInflight.remove(key);
        notify();
    };
    get(QUrl(url), 8000,
        [this, key, square, fail](int status, const QByteArray& body) {
            if (status != 200) {
                mrpcLog() << QStringLiteral("Poster download HTTP %1").arg(status);
                fail();
                return;
            }
            QByteArray raw = body;
            if (square) {
                raw = squarePosterJpeg(body);
                if (raw.isEmpty()) {
                    mrpcLog() << QStringLiteral("Poster download was not a readable image");
                    fail();
                    return;
                }
            }
            uploadBytes(raw, [this, key, fail](const QString& hosted) {
                if (hosted.isEmpty()) {
                    fail();
                    return;
                }
                imgCache.insert(key, ImgEntry{hosted, nowSecs()});
                imgCacheSave();
                imgInflight.remove(key);
                notify();
            });
        },
        headers);
}

void MetadataPrivate::uploadBytes(const QByteArray& jpeg, std::function<void(QString)> done) {
    // Prefer Zipline, fall back to ImgBB.
    auto imgbb = [this, jpeg, done](const QString& hosted) {
        if (!hosted.isEmpty() || imgbbKey().isEmpty()) {
            done(hosted);
            return;
        }
        imgbbUpload(jpeg, done);
    };
    if (ziplineEnabled())
        ziplineUpload(jpeg, imgbb);
    else
        imgbb(QString());
}

namespace {

QHttpPart filePart(const char* field, const QByteArray& jpeg) {
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("image/jpeg"));
    part.setHeader(QNetworkRequest::ContentDispositionHeader,
                   QByteArrayLiteral("form-data; name=\"") + field + QByteArrayLiteral("\"; filename=\"poster.jpg\""));
    part.setBody(jpeg);
    return part;
}

}  // namespace

void MetadataPrivate::ziplineFolder(std::function<void()> then) {
    if (!ziplineFolderId.isEmpty() || ziplineFolderName().isEmpty()) {
        then();
        return;
    }
    ziplineFolderWaiters.push_back(std::move(then));
    if (ziplineFolderResolving) return;
    ziplineFolderResolving = true;

    auto finished = [this] {
        ziplineFolderResolving = false;
        auto waiters = std::move(ziplineFolderWaiters);
        ziplineFolderWaiters.clear();
        for (auto& w : waiters) w();
    };
    const QHash<QByteArray, QByteArray> auth{{QByteArrayLiteral("Authorization"), ziplineToken()}};
    get(QUrl(ziplineUrl() + QStringLiteral("/api/user/folders")), 15000,
        [this, finished](int status, const QByteArray& body) {
            const QString name = ziplineFolderName();
            if (status == 200) {
                for (const QJsonValue v : QJsonDocument::fromJson(body).array()) {
                    const QJsonObject f = v.toObject();
                    const QJsonValue parent = f.value(QStringLiteral("parentId"));
                    if (f.value(QStringLiteral("name")).toString() == name &&
                        (parent.isNull() || parent.isUndefined() || parent.toString().isEmpty())) {
                        ziplineFolderId = f.value(QStringLiteral("id")).toVariant().toString();
                        finished();
                        return;
                    }
                }
            }
            // Not found: create it.
            QNetworkRequest req(QUrl(ziplineUrl() + QStringLiteral("/api/user/folders")));
            req.setTransferTimeout(15000);
            req.setRawHeader("Authorization", ziplineToken());
            req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
            const QByteArray payload = QJsonDocument(QJsonObject{{QStringLiteral("name"), name}}).toJson(QJsonDocument::Compact);
            finish(q->m_nam->post(req, payload), [this, name, finished](int cStatus, const QByteArray& cBody) {
                if (cStatus == 200 || cStatus == 201) {
                    ziplineFolderId = QJsonDocument::fromJson(cBody).object().value(QStringLiteral("id")).toVariant().toString();
                    mrpcLog() << QStringLiteral("Zipline: created folder '%1'").arg(name);
                } else {
                    mrpcLog() << QStringLiteral("Zipline folder resolve failed (HTTP %1)").arg(cStatus);
                }
                finished();
            });
        },
        auth);
}

void MetadataPrivate::ziplineUpload(const QByteArray& jpeg, std::function<void(QString)> done) {
    ziplineFolder([this, jpeg, done] {
        // Zipline v4 expiry: header x-zipline-deletes-at = "date=<ISO8601 UTC>".
        const QString deletes = QDateTime::currentDateTimeUtc()
                                    .addSecs(mdcfg::uploadExpiry())
                                    .toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss'.000Z'"));
        QNetworkRequest req(QUrl(ziplineUrl() + QStringLiteral("/api/upload")));
        req.setTransferTimeout(20000);
        req.setRawHeader("Authorization", ziplineToken());
        req.setRawHeader("x-zipline-deletes-at", QByteArrayLiteral("date=") + deletes.toLatin1());
        if (!ziplineFolderId.isEmpty()) req.setRawHeader("X-Zipline-Folder", ziplineFolderId.toUtf8());

        auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        multi->append(filePart("file", jpeg));
        QNetworkReply* reply = q->m_nam->post(req, multi);
        multi->setParent(reply);
        finish(reply, [done](int status, const QByteArray& body) {
            QString url;
            if (status == 200 || status == 201) {
                const QJsonValue f0 = QJsonDocument::fromJson(body).object().value(QStringLiteral("files")).toArray().at(0);
                url = f0.isObject() ? f0.toObject().value(QStringLiteral("url")).toString() : f0.toString();
            } else {
                mrpcLog() << QStringLiteral("Zipline upload HTTP %1").arg(status);
            }
            done(url);
        });
    });
}

void MetadataPrivate::imgbbUpload(const QByteArray& jpeg, std::function<void(QString)> done) {
    QUrl url(QStringLiteral("https://api.imgbb.com/1/upload"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("key"), imgbbKey());
    query.addQueryItem(QStringLiteral("expiration"), QString::number(mdcfg::uploadExpiry()));
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setTransferTimeout(15000);

    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    multi->append(filePart("image", jpeg));
    QNetworkReply* reply = q->m_nam->post(req, multi);
    multi->setParent(reply);
    finish(reply, [done](int status, const QByteArray& body) {
        QString hosted;
        if (status == 200)
            hosted = QJsonDocument::fromJson(body).object().value(QStringLiteral("data")).toObject().value(QStringLiteral("url")).toString();
        else
            mrpcLog() << QStringLiteral("ImgBB upload HTTP %1").arg(status);
        done(hosted);
    });
}

}  // namespace mrpc
