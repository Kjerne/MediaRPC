#include "theme.h"

#include "app/config.h"

#include <QFontDatabase>

namespace mrpc::panel {

const Theme& Theme::get() {
    static const Theme t = [] {
        Theme out;
        const QString acc = cfg().str(QStringLiteral("PANEL_ACCENT"));
        if (QColor::isValidColorName(acc)) out.accent = QColor::fromString(acc).name().toUpper();
        out.scale = std::clamp(cfg().integer(QStringLiteral("PANEL_SCALE"), 100), 70, 200) / 100.0;
        return out;
    }();
    return t;
}

QString Theme::onAccent() const {
    return QColor::fromString(accent).lightnessF() > 0.55 ? QStringLiteral("#262C67") : QStringLiteral("#F4F4FF");
}

QFont Theme::font(double size, bool bold) const {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")});
    f.setPixelSize(std::max(6, static_cast<int>(std::nearbyint(size * scale))));
    f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QFont Theme::icons(double size) const {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
    f.setPixelSize(std::max(6, static_cast<int>(std::nearbyint(size * scale))));
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QColor alpha(QColor c, double a) {
    c.setAlphaF(static_cast<float>(a));
    return c;
}

QColor alpha(const QString& color, double a) { return alpha(QColor::fromString(color), a); }

QIcon appIcon() {
    static const QIcon icon(QStringLiteral(":/icons/MediaRPC_Active.ico"));
    return icon;
}

QString fmtTime(double seconds) {
    if (seconds < 0) return QStringLiteral("--:--");
    const qint64 s = static_cast<qint64>(seconds);
    const qint64 h = s / 3600, m = (s % 3600) / 60, sec = s % 60;
    if (h > 0) return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QChar(u'0')).arg(sec, 2, 10, QChar(u'0'));
    return QStringLiteral("%1:%2").arg(m).arg(sec, 2, 10, QChar(u'0'));
}

}  // namespace mrpc::panel
