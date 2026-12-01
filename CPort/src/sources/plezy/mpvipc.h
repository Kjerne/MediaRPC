#pragma once
// mpv JSON IPC over Plezy's named pipe (\\.\pipe\plezympv by default).
//
// Python opened the pipe per poll and blocked on kernel32 ReadFile (gated by
// PeekNamedPipe). Here one QLocalSocket stays connected; poll() sends one
// get_property per property with a fresh request_id and finished() fires when
// every reply is in or after a 2 s deadline (missing replies count as null).
// ok=false means the pipe is not there (Plezy not playing) or broke mid-poll.

#include <QJsonObject>
#include <QLocalSocket>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace mrpc {

class MpvIpc : public QObject {
    Q_OBJECT
public:
    explicit MpvIpc(QObject* parent = nullptr);

    void setPipe(const QString& pipe);
    void poll(const QStringList& props);
    bool busy() const { return m_busy; }
    void close();

Q_SIGNALS:
    void finished(bool ok, const QJsonObject& props);

private:
    void sendRequests();
    void onReadyRead();
    void finish(bool ok);

    QLocalSocket m_sock;
    QString m_name;
    QStringList m_props;
    QHash<qint64, QString> m_pending;   // request_id -> property
    QJsonObject m_out;
    QByteArray m_buf;
    QTimer m_deadline;
    qint64 m_nextId = 1;
    bool m_busy = false;
};

}  // namespace mrpc
