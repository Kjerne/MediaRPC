#pragma once
// Live feed of Emby /Sessions (the Python WebSocket in source_emby.ws_loop).
//
// WebSocketSessionFeed subscribes to the Emby WebSocket ("SessionsStart" 0,1000)
// and EmbyClient confirms it with HTTP now and then (needsReconcile()). It needs
// the Qt WebSockets module (MRPC_HAVE_WEBSOCKETS, set by CMake when found);
// without it PollingSessionFeed GETs /Sessions every 2 s instead.

#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QWebSocket;

namespace mrpc {

class SessionFeed : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    virtual void start() = 0;
    virtual void stop() = 0;
    virtual bool running() const = 0;
    virtual bool connected() const = 0;
    // A push feed (WebSocket) can miss transitions, so EmbyClient confirms it with
    // HTTP every HTTP_RECONCILE_INTERVAL. A feed that already is HTTP does not need that.
    virtual bool needsReconcile() const = 0;

    QJsonArray sessions() const { return m_sessions; }
    qint64 lastMessageMs() const { return m_lastMessageMs; }

Q_SIGNALS:
    void updated();   // new sessions arrived

protected:
    QJsonArray m_sessions;
    qint64 m_lastMessageMs = 0;
};

class PollingSessionFeed : public SessionFeed {
    Q_OBJECT
public:
    PollingSessionFeed(QNetworkAccessManager* nam, QString server, QString token, QObject* parent = nullptr);

    void start() override;
    void stop() override;
    bool running() const override { return m_running; }
    bool connected() const override { return m_connected; }
    bool needsReconcile() const override { return false; }

private:
    void poll();

    QNetworkAccessManager* m_nam;
    QString m_server, m_token;
    QTimer m_timer;
    QNetworkReply* m_inflight = nullptr;
    bool m_running = false;
    bool m_connected = false;
    bool m_failLogged = false;
    int m_pollMs = 2000;
    int m_retryMs = 10000;
    int m_timeoutMs = 4000;
};

#ifdef MRPC_HAVE_WEBSOCKETS
class WebSocketSessionFeed : public SessionFeed {
    Q_OBJECT
public:
    WebSocketSessionFeed(const QString& server, const QString& token, QObject* parent = nullptr);
    ~WebSocketSessionFeed() override;

    void start() override;
    void stop() override;
    bool running() const override { return m_running; }
    bool connected() const override { return m_connected; }
    bool needsReconcile() const override { return true; }

private:
    void open();
    void onConnected();
    void onDisconnected();
    void onMessage(const QString& message);

    QUrl m_url;
    QWebSocket* m_ws = nullptr;
    QTimer m_reconnect, m_ping, m_pongTimeout;
    bool m_running = false;
    bool m_connected = false;
    bool m_gotSessions = false;
};
#endif

}  // namespace mrpc
