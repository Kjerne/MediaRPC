#pragma once
// UI modules (tray popup panel, taskbar pill, settings window, ...).
//
// Like sources, a module self-registers with MRPC_REGISTER_UI(Class) in its .cpp
// and gets a UiContext once App is built. It reads NowPlaying, adds tray menu
// entries through Tray, and calls App actions through the std::functions. No
// shared file needs editing to add one.

#include <QObject>
#include <QString>
#include <functional>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

class NowPlaying;
class Tray;
class Metadata;

// Live state of one source, for status dots in Settings.
struct SourceStatus {
    QString id;        // emby | plezy | silage | browser | emby-browsing
    bool active = false;   // showing something right now
    QString problem;       // Source::idleStatus(): "App not running", ... ; empty = fine
    std::optional<bool> peerOnline;   // Source::peerOnline(): browser extension seen recently
};

struct UiContext {
    std::function<QList<SourceStatus>()> sourceStatuses;
    NowPlaying* nowPlaying = nullptr;
    Tray* tray = nullptr;
    QNetworkAccessManager* nam = nullptr;   // e.g. poster downloads
    Metadata* metadata = nullptr;

    // App actions.
    std::function<void()> refresh;                  // reconnect Discord + re-push
    std::function<void(bool)> setPresencePaused;    // tray "Pause presence"
    std::function<void()> checkUpdates;
    std::function<void()> installUpdate;
    std::function<void()> openSettings;             // whichever module owns settings
    std::function<void()> restart;                  // re-launch (after settings change)
    std::function<void()> quit;
};

class UiModule : public QObject {
    Q_OBJECT
public:
    virtual QString id() const = 0;
    // Called once after App is built, before the event loop. ctx stays valid.
    virtual void start(const UiContext& ctx) = 0;
    // The settings module answers true and opens its window; others return false.
    virtual bool openSettings() { return false; }
    virtual void stop() {}
};

using UiFactory = std::function<UiModule*()>;
QList<UiFactory>& uiFactories();
inline bool registerUi(UiFactory f) {
    uiFactories().append(std::move(f));
    return true;
}

}  // namespace mrpc

#define MRPC_REGISTER_UI(Cls) \
    namespace { [[maybe_unused]] const bool mrpc_ui_registered_##Cls = ::mrpc::registerUi([] { return new Cls; }); }
