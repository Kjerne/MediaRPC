#pragma once
// A presence source (Emby, Plezy, Silage, browser bridge, Emby browsing).
//
// App ticks every 2 s, asks sources in priority order whether they are active(),
// and lets the first active one render(). Switching sources clears Discord first
// (Presence::leaveClear), exactly like app.py's rpc_loop.
//
// Adding a source = new files in src/sources/<name>/ + MRPC_REGISTER_SOURCE(Class)
// in the .cpp. Nothing shared needs editing (CMake globs src/).

#include <QObject>
#include <QString>
#include <functional>
#include <optional>

class QNetworkAccessManager;

namespace mrpc {

class Presence;
class Tray;
class Metadata;
class NowPlaying;

struct SourceContext {
    Presence* presence = nullptr;
    Tray* tray = nullptr;
    QNetworkAccessManager* nam = nullptr;
    Metadata* metadata = nullptr;
    const NowPlaying* nowPlaying = nullptr;   // read-only app status (bridge /status)
};

class Source : public QObject {
    Q_OBJECT
public:
    // Priorities used by the Python loop order (lower runs first).
    // StoreApp (Netflix / Disney+ Store apps) sits just below Browser: when the extension
    // also runs inside the app window it reports richer data, so it wins.
    enum Priority { EmbyPlaying = 10, Plezy = 20, Silage = 30, Browser = 40, StoreApp = 45, EmbyBrowsing = 50 };

    virtual QString id() const = 0;            // "emby", "plezy", "silage", "browser", ...
    virtual int priority() const = 0;
    virtual void start() {}                    // ctx is set; open sockets, timers, ...
    virtual bool active() = 0;                 // something to show right now
    virtual void render() = 0;                 // push it (rate limit lives in Presence)
    virtual void reset() {}                    // forget timer caches (refresh / switched away)
    virtual void stop() {}                     // app quitting
    // Short status for the idle tray tooltip ("App not running"); empty = fine.
    virtual QString idleStatus() const { return {}; }
    // For sources fed by another program (browser extension): is it talking to us?
    // nullopt = not applicable. Shown in Settings only, never in the tray tooltip.
    virtual std::optional<bool> peerOnline() const { return std::nullopt; }
    // App: a higher-priority source is showing, so this one cannot. Polling sources
    // pause (and forget cached activity); on false they re-check at once.
    virtual void setBackground(bool) {}

    void setContext(const SourceContext& c) { ctx = c; }

Q_SIGNALS:
    void changed();                            // new data: App renders now instead of next tick

protected:
    SourceContext ctx;
};

using SourceFactory = std::function<Source*()>;
QList<SourceFactory>& sourceFactories();
inline bool registerSource(SourceFactory f) {
    sourceFactories().append(std::move(f));
    return true;
}

}  // namespace mrpc

#define MRPC_REGISTER_SOURCE(Cls) \
    namespace { [[maybe_unused]] const bool mrpc_registered_##Cls = ::mrpc::registerSource([] { return new Cls; }); }
