#pragma once
// What the taskbar pill shows (pure, after F1DockTimers' core/pilltext).
//   full     : "▶ Title S2E3" over "23:41 / 52:10"
//   compact  : "▶ Title S2E3"
//   progress : no text, just the glyph and the bar
// Every style draws a thin progress line when the position is known.

#include <QColor>
#include <QString>

namespace mrpc::panel::pill {

struct Input {
    bool active = false;
    QString title, state, service;
    bool paused = false;
    double position = -1, duration = -1;
    bool presencePaused = false;
};

struct State {
    bool visible = false;
    QString top, bottom, tooltip;
    QString glyph;          // leading play/pause glyph of `top` (empty when idle)
    QColor glyphTint;       // invalid = normal colour; set from the Discord state
    double fraction = -1;   // < 0 = no bar
    bool paused = false;
    bool idle = true;
    bool operator==(const State&) const = default;
};

enum class Style { Full, Compact, Progress };
Style parseStyle(const QString& s);

// "S2E3" found in `state` (or `title`), normalized; empty when none.
QString episodeTag(const QString& title, const QString& state);

State state(const Input& in, Style style, bool showIdle);

}  // namespace mrpc::panel::pill
