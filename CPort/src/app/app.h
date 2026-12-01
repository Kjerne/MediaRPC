#pragma once
// App = app.py's rpc_loop: every 2 s pick the highest-priority active source,
// clear Discord when switching sources, clear once when going idle.

#include "discord/presence.h"
#include "metadata/metadata.h"
#include "nowplaying.h"
#include "sources/source.h"
#include "tray.h"
#include "ui/uimodule.h"
#include "update/updater.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <memory>
#include <vector>

namespace mrpc {

class App : public QObject {
    Q_OBJECT
public:
    App();
    ~App() override;
    void start();

private:
    void tick();
    void quit();
    void restart();
    void trimMemory();
    void setUserPaused(bool paused);
    void openSettings();

    QNetworkAccessManager m_nam;
    Tray m_tray;
    Presence m_presence;
    Metadata m_metadata;
    Updater m_updater;
    NowPlaying m_now;
    std::vector<std::unique_ptr<Source>> m_sources;
    std::vector<std::unique_ptr<UiModule>> m_ui;
    QTimer m_loop;
    QTimer m_trim;   // idle working-set trim
    QPointer<Source> m_current;
    bool m_idle = false;
    bool m_userPaused = false;
};

}  // namespace mrpc
