#pragma once
// Watches one Store "app" that is really an Edge web app window (Netflix, Disney+):
//   * Windows media controls (SMTC) give play/pause, length and a position snapshot.
//   * UI Automation on the app window gives the page URL (the web root's value),
//     e.g. https://www.netflix.com/watch/70273997.
// Runs on its own thread: C++/WinRT's blocking .get() is not allowed on Qt's STA
// main thread, and a UIA tree walk can take tens of ms. Results arrive as queued
// snapshot() signals on the owner's thread.

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QThread>

namespace mrpc {

struct AppMediaSnapshot {
    bool session = false;          // the app has a media session right now
    bool playing = false;          // Playing (else paused / stopped / changing)
    QString aumid;                 // session's app id, e.g. 4DF9E0F8.Netflix_...!Netflix.App
    QString smtcTitle;             // what the page told Windows ("Netflix", "Home - Netflix")
    QString url;                   // page URL without query, empty if UIA could not read it
    double positionS = 0;          // position at snapMs
    double durationS = 0;
    double rate = 1;
    qint64 snapMs = 0;             // when positionS was true (ms since epoch)
    int uiaMs = -1;                // last URL read cost, -1 = not read this round

    double positionAt(qint64 nowMs) const {
        if (!playing || snapMs <= 0) return positionS;
        double p = positionS + (nowMs - snapMs) / 1000.0 * rate;
        return durationS > 0 && p > durationS ? durationS : p;
    }
};

class AppMediaWorker;

class AppMediaWatcher : public QObject {
    Q_OBJECT
public:
    // aumidNeedle: case-insensitive part of the SMTC app id ("Netflix").
    // host: the URL must contain it ("netflix.com").
    // playMarker: path part of a playback page ("/watch/"). An app can have several
    // windows (player + home); the one showing playback wins.
    AppMediaWatcher(QString aumidNeedle, QString host, QString playMarker, QObject* parent = nullptr);
    ~AppMediaWatcher() override;

    void start();
    // Background: another source is showing. Keep watching the session (cheap) but
    // skip the URL reads, which make Edge build its accessibility tree.
    void setBackground(bool bg);

Q_SIGNALS:
    void snapshot(const mrpc::AppMediaSnapshot& s);

private:
    QThread m_thread;
    AppMediaWorker* m_worker = nullptr;
};

}  // namespace mrpc

Q_DECLARE_METATYPE(mrpc::AppMediaSnapshot)
