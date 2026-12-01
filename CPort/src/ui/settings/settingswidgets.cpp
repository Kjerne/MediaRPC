#include "settingswidgets.h"

#include "style.h"

#include <QDateTime>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QTimerEvent>
#include <algorithm>

namespace mrpc::ui {

namespace {

QFont uiFont(double px, int weight = QFont::Normal) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(qRound(px));
    f.setWeight(static_cast<QFont::Weight>(weight));
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

QString clock(qint64 s) {
    s = std::max<qint64>(0, s);
    const qint64 h = s / 3600, m = (s / 60) % 60, sec = s % 60;
    return h ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(sec, 2, 10, QLatin1Char('0'))
             : QStringLiteral("%1:%2").arg(m).arg(sec, 2, 10, QLatin1Char('0'));
}

// Discord's dark profile colours.
const QColor kCard(0x23, 0x24, 0x28);
const QColor kText(0xF2, 0xF3, 0xF5);
const QColor kSub(0xDB, 0xDE, 0xE1);
const QColor kMuted(0xB5, 0xBA, 0xC1);
const QColor kButton(0x4E, 0x50, 0x58);
const QColor kTrack(0x4E, 0x50, 0x58);

constexpr int kPad = 14, kImg = 92, kHeader = 34, kBtnH = 32, kBtnGap = 8;

}  // namespace

// ── Switch ───────────────────────────────────────────────────────────────────

Switch::Switch(QWidget* parent) : QCheckBox(parent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void Switch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track = QRectF(1, 2, width() - 2, height() - 4);
    const double r = track.height() / 2;
    const bool on = isChecked();
    QColor fill = on ? color(Palette::accent) : color(Palette::field);
    QColor edge = on ? color(Palette::accent) : (underMouse() ? color(Palette::muted) : color(Palette::outline));
    if (!isEnabled()) {
        fill.setAlphaF(0.35f);
        edge.setAlphaF(0.35f);
    }
    p.setPen(QPen(edge, 1));
    p.setBrush(fill);
    p.drawRoundedRect(track, r, r);
    const double d = track.height() - 6;
    const double x = on ? track.right() - 3 - d : track.left() + 3;
    QColor knob = on ? color(Palette::onAccent) : color(Palette::muted);
    if (!isEnabled()) knob.setAlphaF(0.5f);
    p.setPen(Qt::NoPen);
    p.setBrush(knob);
    p.drawEllipse(QRectF(x, track.top() + 3, d, d));
    if (hasFocus()) {
        p.setPen(QPen(color(Palette::muted), 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(track.adjusted(-1, -1, 1, 1), r + 1, r + 1);
    }
}

// ── StatusDot ────────────────────────────────────────────────────────────────

StatusDot::StatusDot(QWidget* parent) : QWidget(parent), m_color(color(Palette::outline)) { setFixedSize(10, 10); }

void StatusDot::setColor(const QColor& c) {
    if (c == m_color) return;
    m_color = c;
    update();
}

void StatusDot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(m_color);
    p.drawEllipse(QRectF(0.5, 0.5, width() - 1, height() - 1));
}

// ── PresencePreview ──────────────────────────────────────────────────────────

PresencePreview::PresencePreview(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumWidth(300);
    setAccessibleName(QStringLiteral("Discord presence preview"));
}

void PresencePreview::setData(const PreviewData& d) {
    const int before = wantedHeight();
    m_d = d;
    if (wantedHeight() != before) {
        setFixedHeight(wantedHeight());
        updateGeometry();
    }
    QStringList acc{m_d.header, m_d.details, m_d.state};
    setAccessibleDescription(acc.join(QStringLiteral(", ")));
    update();
}

int PresencePreview::wantedHeight() const {
    if (m_d.empty) return kHeader + 52;
    const int n = static_cast<int>(std::min<qsizetype>(2, m_d.buttons.size()));
    return kHeader + kImg + kPad + (n ? n * kBtnH + (n - 1) * kBtnGap + 12 : 0);
}

QSize PresencePreview::sizeHint() const { return {380, wantedHeight()}; }

void PresencePreview::showEvent(QShowEvent*) {
    setFixedHeight(wantedHeight());
    if (!m_timer) m_timer = startTimer(1000);
}

void PresencePreview::hideEvent(QHideEvent*) {
    if (m_timer) killTimer(m_timer);
    m_timer = 0;
}

void PresencePreview::timerEvent(QTimerEvent*) {
    if (m_d.start || m_d.end) update();
}

void PresencePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(QColor(0x3F, 0x41, 0x47), 1));
    p.setBrush(kCard);
    p.drawRoundedRect(card, 10, 10);

    // Header.
    p.setFont(uiFont(12, QFont::DemiBold));
    p.setPen(kMuted);
    const QRect head(kPad, 10, width() - 2 * kPad, 18);
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(m_d.header, Qt::ElideRight, head.width()));
    if (m_d.hidden || m_d.empty) {
        const QString tag = m_d.hidden ? QStringLiteral("Hidden from Discord") : QStringLiteral("Nothing shown");
        p.setFont(uiFont(11, QFont::DemiBold));
        const int w = p.fontMetrics().horizontalAdvance(tag) + 14;
        const QRectF badge(width() - kPad - w, 9, w, 20);
        p.setPen(QPen(color(Palette::error), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(badge, 10, 10);
        p.setPen(color(Palette::error));
        p.drawText(badge, Qt::AlignCenter, tag);
    }
    if (m_d.empty) {
        p.setFont(uiFont(13));
        p.setPen(kMuted);
        p.drawText(QRect(kPad, kHeader, width() - 2 * kPad, 40), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap,
                   QStringLiteral("Discord shows no activity for this right now."));
        return;
    }

    // Large image (rounded) and the small play/pause badge.
    const QRectF img(kPad, kHeader, kImg, kImg);
    QPainterPath clip;
    clip.addRoundedRect(img, 8, 8);
    p.save();
    p.setClipPath(clip);
    if (!m_d.large.isNull()) {
        const QPixmap scaled = m_d.large.scaled(img.size().toSize(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawPixmap(img.topLeft(), scaled, QRectF((scaled.width() - img.width()) / 2, (scaled.height() - img.height()) / 2,
                                                   img.width(), img.height()));
    } else {
        p.fillRect(img, QColor(0x31, 0x33, 0x38));
        QIcon(QStringLiteral(":/icons/MediaRPC_Active.ico")).paint(&p, img.adjusted(22, 22, -22, -22).toRect());
    }
    p.restore();
    if (m_d.showSmall) {
        const QRectF small(img.right() - 22, img.bottom() - 22, 28, 28);
        p.setPen(QPen(kCard, 3));
        p.setBrush(QColor(0x31, 0x33, 0x38));
        p.drawEllipse(small);
        p.setPen(Qt::NoPen);
        p.setBrush(kText);
        const QPointF c = small.center();
        if (m_d.paused) {
            p.drawRoundedRect(QRectF(c.x() - 5, c.y() - 6, 3.5, 12), 1, 1);
            p.drawRoundedRect(QRectF(c.x() + 1.5, c.y() - 6, 3.5, 12), 1, 1);
        } else {
            QPainterPath tri;
            tri.moveTo(c.x() - 3.5, c.y() - 6.5);
            tri.lineTo(c.x() + 6.5, c.y());
            tri.lineTo(c.x() - 3.5, c.y() + 6.5);
            tri.closeSubpath();
            p.drawPath(tri);
        }
    }

    // Text column.
    const int tx = static_cast<int>(img.right()) + 12;
    const int tw = width() - tx - kPad;
    int y = kHeader + 2;
    auto line = [&](const QString& text, const QFont& f, const QColor& c) {
        if (text.isEmpty()) return;
        p.setFont(f);
        p.setPen(c);
        const int h = p.fontMetrics().height();
        p.drawText(QRect(tx, y, tw, h), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(text, Qt::ElideRight, tw));
        y += h + 1;
    };
    line(m_d.name, uiFont(14, QFont::DemiBold), kText);
    line(m_d.details, uiFont(13), kSub);
    line(m_d.state, uiFont(13), kMuted);

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_d.start && m_d.end && *m_d.end > *m_d.start) {
        const double total = static_cast<double>(*m_d.end - *m_d.start);
        const double frac = std::clamp((now - *m_d.start) / total, 0.0, 1.0);
        p.setFont(uiFont(11));
        const QString left = clock(now - *m_d.start), right = clock(*m_d.end - *m_d.start);
        const int lw = p.fontMetrics().horizontalAdvance(QStringLiteral("00:00:00")) / (right.size() > 5 ? 1 : 2) + 18;
        const int by = std::max(y + 8, kHeader + kImg - 14);
        p.setPen(kMuted);
        p.drawText(QRect(tx, by - 8, lw, 16), Qt::AlignLeft | Qt::AlignVCenter, left);
        p.drawText(QRect(tx + tw - lw, by - 8, lw, 16), Qt::AlignRight | Qt::AlignVCenter, right);
        const QRectF bar(tx + lw + 4, by - 2, tw - 2 * lw - 8, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(kTrack);
        p.drawRoundedRect(bar, 2, 2);
        p.setBrush(kText);
        p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * frac, bar.height()), 2, 2);
    } else if (m_d.start) {
        p.setFont(uiFont(12));
        p.setPen(kMuted);
        p.drawText(QRect(tx, y + 2, tw, 16), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("%1 elapsed").arg(clock(now - *m_d.start)));
    }

    // Buttons.
    int by = kHeader + kImg + 12;
    for (qsizetype i = 0; i < std::min<qsizetype>(2, m_d.buttons.size()); ++i) {
        const QRectF b(kPad, by, width() - 2 * kPad, kBtnH);
        p.setPen(Qt::NoPen);
        p.setBrush(kButton);
        p.drawRoundedRect(b, 4, 4);
        p.setFont(uiFont(13, QFont::DemiBold));
        p.setPen(kText);
        p.drawText(b, Qt::AlignCenter, p.fontMetrics().elidedText(m_d.buttons[i], Qt::ElideRight, static_cast<int>(b.width()) - 16));
        by += kBtnH + kBtnGap;
    }
}

// ── PillPreview ──────────────────────────────────────────────────────────────

PillPreview::PillPreview(QWidget* parent) : QWidget(parent), m_accent(color(Palette::accent)) {
    setFixedHeight(52);
    setMinimumWidth(260);
    setAccessibleName(QStringLiteral("Taskbar pill preview"));
}

void PillPreview::setLook(const QString& style, const QColor& accent, double fontPx, bool enabled) {
    m_style = style;
    m_accent = accent.isValid() ? accent : color(Palette::accent);
    m_fontPx = std::clamp(fontPx, 8.0, 24.0);
    m_enabled = enabled;
    update();
}

void PillPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // A strip of taskbar.
    const QRectF bar = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(color(Palette::outline), 1));
    p.setBrush(QColor(0x1C, 0x1C, 0x1C));
    p.drawRoundedRect(bar, 6, 6);
    if (!m_enabled) {
        p.setPen(QColor(0x8F, 0x8F, 0x9E));
        p.setFont(uiFont(11));
        p.drawText(bar.adjusted(10, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Pill is off"));
        p.setOpacity(0.4);
    }
    // A tray-ish clock on the right, for scale.
    p.setPen(QColor(0xCC, 0xCC, 0xCC));
    p.setFont(uiFont(11));
    p.drawText(QRectF(bar.right() - 60, bar.top(), 52, bar.height()), Qt::AlignRight | Qt::AlignVCenter,
               QStringLiteral("21:37\n01.12.2026"));

    const bool full = m_style == u"full", progress = m_style == u"progress";
    const QFont f = uiFont(m_fontPx, QFont::DemiBold);
    const QFont fs = uiFont(std::max(8.0, m_fontPx - 1));
    const QFontMetrics fm(f);
    const QString top = QStringLiteral("Severance S2E3");
    const QString bottom = QStringLiteral("23:41 / 52:10");
    const int glyph = 14;
    int w = 12 + glyph + 8;
    if (!progress) w += std::max(fm.horizontalAdvance(top), full ? QFontMetrics(fs).horizontalAdvance(bottom) : 0) + 12;
    else w += 70;
    const double h = std::min<double>(bar.height() - 10, full ? 40 : 30);
    const QRectF pill(bar.right() - 72 - w, bar.center().y() - h / 2, w, h);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x2D, 0x2D, 0x2D));
    p.drawRoundedRect(pill, 6, 6);

    // Play glyph.
    const QPointF g(pill.left() + 12 + glyph / 2.0, pill.center().y() - (full ? 4 : 1));
    QPainterPath tri;
    tri.moveTo(g.x() - 4, g.y() - 5.5);
    tri.lineTo(g.x() + 5, g.y());
    tri.lineTo(g.x() - 4, g.y() + 5.5);
    tri.closeSubpath();
    p.setBrush(QColor(0xF2, 0xF2, 0xF2));
    p.drawPath(tri);

    const double tx = pill.left() + 12 + glyph + 8;
    if (!progress) {
        p.setFont(f);
        p.setPen(QColor(0xF2, 0xF2, 0xF2));
        if (full) {
            p.drawText(QRectF(tx, pill.top() + 3, w, h / 2 - 2), Qt::AlignLeft | Qt::AlignVCenter, top);
            p.setFont(fs);
            p.setPen(QColor(0xBB, 0xBB, 0xBB));
            p.drawText(QRectF(tx, pill.center().y() - 2, w, h / 2 - 2), Qt::AlignLeft | Qt::AlignVCenter, bottom);
        } else {
            p.drawText(QRectF(tx, pill.top(), w, h - 3), Qt::AlignLeft | Qt::AlignVCenter, top);
        }
    }
    // Thin progress line along the bottom.
    const QRectF track(pill.left() + 6, pill.bottom() - 4, pill.width() - 12, 2.5);
    p.setBrush(QColor(0x55, 0x55, 0x55));
    p.drawRoundedRect(track, 1.2, 1.2);
    p.setBrush(m_accent);
    p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * 0.45, track.height()), 1.2, 1.2);
}

}  // namespace mrpc::ui
