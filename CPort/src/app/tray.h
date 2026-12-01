#pragma once
// Tray icon + menu (tray.py). setIcon/setTooltip skip unchanged values, so
// renderers can call them every tick. Left click emits leftClicked() (the popup
// panel listens); right click shows the menu. UI modules add entries with
// addMenuAction (they land above "Check for updates").

#include <QIcon>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>

namespace mrpc {

class Tray : public QObject {
    Q_OBJECT
public:
    explicit Tray(QObject* parent = nullptr);
    void show();

    void setIcon(bool paused);
    void setTooltip(const QString& text);
    void notify(const QString& title, const QString& message);

    void setStatus(const QString& text);              // greyed first menu line
    void setUpdateAvailable(const QString& version);  // shows "Install update x.y.z"
    void setPresencePaused(bool paused);              // sync the menu checkbox

    QAction* addMenuAction(const QString& text);      // owned by the menu
    QSystemTrayIcon* icon() { return &m_icon; }       // geometry for anchoring popups

Q_SIGNALS:
    void leftClicked();
    void refreshRequested();
    void pauseToggled(bool paused);
    void settingsRequested();
    void checkUpdatesRequested();
    void installUpdateRequested();
    void quitRequested();

private:
    QSystemTrayIcon m_icon;
    QMenu m_menu;
    QAction* m_status = nullptr;
    QAction* m_pause = nullptr;
    QAction* m_install = nullptr;
    QAction* m_extrasAnchor = nullptr;
    QIcon m_active, m_inactive;
    int m_paused = -1;
    QString m_tooltip;
};

}  // namespace mrpc
