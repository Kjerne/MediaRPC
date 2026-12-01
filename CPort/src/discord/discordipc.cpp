#include "discordipc.h"

#include "app/log.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QtEndian>

namespace mrpc {

namespace {
enum Op : qint32 { Handshake = 0, Frame = 1, Close = 2, Ping = 3, Pong = 4 };
constexpr qint32 MAX_FRAME = 64 * 1024;
}  // namespace

QString DiscordUser::avatarUrl() const {
    if (!valid()) return {};
    if (!avatar.isEmpty()) {
        const QString ext = avatar.startsWith(QStringLiteral("a_")) ? QStringLiteral("gif") : QStringLiteral("png");
        return QStringLiteral("https://cdn.discordapp.com/avatars/%1/%2.%3?size=64").arg(id, avatar, ext);
    }
    // Default avatar index for the new username system: (id >> 22) % 6.
    const int idx = static_cast<int>((id.toULongLong() >> 22) % 6);
    return QStringLiteral("https://cdn.discordapp.com/embed/avatars/%1.png").arg(idx);
}

DiscordIpc::DiscordIpc(QObject* parent) : QObject(parent) {
    connect(&m_sock, &QLocalSocket::readyRead, this, &DiscordIpc::onReadyRead);
    connect(&m_sock, &QLocalSocket::disconnected, this, &DiscordIpc::onDisconnected);
}

DiscordIpc::~DiscordIpc() { close(); }

bool DiscordIpc::connectTo(const QString& clientId) {
    close();
    for (int i = 0; i < 10; ++i) {
        // On Windows QLocalSocket adds the \\.\pipe\ prefix itself.
        m_sock.connectToServer(QStringLiteral("discord-ipc-%1").arg(i));
        if (m_sock.waitForConnected(100)) {
            mrpcDebug() << "Discord IPC: pipe" << i << "open, handshaking";
            return send(Handshake, {{QStringLiteral("v"), 1}, {QStringLiteral("client_id"), clientId}});
        }
        m_sock.abort();
    }
    return false;
}

void DiscordIpc::close() {
    m_ready = false;
    m_buf.clear();
    if (m_sock.state() != QLocalSocket::UnconnectedState) {
        m_sock.blockSignals(true);
        m_sock.abort();
        m_sock.blockSignals(false);
    }
}

bool DiscordIpc::send(int op, const QJsonObject& body) {
    if (m_sock.state() != QLocalSocket::ConnectedState) return false;
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray frame(8, Qt::Uninitialized);
    qToLittleEndian<qint32>(op, frame.data());
    qToLittleEndian<qint32>(static_cast<qint32>(json.size()), frame.data() + 4);
    frame += json;
    if (m_sock.write(frame) != frame.size()) return false;
    m_sock.flush();
    return true;
}

bool DiscordIpc::setActivity(const QJsonObject& activity) {
    if (!m_ready) return false;
    QJsonObject args{{QStringLiteral("pid"), static_cast<qint64>(QCoreApplication::applicationPid())}};
    if (!activity.isEmpty()) args.insert(QStringLiteral("activity"), activity);
    mrpcDebug() << "Discord SET_ACTIVITY:"
                << (activity.isEmpty() ? QByteArray("(clear)") : QJsonDocument(activity).toJson(QJsonDocument::Compact));
    return send(Frame, {{QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY")},
                        {QStringLiteral("args"), args},
                        {QStringLiteral("nonce"), QString::number(++m_nonce)}});
}

void DiscordIpc::onReadyRead() {
    m_buf += m_sock.readAll();
    while (m_buf.size() >= 8) {
        const qint32 op = qFromLittleEndian<qint32>(m_buf.constData());
        const qint32 len = qFromLittleEndian<qint32>(m_buf.constData() + 4);
        if (len < 0 || len > MAX_FRAME) {
            mrpcLog() << "Discord IPC: bad frame length" << len;
            close();
            Q_EMIT disconnected(QStringLiteral("bad frame"));
            return;
        }
        if (m_buf.size() < 8 + len) return;
        const QByteArray payload = m_buf.mid(8, len);
        m_buf.remove(0, 8 + len);
        const QJsonObject obj = QJsonDocument::fromJson(payload).object();

        switch (op) {
        case Frame: {
            const QString cmd = obj.value(QStringLiteral("cmd")).toString();
            const QString evt = obj.value(QStringLiteral("evt")).toString();
            if (cmd == QStringLiteral("DISPATCH") && evt == QStringLiteral("READY")) {
                m_ready = true;
                const QJsonObject u = obj.value(QStringLiteral("data")).toObject().value(QStringLiteral("user")).toObject();
                m_user.id = u.value(QStringLiteral("id")).toString();
                m_user.username = u.value(QStringLiteral("username")).toString();
                m_user.globalName = u.value(QStringLiteral("global_name")).toString();
                m_user.avatar = u.value(QStringLiteral("avatar")).toString();
                Q_EMIT ready(m_user.username);
            } else if (evt == QStringLiteral("ERROR")) {
                mrpcLog() << "Discord IPC error:"
                          << obj.value(QStringLiteral("data")).toObject().value(QStringLiteral("message")).toString();
            }
            break;
        }
        case Ping:
            send(Pong, obj);
            break;
        case Close: {
            const QString msg = obj.value(QStringLiteral("message")).toString();
            mrpcLog() << "Discord IPC closed by Discord:" << msg;
            close();
            Q_EMIT disconnected(msg);
            return;
        }
        default:
            break;
        }
    }
}

void DiscordIpc::onDisconnected() {
    const bool wasReady = m_ready;
    m_ready = false;
    m_buf.clear();
    if (wasReady) Q_EMIT disconnected(QStringLiteral("pipe closed"));
}

}  // namespace mrpc
