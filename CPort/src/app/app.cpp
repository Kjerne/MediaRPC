#include "app.h"

#include "config.h"
#include "log.h"
#include "selfcheck.h"
#include "ui/settings/commands.h"
#include "version.h"

#include <QApplication>
#include <QDesktopServices>
#include <QWindow>

#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QProcess>
#include <QUrl>
#include <algorithm>

namespace mrpc {

App::App() : m_metadata(&m_nam), m_updater(&m_nam) {
    for (const SourceFactory& make : sourceFactories()) m_sources.emplace_back(make());
    std::stable_sort(m_sources.begin(), m_sources.end(),
                     [](const auto& a, const auto& b) { return a->priority() < b->priority(); });
    const SourceContext ctx{&m_presence, &m_tray, &m_nam, &m_metadata, &m_now};
    for (auto& s : m_sources) {
        s->setContext(ctx);
        // New data: render right away instead of waiting for the next tick.
        connect(s.get(), &Source::changed, this, [this] { QTimer::singleShot(0, this, &App::tick); });
    }

    for (const UiFactory& make : uiFactories()) m_ui.emplace_back(make());

    m_loop.setInterval(2000);
    connect(&m_loop, &QTimer::timeout, this, &App::tick);
    connect(&m_metadata, &Metadata::updated, this, &App::tick);

    connect(&m_presence, &Presence::connectionChanged, this, [this](bool up) {
        m_tray.setStatus(up ? QStringLiteral("Discord connected") : QStringLiteral("Discord not connected"));
        m_now.setDiscordConnected(up, m_presence.user());
        if (up) tick();
    });
    connect(&m_presence, &Presence::refreshed, this, [this] {
        for (auto& s : m_sources) s->reset();
        m_current = nullptr;
        m_idle = false;
    });

    connect(&m_tray, &Tray::refreshRequested, &m_presence, &Presence::refresh);
    connect(&m_tray, &Tray::pauseToggled, this, &App::setUserPaused);
    connect(&m_tray, &Tray::settingsRequested, this, &App::openSettings);
    connect(&m_tray, &Tray::quitRequested, this, &App::quit);

    connect(&m_tray, &Tray::checkUpdatesRequested, this, [this] { m_updater.check(true); });
    connect(&m_tray, &Tray::installUpdateRequested, &m_updater, &Updater::install);
    connect(&m_updater, &Updater::available, &m_tray, &Tray::setUpdateAvailable);
    connect(&m_updater, &Updater::available, &m_now, &NowPlaying::setUpdateVersion);
    connect(&m_updater, &Updater::checked, this, [this](bool, const QString& msg) {
        m_tray.notify(QStringLiteral("MediaRPC"), msg);
    });
    connect(&m_updater, &Updater::failed, this, [this](const QString& msg) {
        m_tray.notify(QStringLiteral("MediaRPC update"), msg);
    });
    connect(&m_updater, &Updater::readyToQuit, this, &App::quit);
}

App::~App() {
    // Members die in reverse order, so UI modules and NowPlaying go before Presence.
    // Nothing a dying member emits may reach them: cut Presence's and the sources'
    // signals first (a Discord pipe closing in ~Presence crashed every quit).
    m_loop.stop();
    QObject::disconnect(&m_presence, nullptr, nullptr, nullptr);
    for (auto& s : m_sources) QObject::disconnect(s.get(), nullptr, nullptr, nullptr);
}

void App::start() {
    mrpcLog() << "MediaRPC" << VERSION << "(C++/Qt) starting, settings in" << cfg().settingsDir();
    const QStringList missing = selfcheck::validateConfig();
    selfcheck::apiSelfTest(&m_nam);
    m_tray.show();
    for (auto& s : m_sources) {
        mrpcLog() << "Source:" << s->id();
        s->start();
    }

    UiContext ui;
    ui.nowPlaying = &m_now;
    ui.tray = &m_tray;
    ui.nam = &m_nam;
    ui.metadata = &m_metadata;
    ui.refresh = [this] { m_presence.refresh(); };
    ui.setPresencePaused = [this](bool p) { setUserPaused(p); };
    ui.checkUpdates = [this] { m_updater.check(true); };
    ui.installUpdate = [this] { m_updater.install(); };
    ui.openSettings = [this] { openSettings(); };
    ui.restart = [this] { restart(); };
    ui.quit = [this] { quit(); };
    ui.sourceStatuses = [this] {
        QList<SourceStatus> out;
        for (auto& s : m_sources) out.append({s->id(), s.get() == m_current.data(), s->idleStatus(), s->peerOnline()});
        return out;
    };
    for (auto& m : m_ui) {
        mrpcLog() << "UI:" << m->id();
        m->start(ui);
    }
    // Missing Discord ID: the settings module already opens its first-run view.
    // Other required keys (Emby): open Settings with the list, like validate_config.
    if (!missing.isEmpty() && !missing.contains(QStringLiteral("DISCORD_CLIENT_ID"))) {
        const QString note = QStringLiteral("Fill in the required settings: ") + missing.join(QStringLiteral(", "));
        QTimer::singleShot(0, this, [note] { settingsui::dispatch(QStringLiteral("settings"), note); });
    }

    m_presence.start();
    m_updater.start();
    m_loop.start();
    tick();

    // Idle memory: give untouched pages back to Windows. 30 s after start (startup
    // work done), 15 s after the last MediaRPC window loses focus (panel / Settings
    // closed), then every 15 min while idle. Task Manager drops from ~31 MB to ~4 MB;
    // pages fault back in when used. Never while one of our windows is focused.
    m_trim.setSingleShot(true);
    connect(&m_trim, &QTimer::timeout, this, &App::trimMemory);
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* w) {
        if (w) m_trim.stop();
        else m_trim.start(15'000);
    });
    m_trim.start(30'000);
}

void App::trimMemory() {
    if (QGuiApplication::focusWindow()) return;   // in use: the focus change re-arms us
#ifdef Q_OS_WIN
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
#endif
    m_trim.start(15 * 60'000);
}

void App::setUserPaused(bool paused) {
    m_userPaused = paused;
    m_tray.setPresencePaused(paused);
    m_now.setPresencePaused(paused);
    if (paused) {
        m_presence.safeClear();
        m_presence.forgetSignature();
        m_now.clear();
        m_tray.setTooltip(QStringLiteral("MediaRPC - Paused by user"));
        m_tray.setIcon(true);
    }
    for (auto& s : m_sources) s->reset();
    m_current = nullptr;
    m_idle = false;
    tick();
}

void App::openSettings() {
    for (auto& m : m_ui)
        if (m->openSettings()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(cfg().settingsDir()));   // no settings window
}

void App::tick() {
    if (m_userPaused) return;

    Source* next = nullptr;
    for (auto& s : m_sources) {
        if (s->active()) {
            next = s.get();
            break;
        }
    }

    // Sources below the one showing cannot appear: let them stop polling. Sources
    // above keep going so they can still take over.
    for (auto& s : m_sources) s->setBackground(next && s->priority() > next->priority());

    if (next != m_current) {
        if (m_current) {
            mrpcLog() << m_current->id() << "activity ended - clearing presence";
            m_current->reset();
            m_presence.leaveClear();
        }
        if (next) mrpcLog() << "Switching to" << next->id();
        m_current = next;
    }

    if (next) {
        m_idle = false;
        next->render();
        if (m_presence.hasRequested()) m_now.set(next->id(), m_presence.lastRequested());
        else m_now.clear();
        m_now.setHiddenFromDiscord(m_presence.hiddenNow());
        return;
    }

    // Idle: clear once on the transition, not every tick.
    if (!m_idle) {
        m_presence.safeClear();
        m_presence.forgetSignature();
        m_idle = true;
    }
    m_now.clear();
    m_now.setHiddenFromDiscord(false);
    m_tray.setIcon(true);
    // Every tick (2 s), so this doubles as Python's tooltip_heartbeat.
    QString status;
    if (!m_presence.connected()) status = QStringLiteral("Discord not connected");
    for (auto& s : m_sources) {
        if (!status.isEmpty()) break;
        status = s->idleStatus();
    }
    m_tray.setTooltip(status.isEmpty() ? QStringLiteral("MediaRPC") : QStringLiteral("MediaRPC - ") + status);
}

void App::restart() {
    mrpcLog() << "Restarting";
    QProcess::startDetached(QApplication::applicationFilePath(), {QStringLiteral("--restarted")});
    quit();
}

void App::quit() {
    m_loop.stop();
    for (auto& m : m_ui) m->stop();
    for (auto& s : m_sources) s->stop();
    m_presence.safeClear();
    QApplication::quit();
}

}  // namespace mrpc
