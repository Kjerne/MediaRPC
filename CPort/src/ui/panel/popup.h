#pragma once
// Tray popup: frameless Now Playing panel anchored at the tray icon, animated,
// dismissed when it loses focus unless pinned (port of F1DockTimers ui/popup).

#include "panel.h"

#include <QElapsedTimer>
#include <QParallelAnimationGroup>
#include <QPointer>
#include <QWidget>
#include <functional>
#include <utility>

namespace mrpc::panel {

inline constexpr int BASE_W = 400, GAP = 10;

// Where the popup goes for a tray icon rect, and the taskbar edge. Clamped inside
// the available area (never under the taskbar).
std::pair<QPoint, QString> anchorPosition(const QRect& icon, const QRect& avail, const QRect& full, const QSize& size,
                                          int gap = GAP);

class TrayPopup : public QWidget {
    Q_OBJECT
public:
    explicit TrayPopup(const UiContext& ctx, QWidget* parent = nullptr);
    void toggle(const QRect& iconRect);
    void showAt(const QRect& iconRect);
    void hideAnimated();
    NowPanel* panel = nullptr;

protected:
    void changeEvent(QEvent* e) override;

private:
    QString place(const QRect& iconRect);
    void animate(const QPoint& start, const QPoint& end, double o0, double o1, int ms, std::function<void()> done = {});

    QRect m_iconRect;
    QElapsedTimer m_hiddenAt;
    QPointer<QParallelAnimationGroup> m_anim;
};

}  // namespace mrpc::panel
