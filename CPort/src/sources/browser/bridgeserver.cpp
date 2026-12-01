#include "bridgeserver.h"

#include "app/log.h"

#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpSocket>
#include <cmath>

namespace mrpc {

namespace {
constexpr qsizetype MAX_HEADER = 16 * 1024;
constexpr qsizetype MAX_BODY = 64 * 1024;      // real payloads are a few hundred bytes
constexpr int STR_MAX = 200;
constexpr double MAX_SECONDS = 7 * 86400.0;

bool truthy(const QJsonValue& v) {
    switch (v.type()) {
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    default: return false;
    }
}

QString asString(const QJsonValue& v) {
    if (v.isString()) return v.toString().left(STR_MAX);
    if (v.isDouble()) return QString::number(v.toDouble()).left(STR_MAX);
    if (v.isBool()) return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    return {};
}

double asSeconds(const QJsonValue& v) {
    double d = 0;
    if (v.isDouble()) d = v.toDouble();
    else if (v.isString()) d = v.toString().toDouble();
    else if (v.isBool()) d = v.toBool() ? 1 : 0;
    // Reject NaN/inf/negative; cap at 7 days to keep timestamps sane.
    return (std::isfinite(d) && d >= 0 && d <= MAX_SECONDS) ? d : 0.0;
}

QByteArray statusText(int status) {
    switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    default: return "Error";
    }
}
}  // namespace

BridgeServer::BridgeServer(QObject* parent) : QObject(parent) {
    connect(&m_server, &QTcpServer::newConnection, this, &BridgeServer::onNewConnection);
}

bool BridgeServer::listen(const QString& host, quint16 port) {
    QHostAddress addr(host);
    if (addr.isNull()) addr = QHostAddress::LocalHost;
    if (!m_server.listen(addr, port)) {
        mrpcLog() << "Browser bridge error:" << m_server.errorString();
        return false;
    }
    mrpcLog() << QStringLiteral("Browser bridge listening on http://%1:%2/bridge").arg(addr.toString()).arg(port);
    return true;
}

std::optional<MediaActivity> BridgeServer::sanitize(const QByteArray& body) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    const QJsonObject o = doc.object();
    MediaActivity a;
    a.service = asString(o.value(QStringLiteral("service")));
    a.mode = asString(o.value(QStringLiteral("mode")));
    a.title = asString(o.value(QStringLiteral("title")));
    a.subtitle = asString(o.value(QStringLiteral("subtitle")));
    a.active = truthy(o.value(QStringLiteral("active")));
    a.paused = truthy(o.value(QStringLiteral("paused")));
    a.live = truthy(o.value(QStringLiteral("live")));
    a.backgroundHeartbeat = truthy(o.value(QStringLiteral("backgroundHeartbeat")));
    a.position = asSeconds(o.value(QStringLiteral("position")));
    a.duration = asSeconds(o.value(QStringLiteral("duration")));
    // Optional release year (newer extension builds may send it).
    const int y = static_cast<int>(asSeconds(o.value(QStringLiteral("year"))));
    a.year = (y >= 1870 && y <= 2100) ? y : 0;
    return a;
}

void BridgeServer::onNewConnection() {
    while (QTcpSocket* sock = m_server.nextPendingConnection()) {
        m_buffers.insert(sock, {});
        connect(sock, &QTcpSocket::readyRead, this, [this, sock] { onReadyRead(sock); });
        connect(sock, &QTcpSocket::disconnected, this, [this, sock] {
            m_buffers.remove(sock);
            sock->deleteLater();
        });
    }
}

void BridgeServer::reply(QTcpSocket* sock, int status, const QByteArray& body, const QByteArray& type) {
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + ' ' + statusText(status) + "\r\n";
    if (!type.isEmpty()) out += "Content-Type: " + type + "\r\n";
    out += "Content-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    sock->write(out);
    m_buffers.remove(sock);
    sock->disconnectFromHost();
}

void BridgeServer::onReadyRead(QTcpSocket* sock) {
    if (!m_buffers.contains(sock)) return;   // already answered
    QByteArray& buf = m_buffers[sock];
    buf += sock->readAll();

    const qsizetype headerEnd = buf.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (buf.size() > MAX_HEADER) reply(sock, 413, "too large");
        return;
    }

    const QList<QByteArray> lines = buf.left(headerEnd).split('\n');
    const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
    const QByteArray method = requestLine.value(0);
    QByteArray path = requestLine.value(1);
    if (const qsizetype q = path.indexOf('?'); q >= 0) path.truncate(q);

    QHash<QByteArray, QByteArray> headers;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const qsizetype colon = lines[i].indexOf(':');
        if (colon > 0) headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
    }

    // Origin gate: extensions and non-browser clients only.
    const QByteArray origin = headers.value("origin");
    if (!origin.isEmpty() && !origin.startsWith("moz-extension://") && !origin.startsWith("chrome-extension://")) {
        mrpcDebug() << "Bridge: rejected request from origin" << origin;
        reply(sock, 403, "forbidden");
        return;
    }
    // An extension is talking to us. Firefox omits Origin on requests from an extension
    // that has host permission for the bridge, so also accept a browser User-Agent with
    // no Origin (web pages always send one and were rejected above; curl has no Mozilla UA).
    const QByteArray ua = headers.value("user-agent");
    if (!origin.isEmpty() || ua.contains("Mozilla/")) m_lastExtensionMs = QDateTime::currentMSecsSinceEpoch();

    if (method == "GET") {
        if (path != "/" && path != "/bridge" && path != "/status") {
            reply(sock, 404, "not found");
            return;
        }
        const auto act = statusActivity ? statusActivity() : std::nullopt;
        QJsonObject status{{QStringLiteral("ok"), true},
                                 {QStringLiteral("bridgeEnabled"), bridgeEnabled},
                                 {QStringLiteral("hasActivity"), act.has_value()},
                                 {QStringLiteral("activity"), act ? QJsonValue(act->toJson()) : QJsonValue()}};
        if (statusExtra) {
            const QJsonObject extra = statusExtra();
            for (auto it = extra.begin(); it != extra.end(); ++it) status.insert(it.key(), it.value());
        }
        reply(sock, 200, QJsonDocument(status).toJson(QJsonDocument::Indented), "application/json; charset=utf-8");
        return;
    }
    if (method != "POST") {
        reply(sock, 405, "method not allowed");
        return;
    }
    if (path != "/bridge") {
        reply(sock, 404, "not found");
        return;
    }

    bool ok = false;
    const qsizetype length = headers.value("content-length", "0").toLongLong(&ok);
    if (!ok || length < 0 || length > MAX_BODY) {
        reply(sock, 413, "too large");
        return;
    }
    if (buf.size() < headerEnd + 4 + length) return;   // wait for the rest of the body

    const auto payload = sanitize(buf.mid(headerEnd + 4, length));
    if (!payload) {
        reply(sock, 400, "bad json");
        return;
    }
    if (payload->active) {
        MediaActivity a = *payload;
        a.receivedAtMs = QDateTime::currentMSecsSinceEpoch();
        m_latest = a;
    } else {
        m_latest.reset();
    }
    reply(sock, 204);
    Q_EMIT received();
}

}  // namespace mrpc
