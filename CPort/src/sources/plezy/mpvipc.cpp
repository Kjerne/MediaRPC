#include "mpvipc.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace mrpc {

MpvIpc::MpvIpc(QObject* parent) : QObject(parent) {
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(2000);   // whole poll, not per property (same as Python)
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        // Partial answers are fine: what did not arrive is null, like Python's val=None.
        // A dead connect attempt is a missing pipe.
        finish(m_sock.state() == QLocalSocket::ConnectedState);
    });
    connect(&m_sock, &QLocalSocket::connected, this, [this] {
        if (m_busy) sendRequests();
    });
    connect(&m_sock, &QLocalSocket::readyRead, this, &MpvIpc::onReadyRead);
    connect(&m_sock, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        if (m_busy) finish(false);
    });
    connect(&m_sock, &QLocalSocket::disconnected, this, [this] {
        m_buf.clear();
        if (m_busy) finish(false);   // mpv exited mid-poll
    });
}

void MpvIpc::setPipe(const QString& pipe) {
    // QLocalSocket wants the bare pipe name on Windows; it adds \\.\pipe\ itself.
    QString name = pipe;
    for (const QString& prefix : {QStringLiteral("\\\\.\\pipe\\"), QStringLiteral("//./pipe/")}) {
        if (name.startsWith(prefix, Qt::CaseInsensitive)) {
            name = name.mid(prefix.size());
            break;
        }
    }
    m_name = name;
}

void MpvIpc::poll(const QStringList& props) {
    if (m_busy) return;
    m_busy = true;
    m_props = props;
    m_pending.clear();
    m_out = {};
    m_deadline.start();
    if (m_sock.state() == QLocalSocket::ConnectedState) {
        sendRequests();
        return;
    }
    if (m_sock.state() != QLocalSocket::UnconnectedState) m_sock.abort();
    // May report ServerNotFound synchronously; finish() copes with that.
    m_sock.connectToServer(m_name, QIODevice::ReadWrite);
}

void MpvIpc::sendRequests() {
    QByteArray out;
    for (const QString& p : std::as_const(m_props)) {
        const qint64 id = m_nextId++;
        m_pending.insert(id, p);
        const QJsonObject cmd{{QStringLiteral("command"), QJsonArray{QStringLiteral("get_property"), p}},
                              {QStringLiteral("request_id"), id}};
        out += QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n';
    }
    if (m_sock.write(out) < 0) {
        finish(false);
        return;
    }
    m_sock.flush();
}

void MpvIpc::onReadyRead() {
    m_buf += m_sock.readAll();
    qsizetype nl;
    while ((nl = m_buf.indexOf('\n')) >= 0) {
        const QByteArray line = m_buf.left(nl);
        m_buf.remove(0, nl + 1);
        if (!m_busy) continue;   // late reply to a timed-out poll, or an mpv event
        const QJsonObject m = QJsonDocument::fromJson(line).object();
        if (!m.contains(QStringLiteral("request_id"))) continue;   // events
        const qint64 id = m.value(QStringLiteral("request_id")).toInteger(-1);
        const auto it = m_pending.find(id);
        if (it == m_pending.end()) continue;
        const bool ok = m.value(QStringLiteral("error")).toString() == QStringLiteral("success");
        m_out.insert(*it, ok ? m.value(QStringLiteral("data")) : QJsonValue());
        m_pending.erase(it);
        if (m_pending.isEmpty()) {
            finish(true);
            return;
        }
    }
}

void MpvIpc::finish(bool ok) {
    if (!m_busy) return;
    m_busy = false;
    m_deadline.stop();
    m_pending.clear();
    const QJsonObject out = ok ? m_out : QJsonObject{};
    m_out = {};
    Q_EMIT finished(ok, out);
}

void MpvIpc::close() {
    m_busy = false;
    m_deadline.stop();
    m_sock.abort();
}

}  // namespace mrpc
