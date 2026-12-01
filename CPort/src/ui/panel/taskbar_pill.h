#pragma once
// Taskbar Now Playing pill, floating mode (port of F1DockTimers ui/taskbar_pill).
//
// Windows 11 has no supported way to put custom content inside the taskbar, so
// this is a small frameless, topmost, non-activating window over the empty
// taskbar area just left of the notification icons (and left of other apps'
// widgets docked there). Every 2 s it checks what is under it and hides when
// something (a fullscreen game, a video) covers the taskbar; otherwise it
// re-asserts topmost. F1's embedded mode is not ported.

#include "pilltext.h"
#include "theme.h"
#include "winshell.h"

#include <QColor>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

namespace mrpc::panel {

struct PillLook {
    QColor bg, hover, top, bottom, accent, track;
    std::optional<QColor> border;
    double radius = 7;
    static PillLook resolve(const QString& look);   // "taskbar" (Windows colours) | "panel" (Noctalia)
};

struct PillOptions {
    pill::Style style = pill::Style::Full;
    bool showIdle = false;
    QString look = QStringLiteral("taskbar");
    int offset = 0;          // px further from the tray (drag to change)
    bool autoDock = true;    // sit beside other apps' taskbar widgets
    double fontPx = 12;
};

class TaskbarPill : public QWidget {
    Q_OBJECT
public:
    TaskbarPill(std::function<QRect()> trayRect, QWidget* parent = nullptr);
    ~TaskbarPill() override;

    void setOptions(const PillOptions& o);
    const PillOptions& options() const { return m_opt; }
    void start();   // enable (shows when there is something to show)
    void stop();
    bool running() const { return m_running; }
    void setState(const pill::State& st);
    static constexpr double DOCK_SETTLE_S = 4.0;

Q_SIGNALS:
    void clicked();
    void menuRequested(const QPoint& globalPos);
    void offsetChanged(int offset);   // dragged: persist

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    struct Anchor {
        QRect bar, tray;
        bool vertical;
    };
    std::optional<Anchor> anchor() const;
    std::optional<QRect> myRect() const;
    QRect steadyAnchor(const QRect& bar, const QRect& anchor, double now) const;
    int autoWidth(int height) const;
    double pad() const;
    int offset() const;
    void place();
    void guard();
    void raiseTop();
    void foregroundChanged();
    bool taskbarUnderMe() const;
    void updateVisibility();
    QStringList lines() const;

    std::function<QRect()> m_trayRect;
    PillOptions m_opt;
    PillLook m_look;
    pill::State m_state;
    bool m_running = false, m_hover = false, m_moved = false, m_fsHidden = false;
    std::optional<QPoint> m_press;
    int m_pressOffset = 0;
    QTimer m_guard, m_raiser;
    std::unique_ptr<winshell::ForegroundWatch> m_fgWatch;
    mutable std::optional<std::pair<QRect, int>> m_dockEdge;
    mutable std::optional<double> m_dockSince;
};

}  // namespace mrpc::panel
