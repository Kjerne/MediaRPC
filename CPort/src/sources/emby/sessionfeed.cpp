#include "sessionfeed.h"

#include "app/config.h"
#include "app/log.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace mrpc {

PollingSessionFeed::PollingSessionFeed(QNetworkAccessManager* nam, QString server, QString token, QObject* parent)
    : SessionFeed(parent), m_nam(nam), m_server(std::move(server)), m_token(std::move(token)) {
    m_timer.setSingleShot(true);
    m_timeoutMs = std::max(1, cfg().integer(QStringLiteral("RECONCILE_TIMEOUT"), 4)) * 1000;
    connect(&m_timer, &QTimer::timeout, this, &PollingSessionFeed::poll);
}

void PollingSessionFeed::start() {
    if (m_running) return;
    m_running = true;
    mrpcLog() << "Emby session feed: polling /Sessions every" << m_pollMs / 1000 << "s";
    poll();
}

void PollingSessionFeed::stop() {
    if (!m_running) return;
    m_running = false;
    m_timer.stop();
    if (m_inflight) m_inflight->abort();
    if (m_connected) mrpcLog() << "Emby session feed stopped";
    m_connected = false;
}

void PollingSessionFeed::poll() {
    if (!m_running || m_inflight) return;
    QNetworkRequest req(QUrl(m_server + QStringLiteral("/Sessions")));
    req.setRawHeader("X-Emby-Token", m_token.toUtf8());
    req.setTransferTimeout(m_timeoutMs);
    m_inflight = m_nam->get(req);
    connect(m_inflight, &QNetworkReply::finished, this, [this, reply = m_inflight] {
        reply->deleteLater();
        if (reply == m_inflight) m_inflight = nullptr;
        if (!m_running) return;

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const bool ok = reply->error() == QNetworkReply::NoError && status == 200 && doc.isArray();
        if (ok) {
            if (!m_connected) mrpcLog() << "Emby session feed connected";
            m_connected = true;
            m_failLogged = false;
            m_sessions = doc.array();
            m_lastMessageMs = QDateTime::currentMSecsSinceEpoch();
            Q_EMIT updated();
            m_timer.start(m_pollMs);
        } else {
            // Same cadence as the Python WebSocket reconnect: back off 10 s.
            if (!m_failLogged)
                mrpcLog() << "Emby session feed error:" << (status ? QStringLiteral("HTTP %1").arg(status) : reply->errorString())
                          << "- retrying in" << m_retryMs / 1000 << "s";
            m_connected = false;
            m_failLogged = true;   // log once per outage, not every retry
            m_timer.start(m_retryMs);
        }
    });
}

}  // namespace mrpc

#ifdef MRPC_HAVE_WEBSOCKETS
#include <QJsonObject>
#include <QUrlQuery>
#include <QWebSocket>

namespace mrpc {

namespace {
constexpr int RECONNECT_MS = 10000;     // ws_loop: "reconnecting in 10s"
constexpr int PING_MS = 30000;          // run_forever(ping_interval=30, ping_timeout=10)
constexpr int PONG_TIMEOUT_MS = 10000;
}  // namespace

WebSocketSessionFeed::WebSocketSessionFeed(const QString& server, const QString& token, QObject* parent)
    : SessionFeed(parent) {
    QString base = server;
    if (base.startsWith(QStringLiteral("https://"))) base.replace(0, 8, QStringLiteral("wss://"));
    else if (base.startsWith(QStringLiteral("http://"))) base.replace(0, 7, QStringLiteral("ws://"));
    m_url = QUrl(base + QStringLiteral("/embywebsocket"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("api_key"), token);
    q.addQueryItem(QStringLiteral("deviceId"), QStringLiteral("mediarpc-discord-presence"));
    m_url.setQuery(q);

    m_reconnect.setSingleShot(true);
    m_pongTimeout.setSingleShot(true);
    m_ping.setInterval(PING_MS);
    connect(&m_reconnect, &QTimer::timeout, this, &WebSocketSessionFeed::open);
    connect(&m_ping, &QTimer::timeout, this, [this] {
        if (!m_ws || !m_connected) return;
        m_ws->ping();
        m_pongTimeout.start(PONG_TIMEOUT_MS);
    });
    connect(&m_pongTimeout, &QTimer::timeout, this, [this] {
        mrpcLog() << "WebSocket ping timeout - dropping connection";
        if (m_ws) m_ws->abort();
    });
}

WebSocketSessionFeed::~WebSocketSessionFeed() {
    m_running = false;
    if (m_ws) {
        m_ws->disconnect(this);
        m_ws->abort();
    }
}

void WebSocketSessionFeed::start() {
    if (m_running) return;
    m_running = true;
    open();
}

void WebSocketSessionFeed::stop() {
    if (!m_running) return;
    m_running = false;
    m_reconnect.stop();
    m_ping.stop();
    m_pongTimeout.stop();
    if (m_ws) {
        mrpcLog() << "Closing Emby WebSocket";
        m_ws->close();
    }
    m_connected = false;
}

void WebSocketSessionFeed::open() {
    if (!m_running) return;
    if (m_ws) {
        m_ws->disconnect(this);
        m_ws->abort();
        m_ws->deleteLater();
    }
    m_ws = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_ws, &QWebSocket::connected, this, &WebSocketSessionFeed::onConnected);
    connect(m_ws, &QWebSocket::disconnected, this, &WebSocketSessionFeed::onDisconnected);
    connect(m_ws, &QWebSocket::textMessageReceived, this, &WebSocketSessionFeed::onMessage);
    connect(m_ws, &QWebSocket::pong, this, [this] { m_pongTimeout.stop(); });
    connect(m_ws, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_ws) mrpcLog() << "WebSocket error:" << m_ws->errorString();
    });
    mrpcLog() << "WebSocket connecting to Emby...";
    m_ws->open(m_url);
}

void WebSocketSessionFeed::onConnected() {
    m_connected = true;
    m_gotSessions = false;
    m_lastMessageMs = QDateTime::currentMSecsSinceEpoch();
    mrpcLog() << "WebSocket connected - subscribing to session updates";
    // Ask Emby to push session state every 1 s.
    m_ws->sendTextMessage(QStringLiteral(R"({"MessageType":"SessionsStart","Data":"0,1000"})"));
    m_ping.start();
}

void WebSocketSessionFeed::onDisconnected() {
    const bool was = m_connected;
    m_connected = false;
    m_ping.stop();
    m_pongTimeout.stop();
    if (was && m_ws) mrpcLog() << "WebSocket closed (code=" << static_cast<int>(m_ws->closeCode()) << ")";
    if (m_running) {
        mrpcLog() << "WebSocket reconnecting in" << RECONNECT_MS / 1000 << "s...";
        m_reconnect.start(RECONNECT_MS);
    }
}

void WebSocketSessionFeed::onMessage(const QString& message) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) {
        mrpcLog() << "WebSocket message error:" << err.errorString();
        return;
    }
    const QJsonObject o = doc.object();
    const QString type = o.value(QStringLiteral("MessageType")).toString();
    if (type != QStringLiteral("Sessions")) {
        mrpcDebug() << "WebSocket message:" << type;
        return;
    }
    m_sessions = o.value(QStringLiteral("Data")).toArray();
    if (!m_gotSessions) mrpcLog() << "WebSocket: receiving session updates (" << m_sessions.size() << "sessions )";
    m_gotSessions = true;
    m_lastMessageMs = QDateTime::currentMSecsSinceEpoch();
    Q_EMIT updated();
}

}  // namespace mrpc
#endif
