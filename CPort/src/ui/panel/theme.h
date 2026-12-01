#pragma once
// Noctalia palette and metrics for the Now Playing panel and taskbar pill
// (same look as F1DockTimers' ui/theme). Icons are Segoe Fluent Icons glyphs
// (Windows 11; Segoe MDL2 Assets on Windows 10), so no SVG module is needed.

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>
#include <algorithm>
#include <cmath>

namespace mrpc::panel {

inline constexpr const char* GREEN = "#1FBF5B";
inline constexpr const char* RED = "#E10600";

// Segoe Fluent Icons code points.
namespace glyph {
inline constexpr char16_t PLAY = 0xE768;
inline constexpr char16_t PAUSE = 0xE769;
inline constexpr char16_t REFRESH = 0xE72C;
inline constexpr char16_t SETTINGS = 0xE713;
inline constexpr char16_t PIN = 0xE718;
inline constexpr char16_t PINNED = 0xE840;
inline constexpr char16_t MINIMIZE = 0xE921;
inline constexpr char16_t DOWNLOAD = 0xE896;
inline constexpr char16_t HIDE = 0xED1A;
inline constexpr char16_t VIEW = 0xE890;
}  // namespace glyph

struct Theme {
    QString accent = QStringLiteral("#BCC2FF");
    QString surface = QStringLiteral("#1B1B29");
    QString surfaceHi = QStringLiteral("#24243A");
    QString onSurface = QStringLiteral("#E4E1EC");
    QString muted = QStringLiteral("#C6C5D0");
    QString outline = QStringLiteral("#46464F");
    QString error = QStringLiteral("#FFB4AB");
    double scale = 1.0;

    static const Theme& get();   // built once from .env (PANEL_ACCENT, PANEL_SCALE)
    QString onAccent() const;     // dark text on light accents, light text otherwise
    int px(double v) const { return std::max(1, static_cast<int>(std::nearbyint(v * scale))); }
    QFont font(double size, bool bold = false) const;
    QFont icons(double size) const;
};

QColor alpha(const QString& color, double a);
QColor alpha(QColor c, double a);

// The tray's "active" icon, for the panel header and the poster fallback.
QIcon appIcon();

// "23:41" / "1:02:03".
QString fmtTime(double seconds);

}  // namespace mrpc::panel
