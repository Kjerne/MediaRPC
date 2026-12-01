#include "widgets.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>

namespace mrpc::panel {

// ── Text ─────────────────────────────────────────────────────────────────────

Text::Text(const QString& text, double size, bool bold, const QString& color, Qt::Alignment align, double tracking,
           QWidget* parent)
    : QWidget(parent), m_text(text), m_font(Theme::get().font(size, bold)),
      m_color(QColor::fromString(color.isEmpty() ? Theme::get().onSurface : color)), m_align(align) {
    if (tracking != 0.0) m_font.setLetterSpacing(QFont::AbsoluteSpacing, tracking * Theme::get().scale);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void Text::setText(const QString& text) {
    if (text == m_text) return;
    m_text = text;
    setToolTip(QString());
    updateGeometry();
    update();
}

void Text::setColor(const QString& color) {
    m_color = QColor::fromString(color);
    update();
}

QSize Text::sizeHint() const {
    const QFontMetrics fm(m_font);
    return {fm.horizontalAdvance(m_text) + 2, fm.height()};
}

QSize Text::minimumSizeHint() const { return {0, QFontMetrics(m_font).height()}; }

void Text::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setFont(m_font);
    p.setPen(m_color);
    const QFontMetrics fm(m_font);
    const QString shown = fm.elidedText(m_text, Qt::ElideRight, width());
    p.drawText(rect(), int(m_align | Qt::AlignVCenter), shown);
}

// ── WrapText ─────────────────────────────────────────────────────────────────

WrapText::WrapText(double size, bool bold, const QString& color, int maxLines, QWidget* parent)
    : QLabel(parent), m_maxLines(maxLines) {
    setFont(Theme::get().font(size, bold));
    setWordWrap(true);
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setStyleSheet(QStringLiteral("color:%1;background:transparent;").arg(color.isEmpty() ? Theme::get().onSurface : color));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setMinimumWidth(10);
}

void WrapText::setFullText(const QString& text) {
    if (text == m_full) return;
    m_full = text;
    m_fitWidth = -1;
    refit();
}

void WrapText::resizeEvent(QResizeEvent* e) {
    QLabel::resizeEvent(e);
    if (width() != m_fitWidth) refit();
}

void WrapText::refit() {
    const int w = std::max(10, width());
    m_fitWidth = width();
    QTextLayout layout(m_full, font());
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(opt);
    layout.beginLayout();
    int lines = 0;
    qsizetype lastStart = 0;
    bool more = false;
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(w);
        if (lines == m_maxLines) {
            more = true;
            break;
        }
        lastStart = line.textStart();
        ++lines;
    }
    layout.endLayout();
    QString shown = m_full;
    if (more) {
        const QFontMetrics fm(font());
        shown = m_full.left(lastStart) + fm.elidedText(m_full.mid(lastStart).simplified(), Qt::ElideRight, w);
        setToolTip(m_full);
    } else {
        setToolTip(QString());
    }
    setText(shown);
}

// ── PillButton ───────────────────────────────────────────────────────────────

PillButton::PillButton(const QString& text, char16_t icon, bool primary, QWidget* parent)
    : QWidget(parent), m_text(text), m_icon(icon), m_primary(primary), m_font(Theme::get().font(12.5)),
      m_iconFont(Theme::get().icons(12)) {
    setFixedHeight(Theme::get().px(30));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    fit();
}

void PillButton::setText(const QString& text, char16_t icon) {
    m_text = text;
    m_icon = icon;
    fit();
    update();
}

void PillButton::fit() {
    const Theme& t = Theme::get();
    int w = QFontMetrics(m_font).horizontalAdvance(m_text) + t.px(22);
    if (m_icon) w += QFontMetrics(m_iconFont).horizontalAdvance(QChar(m_icon)) + t.px(6);
    setFixedWidth(w);
    setAccessibleName(m_text);
}

void PillButton::enterEvent(QEnterEvent*) {
    m_hover = true;
    update();
}

void PillButton::leaveEvent(QEvent*) {
    m_hover = false;
    update();
}

void PillButton::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) Q_EMIT clicked();
}

void PillButton::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const int rad = t.px(6);
    if (!isEnabled()) p.setOpacity(0.38);
    QColor fg;
    if (m_primary) {
        p.setPen(Qt::NoPen);
        p.setBrush(m_hover ? QColor::fromString(t.accent).lighter(108) : QColor::fromString(t.accent));
        p.drawRoundedRect(r, rad, rad);
        fg = QColor::fromString(t.onAccent());
    } else {
        p.setPen(QPen(m_hover ? QColor::fromString(t.muted) : QColor::fromString(t.outline), 1));
        p.setBrush(m_hover ? alpha(t.onSurface, 0.08) : QColor(Qt::transparent));
        p.drawRoundedRect(r, rad, rad);
        fg = QColor::fromString(t.onSurface);
    }
    p.setPen(fg);
    int x = t.px(11);
    if (m_icon) {
        p.setFont(m_iconFont);
        const QString g{QChar(m_icon)};
        const int gw = QFontMetrics(m_iconFont).horizontalAdvance(g);
        p.drawText(QRect(x, 0, gw, height()), Qt::AlignVCenter | Qt::AlignLeft, g);
        x += gw + t.px(6);
    }
    p.setFont(m_font);
    p.drawText(QRect(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft, m_text);
}

// ── IconButton ───────────────────────────────────────────────────────────────

IconButton::IconButton(char16_t icon, const QString& tip, int size, QWidget* parent)
    : QWidget(parent), m_icon(icon), m_font(Theme::get().icons(size)) {
    const Theme& t = Theme::get();
    setFixedSize(t.px(size + 10), t.px(size + 10));
    setCursor(Qt::PointingHandCursor);
    setToolTip(tip);
    setAccessibleName(tip);
}

void IconButton::setIcon(char16_t icon) {
    m_icon = icon;
    update();
}

void IconButton::setActive(bool on) {
    m_active = on;
    update();
}

void IconButton::enterEvent(QEnterEvent*) {
    m_hover = true;
    update();
}

void IconButton::leaveEvent(QEvent*) {
    m_hover = false;
    update();
}

void IconButton::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) Q_EMIT clicked();
}

void IconButton::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_hover) {
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(t.onSurface, 0.08));
        p.drawRoundedRect(QRectF(rect()), t.px(5), t.px(5));
    }
    p.setPen(QColor::fromString((m_active || m_hover) ? t.accent : t.muted));
    p.setFont(m_font);
    p.drawText(rect(), Qt::AlignCenter, QString(QChar(m_icon)));
}

// ── Divider / ProgressBar / Dot ──────────────────────────────────────────────

Divider::Divider(QWidget* parent) : QWidget(parent) { setFixedHeight(1); }

void Divider::paintEvent(QPaintEvent*) { QPainter(this).fillRect(rect(), QColor::fromString(Theme::get().outline)); }

ProgressBar::ProgressBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(Theme::get().px(4));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ProgressBar::setFraction(double f) {
    if (f >= 0) f = std::clamp(f, 0.0, 1.0);
    if (std::abs(f - m_frac) < 1e-4) return;
    m_frac = f;
    update();
}

void ProgressBar::setDimmed(bool on) {
    if (on == m_dim) return;
    m_dim = on;
    update();
}

void ProgressBar::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const QRectF r(rect());
    const double rad = r.height() / 2;
    p.setBrush(alpha(t.outline, 0.9));
    p.drawRoundedRect(r, rad, rad);
    if (m_frac > 0) {
        p.setBrush(m_dim ? QColor::fromString(t.muted) : QColor::fromString(t.accent));
        p.drawRoundedRect(QRectF(r.left(), r.top(), std::max(r.height(), r.width() * m_frac), r.height()), rad, rad);
    }
}

Dot::Dot(QWidget* parent) : QWidget(parent) {
    const int d = Theme::get().px(8);
    setFixedSize(d, d);
}

void Dot::setColor(const QColor& c) {
    m_c = c;
    update();
}

void Dot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(m_c);
    p.drawEllipse(QRectF(rect()));
}

// ── Poster ───────────────────────────────────────────────────────────────────

Poster::Poster(QWidget* parent) : QWidget(parent) {
    const Theme& t = Theme::get();
    setFixedSize(t.px(96), t.px(144));
}

void Poster::setPixmap(const QPixmap& pm) {
    m_pm = pm;
    update();
}

void Poster::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF r(rect());
    QPainterPath path;
    path.addRoundedRect(r, t.px(8), t.px(8));
    p.setClipPath(path);
    if (!m_pm.isNull()) {
        // Cover crop: fill the frame, centre the overflow.
        const QSizeF src = m_pm.deviceIndependentSize();
        const double s = std::max(r.width() / src.width(), r.height() / src.height());
        const QSizeF out(src.width() * s, src.height() * s);
        p.drawPixmap(QRectF(r.center().x() - out.width() / 2, r.center().y() - out.height() / 2, out.width(), out.height()),
                     m_pm, QRectF(QPointF(0, 0), QSizeF(m_pm.size())));
    } else {
        p.fillRect(r, QColor::fromString(t.surfaceHi));
        const int is = t.px(40);
        appIcon().paint(&p, QRect(int(r.center().x()) - is / 2, int(r.center().y()) - is / 2, is, is));
    }
    p.setClipping(false);
    p.setPen(QPen(alpha(t.outline, 0.8), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), t.px(8), t.px(8));
}

// ── Avatar ───────────────────────────────────────────────────────────────────

Avatar::Avatar(int size, QWidget* parent) : QWidget(parent) {
    const int s = Theme::get().px(size);
    setFixedSize(s, s);
}

void Avatar::setPixmap(const QPixmap& pm) {
    m_pm = pm;
    update();
}

void Avatar::setDotColor(const QColor& c) {
    m_dot = c;
    update();
}

void Avatar::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF r(rect());
    QPainterPath circle;
    circle.addEllipse(r);
    p.save();
    p.setClipPath(circle);
    if (!m_pm.isNull()) {
        const QSizeF src = m_pm.deviceIndependentSize();
        const double s = std::max(r.width() / src.width(), r.height() / src.height());
        const QSizeF out(src.width() * s, src.height() * s);
        p.drawPixmap(QRectF(r.center().x() - out.width() / 2, r.center().y() - out.height() / 2, out.width(), out.height()),
                     m_pm, QRectF(QPointF(0, 0), QSizeF(m_pm.size())));
    } else {
        p.fillRect(r, QColor::fromString(t.surfaceHi));
        const int is = qRound(r.width() * 0.62);
        appIcon().paint(&p, QRect(int(r.center().x()) - is / 2, int(r.center().y()) - is / 2, is, is));
    }
    p.restore();
    if (!m_dot.isValid()) return;
    // Status dot: ~30% of the avatar, its ring cut out of the picture like Discord's.
    const double d = std::round(r.width() * 0.3);
    const double ring = std::max(2.0, std::round(r.width() * 0.08));
    const double outer = d + 2 * ring;
    const QRectF o(r.right() - outer, r.bottom() - outer, outer, outer);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor::fromString(t.surface));
    p.drawEllipse(o);
    p.setBrush(m_dot);
    p.drawEllipse(o.adjusted(ring, ring, -ring, -ring));
}

}  // namespace mrpc::panel
