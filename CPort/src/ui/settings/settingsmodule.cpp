// Settings UI module: owns the Settings window, opens it on the first run
// (no DISCORD_CLIENT_ID yet) and runs commands from main.cpp.

#include "app/config.h"
#include "app/log.h"
#include "app/tray.h"
#include "commands.h"
#include "settingswindow.h"
#include "ui/uimodule.h"

#include <QFile>
#include <QPointer>
#include <QTimer>

namespace mrpc::ui {

class SettingsModule : public UiModule {
    Q_OBJECT
public:
    static inline SettingsModule* s_instance = nullptr;

    QString id() const override { return QStringLiteral("settings"); }

    void start(const UiContext& ctx) override {
        m_ctx = ctx;
        s_instance = this;
        if (cfg().str(QStringLiteral("DISCORD_CLIENT_ID")).isEmpty()) {
            mrpcLog() << "Settings: no DISCORD_CLIENT_ID yet - opening first-run settings";
            QTimer::singleShot(0, this, [this] { open(SettingsWindow::Mode::FirstRun, {}); });
        }
    }

    bool openSettings() override {
        open(SettingsWindow::Mode::Normal, {});
        return true;
    }

    void stop() override {
        if (m_window) m_window->deleteLater();
        if (s_instance == this) s_instance = nullptr;
    }

    void open(SettingsWindow::Mode mode, const QString& message) {
        if (!m_window) {
            m_window = new SettingsWindow(m_ctx, mode, message);
        } else if (!message.isEmpty()) {
            m_window->setMessage(message, true);
        }
        m_window->show();
        m_window->setWindowState((m_window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
        m_window->raise();
        m_window->activateWindow();
    }

    bool command(const QString& cmd, const QString& message) {
        if (cmd == u"settings") {
            open(cfg().str(QStringLiteral("DISCORD_CLIENT_ID")).isEmpty() && !m_window ? SettingsWindow::Mode::FirstRun
                                                                                       : SettingsWindow::Mode::Normal,
                 message);
            return true;
        }
        if (cmd == u"show") {
            // The Now Playing panel listens to the tray's left click.
            if (m_ctx.tray) Q_EMIT m_ctx.tray->leftClicked();
            return true;
        }
        if (cmd == u"quit") {
            if (m_ctx.quit) m_ctx.quit();
            return true;
        }
        return false;
    }

private:
    UiContext m_ctx;
    QPointer<SettingsWindow> m_window;
};

}  // namespace mrpc::ui

namespace mrpc::settingsui {

bool dispatch(const QString& command, const QString& message) {
    auto* m = ui::SettingsModule::s_instance;
    return m && m->command(command, message);
}

}  // namespace mrpc::settingsui

using mrpc::ui::SettingsModule;
MRPC_REGISTER_UI(SettingsModule)

#include "settingsmodule.moc"
