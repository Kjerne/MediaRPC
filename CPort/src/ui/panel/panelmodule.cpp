// UI module: the tray popup Now Playing panel (default) and the optional taskbar
// pill. Wiring only; the pieces live in popup / panel / taskbar_pill.
//
// .env keys (read once at start, written back by the tray / pill menu toggles):
//   PILL_ENABLED=false     show the taskbar pill
//   PILL_STYLE=full        full | compact | progress
//   PILL_SHOW_IDLE=false   keep the pill visible when nothing plays
//   PILL_LOOK=taskbar      taskbar (Windows colours, no background) | panel (dark pill)
//   PILL_OFFSET=0          px further left of the tray (drag the pill to change)
//   PILL_AUTO_DOCK=true    sit beside other apps' taskbar widgets
//   PILL_FONT_PX=12        max text size
//   PANEL_ACCENT, PANEL_SCALE, PANEL_ANIMATIONS: panel look

#include "app/config.h"
#include "app/log.h"
#include "app/nowplaying.h"
#include "app/tray.h"
#include "popup.h"
#include "taskbar_pill.h"
#include "ui/settings/envfile.h"
#include "ui/uimodule.h"

#include <QActionGroup>
#include <QMenu>
#include <QPointer>
#include <QTimer>

namespace mrpc::panel {

class PanelModule : public UiModule {
    Q_OBJECT
public:
    ~PanelModule() override {
        delete m_popup;
        delete m_pill;
    }
    QString id() const override { return QStringLiteral("panel"); }

    void start(const UiContext& ctx) override {
        m_ctx = ctx;
        m_popup = new TrayPopup(ctx);
        if (ctx.tray)
            connect(ctx.tray, &Tray::leftClicked, this, [this] { m_popup->toggle(trayRect()); });

        // ── taskbar pill ──
        PillOptions o;
        o.style = pill::parseStyle(cfg().str(QStringLiteral("PILL_STYLE"), QStringLiteral("full")));
        o.showIdle = cfg().flag(QStringLiteral("PILL_SHOW_IDLE"), false);
        o.look = cfg().str(QStringLiteral("PILL_LOOK"), QStringLiteral("taskbar")).toLower();
        o.offset = cfg().integer(QStringLiteral("PILL_OFFSET"), 0);
        o.autoDock = cfg().flag(QStringLiteral("PILL_AUTO_DOCK"), true);
        o.fontPx = std::clamp(cfg().number(QStringLiteral("PILL_FONT_PX"), 12), 8.0, 24.0);
        m_pill = new TaskbarPill([this] { return trayRect(); });
        m_pill->setOptions(o);
        connect(m_pill, &TaskbarPill::clicked, this, [this] {
            if (m_popup->isVisible()) m_popup->hideAnimated();
            else m_popup->showAt(trayRect());
        });
        connect(m_pill, &TaskbarPill::menuRequested, this, &PanelModule::pillMenu);
        connect(m_pill, &TaskbarPill::offsetChanged, this,
                [](int off) { save({{QStringLiteral("PILL_OFFSET"), QString::number(off)}}); });

        m_pillTick.setInterval(1000);
        connect(&m_pillTick, &QTimer::timeout, this, &PanelModule::updatePill);
        connect(ctx.nowPlaying, &NowPlaying::changed, this, &PanelModule::updatePill);
        connect(ctx.nowPlaying, &NowPlaying::statusChanged, this, &PanelModule::updatePill);

        if (ctx.tray) {
            m_pillAction = ctx.tray->addMenuAction(QStringLiteral("Show taskbar pill"));
            m_pillAction->setCheckable(true);
            connect(m_pillAction, &QAction::toggled, this, [this](bool on) { setPillEnabled(on, true); });
        }
        const bool enabled = cfg().flag(QStringLiteral("PILL_ENABLED"), false);
        if (m_pillAction) {
            const QSignalBlocker block(m_pillAction);
            m_pillAction->setChecked(enabled);
        }
        setPillEnabled(enabled, false);
    }

    void stop() override {
        if (m_pill) m_pill->stop();
        m_pillTick.stop();
    }

private:
    QRect trayRect() const {
        return m_ctx.tray ? m_ctx.tray->icon()->geometry() : QRect();
    }

    // .env writer shared with the settings window (ui/settings/envfile).
    static void save(const envfile::Updates& updates) {
        QString err;
        if (!envfile::write(updates, {}, &err)) mrpcLog() << "panel: could not write .env:" << err;
    }

    void setPillEnabled(bool on, bool persist) {
        if (persist) save({{QStringLiteral("PILL_ENABLED"), on ? QStringLiteral("true") : QStringLiteral("false")}});
        if (m_pillAction && m_pillAction->isChecked() != on) {
            const QSignalBlocker block(m_pillAction);
            m_pillAction->setChecked(on);
        }
        if (on) {
            updatePill();
            m_pill->start();
        } else {
            m_pill->stop();
            m_pillTick.stop();
        }
    }

    void updatePill() {
        if (!m_pill->running()) return;
        const NowPlaying* np = m_ctx.nowPlaying;
        pill::Input in;
        in.active = np->active();
        in.presencePaused = np->presencePaused();
        if (in.active) {
            const Activity& a = np->activity();
            in.title = a.details;
            in.state = a.state;
            in.service = np->sourceLabel();
            in.paused = a.paused;
            in.position = np->positionNow();
            in.duration = a.durationS;
        }
        const PillOptions& o = m_pill->options();
        pill::State st = pill::state(in, o.style, o.showIdle);
        // Subtle hint of the Discord state on the glyph: grey held, red offline.
        switch (np->discordState()) {
        case NowPlaying::DiscordState::Held: st.glyphTint = QColor(0x80, 0x84, 0x8E); break;
        case NowPlaying::DiscordState::Offline: st.glyphTint = QColor(0xF2, 0x3F, 0x43); break;
        default: break;
        }
        m_pill->setState(st);
        const bool live = in.active && !in.paused && in.position >= 0;
        if (live && !m_pillTick.isActive()) m_pillTick.start();
        else if (!live && m_pillTick.isActive()) m_pillTick.stop();
    }

    void pillMenu(const QPoint& pos) {
        auto* menu = new QMenu();
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(QStringLiteral("Open Now Playing"), this, [this] { m_popup->showAt(trayRect()); });
        menu->addSeparator();
        auto* group = new QActionGroup(menu);
        const PillOptions cur = m_pill->options();
        const std::pair<pill::Style, QString> styles[] = {{pill::Style::Full, QStringLiteral("full")},
                                                         {pill::Style::Compact, QStringLiteral("compact")},
                                                         {pill::Style::Progress, QStringLiteral("progress")}};
        const QString labels[] = {QStringLiteral("Title and time"), QStringLiteral("Title only"),
                                  QStringLiteral("Progress bar only")};
        for (int i = 0; i < 3; ++i) {
            QAction* a = menu->addAction(labels[i]);
            a->setCheckable(true);
            a->setChecked(cur.style == styles[i].first);
            group->addAction(a);
            const auto style = styles[i];
            connect(a, &QAction::triggered, this, [this, style] {
                PillOptions o = m_pill->options();
                o.style = style.first;
                m_pill->setOptions(o);
                save({{QStringLiteral("PILL_STYLE"), style.second}});
                updatePill();
            });
        }
        menu->addSeparator();
        QAction* idle = menu->addAction(QStringLiteral("Show when nothing plays"));
        idle->setCheckable(true);
        idle->setChecked(cur.showIdle);
        connect(idle, &QAction::toggled, this, [this](bool on) {
            PillOptions o = m_pill->options();
            o.showIdle = on;
            m_pill->setOptions(o);
            save({{QStringLiteral("PILL_SHOW_IDLE"), on ? QStringLiteral("true") : QStringLiteral("false")}});
            updatePill();
        });
        if (cur.offset != 0) {
            menu->addAction(QStringLiteral("Reset position"), this, [this] {
                PillOptions o = m_pill->options();
                o.offset = 0;
                m_pill->setOptions(o);
                save({{QStringLiteral("PILL_OFFSET"), std::nullopt}});
            });
        }
        menu->addSeparator();
        menu->addAction(QStringLiteral("Hide taskbar pill"), this, [this] { setPillEnabled(false, true); });
        menu->popup(pos);
    }

    UiContext m_ctx;
    QPointer<TrayPopup> m_popup;
    QPointer<TaskbarPill> m_pill;
    QAction* m_pillAction = nullptr;
    QTimer m_pillTick;
};

}  // namespace mrpc::panel

using mrpc::panel::PanelModule;
MRPC_REGISTER_UI(PanelModule)

#include "panelmodule.moc"
