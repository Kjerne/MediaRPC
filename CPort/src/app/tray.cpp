#include "tray.h"

#include "config.h"
#include "log.h"
#include "version.h"

#include <QDesktopServices>
#include <QUrl>

namespace mrpc {

Tray::Tray(QObject* parent)
    : QObject(parent),
      m_active(QStringLiteral(":/icons/MediaRPC_Active.ico")),
      m_inactive(QStringLiteral(":/icons/MediaRPC_Inactive.ico")) {
    m_status = m_menu.addAction(QStringLiteral("MediaRPC %1").arg(QLatin1StringView(VERSION)));
    m_status->setEnabled(false);
    m_menu.addSeparator();
    connect(m_menu.addAction(QStringLiteral("Refresh presence")), &QAction::triggered, this, &Tray::refreshRequested);
    m_pause = m_menu.addAction(QStringLiteral("Pause presence"));
    m_pause->setCheckable(true);
    connect(m_pause, &QAction::toggled, this, &Tray::pauseToggled);
    m_menu.addSeparator();
    connect(m_menu.addAction(QStringLiteral("Settings...")), &QAction::triggered, this, &Tray::settingsRequested);
    connect(m_menu.addAction(QStringLiteral("Open settings folder")), &QAction::triggered, this,
            [] { QDesktopServices::openUrl(QUrl::fromLocalFile(cfg().settingsDir())); });
    connect(m_menu.addAction(QStringLiteral("Toggle console")), &QAction::triggered, this, [] { log::toggleConsole(); });
    QAction* debug = m_menu.addAction(QStringLiteral("Debug logging"));
    debug->setCheckable(true);
    debug->setChecked(log::debugEnabled());
    connect(debug, &QAction::toggled, this, [](bool on) { log::setDebug(on); });
    m_extrasAnchor = m_menu.addAction(QStringLiteral("Check for updates"));
    connect(m_extrasAnchor, &QAction::triggered, this, &Tray::checkUpdatesRequested);
    m_install = m_menu.addAction(QString());
    m_install->setVisible(false);
    connect(m_install, &QAction::triggered, this, &Tray::installUpdateRequested);
    m_menu.addSeparator();
    connect(m_menu.addAction(QStringLiteral("Quit")), &QAction::triggered, this, &Tray::quitRequested);

    m_icon.setContextMenu(&m_menu);
    connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger) Q_EMIT leftClicked();
    });
    setIcon(true);
    setTooltip(QStringLiteral("MediaRPC"));
}

void Tray::show() { m_icon.show(); }

void Tray::setIcon(bool paused) {
    if (m_paused == int(paused)) return;
    m_paused = int(paused);
    m_icon.setIcon(paused ? m_inactive : m_active);
}

void Tray::setTooltip(const QString& text) {
    if (text == m_tooltip) return;
    m_tooltip = text;
    m_icon.setToolTip(text.left(127));   // Windows tray tooltip limit
}

void Tray::notify(const QString& title, const QString& message) {
    m_icon.showMessage(title, message, QSystemTrayIcon::Information, 5000);
}

void Tray::setStatus(const QString& text) { m_status->setText(text); }

void Tray::setUpdateAvailable(const QString& version) {
    m_install->setText(QStringLiteral("Install update %1").arg(version));
    m_install->setVisible(!version.isEmpty());
}

void Tray::setPresencePaused(bool paused) {
    const QSignalBlocker block(m_pause);
    m_pause->setChecked(paused);
}

QAction* Tray::addMenuAction(const QString& text) {
    auto* a = new QAction(text, &m_menu);
    m_menu.insertAction(m_extrasAnchor, a);
    return a;
}

}  // namespace mrpc
