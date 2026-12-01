#include "taskbar_pill.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>

namespace mrpc::panel {

namespace {

struct WinTheme {
    bool dark = true;
    std::optional<QColor> accent;
};

WinTheme windowsTheme() {
    WinTheme out;
    QSettings personalize(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
                          QSettings::NativeFormat);
    if (personalize.contains(QStringLiteral("SystemUsesLightTheme")))
        out.dark = personalize.value(QStringLiteral("SystemUsesLightTheme")).toInt() == 0;
    QSettings dwm(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\DWM"), QSettings::NativeFormat);
    if (dwm.contains(QStringLiteral("AccentColor"))) {
        const quint32 abgr = dwm.value(QStringLiteral("AccentColor")).toUInt();
        out.accent = QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF));
    }
    return out;
}

QFont pillFont(double px, bool bold) {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")});
    f.setPixelSize(std::max(6, static_cast<int>(std::nearbyint(px))));
    f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

// Largest font (<= maxPx) at which every line fits.
QList<QFont> fitFonts(const QStringList& lines, double width, double height, double maxPx) {
    double px = maxPx;
    auto make = [&](double s) {
        QList<QFont> out;
        for (qsizetype i = 0; i < lines.size(); ++i) out << pillFont(s, i == 0);
        return out;
    };
    while (px > 7) {
        const QList<QFont> fs = make(px);
        double tall = 0, wide = 0;
        for (qsizetype i = 0; i < fs.size(); ++i) {
            const QFontMetricsF fm(fs[i]);
            tall += fm.height();
            wide = std::max(wide, fm.horizontalAdvance(lines[i]));
        }
        if (tall * 0.92 <= height && wide <= width) return fs;
        px -= 0.5;
    }
    return make(7);
}

constexpr int MAX_TEXT_W = 320;   // auto width cap (px), long titles elide
constexpr int PROGRESS_W = 110;

}  // namespace

PillLook PillLook::resolve(const QString& look) {
    PillLook st;
    const Theme& t = Theme::get();
    if (look == u"panel") {
        st.bg = alpha(t.surface, 0.90);
        st.hover = alpha(t.onSurface, 0.07);
        st.border = QColor::fromString(t.outline);
        st.top = QColor::fromString(t.onSurface);
        st.bottom = QColor::fromString(t.accent);
        st.accent = QColor::fromString(t.accent);
        st.track = alpha(t.outline, 0.9);
        return st;
    }
    const WinTheme win = windowsTheme();
    st.top = win.dark ? QColor(255, 255, 255) : QColor(0, 0, 0);
    st.bottom = win.dark ? QColor(0xC5, 0xC5, 0xC5) : QColor(0x3A, 0x3A, 0x3A);
    st.bg = alpha(QColor(0, 0, 0), 0.004);   // invisible, but still clickable
    st.hover = alpha(win.dark ? QColor(255, 255, 255) : QColor(0, 0, 0), 0.08);
    st.accent = win.accent.value_or(QColor::fromString(t.accent));
    st.track = alpha(win.dark ? QColor(255, 255, 255) : QColor(0, 0, 0), 0.30);
    return st;
}

TaskbarPill::TaskbarPill(std::function<QRect()> trayRect, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint |
                          Qt::WindowDoesNotAcceptFocus),
      m_trayRect(std::move(trayRect)) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setWindowTitle(QStringLiteral("MediaRPC taskbar pill"));
    setAccessibleName(QStringLiteral("MediaRPC now playing"));
    m_look = PillLook::resolve(m_opt.look);
    m_guard.setInterval(2000);
    connect(&m_guard, &QTimer::timeout, this, &TaskbarPill::guard);
    // Clicking the taskbar lifts it over us; re-raise (cheap SetWindowPos only).
    m_raiser.setInterval(2000);
    connect(&m_raiser, &QTimer::timeout, this, &TaskbarPill::raiseTop);
}

TaskbarPill::~TaskbarPill() = default;

void TaskbarPill::setOptions(const PillOptions& o) {
    m_opt = o;
    m_look = PillLook::resolve(o.look);
    m_dockEdge.reset();
    if (m_running) {
        place();
        update();
    }
}

void TaskbarPill::start() {
    if (m_running) return;
    m_running = true;
    m_look = PillLook::resolve(m_opt.look);   // Windows theme may have changed
    m_guard.start();
    m_raiser.start();
    if (!m_fgWatch) m_fgWatch = std::make_unique<winshell::ForegroundWatch>([this] { foregroundChanged(); });
    updateVisibility();
    QTimer::singleShot(50, this, &TaskbarPill::guard);
}

void TaskbarPill::stop() {
    m_running = false;
    m_guard.stop();
    m_raiser.stop();
    m_fgWatch.reset();
    hide();
}

void TaskbarPill::setState(const pill::State& st) {
    if (st == m_state) return;
    const bool linesChanged = st.top != m_state.top || st.bottom != m_state.bottom || st.visible != m_state.visible;
    m_state = st;
    setToolTip(st.tooltip);
    if (!m_running) return;
    if (linesChanged) {
        updateVisibility();
        if (isVisible()) place();
    }
    update();
}

void TaskbarPill::updateVisibility() {
    const bool want = m_running && m_state.visible && !m_fsHidden;
    if (want && !isVisible()) {
        place();
        show();
        raiseTop();
    } else if (!want && isVisible()) {
        hide();
    }
}

void TaskbarPill::foregroundChanged() {
    for (int ms : {0, 150, 500}) QTimer::singleShot(ms, this, &TaskbarPill::guard);
}

void TaskbarPill::raiseTop() {
    // Never jump over an open menu (ours or another app's).
    if (isVisible() && !m_press && !QApplication::activePopupWidget() && !winshell::menuIsOpen())
        winshell::keepTopmost(static_cast<quintptr>(winId()));
}

// ── geometry ─────────────────────────────────────────────────────────────────

std::optional<TaskbarPill::Anchor> TaskbarPill::anchor() const {
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) return std::nullopt;
    if (auto rects = winshell::taskbarRects(myRect())) {
        if (rects->anchor.isValid()) {
            static QElapsedTimer clock;
            if (!clock.isValid()) clock.start();
            rects->anchor = steadyAnchor(rects->bar, rects->anchor, clock.elapsed() / 1000.0);
        }
        const double d = screen->devicePixelRatio();
        const QRect sg = screen->geometry();
        auto logical = [&](const QRect& r) {
            return QRect(qRound(sg.x() + (r.x() - sg.x()) / d), qRound(sg.y() + (r.y() - sg.y()) / d), qRound(r.width() / d),
                         qRound(r.height() / d));
        };
        const QRect bar = logical(rects->bar);
        const QRect edge = m_opt.autoDock && rects->anchor.isValid() ? rects->anchor : rects->tray;
        QRect tray = edge.isValid() ? logical(edge) : QRect();
        if (!tray.isValid()) {
            const QRect icon = m_trayRect ? m_trayRect() : QRect();
            tray = icon.isValid() ? icon : QRect(bar.right() - 200, bar.top(), 200, bar.height());
        }
        return Anchor{bar, tray, bar.height() > bar.width()};
    }
    const QRect icon = m_trayRect ? m_trayRect() : QRect();
    const QRect avail = screen->availableGeometry(), full = screen->geometry();
    if (avail.bottom() < full.bottom()) {
        const QRect bar(full.left(), avail.bottom() + 1, full.width(), full.bottom() - avail.bottom());
        return Anchor{bar, icon.isValid() ? icon : QRect(bar.right() - 260, bar.top(), 260, bar.height()), false};
    }
    return std::nullopt;
}

std::optional<QRect> TaskbarPill::myRect() const {
    return isVisible() ? winshell::windowRect(static_cast<quintptr>(winId())) : std::nullopt;
}

QRect TaskbarPill::steadyAnchor(const QRect& bar, const QRect& anchor, double now) const {
    // A widget that pushes us outward is followed at once; a gap opening toward the
    // tray is only filled after it stayed open for DOCK_SETTLE_S (no place swapping).
    const bool vertical = bar.height() > bar.width();
    const int edge = vertical ? anchor.top() : anchor.left();
    if (!m_dockEdge || m_dockEdge->first != bar || edge <= m_dockEdge->second || m_press) {
        m_dockEdge = std::pair{bar, edge};
        m_dockSince.reset();
        return anchor;
    }
    if (!m_dockSince) m_dockSince = now;
    if (now - *m_dockSince >= DOCK_SETTLE_S) {
        m_dockEdge = std::pair{bar, edge};
        m_dockSince.reset();
        return anchor;
    }
    QRect held = anchor;
    if (vertical) held.setTop(m_dockEdge->second);
    else held.setLeft(m_dockEdge->second);
    return held;
}

double TaskbarPill::pad() const { return std::max(6.0, std::min(12.0, height() * 0.25)); }

int TaskbarPill::offset() const { return m_opt.autoDock ? std::max(0, m_opt.offset) : m_opt.offset; }

QStringList TaskbarPill::lines() const {
    QStringList l;
    if (m_opt.style == pill::Style::Progress && !m_state.idle) return l;
    l << m_state.top;
    if (!m_state.bottom.isEmpty()) l << m_state.bottom;
    return l;
}

int TaskbarPill::autoWidth(int h) const {
    const QStringList ls = lines();
    if (ls.isEmpty()) return PROGRESS_W;
    const QList<QFont> fonts = fitFonts(ls, 10'000, h - 3, m_opt.fontPx);
    double wide = 0;
    for (qsizetype i = 0; i < fonts.size(); ++i) wide = std::max(wide, QFontMetricsF(fonts[i]).horizontalAdvance(ls[i]));
    return qRound(std::min<double>(wide, MAX_TEXT_W) + 2 * pad() + 2);
}

void TaskbarPill::place() {
    const auto a = anchor();
    if (!a) {
        resize(160, 34);
        return;
    }
    const QRect& bar = a->bar;
    if (a->vertical) {
        const int h = 40;
        const int w = std::max(40, bar.width() - 6);
        const int y = std::max(bar.top() + 2, std::min(bar.bottom() - h - 1, a->tray.top() - h - 6 - offset()));
        setGeometry(bar.left() + 3, y, w, h);
        return;
    }
    const int h = std::max(20, std::min(48, bar.height() - 2));
    int w = autoWidth(h);
    w = std::max(40, std::min(w, bar.width() / 2));
    const int x = std::max(bar.left() + 2, std::min(bar.right() - w - 1, a->tray.left() - w - 6 - offset()));
    setGeometry(x, bar.top() + (bar.height() - h) / 2, w, h);
}

bool TaskbarPill::taskbarUnderMe() const {
    const QRect g = geometry();
    QScreen* sc = screen() ? screen() : QGuiApplication::primaryScreen();
    const double d = sc->devicePixelRatio();
    const QRect sg = sc->geometry();
    return winshell::taskbarIsVisibleAt(qRound(sg.x() + (g.center().x() - sg.x()) * d),
                                        qRound(sg.y() + (g.center().y() - sg.y()) * d));
}

void TaskbarPill::guard() {
    if (!m_running || m_press) return;
    if (!m_state.visible) {
        updateVisibility();
        return;
    }
    // Check where we would be, even while hidden for fullscreen.
    const bool covered = winshell::foregroundIsFullscreen() || (isVisible() && !taskbarUnderMe());
    if (covered) {
        if (isVisible()) {
            m_fsHidden = true;
            hide();
        }
        return;
    }
    if (m_fsHidden) {
        m_fsHidden = false;
        updateVisibility();
    }
    if (isVisible()) {
        place();
        raiseTop();
    }
}

// ── input ────────────────────────────────────────────────────────────────────

void TaskbarPill::enterEvent(QEnterEvent*) {
    m_hover = true;
    update();
}

void TaskbarPill::leaveEvent(QEvent*) {
    m_hover = false;
    update();
}

void TaskbarPill::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_press = e->globalPosition().toPoint();
    m_pressOffset = m_opt.offset;
    m_moved = false;
}

void TaskbarPill::mouseMoveEvent(QMouseEvent* e) {
    if (!m_press) return;
    const QPoint d = e->globalPosition().toPoint() - *m_press;
    if (std::abs(d.x()) > 3 || std::abs(d.y()) > 3) m_moved = true;
    if (!m_moved) return;
    const auto a = anchor();
    const bool vertical = a && a->vertical;
    const int delta = vertical ? -d.y() : -d.x();
    const int low = m_opt.autoDock ? 0 : -400;
    m_opt.offset = std::max(low, std::min(1600, m_pressOffset + delta));
    place();
}

void TaskbarPill::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && m_press) {
        if (m_moved) Q_EMIT offsetChanged(m_opt.offset);
        else Q_EMIT clicked();
    } else if (e->button() == Qt::RightButton) {
        Q_EMIT menuRequested(e->globalPosition().toPoint());
    }
    m_press.reset();
}

// ── paint ────────────────────────────────────────────────────────────────────

void TaskbarPill::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF rect(this->rect());
    const QRectF r = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath path;
    const double rad = std::min(m_look.radius, r.height() / 2);
    path.addRoundedRect(r, rad, rad);
    p.fillPath(path, m_look.bg);
    if (m_hover) p.fillPath(path, m_look.hover);
    if (m_look.border) {
        p.setPen(*m_look.border);
        p.drawPath(path);
    }
    const double pd = pad();
    const double innerW = rect.width() - 2 * pd;
    const QStringList ls = lines();

    if (ls.isEmpty()) {
        // Progress style: glyph + a centred bar.
        const QFont gf = pillFont(m_opt.fontPx, true);
        p.setFont(gf);
        p.setPen(m_state.glyphTint.isValid() ? m_state.glyphTint : m_look.top);
        const double gw = QFontMetricsF(gf).horizontalAdvance(m_state.top) + 6;
        p.drawText(QRectF(pd, 0, gw, rect.height()), Qt::AlignVCenter | Qt::AlignLeft, m_state.top);
        const QRectF track(pd + gw, rect.height() / 2 - 2, std::max(10.0, innerW - gw), 4);
        p.setPen(Qt::NoPen);
        p.setBrush(m_look.track);
        p.drawRoundedRect(track, 2, 2);
        if (m_state.fraction > 0) {
            QColor fill = m_look.accent;
            if (m_state.paused) fill.setAlphaF(0.55f);
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(track.left(), track.top(), std::max(4.0, track.width() * m_state.fraction), 4), 2, 2);
        }
        return;
    }

    const bool bar = m_state.fraction >= 0;
    // Progress line: 3 px, 2 px above the bottom edge; text moves up to make room.
    constexpr double BAR_H = 3, BAR_GAP = 2;
    const double barSpace = bar ? BAR_H + BAR_GAP : 0;
    const double innerH = rect.height() - 3;
    const QList<QFont> fonts = fitFonts(ls, innerW, innerH, m_opt.fontPx);
    QList<double> heights;
    double total = 0;
    for (const QFont& f : fonts) {
        heights << QFontMetricsF(f).height() * (ls.size() > 1 ? 0.92 : 1.0);
        total += heights.last();
    }
    double y = (rect.height() - barSpace - total) / 2;
    const QColor colors[2] = {m_look.top, m_look.bottom};
    for (qsizetype i = 0; i < ls.size(); ++i) {
        p.setFont(fonts[i]);
        p.setPen(colors[std::min<qsizetype>(i, 1)]);
        const QString shown = QFontMetricsF(fonts[i]).elidedText(ls[i], Qt::ElideRight, innerW);
        const QRectF line(pd, y, innerW, heights[i]);
        if (i == 0 && m_state.glyphTint.isValid() && !m_state.glyph.isEmpty() && shown.startsWith(m_state.glyph)) {
            // Glyph tinted by the Discord state (grey held, red offline), rest as usual.
            p.setPen(m_state.glyphTint);
            p.drawText(line, int(Qt::AlignLeft | Qt::AlignVCenter), m_state.glyph);
            const double gw = QFontMetricsF(fonts[i]).horizontalAdvance(m_state.glyph);
            p.setPen(colors[0]);
            p.drawText(line.adjusted(gw, 0, 0, 0), int(Qt::AlignLeft | Qt::AlignVCenter), shown.mid(m_state.glyph.size()));
        } else {
            p.drawText(line, int(Qt::AlignLeft | Qt::AlignVCenter), shown);
        }
        y += heights[i];
    }
    if (bar) {
        // Progress line along the bottom. Playing: accent fill; paused: the same accent
        // dimmed (light grey on the faint track was nearly invisible on a dark taskbar).
        const QRectF track(pd, rect.height() - BAR_GAP - BAR_H, innerW, BAR_H);
        p.setPen(Qt::NoPen);
        p.setBrush(m_look.track);
        p.drawRoundedRect(track, BAR_H / 2, BAR_H / 2);
        if (m_state.fraction > 0) {
            QColor fill = m_look.accent;
            if (m_state.paused) fill.setAlphaF(0.55f);
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(track.left(), track.top(), std::max(BAR_H, track.width() * m_state.fraction), BAR_H),
                              BAR_H / 2, BAR_H / 2);
        }
    }
}

}  // namespace mrpc::panel
