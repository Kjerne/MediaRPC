#include "style.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mrpc::ui {

namespace {

QFont uiFont(double px, bool bold = false) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(qRound(px));
    f.setWeight(bold ? QFont::Bold : QFont::Normal);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

// The stylesheet needs image files for the tick and the chevrons. Paint them as
// PNGs (no Qt Svg dependency) into a temp folder once per run.
QString glyphFile(const QString& name, const QColor& c, const QList<QPointF>& pts) {
    const QString dir = QDir::temp().filePath(QStringLiteral("MediaRPC-ui"));
    QDir().mkpath(dir);
    const QString path = QDir(dir).filePath(name + u'_' + c.name().mid(1) + QStringLiteral(".png"));
    if (!QFile::exists(path)) {
        QImage img(48, 48, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(c, 6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath path2(pts.first() * 2);
        for (qsizetype i = 1; i < pts.size(); ++i) path2.lineTo(pts[i] * 2);
        p.drawPath(path2);
        p.end();
        img.save(path, "PNG");
    }
    return QDir::fromNativeSeparators(path);
}

}  // namespace

void applyAppStyle() {
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette pal;
    const std::pair<QPalette::ColorRole, const char*> colors[] = {
        {QPalette::Window, "#1B1B29"},      {QPalette::WindowText, "#E4E1EC"},    {QPalette::Base, "#24243A"},
        {QPalette::AlternateBase, "#2A2A40"}, {QPalette::Text, "#E4E1EC"},      {QPalette::Button, "#2A2A40"},
        {QPalette::ButtonText, "#E4E1EC"},  {QPalette::Highlight, "#BCC2FF"},   {QPalette::HighlightedText, "#262C67"},
        {QPalette::ToolTipBase, "#24243A"}, {QPalette::ToolTipText, "#E4E1EC"}, {QPalette::PlaceholderText, "#8F8F9E"},
        {QPalette::Link, "#BCC2FF"},        {QPalette::Mid, "#46464F"},         {QPalette::Dark, "#141420"}};
    for (const auto& [role, c] : colors) pal.setColor(role, color(c));
    for (auto role : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
        pal.setColor(QPalette::Disabled, role, color("#6E6E7A"));
    QApplication::setPalette(pal);
    QApplication::setFont(uiFont(13));
}

QString settingsStylesheet() {
    const QString tick = glyphFile(QStringLiteral("check"), color(Palette::onSurface), {{5, 12}, {10, 17}, {20, 7}});
    const QString down = glyphFile(QStringLiteral("down"), color(Palette::muted), {{6, 9}, {12, 15}, {18, 9}});
    const QString up = glyphFile(QStringLiteral("up"), color(Palette::muted), {{6, 15}, {12, 9}, {18, 15}});
    QString css = QStringLiteral(R"(
    QWidget#settingsWindow, QWidget#page { background:%SURFACE%; color:%ON%; }
    QLabel { color:%ON%; background:transparent; }
    QLabel:disabled { color:#6E6E7A; }
    QLabel[hint="true"] { color:%MUTED%; font-size:12px; }
    QLabel[section="true"] { color:%MUTED%; font-size:11px; font-weight:bold; letter-spacing:0.3px; padding-top:10px; }
    QLabel[banner="true"] { background:%FIELD%; border:1px solid %OUTLINE%; border-radius:6px; padding:8px 10px; }
    QLabel[banner="error"] { background:%FIELD%; color:%ERROR%; border:1px solid %ERROR%; border-radius:6px; padding:8px 10px; }
    QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background:%FIELD%; color:%ON%;
        border:1px solid %OUTLINE%; border-radius:6px; padding:4px 6px; min-height:18px;
        selection-background-color:%ACCENT%; selection-color:%ONACCENT%; }
    QComboBox { combobox-popup:0; padding-right:24px; }
    QComboBox:hover, QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover { border-color:%MUTED%; }
    QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color:%ACCENT%; }
    QComboBox:disabled, QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QPushButton:disabled { color:%OUTLINE%; }
    QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:center right; width:22px; border:none; }
    QComboBox::down-arrow { image:url(%DOWN%); width:10px; height:10px; }
    QComboBox QAbstractItemView { background:%FIELD%; color:%ON%; border:1px solid %OUTLINE%; outline:0; padding:2px;
        selection-background-color:%ACCENT%; selection-color:%ONACCENT%; }
    QComboBox QAbstractItemView::item { min-height:24px; padding:2px 8px; }
    QSpinBox, QDoubleSpinBox { padding-right:22px; }
    QSpinBox::up-button, QDoubleSpinBox::up-button { subcontrol-origin:border; subcontrol-position:top right;
        width:20px; border:none; border-left:1px solid %OUTLINE%; border-top-right-radius:6px; background:%BUTTON%; }
    QSpinBox::down-button, QDoubleSpinBox::down-button { subcontrol-origin:border; subcontrol-position:bottom right;
        width:20px; border:none; border-left:1px solid %OUTLINE%; border-bottom-right-radius:6px; background:%BUTTON%; }
    QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
    QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background:#383852; }
    QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image:url(%UP%); width:9px; height:9px; }
    QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image:url(%DOWN%); width:9px; height:9px; }
    QToolTip { background:%FIELD%; color:%ON%; border:1px solid %OUTLINE%; padding:4px 6px; }
    QCheckBox { color:%ON%; spacing:8px; background:transparent; }
    QCheckBox::indicator { width:16px; height:16px; border:1px solid %OUTLINE%; border-radius:3px; background:%FIELD%; }
    QCheckBox::indicator:hover { border-color:%MUTED%; }
    QCheckBox::indicator:checked { image:url(%TICK%); }
    QCheckBox::indicator:disabled { background:transparent; }
    QPushButton { background:%BUTTON%; color:%ON%; border:1px solid %OUTLINE%; border-radius:6px; padding:5px 12px; }
    QPushButton:hover { background:%BUTTONHOVER%; }
    QPushButton:default { background:%ACCENT%; color:%ONACCENT%; border:none; }
    QPushButton[reveal="true"] { padding:4px 8px; min-width:40px; }
    QScrollArea { background:transparent; border:none; }
    QScrollBar:vertical { background:transparent; width:10px; margin:0; }
    QScrollBar::handle:vertical { background:%OUTLINE%; border-radius:4px; min-height:24px; margin:1px; }
    QScrollBar::handle:vertical:hover { background:%MUTED%; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }
    )");
    css.replace(QStringLiteral("%SURFACE%"), QLatin1StringView(Palette::surface))
        .replace(QStringLiteral("%ON%"), QLatin1StringView(Palette::onSurface))
        .replace(QStringLiteral("%MUTED%"), QLatin1StringView(Palette::muted))
        .replace(QStringLiteral("%OUTLINE%"), QLatin1StringView(Palette::outline))
        .replace(QStringLiteral("%FIELD%"), QLatin1StringView(Palette::field))
        .replace(QStringLiteral("%BUTTONHOVER%"), QLatin1StringView(Palette::buttonHover))
        .replace(QStringLiteral("%BUTTON%"), QLatin1StringView(Palette::button))
        .replace(QStringLiteral("%ACCENT%"), QLatin1StringView(Palette::accent))
        .replace(QStringLiteral("%ONACCENT%"), QLatin1StringView(Palette::onAccent))
        .replace(QStringLiteral("%ERROR%"), QLatin1StringView(Palette::error))
        .replace(QStringLiteral("%TICK%"), tick)
        .replace(QStringLiteral("%DOWN%"), down)
        .replace(QStringLiteral("%UP%"), up);
    return css;
}

void darkTitleBar(QWidget* window) {
#ifdef Q_OS_WIN
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto fn = [] {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        return dwm ? reinterpret_cast<SetAttr>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) : nullptr;
    }();
    if (!fn || !window) return;
    const BOOL on = TRUE;
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    for (DWORD attr : {20u, 19u})   // DWMWA_USE_IMMERSIVE_DARK_MODE (new, old builds)
        if (SUCCEEDED(fn(hwnd, attr, &on, sizeof(on)))) break;
#else
    Q_UNUSED(window);
#endif
}

// ── PillButton ───────────────────────────────────────────────────────────────

PillButton::PillButton(const QString& text, bool selected, QWidget* parent)
    : QWidget(parent), m_text(text), m_selected(selected) {
    const QFontMetrics fm(uiFont(12.5));
    setFixedHeight(30);
    setFixedWidth(fm.horizontalAdvance(text) + 20);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName(text + QStringLiteral(" tab"));
}

void PillButton::setSelected(bool on) {
    m_selected = on;
    update();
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
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    if (m_selected) {
        p.setPen(Qt::NoPen);
        p.setBrush(color(Palette::accent));
        p.drawRoundedRect(r, 6, 6);
        p.setPen(color(Palette::onAccent));
    } else {
        QColor hoverFill = color(Palette::onSurface);
        hoverFill.setAlphaF(0.08f);
        p.setPen(QPen(m_hover ? color(Palette::muted) : color(Palette::outline), 1));
        p.setBrush(m_hover ? hoverFill : QColor(Qt::transparent));
        p.drawRoundedRect(r, 6, 6);
        p.setPen(color(Palette::onSurface));
    }
    p.setFont(uiFont(12.5));
    p.drawText(rect(), Qt::AlignCenter, m_text);
}

// ── Toggle ───────────────────────────────────────────────────────────────────

Toggle::Toggle(const QString& text, bool checked, QWidget* parent) : QWidget(parent) {
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    box = new QCheckBox();
    box->setChecked(checked);
    box->setAccessibleName(text);
    label = new QLabel(text);
    label->setWordWrap(true);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    lay->addWidget(box, 0, Qt::AlignTop);
    lay->addWidget(label, 1);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
}

void Toggle::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && isEnabled() && rect().contains(e->position().toPoint())) box->toggle();
}

QLabel* sectionLabel(const QString& text) {
    auto* l = new QLabel(text.toUpper());
    l->setProperty("section", true);
    return l;
}

QLabel* hintLabel(const QString& text) {
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    l->setProperty("hint", true);
    return l;
}

}  // namespace mrpc::ui
