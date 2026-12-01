#pragma once
// The extension bridge: a tiny HTTP/1.1 server on 127.0.0.1:BRIDGE_PORT
// (source_browser.py's NetflixRpcHandler). POST /bridge stores the latest
// playback report, GET / /bridge /status returns it as JSON.
//
// Only extension origins (moz-extension://, chrome-extension://) or no Origin at
// all (curl) are accepted, so a web page can't inject presence or read status.

#include "mediaactivity.h"

#include <QHash>
#include <QObject>
#include <QTcpServer>
#include <functional>
#include <optional>

class QTcpSocket;

namespace mrpc {

class BridgeServer : public QObject {
    Q_OBJECT
public:
    explicit BridgeServer(QObject* parent = nullptr);
    bool listen(const QString& host, quint16 port);

    std::optional<MediaActivity> latest() const { return m_latest; }
    // Last request from a browser extension (moz-/chrome-extension origin), ms epoch; 0 = never.
    qint64 lastExtensionMs() const { return m_lastExtensionMs; }
    // Builds the /status "activity" field (the source applies timeout + toggles).
    std::function<std::optional<MediaActivity>()> statusActivity;
    bool bridgeEnabled = true;
    // Extra top-level /status fields (app, discord, shown); merged into the reply.
    std::function<QJsonObject()> statusExtra;

    // Whitelist + coerce a raw payload (public for tests).
    static std::optional<MediaActivity> sanitize(const QByteArray& body);

Q_SIGNALS:
    void received();

private:
    void onNewConnection();
    void onReadyRead(QTcpSocket* sock);
    void reply(QTcpSocket* sock, int status, const QByteArray& body = {}, const QByteArray& type = {});

    QTcpServer m_server;
    QHash<QTcpSocket*, QByteArray> m_buffers;
    std::optional<MediaActivity> m_latest;
    qint64 m_lastExtensionMs = 0;
};

}  // namespace mrpc
