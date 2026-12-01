#pragma once
// Discord local RPC over the named pipe \\.\pipe\discord-ipc-N (what pypresence does).
// Frame = int32 opcode, int32 length (little endian), then UTF-8 JSON.
// Opcodes: 0 handshake, 1 frame, 2 close, 3 ping, 4 pong.

#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>

namespace mrpc {

// The signed-in Discord user, from the READY dispatch.
struct DiscordUser {
    QString id, username, globalName, avatar;   // avatar = hash, may be empty
    bool valid() const { return !id.isEmpty(); }
    QString displayName() const { return globalName.isEmpty() ? username : globalName; }
    // CDN avatar (64 px); Discord's default avatar when the user has none.
    QString avatarUrl() const;
};

class DiscordIpc : public QObject {
    Q_OBJECT
public:
    explicit DiscordIpc(QObject* parent = nullptr);
    // Closes the pipe without emitting disconnected(): during shutdown the receivers
    // (Presence -> App -> NowPlaying) may already be gone.
    ~DiscordIpc() override;

    // Tries discord-ipc-0..9 (blocking, ~100 ms each at most) and sends the
    // handshake. True when a pipe opened; ready() follows when Discord answers.
    bool connectTo(const QString& clientId);
    void close();
    bool isReady() const { return m_ready; }
    const DiscordUser& user() const { return m_user; }

    // SET_ACTIVITY; an empty object clears the activity.
    bool setActivity(const QJsonObject& activity);
    bool clearActivity() { return setActivity({}); }

Q_SIGNALS:
    void ready(const QString& userName);
    void disconnected(const QString& reason);

private:
    bool send(int op, const QJsonObject& body);
    void onReadyRead();
    void onDisconnected();

    QLocalSocket m_sock;
    QByteArray m_buf;
    bool m_ready = false;
    quint64 m_nonce = 0;
    DiscordUser m_user;
};

}  // namespace mrpc
