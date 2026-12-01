#pragma once
// Win32 helpers for the taskbar pill (subset of F1DockTimers services/winshell).
// All fail soft.

#include <QList>
#include <QRect>
#include <functional>
#include <optional>

namespace mrpc::panel::winshell {

struct TaskbarRects {
    QRect bar, tray, anchor;   // physical pixels; anchor = tray grown over other apps' add-ons
};

// `mine`: where the pill sits now (physical px), if shown: widgets on its far side
// from the tray then don't push it.
std::optional<TaskbarRects> taskbarRects(std::optional<QRect> mine = std::nullopt);
QRect withNeighbours(const QRect& bar, const QRect& tray, const QList<QRect>& others,
                     std::optional<QRect> mine = std::nullopt);
std::optional<QRect> windowRect(quintptr hwnd);
bool windowVisible(quintptr hwnd);
bool foregroundIsFullscreen();
// Is the taskbar really what sits under physical point (x, y)?
bool taskbarIsVisibleAt(int x, int y);
void keepTopmost(quintptr hwnd);
bool menuIsOpen();

// Calls `callback` whenever another app's window becomes the foreground one.
class ForegroundWatch {
public:
    explicit ForegroundWatch(std::function<void()> callback);
    ~ForegroundWatch();
    ForegroundWatch(const ForegroundWatch&) = delete;
    ForegroundWatch& operator=(const ForegroundWatch&) = delete;

private:
    void* m_hook = nullptr;
};

}  // namespace mrpc::panel::winshell
