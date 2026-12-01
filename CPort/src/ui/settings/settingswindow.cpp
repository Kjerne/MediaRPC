// Settings window: frame, field registry, search / mode visibility, load / save.
// The pages themselves are built in settingspages.cpp.

#include "settingswindow.h"

#include "app/config.h"
#include "app/log.h"
#include "app/nowplaying.h"
#include "autostart.h"
#include "envfile.h"
#include "firstrun.h"
#include "settingswidgets.h"
#include "style.h"
#include "version.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace mrpc::ui {

namespace {

constexpr int kLabelWidth = 200;
constexpr int kIndent = 22;

// A wheel over a drop-down or number box that isn't focused scrolls the page
// instead of changing the value under the mouse (F1DockTimers).
class WheelScrollsPage : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (ev->type() == QEvent::Wheel && obj->isWidgetType() && !static_cast<QWidget*>(obj)->hasFocus()) {
            for (QWidget* w = static_cast<QWidget*>(obj)->parentWidget(); w; w = w->parentWidget())
                if (auto* sa = qobject_cast<QAbstractScrollArea*>(w)) {
                    QApplication::sendEvent(sa->verticalScrollBar(), ev);
                    break;
                }
            return true;
        }
        return false;
    }
};

bool isTrue(const QString& v) { return v.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0; }

QSettings uiSettings() { return QSettings(QStringLiteral("Kjerne"), QStringLiteral("MediaRPC")); }

// Extra rules on top of settingsStylesheet() for the cards, chips and header.
QString extraStylesheet() {
    QString css = QStringLiteral(R"(
    QFrame[card="true"] { background:#202033; border:1px solid %OUTLINE%; border-radius:10px; }
    QFrame[card="true"] QLabel { background:transparent; }
    QLabel[cardTitle="true"] { font-size:14px; font-weight:bold; }
    QLabel[pageHeading="true"] { font-size:16px; font-weight:bold; padding-top:14px; }
    QLabel[title="true"] { font-size:17px; font-weight:bold; }
    QLabel[status="true"] { color:%MUTED%; font-size:12px; }
    QLabel[result="ok"] { color:#A6E3A1; font-size:12px; }
    QLabel[result="bad"] { color:%ERROR%; font-size:12px; }
    QLabel[result="busy"] { color:%MUTED%; font-size:12px; }
    QLabel[order="true"] { background:%ACCENT%; color:%ONACCENT%; border-radius:9px; font-size:11px; font-weight:bold; }
    QPushButton[chip="true"] { background:%FIELD%; border:1px solid %OUTLINE%; border-radius:11px; padding:2px 9px;
        font-family:Consolas, 'Cascadia Mono', monospace; font-size:12px; }
    QPushButton[chip="true"]:hover { border-color:%ACCENT%; }
    QPushButton[small="true"] { padding:3px 10px; }
    QPushButton[link="true"] { background:transparent; border:none; color:%ACCENT%; padding:2px 0; text-align:left; }
    QPushButton[link="true"]:hover { text-decoration:underline; }
    QPushButton[swatch="true"] { border:2px solid transparent; border-radius:13px; min-width:22px; max-width:22px;
        min-height:22px; max-height:22px; padding:0; }
    QPushButton[swatch="true"]:checked { border:2px solid %ON%; }
    QToolButton[reset="true"] { background:transparent; border:none; color:%MUTED%; font-family:'Segoe UI Symbol';
        font-size:14px; padding:0 2px; }
    QToolButton[reset="true"]:hover { color:%ACCENT%; }
    QLineEdit[search="true"] { border-radius:14px; padding:4px 10px; }
    QListWidget { background:%FIELD%; color:%ON%; border:1px solid %OUTLINE%; border-radius:6px; padding:4px; outline:0; }
    QListWidget::item { padding:4px 4px; border-radius:4px; }
    QListWidget::item:hover { background:%BUTTON%; }
    QListWidget::item:selected { background:%BUTTONHOVER%; color:%ON%; }
    QListWidget::indicator { width:16px; height:16px; border:1px solid %OUTLINE%; border-radius:3px; background:%FIELD%; }
    QListWidget::indicator:checked { image:url(%TICK%); }
    )");
    // settingsStylesheet() already painted the tick glyph there.
    css.replace(QStringLiteral("%TICK%"), QDir::fromNativeSeparators(QDir::temp().filePath(
                                              QStringLiteral("MediaRPC-ui/check_") + color(Palette::onSurface).name().mid(1) + QStringLiteral(".png"))));
    css.replace(QStringLiteral("%SURFACE%"), QLatin1StringView(Palette::surface))
        .replace(QStringLiteral("%ON%"), QLatin1StringView(Palette::onSurface))
        .replace(QStringLiteral("%MUTED%"), QLatin1StringView(Palette::muted))
        .replace(QStringLiteral("%OUTLINE%"), QLatin1StringView(Palette::outline))
        .replace(QStringLiteral("%FIELD%"), QLatin1StringView(Palette::field))
        .replace(QStringLiteral("%BUTTONHOVER%"), QLatin1StringView(Palette::buttonHover))
        .replace(QStringLiteral("%BUTTON%"), QLatin1StringView(Palette::button))
        .replace(QStringLiteral("%ACCENT%"), QLatin1StringView(Palette::accent))
        .replace(QStringLiteral("%ONACCENT%"), QLatin1StringView(Palette::onAccent))
        .replace(QStringLiteral("%ERROR%"), QLatin1StringView(Palette::error));
    return css;
}

void repolish(QWidget* w) {
    w->style()->unpolish(w);
    w->style()->polish(w);
}

}  // namespace

SettingsWindow::SettingsWindow(const UiContext& ctx, Mode mode, const QString& message, QWidget* parent)
    : QWidget(parent, Qt::Window), m_ctx(ctx), m_mode(mode) {
    setObjectName(QStringLiteral("settingsWindow"));
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_StyledBackground, true);
    setWindowTitle(QStringLiteral("%1 settings (v%2)").arg(QLatin1StringView(APP_TITLE), QLatin1StringView(VERSION)));
    setWindowIcon(QIcon(QStringLiteral(":/icons/MediaRPC_Active.ico")));
    setStyleSheet(settingsStylesheet() + extraStylesheet());
    resize(720, 720);
    setMinimumSize(600, 460);

    m_current = envfile::read();
    m_advanced = uiSettings().value(QStringLiteral("settings/advanced"), false).toBool();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    // Header: title, search (Advanced), Advanced switch.
    auto* head = new QHBoxLayout();
    head->setSpacing(10);
    auto* title = new QLabel(QStringLiteral("Settings"));
    title->setProperty("title", true);
    head->addWidget(title);
    head->addStretch(1);
    m_search = new QLineEdit();
    m_search->setProperty("search", true);
    m_search->setPlaceholderText(QStringLiteral("Search all settings"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedWidth(230);
    m_search->setAccessibleName(QStringLiteral("Search settings"));
    connect(m_search, &QLineEdit::textChanged, this, &SettingsWindow::setSearch);
    head->addWidget(m_search);
    auto* advLabel = new QLabel(QStringLiteral("Advanced"));
    advLabel->setToolTip(QStringLiteral("Show every setting: metadata, image hosting, timing, panel extras, debug."));
    head->addWidget(advLabel);
    m_advSwitch = new Switch();
    m_advSwitch->setAccessibleName(QStringLiteral("Advanced settings"));
    m_advSwitch->setToolTip(advLabel->toolTip());
    m_advSwitch->setChecked(m_advanced);
    connect(m_advSwitch, &QCheckBox::toggled, this, &SettingsWindow::setAdvanced);
    head->addWidget(m_advSwitch);
    root->addLayout(head);

    m_banner = new QLabel();
    m_banner->setWordWrap(true);
    m_banner->setTextFormat(Qt::PlainText);
    m_banner->hide();
    root->addWidget(m_banner);

    auto* tabs = new QHBoxLayout();
    tabs->setSpacing(4);
    m_tabRow = tabs;
    root->addLayout(tabs);

    auto* sa = new QScrollArea();
    sa->setObjectName(QStringLiteral("scroller"));
    sa->setWidgetResizable(true);
    sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* holder = new QWidget();
    holder->setObjectName(QStringLiteral("page"));
    m_stack = new QVBoxLayout(holder);
    m_stack->setContentsMargins(0, 0, 8, 0);
    m_stack->setSpacing(4);
    sa->setWidget(holder);
    root->addWidget(sa, 1);

    // Basic pages, then the Advanced ones.
    buildDiscord();
    buildSources();
    buildLook();
    buildGeneral();
    buildMetadata();
    buildImages();
    buildTuning();
    buildPanelExtras();
    buildDebug();

    m_noResults = hintLabel(QStringLiteral("No setting matches the search."));
    m_noResults->hide();
    m_stack->addWidget(m_noResults);
    m_stack->addStretch(1);
    tabs->addStretch(1);

    // Bottom bar: folder on the left, the actions on the right.
    auto* bar = new QHBoxLayout();
    auto* folder = new QPushButton(QStringLiteral("Open settings folder"));
    folder->setToolTip(QDir::toNativeSeparators(cfg().settingsDir()));
    folder->setAutoDefault(false);
    connect(folder, &QPushButton::clicked, this, [] {
        QDir().mkpath(cfg().settingsDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(cfg().settingsDir()));
    });
    bar->addWidget(folder);
    bar->addStretch(1);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    auto* saveOnly = new QPushButton(QStringLiteral("Save"));
    auto* saveRestart = new QPushButton(m_mode == Mode::FirstRun ? QStringLiteral("Save && start") : QStringLiteral("Save && restart"));
    saveOnly->setToolTip(QStringLiteral("Write the settings. They apply the next time MediaRPC starts."));
    saveRestart->setToolTip(QStringLiteral("Write the settings and restart MediaRPC so they apply now."));
    saveRestart->setDefault(true);
    saveOnly->setAutoDefault(false);
    cancel->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, this, &QWidget::close);
    connect(saveOnly, &QPushButton::clicked, this, [this] { save(false); });
    connect(saveRestart, &QPushButton::clicked, this, [this] { save(true); });
    bar->addWidget(cancel);
    bar->addWidget(saveOnly);
    bar->addWidget(saveRestart);
    root->addLayout(bar);

    // Inputs: the wheel scrolls the page unless the field has focus.
    auto* wheel = new WheelScrollsPage(this);
    for (QWidget* w : findChildren<QWidget*>())
        if (qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w)) {
            w->setFocusPolicy(Qt::StrongFocus);
            w->installEventFilter(wheel);
        }

    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(60);
    connect(&m_previewTimer, &QTimer::timeout, this, &SettingsWindow::updatePreview);
    loadValues();

    m_statusTimer.setInterval(2000);
    connect(&m_statusTimer, &QTimer::timeout, this, &SettingsWindow::refreshStatuses);
    m_statusTimer.start();
    if (m_ctx.nowPlaying) {
        connect(m_ctx.nowPlaying, &NowPlaying::statusChanged, this, &SettingsWindow::refreshDiscordStatus);
        connect(m_ctx.nowPlaying, &NowPlaying::changed, this, &SettingsWindow::schedulePreview);
    }
    refreshDiscordStatus();
    refreshStatuses();
    updatePreview();

    setAdvanced(m_advanced);
    setPage(0);   // Discord (also the first-run page)
    if (m_mode == Mode::FirstRun)
        setMessage(QStringLiteral("Welcome to MediaRPC. Enter your Discord application ID below and turn on the sources you use "
                                  "(Sources tab), then press Save & start."),
                   false);
    if (!message.isEmpty()) setMessage(message, true);
    darkTitleBar(this);
}

// ── building blocks ──────────────────────────────────────────────────────────

QVBoxLayout* SettingsWindow::page(const QString& title, bool advanced) {
    const int index = static_cast<int>(m_pages.size());
    Page pg;
    pg.title = title;
    pg.advanced = advanced;
    pg.w = new QWidget();
    pg.w->setObjectName(QStringLiteral("page"));
    pg.lay = new QVBoxLayout(pg.w);
    pg.lay->setContentsMargins(0, 0, 0, 6);
    pg.lay->setSpacing(10);
    pg.heading = new QLabel(title);
    pg.heading->setProperty("pageHeading", true);
    pg.heading->hide();
    pg.lay->addWidget(pg.heading);
    pg.w->hide();
    m_stack->addWidget(pg.w);
    pg.tab = new PillButton(title, false);
    if (advanced) pg.tab->setToolTip(QStringLiteral("Advanced"));
    connect(pg.tab, &PillButton::clicked, this, [this, index] {
        if (!m_query.isEmpty()) m_search->clear();
        setPage(index);
    });
    m_tabRow->addWidget(pg.tab);
    m_pages << pg;
    return pg.lay;
}

QVBoxLayout* SettingsWindow::block(const QString& title, bool advanced, QWidget* frame) {
    QWidget* w = frame ? frame : new QWidget();
    auto* lay = qobject_cast<QVBoxLayout*>(w->layout());
    if (!lay) {
        lay = new QVBoxLayout(w);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(8);
        if (!title.isEmpty()) lay->addWidget(sectionLabel(title));
    }
    m_pages.last().lay->addWidget(w);
    m_blocks.append({w, static_cast<int>(m_pages.size()) - 1, advanced || m_pages.last().advanced, title.toLower()});
    m_blockLay = lay;
    return lay;
}

QVBoxLayout* SettingsWindow::card(const QString& title, const QString& enableKey, const QString& id, const QString& blurb) {
    auto* frame = new QFrame();
    frame->setProperty("card", true);
    auto* outer = new QVBoxLayout(frame);
    outer->setContentsMargins(14, 12, 14, 12);
    outer->setSpacing(8);
    block(title, false, frame);

    auto* head = new QHBoxLayout();
    head->setSpacing(10);
    outer->addLayout(head);
    add({enableKey, QStringLiteral("Use ") + title, Kind::Custom, QStringLiteral("true")}, head);
    auto* name = new QLabel(title);
    name->setProperty("cardTitle", true);
    head->addWidget(name);
    head->addStretch(1);
    SourceCard c;
    c.id = id;
    c.enableKey = enableKey;
    c.dot = new StatusDot();
    c.status = new QLabel();
    c.status->setProperty("status", true);
    c.test = smallButton(QStringLiteral("Test"), QStringLiteral("Check the connection with the values in this window (no need to save)."));
    head->addWidget(c.dot);
    head->addWidget(c.status);
    head->addWidget(c.test);
    connect(c.test, &QPushButton::clicked, this, [this, id] { testSource(id); });

    auto* body = new QWidget();
    auto* lay = new QVBoxLayout(body);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);
    outer->addWidget(body);
    if (!blurb.isEmpty()) hint(lay, blurb);
    c.result = new QLabel();
    c.result->setWordWrap(true);
    c.result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    c.result->hide();
    outer->addWidget(c.result);
    m_cards << c;
    dependsOn(enableKey, body);
    m_blockLay = lay;
    return lay;
}

QLabel* SettingsWindow::hint(QBoxLayout* p, const QString& text, bool indent) {
    QLabel* l = hintLabel(text);
    if (indent) l->setContentsMargins(kIndent, 0, 0, 0);
    p->addWidget(l);
    if (!m_blocks.isEmpty()) m_blocks.last().text += u'\n' + text.toLower();
    return l;
}

QPushButton* SettingsWindow::smallButton(const QString& text, const QString& tip) {
    auto* b = new QPushButton(text);
    b->setProperty("small", true);
    b->setAutoDefault(false);
    if (!tip.isEmpty()) b->setToolTip(tip);
    return b;
}

QToolButton* SettingsWindow::resetButton(const QString& key) {
    auto* b = new QToolButton();
    b->setProperty("reset", true);
    b->setText(QStringLiteral("↺"));
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    b->setAccessibleName(QStringLiteral("Reset %1 to default").arg(key));
    QSizePolicy sp = b->sizePolicy();
    sp.setRetainSizeWhenHidden(true);
    b->setSizePolicy(sp);
    b->hide();
    connect(b, &QToolButton::clicked, this, [this, key] {
        auto it = m_fields.find(key);
        if (it == m_fields.end()) return;
        applyValue(*it, it->def);
        edited(key);
    });
    return b;
}

void SettingsWindow::item(QWidget* w, const QString& text, bool advanced) {
    const QString t = text.toLower();
    m_items.append({w, static_cast<int>(m_blocks.size()) - 1, advanced, t});
    if (!m_blocks.isEmpty()) m_blocks.last().text += u'\n' + t;
}

void SettingsWindow::advancedOnly(const QString& key) {
    QWidget* row = m_fields.value(key).row;
    for (Item& it : m_items)
        if (it.w == row) it.advanced = true;
}

SettingsWindow::Field& SettingsWindow::add(Field f, QBoxLayout* into) {
    if (!into) into = m_blockLay;
    QWidget* control = nullptr;
    QWidget* row = nullptr;
    if (f.kind == Kind::Custom) {
        // Kind::Custom given to add() = an on/off Switch in a card header.
        auto* s = new Switch();
        s->setToolTip(f.tip.isEmpty() ? f.label : f.tip);
        into->addWidget(s);
        control = row = s;
        f.kind = Kind::Bool;
        connect(s, &QCheckBox::toggled, this, [this, key = f.key] { edited(key); });
    } else {
        row = new QWidget();
        auto* lay = new QHBoxLayout(row);
        lay->setContentsMargins(f.indent ? kIndent : 0, 0, 0, 0);
        lay->setSpacing(8);
        if (f.kind == Kind::Bool) {
            auto* t = new Toggle(f.label, false);
            lay->addWidget(t, 1);
            control = t->box;
            if (!f.tip.isEmpty()) t->setToolTip(f.tip);
            connect(t->box, &QCheckBox::toggled, this, [this, key = f.key] { edited(key); });
        } else {
            auto* label = new QLabel(f.label);
            label->setFixedWidth(kLabelWidth - (f.indent ? kIndent : 0));
            label->setWordWrap(true);
            lay->addWidget(label);
            switch (f.kind) {
            case Kind::Int: {
                auto* s = new QSpinBox();
                s->setRange(f.min, f.max);
                s->setMinimumWidth(110);
                lay->addWidget(s);
                lay->addStretch(1);
                control = s;
                connect(s, &QSpinBox::valueChanged, this, [this, key = f.key] { edited(key); });
                break;
            }
            case Kind::Float: {
                auto* s = new QDoubleSpinBox();
                s->setDecimals(2);
                s->setSingleStep(0.1);
                s->setRange(0, 3600);
                s->setMinimumWidth(110);
                lay->addWidget(s);
                lay->addStretch(1);
                control = s;
                connect(s, &QDoubleSpinBox::valueChanged, this, [this, key = f.key] { edited(key); });
                break;
            }
            case Kind::Choice: {
                auto* c = new QComboBox();
                for (const auto& [val, text] : f.choices) c->addItem(text, val);
                lay->addWidget(c);
                lay->addStretch(1);
                control = c;
                connect(c, &QComboBox::currentIndexChanged, this, [this, key = f.key] { edited(key); });
                break;
            }
            case Kind::Secret: {
                auto* e = new QLineEdit();
                e->setEchoMode(QLineEdit::Password);
                e->setPlaceholderText(f.def);
                auto* reveal = new QPushButton(QStringLiteral("Show"));
                reveal->setProperty("reveal", true);
                reveal->setCheckable(true);
                reveal->setAutoDefault(false);
                reveal->setFocusPolicy(Qt::NoFocus);
                reveal->setToolTip(QStringLiteral("Show or hide the value"));
                connect(reveal, &QPushButton::toggled, e, [e, reveal](bool on) {
                    e->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
                    reveal->setText(on ? QStringLiteral("Hide") : QStringLiteral("Show"));
                });
                lay->addWidget(e, 1);
                lay->addWidget(reveal);
                control = e;
                connect(e, &QLineEdit::textChanged, this, [this, key = f.key] { edited(key); });
                break;
            }
            default: {
                auto* e = new QLineEdit();
                e->setPlaceholderText(f.def);
                lay->addWidget(e, 1);
                control = e;
                connect(e, &QLineEdit::textChanged, this, [this, key = f.key] { edited(key); });
                break;
            }
            }
            if (!f.tip.isEmpty()) {
                label->setToolTip(f.tip);
                control->setToolTip(f.tip);
            }
        }
        f.reset = resetButton(f.key);
        f.reset->setToolTip(f.def.isEmpty() ? QStringLiteral("Reset (clear)")
                                            : QStringLiteral("Reset to default: %1").arg(f.kind == Kind::Bool ? (isTrue(f.def) ? QStringLiteral("on") : QStringLiteral("off")) : f.def));
        lay->addWidget(f.reset);
        into->addWidget(row);
        item(row, f.label + u'\n' + f.key + u'\n' + f.tip);
    }
    control->setAccessibleName(f.key);
    if (row == control && !m_blocks.isEmpty()) m_blocks.last().text += u'\n' + f.label.toLower() + u'\n' + f.key.toLower();
    f.row = row;
    f.control = control;
    m_order << f.key;
    return m_fields[f.key] = std::move(f);
}

SettingsWindow::Field& SettingsWindow::addCustom(const QString& key, const QString& label, const QString& def,
                                                 std::function<QString()> get, std::function<void(const QString&)> set,
                                                 const QString& searchText) {
    Field f;
    f.key = key;
    f.label = label;
    f.kind = Kind::Custom;
    f.def = def;
    f.get = std::move(get);
    f.set = std::move(set);
    if (!m_blocks.isEmpty()) m_blocks.last().text += u'\n' + (label + u'\n' + key + u'\n' + searchText).toLower();
    m_order << key;
    return m_fields[key] = std::move(f);
}

QWidget* SettingsWindow::testRow(QPushButton* button, QLabel* result) {
    auto* w = new QWidget();
    auto* lay = new QHBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(10);
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    lay->addWidget(button);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    result->setOpenExternalLinks(true);
    lay->addWidget(result, 1);
    lay->addStretch(0);
    return w;
}

void SettingsWindow::setResult(QLabel* label, bool ok, const QString& text, bool busy) {
    label->setProperty("result", busy ? QStringLiteral("busy") : ok ? QStringLiteral("ok") : QStringLiteral("bad"));
    label->setText(text);
    label->setVisible(!text.isEmpty());
    repolish(label);
}

void SettingsWindow::dependsOn(const QString& master, QWidget* body) {
    auto* box = qobject_cast<QCheckBox*>(m_fields.value(master).control);
    if (!box || !body) return;
    connect(box, &QCheckBox::toggled, body, &QWidget::setEnabled);
}

void SettingsWindow::edited(const QString& key) {
    if (m_loading) return;
    if (auto it = m_fields.constFind(key); it != m_fields.constEnd() && it->reset) it->reset->setVisible(showReset(*it));
    updatePillPreview();
    updateEmbyAccount();
    schedulePreview();
    refreshStatuses();
}

// ── visibility: mode, page, search ───────────────────────────────────────────

void SettingsWindow::setAdvanced(bool on) {
    m_advanced = on;
    if (m_advSwitch->isChecked() != on) m_advSwitch->setChecked(on);
    uiSettings().setValue(QStringLiteral("settings/advanced"), on);
    m_search->setVisible(on);
    if (!on && !m_query.isEmpty()) m_search->clear();
    if (!on && m_page < m_pages.size() && m_pages[m_page].advanced) m_page = 0;
    refreshVisibility();
}

void SettingsWindow::setSearch(const QString& text) {
    m_query = text.trimmed().toLower();
    refreshVisibility();
}

void SettingsWindow::setPage(int index) {
    index = std::clamp(index, 0, static_cast<int>(m_pages.size()) - 1);
    if (m_pages[index].advanced && !m_advanced) index = 0;
    m_page = index;
    refreshVisibility();
    if (auto* sa = findChild<QScrollArea*>(QStringLiteral("scroller"))) sa->verticalScrollBar()->setValue(0);
}

void SettingsWindow::refreshVisibility() {
    const QString q = m_advanced ? m_query : QString();
    const bool searching = !q.isEmpty();
    auto pageAllowed = [this](int i) { return !m_pages[i].advanced || m_advanced; };

    // Match at the start of a word ("port" finds "Bridge port", not "import").
    const QRegularExpression re(QStringLiteral("(^|[^a-z0-9])") + QRegularExpression::escape(q));
    auto matches = [&](const QString& text) { return text.contains(re); };
    QList<bool> blockMatch(m_blocks.size()), blockItemMatch(m_blocks.size(), false);
    for (int b = 0; b < m_blocks.size(); ++b) blockMatch[b] = !searching || matches(m_blocks[b].text);
    auto allowed = [this](const Item& it) { return (!it.advanced || m_advanced) && !m_condHidden.contains(it.w); };
    if (searching)
        for (const Item& it : std::as_const(m_items))
            if (it.block >= 0 && allowed(it) && matches(it.text)) blockItemMatch[it.block] = true;
    for (const Item& it : std::as_const(m_items)) {
        bool show = allowed(it);
        if (show && searching && it.block >= 0 && blockItemMatch[it.block]) show = matches(it.text);
        it.w->setVisible(show);
    }
    QList<bool> pageHasBlock(m_pages.size(), false);
    for (int b = 0; b < m_blocks.size(); ++b) {
        const Block& bl = m_blocks[b];
        const bool show = (!bl.advanced || m_advanced) && pageAllowed(bl.page) && blockMatch[b];
        bl.w->setVisible(show);
        if (show) pageHasBlock[bl.page] = true;
    }
    bool any = false;
    for (int i = 0; i < m_pages.size(); ++i) {
        const bool show = searching ? pageAllowed(i) && pageHasBlock[i] : i == m_page;
        m_pages[i].w->setVisible(show);
        m_pages[i].heading->setVisible(searching && show);
        m_pages[i].tab->setVisible(pageAllowed(i));
        m_pages[i].tab->setSelected(!searching && i == m_page);
        any = any || show;
    }
    m_noResults->setVisible(searching && !any);
}

// ── values ───────────────────────────────────────────────────────────────────

QString SettingsWindow::storedValue(const Field& f) const { return m_current.value(f.key, f.def); }

void SettingsWindow::applyValue(Field& f, const QString& v) {
    if (f.kind == Kind::Custom) {
        if (f.set) f.set(v);
    } else if (auto* b = qobject_cast<QCheckBox*>(f.control)) {
        b->setChecked(v.isEmpty() ? isTrue(f.def) : isTrue(v));
    } else if (auto* s = qobject_cast<QSpinBox*>(f.control)) {
        bool ok = false;
        const int n = v.toInt(&ok);
        s->setValue(ok ? n : f.def.toInt());
    } else if (auto* d = qobject_cast<QDoubleSpinBox*>(f.control)) {
        bool ok = false;
        const double n = v.toDouble(&ok);
        d->setValue(ok ? n : f.def.toDouble());
    } else if (auto* c = qobject_cast<QComboBox*>(f.control)) {
        int i = c->findData(v.trimmed().toLower());
        if (i < 0 && !v.isEmpty()) {   // keep a value this build doesn't know
            c->addItem(v, v);
            i = c->count() - 1;
        }
        c->setCurrentIndex(i < 0 ? std::max(0, c->findData(f.def)) : i);
    } else if (auto* e = qobject_cast<QLineEdit*>(f.control)) {
        e->setText(v);
    }
}

// Fields whose default is empty (IDs, URLs, keys) are cleared by hand; no reset arrow.
bool SettingsWindow::showReset(const Field& f) const { return !f.def.isEmpty() && !isDefault(f); }

bool SettingsWindow::isDefault(const Field& f) const {
    if (f.kind == Kind::Custom) return f.get && f.get() == f.canonDef;
    if (auto* b = qobject_cast<QCheckBox*>(f.control)) return b->isChecked() == isTrue(f.def);
    if (auto* s = qobject_cast<QSpinBox*>(f.control)) return s->value() == f.def.toInt();
    if (auto* d = qobject_cast<QDoubleSpinBox*>(f.control)) return std::abs(d->value() - f.def.toDouble()) < 1e-9;
    if (auto* c = qobject_cast<QComboBox*>(f.control)) return c->currentData().toString().compare(f.def, Qt::CaseInsensitive) == 0;
    if (auto* e = qobject_cast<QLineEdit*>(f.control)) return e->text().trimmed() == f.def;
    return true;
}

void SettingsWindow::loadValues(const QMap<QString, QString>& overlay) {
    m_loading = true;
    for (Field& f : m_fields) {
        if (!overlay.isEmpty()) {
            if (overlay.contains(f.key)) applyValue(f, overlay.value(f.key));   // import: only the keys the old file sets
            continue;
        }
        if (f.kind == Kind::Custom && f.set && f.get) {
            f.set(f.def);
            f.canonDef = f.get();
            f.set(storedValue(f));
            f.canonStored = f.get();
        } else {
            applyValue(f, storedValue(f));
        }
    }
    m_loading = false;
    // Sync card bodies with their switches and the reset buttons with the values.
    for (const Field& f : std::as_const(m_fields)) {
        if (f.reset) f.reset->setVisible(showReset(f));
        if (auto* b = qobject_cast<QCheckBox*>(f.control)) Q_EMIT b->toggled(b->isChecked());
    }
    showTemplateSource();
    updateButtonsUi();
    updatePillPreview();
    updateEmbyAccount();
    schedulePreview();
}

QString SettingsWindow::formValue(const QString& key) const {
    const Field f = m_fields.value(key);
    const QString stored = storedValue(f);
    if (f.kind == Kind::Custom) {
        const QString v = f.get ? f.get() : stored;
        return v == f.canonStored ? stored : v;
    }
    if (auto* b = qobject_cast<QCheckBox*>(f.control)) {
        // Keep the file's spelling ("True") when the meaning did not change.
        return b->isChecked() == isTrue(stored) && !stored.isEmpty() ? stored : (b->isChecked() ? QStringLiteral("true") : QStringLiteral("false"));
    }
    if (auto* s = qobject_cast<QSpinBox*>(f.control)) {
        bool ok = false;
        const int n = stored.toInt(&ok);
        return ok && n == s->value() ? stored : QString::number(s->value());
    }
    if (auto* d = qobject_cast<QDoubleSpinBox*>(f.control)) {
        bool ok = false;
        const double n = stored.toDouble(&ok);
        return ok && std::abs(n - d->value()) < 1e-9 ? stored : QString::number(d->value());
    }
    if (auto* c = qobject_cast<QComboBox*>(f.control)) {
        const QString v = c->currentData().toString();
        return v.compare(stored.trimmed(), Qt::CaseInsensitive) == 0 ? stored : v;
    }
    if (auto* e = qobject_cast<QLineEdit*>(f.control)) {
        const QString v = e->text().trimmed();
        return v == stored.trimmed() ? stored : v;
    }
    return stored;
}

bool SettingsWindow::hasChanges() const {
    if (m_autostart && m_autostart->box->isChecked() != m_autostartInitial) return true;
    for (const Field& f : std::as_const(m_fields))
        if (formValue(f.key) != storedValue(f)) return true;
    return false;
}

bool SettingsWindow::validate(QString* error) const {
    auto isUrl = [](const QString& v) {
        return v.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || v.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
    };
    const QString id = formValue(QStringLiteral("DISCORD_CLIENT_ID"));
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    if (!id.isEmpty() && !digits.match(id).hasMatch()) {
        *error = QStringLiteral("The Discord application ID is a number (digits only).");
        return false;
    }
    for (const QString key : {QStringLiteral("EMBY_SERVER"), QStringLiteral("SILAGE_SERVER"), QStringLiteral("ZIPLINE_URL")}) {
        const QString v = formValue(key);
        if (!v.isEmpty() && !isUrl(v)) {
            *error = QStringLiteral("%1 must start with http:// or https://.").arg(m_fields.value(key).label);
            return false;
        }
    }
    for (const ButtonKind& b : m_buttonKinds) {
        if (!m_buttonOrder.contains(b.kind)) continue;
        if (b.kind == u"custom") {
            const QString label = m_customLabel->text().trimmed(), url = m_customUrl->text().trimmed();
            if (label.isEmpty() || url.isEmpty() || !isUrl(url)) {
                *error = QStringLiteral("The custom button needs a label and a link that starts with http:// or https://.");
                return false;
            }
            if (label.contains(u',') || label.contains(u'|') || url.contains(u',')) {
                *error = QStringLiteral("The custom button label and link can't contain commas or \"|\".");
                return false;
            }
            if (label.size() > 32) {
                *error = QStringLiteral("Discord allows at most 32 characters in a button label.");
                return false;
            }
        } else if (!b.urlKey.isEmpty()) {
            const QString v = formValue(b.urlKey);
            if (!v.isEmpty() && !isUrl(v)) {
                *error = QStringLiteral("The %1 profile link must start with http:// or https://.").arg(b.label);
                return false;
            }
        }
    }
    const QString accent = formValue(QStringLiteral("PANEL_ACCENT"));
    if (!accent.isEmpty() && !QColor::isValidColorName(accent)) {
        *error = QStringLiteral("The panel accent colour is not a valid colour.");
        return false;
    }
    return true;
}

envfile::Updates SettingsWindow::pendingUpdates() const {
    // ui_settings.py save(): untouched defaults stay out of the file; a key the
    // file has is written (envfile leaves same-value lines byte for byte).
    envfile::Updates updates;
    for (const QString& key : m_order) {
        const Field& f = m_fields[key];
        const QString val = formValue(key);
        const bool inFile = m_current.contains(key);
        if (val == storedValue(f) && !inFile) continue;
        if (val.isEmpty() && !inFile) continue;
        updates.append({key, val});
    }
    return updates;
}

bool SettingsWindow::save(bool restart) {
    QString error;
    if (!validate(&error)) {
        QMessageBox::warning(this, QLatin1StringView(APP_TITLE), error);
        return false;
    }
    const envfile::Updates updates = pendingUpdates();
    if (!QFile::exists(cfg().envPath()) && !firstrun::createDefault()) {
        QMessageBox::critical(this, QLatin1StringView(APP_TITLE), QStringLiteral("Couldn't create %1.").arg(QDir::toNativeSeparators(cfg().envPath())));
        return false;
    }
    if (!envfile::write(updates, {}, &error)) {
        QMessageBox::critical(this, QLatin1StringView(APP_TITLE), QStringLiteral("Couldn't save settings: %1").arg(error));
        return false;
    }
    if (m_autostart) {
        const bool want = m_autostart->box->isChecked();
        // Only touch the Run value when the box changed, or to re-point an entry at this exe.
        if ((want != m_autostartInitial || (want && !autostart::pointsHere())) && !autostart::setEnabled(want))
            QMessageBox::warning(this, QLatin1StringView(APP_TITLE), QStringLiteral("Couldn't change the Start with Windows setting."));
    }
    m_current = envfile::read();
    for (Field& f : m_fields)
        if (f.kind == Kind::Custom && f.get) f.canonStored = f.get();
    m_autostartInitial = autostart::isEnabled();
    mrpcLog() << "Settings saved" << (restart ? "- restarting" : "");
    if (restart && m_ctx.restart) {
        close();
        m_ctx.restart();
        return true;
    }
    QMessageBox::information(this, QLatin1StringView(APP_TITLE), QStringLiteral("Saved. Changes apply after MediaRPC restarts."));
    close();
    return true;
}

void SettingsWindow::importLegacy(const QString& dir) {
    if (dir.isEmpty()) return;
    const QString oldEnv = QDir(dir).filePath(QStringLiteral(".env"));
    if (QFileInfo(oldEnv).absoluteFilePath().compare(QFileInfo(cfg().envPath()).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::information(this, QLatin1StringView(APP_TITLE), QStringLiteral("That is the settings file already in use."));
        return;
    }
    const bool fresh = !QFile::exists(cfg().envPath());
    const QStringList copied = firstrun::importFrom(dir);   // never overwrites
    if (fresh && copied.contains(QStringLiteral(".env"))) {
        // Fresh install: the old file (with its comments) is now ours.
        m_current = envfile::read();
        loadValues();
        setMessage(QStringLiteral("Imported %1 from %2. Check the settings, then press Save.")
                       .arg(copied.join(QStringLiteral(", ")), dir),
                   false);
        return;
    }
    // Settings exist: load the old values into the form; Save writes them.
    QMap<QString, QString> old = envfile::read(oldEnv);
    for (auto it = old.begin(); it != old.end();)
        it = m_fields.contains(it.key()) ? std::next(it) : old.erase(it);
    if (old.isEmpty() && copied.isEmpty()) {
        QMessageBox::information(this, QLatin1StringView(APP_TITLE), QStringLiteral("Nothing to import from that folder."));
        return;
    }
    if (!old.isEmpty()) {
        loadValues(old);
        for (const Field& f : std::as_const(m_fields))
            if (f.reset) f.reset->setVisible(showReset(f));
        showTemplateSource();
        updateButtonsUi();
        updatePillPreview();
        updateEmbyAccount();
        schedulePreview();
    }
    QString msg = QStringLiteral("Loaded %1 setting(s) from %2.").arg(old.size()).arg(dir);
    if (!copied.isEmpty()) msg += QStringLiteral(" Copied %1.").arg(copied.join(QStringLiteral(", ")));
    msg += QStringLiteral(" Review them, then press Save to keep them.");
    setMessage(msg, false);
}

// ── window ───────────────────────────────────────────────────────────────────

void SettingsWindow::setMessage(const QString& message, bool error) {
    m_banner->setText(message);
    m_banner->setProperty("banner", error ? QStringLiteral("error") : QStringLiteral("true"));
    repolish(m_banner);
    m_banner->setVisible(!message.isEmpty());
}

void SettingsWindow::closeEvent(QCloseEvent* e) {
    if (hasChanges()) {
        const auto r = QMessageBox::question(this, QLatin1StringView(APP_TITLE), QStringLiteral("Discard your changes?"),
                                             QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (r != QMessageBox::Discard) {
            e->ignore();
            return;
        }
    }
    m_statusTimer.stop();
    e->accept();
}

void SettingsWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        if (m_search->hasFocus() && !m_search->text().isEmpty()) {
            m_search->clear();
            return;
        }
        close();
        return;
    }
    if (e->matches(QKeySequence::Find) && m_advanced) {
        m_search->setFocus();
        m_search->selectAll();
        return;
    }
    QWidget::keyPressEvent(e);
}

}  // namespace mrpc::ui
