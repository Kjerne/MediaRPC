// MediaRPC (C++/Qt port): entry point, command line and single instance.
//
//   (no args)          start; a second launch opens Settings in the running app
//   --settings         open the Settings window (in the running app if there is one)
//   --message TEXT     with --settings: note shown at the top of the window
//   --show             open the Now Playing panel (in the running app if there is one)
//   --quit             ask the running app to quit, wait for it, then exit
//   --restarted        started by App::restart: wait for the old process first

#include "app/crashlog.h"
#include "app/app.h"
#include "app/config.h"
#include "app/log.h"
#include "ui/settings/commands.h"
#include "ui/settings/style.h"
#include "version.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>
#include <memory>

namespace {

// One instance per Windows user (both builds bind the bridge port, so run one at a time).
QString serverName() {
    const QString user = qEnvironmentVariable("USERNAME", QStringLiteral("user"));
    return QStringLiteral("MediaRPC-CPort-") +
           QString::fromLatin1(QCryptographicHash::hash(user.toUtf8(), QCryptographicHash::Sha1).toHex().left(10));
}

bool serverUp(const QString& name) {
    QLocalSocket probe;
    probe.connectToServer(name);
    const bool up = probe.waitForConnected(300);
    if (up) probe.disconnectFromServer();
    return up;
}

// Sends "command\tmessage" to the running instance. False when nothing is running.
bool sendToRunning(const QString& name, const QString& command, const QString& message = {}) {
    QLocalSocket s;
    s.connectToServer(name);
    if (!s.waitForConnected(300)) return false;
    s.write((command + u'\t' + QString(message).replace(u'\n', u' ') + u'\n').toUtf8());
    s.flush();
    s.waitForBytesWritten(1000);
    // The running app closes the pipe once it has read the line.
    if (s.state() == QLocalSocket::ConnectedState) s.waitForDisconnected(2000);
    return true;
}

// Waits until no instance answers (it quit), up to `ms`.
bool waitGone(const QString& name, int ms) {
    QDeadlineTimer deadline(ms);
    while (serverUp(name)) {
        if (deadline.hasExpired()) return false;
        QThread::msleep(150);
    }
    return true;
}

QString argValue(const QStringList& args, const QString& flag) {
    const qsizetype i = args.indexOf(flag);
    return i >= 0 && i + 1 < args.size() ? args[i + 1] : QString();
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication qapp(argc, argv);
    QApplication::setApplicationName(QString::fromLatin1(mrpc::APP_TITLE));
    QApplication::setApplicationVersion(QString::fromLatin1(mrpc::VERSION));
    QApplication::setQuitOnLastWindowClosed(false);   // tray app

    mrpc::cfg().load();

    const QStringList args = QApplication::arguments();
    const bool wantQuit = args.contains(QStringLiteral("--quit"));
    const bool wantSettings = args.contains(QStringLiteral("--settings"));
    const bool wantShow = args.contains(QStringLiteral("--show"));
    const bool restarted = args.contains(QStringLiteral("--restarted"));
    const QString message = argValue(args, QStringLiteral("--message"));
    const QString name = serverName();

    if (wantQuit) {
        if (!sendToRunning(name, QStringLiteral("quit"))) return 0;   // nothing running
        return waitGone(name, 15'000) ? 0 : 1;
    }

    if (restarted) {
        // After App::restart the old process may still be shutting down: wait for it.
        waitGone(name, 10'000);
    } else {
        // Already running: hand the request to it instead of starting a second copy.
        // A plain second launch opens Settings, like the Python build.
        const QString cmd = wantShow && !wantSettings ? QStringLiteral("show") : QStringLiteral("settings");
        if (sendToRunning(name, cmd, message)) return 0;   // no log: the running app owns the log file
    }

    mrpc::log::install();
    mrpc::crashlog::install();

    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(name)) {
        // A stale pipe name, or another instance won the race.
        if (serverUp(name)) {
            mrpcLog() << "Another MediaRPC (C++) is already running - exiting";
            return 0;
        }
        QLocalServer::removeServer(name);
        if (!server.listen(name)) mrpcLog() << "Single-instance channel unavailable:" << server.errorString();
    }

    mrpc::ui::applyAppStyle();
    mrpc::App app;
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&server] {
        while (QLocalSocket* c = server.nextPendingConnection()) {
            // One line "command\tmessage\n"; the server closes the pipe once it has it.
            auto buf = std::make_shared<QByteArray>();
            auto take = [c, buf] {
                *buf += c->readAll();
                const qsizetype nl = buf->indexOf('\n');
                if (nl < 0) return;
                const QString msg = QString::fromUtf8(buf->left(nl));
                buf->clear();
                c->disconnectFromServer();
                const QString cmd = msg.section(u'\t', 0, 0).trimmed();
                const QString note = msg.section(u'\t', 1);
                mrpcLog() << "Command from a second launch:" << cmd;
                // Queued: "quit" tears the app down, not from inside this socket's signal.
                QTimer::singleShot(0, qApp, [cmd, note] { mrpc::settingsui::dispatch(cmd, note); });
            };
            QObject::connect(c, &QLocalSocket::readyRead, c, take);
            QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
            take();   // the line may already be buffered
        }
    });
    app.start();

    if (wantSettings) mrpc::settingsui::dispatch(QStringLiteral("settings"), message);
    else if (wantShow) QTimer::singleShot(0, qApp, [] { mrpc::settingsui::dispatch(QStringLiteral("show")); });
    return QApplication::exec();
}
