#include "panel.h"

#include "app/config.h"
#include "app/nowplaying.h"

#include <QBoxLayout>
#include <QDateTime>
#include <QKeyEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>

namespace mrpc::panel {

namespace {
constexpr int POSTER_CACHE = 24;
constexpr qint64 POSTER_MAX_BYTES = 8 * 1024 * 1024;

// Banner: accent-tinted rounded box.
class Banner : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& t = Theme::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(alpha(t.accent, 0.45), 1));
        p.setBrush(alpha(t.accent, 0.12));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), t.px(8), t.px(8));
    }
};
}  // namespace

// Row of "● Emby  ● Plezy  ● Silo  ● Browser" connection dots.
//   green = showing now / extension connected, amber = a problem, grey = idle.
void SourceDots::setDots(const QList<Dot>& dots) {
    if (dots.size() == m_dots.size()) {
        bool same = true;
        for (qsizetype i = 0; i < dots.size() && same; ++i)
            same = dots[i].label == m_dots[i].label && dots[i].color == m_dots[i].color && dots[i].tip == m_dots[i].tip;
        if (same) return;
    }
    m_dots = dots;
    QStringList tips;
    for (const Dot& d : m_dots) tips << d.label + QStringLiteral(": ") + d.tip;
    setToolTip(tips.join(u'\n'));
    update();
}

QSize SourceDots::sizeHint() const { return {Theme::get().px(200), Theme::get().px(18)}; }

void SourceDots::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f = font();
    f.setPointSizeF(10.5);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const double d = t.px(7), gap = t.px(5), between = t.px(14);
    double x = 0;
    const double cy = height() / 2.0;
    for (const Dot& dot : m_dots) {
        p.setPen(Qt::NoPen);
        p.setBrush(dot.color);
        p.drawEllipse(QRectF(x, cy - d / 2, d, d));
        x += d + gap;
        p.setPen(QColor::fromString(t.muted));
        const double w = fm.horizontalAdvance(dot.label);
        p.drawText(QRectF(x, 0, w + 1, height()), Qt::AlignVCenter | Qt::AlignLeft, dot.label);
        x += w + between;
    }
}

void NowPanel::refreshSources() {
    if (!m_sources || !m_sources->isVisible() || !m_ctx.sourceStatuses) return;
    const QList<SourceStatus> st = m_ctx.sourceStatuses();
    const QColor green(0x23, 0xA5, 0x5A), amber(0xF0, 0xB2, 0x32), grey(0x80, 0x84, 0x8E);
    auto find = [&](const QString& id) -> const SourceStatus* {
        for (const SourceStatus& s : st)
            if (s.id == id) return &s;
        return nullptr;
    };
    QList<SourceDots::Dot> dots;
    auto add = [&](const QString& id, const QString& label) {
        const SourceStatus* s = find(id);
        if (!s) return;   // source not built in
        SourceDots::Dot dot{label, grey, QStringLiteral("idle")};
        const bool browsing = id == u"emby" && find(QStringLiteral("emby-browsing")) && find(QStringLiteral("emby-browsing"))->active;
        if (s->active || browsing) {
            dot.color = green;
            dot.tip = browsing && !s->active ? QStringLiteral("showing browsing") : QStringLiteral("showing now");
        } else if (s->peerOnline.has_value()) {
            dot.color = *s->peerOnline ? green : grey;
            dot.tip = *s->peerOnline ? QStringLiteral("extension connected") : QStringLiteral("extension not connected");
        } else if (!s->problem.isEmpty()) {
            dot.color = amber;
            dot.tip = s->problem;
        }
        if (s->active && s->peerOnline.value_or(false)) dot.tip = QStringLiteral("showing now, extension connected");
        dots << dot;
    };
    add(QStringLiteral("emby"), QStringLiteral("Emby"));
    add(QStringLiteral("plezy"), QStringLiteral("Plezy"));
    add(QStringLiteral("silage"), QStringLiteral("Silo"));
    add(QStringLiteral("browser"), QStringLiteral("Browser"));
    add(QStringLiteral("netflixapp"), QStringLiteral("Netflix app"));
    add(QStringLiteral("disneyapp"), QStringLiteral("Disney+ app"));
    m_sources->setDots(dots);
}

NowPanel::NowPanel(const UiContext& ctx, QWidget* parent) : QWidget(parent), m_ctx(ctx) {
    setFocusPolicy(Qt::StrongFocus);
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, &NowPanel::tick);
    build();
    connect(m_ctx.nowPlaying, &NowPlaying::changed, this, &NowPanel::onChanged);
    connect(m_ctx.nowPlaying, &NowPlaying::statusChanged, this, &NowPanel::onStatus);
    onChanged();
    onStatus();
}

void NowPanel::build() {
    const Theme& t = Theme::get();
    auto* root = new QVBoxLayout(this);
    const int pad = t.px(14);
    root->setContentsMargins(pad, t.px(12), pad, t.px(12));
    root->setSpacing(t.px(10));

    // ── header ──
    auto* header = new QHBoxLayout();
    header->setSpacing(t.px(10));
    m_avatar = new Avatar(36);
    header->addWidget(m_avatar, 0, Qt::AlignVCenter);
    auto* who = new QVBoxLayout();
    who->setContentsMargins(0, 0, 0, 0);
    who->setSpacing(t.px(1));
    who->addStretch(1);
    m_name = new Text(QString(), 13.5, true, t.onSurface, Qt::AlignLeft);
    who->addWidget(m_name);
    m_statusLine = new Text(QString(), 11.5, false, t.muted, Qt::AlignLeft);
    who->addWidget(m_statusLine);
    who->addStretch(1);
    header->addLayout(who, 1);
    header->addSpacing(t.px(2));
    m_pinBtn = new IconButton(glyph::PIN, QStringLiteral("Pin (keep open when clicking elsewhere)"), 13);
    connect(m_pinBtn, &IconButton::clicked, this, [this] {
        setPinned(!m_pinned);
        Q_EMIT pinToggled(m_pinned);
    });
    header->addWidget(m_pinBtn);
    auto* minBtn = new IconButton(glyph::MINIMIZE, QStringLiteral("Hide (Esc)"), 13);
    connect(minBtn, &IconButton::clicked, this, &NowPanel::closeRequested);
    header->addWidget(minBtn);
    root->addLayout(header);
    root->addWidget(new Divider());

    // ── update banner ──
    m_banner = new Banner();
    auto* bl = new QHBoxLayout(m_banner);
    bl->setContentsMargins(t.px(12), t.px(8), t.px(8), t.px(8));
    bl->setSpacing(t.px(8));
    m_bannerText = new Text(QString(), 12.5, true, t.onSurface);
    bl->addWidget(m_bannerText, 1);
    auto* install = new PillButton(QStringLiteral("Install"), glyph::DOWNLOAD, true);
    install->setToolTip(QStringLiteral("Download and install the update (MediaRPC restarts)"));
    connect(install, &PillButton::clicked, this, [this] {
        if (m_ctx.installUpdate) m_ctx.installUpdate();
    });
    bl->addWidget(install);
    m_banner->hide();
    root->addWidget(m_banner);

    // ── body ──
    m_stack = new QStackedWidget();
    auto* playing = new QWidget();
    auto* pl = new QHBoxLayout(playing);
    pl->setContentsMargins(0, 0, 0, 0);
    pl->setSpacing(t.px(14));
    m_poster = new Poster();
    pl->addWidget(m_poster, 0, Qt::AlignTop);
    auto* col = new QVBoxLayout();
    col->setContentsMargins(0, t.px(2), 0, 0);
    col->setSpacing(t.px(4));
    m_service = new Text(QString(), 10.5, true, t.accent, Qt::AlignLeft, 0.8);
    col->addWidget(m_service);
    m_title = new WrapText(17, true, t.onSurface, 2);
    col->addWidget(m_title);
    m_state = new WrapText(12.5, false, t.muted, 2);
    col->addWidget(m_state);
    col->addStretch(1);
    m_pausedNote = new Text(QStringLiteral("Presence paused: hidden on Discord"), 11, false, t.error);
    col->addWidget(m_pausedNote);
    auto* playRow = new QHBoxLayout();
    playRow->setSpacing(t.px(6));
    m_playGlyph = new QLabel();
    m_playGlyph->setFont(t.icons(11));
    m_playGlyph->setStyleSheet(QStringLiteral("color:%1;background:transparent;").arg(t.accent));
    playRow->addWidget(m_playGlyph);
    m_playText = new Text(QString(), 11.5, false, t.onSurface);
    playRow->addWidget(m_playText, 1);
    col->addLayout(playRow);
    m_bar = new ProgressBar();
    col->addWidget(m_bar);
    auto* times = new QHBoxLayout();
    times->setSpacing(0);
    m_elapsed = new Text(QString(), 11, false, t.muted, Qt::AlignLeft);
    m_total = new Text(QString(), 11, false, t.muted, Qt::AlignRight);
    times->addWidget(m_elapsed, 1);
    times->addWidget(m_total, 1);
    col->addLayout(times);
    pl->addLayout(col, 1);
    m_stack->addWidget(playing);

    auto* idle = new QWidget();
    auto* il = new QVBoxLayout(idle);
    il->setContentsMargins(0, t.px(6), 0, t.px(6));
    il->setSpacing(t.px(6));
    il->addStretch(1);
    auto* bigIcon = new QLabel();
    bigIcon->setPixmap(appIcon().pixmap(t.px(44), t.px(44)));
    bigIcon->setAlignment(Qt::AlignCenter);
    il->addWidget(bigIcon);
    m_idleTitle = new Text(QStringLiteral("Nothing playing"), 17, true, t.onSurface, Qt::AlignHCenter);
    il->addWidget(m_idleTitle);
    m_idleStatus = new WrapText(12, false, t.muted, 3);
    m_idleStatus->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    il->addWidget(m_idleStatus);
    il->addStretch(1);
    m_stack->addWidget(idle);
    root->addWidget(m_stack, 1);

    // ── source connection dots ──
    // Off by default (PANEL_SOURCE_DOTS); Settings > Sources always shows them.
    m_sources = new SourceDots();
    root->addWidget(m_sources);
    m_sources->setVisible(cfg().flag(QStringLiteral("PANEL_SOURCE_DOTS"), false));
    refreshSources();

    // ── footer ──
    root->addWidget(new Divider());
    auto* foot = new QHBoxLayout();
    foot->setSpacing(t.px(6));
    auto* refresh = new PillButton(QStringLiteral("Refresh"), glyph::REFRESH);
    refresh->setToolTip(QStringLiteral("Reconnect to Discord and push the presence again (R)"));
    connect(refresh, &PillButton::clicked, this, [this] {
        if (m_ctx.refresh) m_ctx.refresh();
    });
    foot->addWidget(refresh);
    m_pauseBtn = new PillButton(QStringLiteral("Pause presence"), glyph::HIDE);
    connect(m_pauseBtn, &PillButton::clicked, this, [this] {
        if (m_ctx.setPresencePaused) m_ctx.setPresencePaused(!m_ctx.nowPlaying->presencePaused());
    });
    foot->addWidget(m_pauseBtn);
    foot->addStretch(1);
    auto* settings = new IconButton(glyph::SETTINGS, QStringLiteral("Settings (Ctrl+,)"), 15);
    connect(settings, &IconButton::clicked, this, [this] {
        Q_EMIT closeRequested();
        if (m_ctx.openSettings) m_ctx.openSettings();
    });
    foot->addWidget(settings);
    root->addLayout(foot);
}

void NowPanel::setPinned(bool on) {
    m_pinned = on;
    m_pinBtn->setIcon(on ? glyph::PINNED : glyph::PIN);
    m_pinBtn->setActive(on);
}

void NowPanel::setTicking(bool on) {
    if (on) {
        tick();
        m_tick.start();
    } else {
        m_tick.stop();
    }
}

void NowPanel::onChanged() {
    const NowPlaying* np = m_ctx.nowPlaying;
    if (!np->active()) {
        m_stack->setCurrentIndex(1);
        m_posterUrl.clear();
        onStatus();   // also refreshes the profile
        return;
    }
    m_stack->setCurrentIndex(0);
    const Activity& a = np->activity();
    QString service = np->sourceLabel().toUpper();
    if (!a.smallText.isEmpty() && a.smallText != np->sourceLabel()) service += QStringLiteral(" · ") + a.smallText.toUpper();
    m_service->setText(service);
    m_title->setFullText(a.details.isEmpty() ? np->sourceLabel() : a.details);
    m_state->setFullText(a.state);
    m_state->setVisible(!a.state.isEmpty());
    m_playGlyph->setText(QString(QChar(a.paused ? glyph::PAUSE : glyph::PLAY)));
    m_playText->setText(a.paused ? QStringLiteral("Paused") : QStringLiteral("Playing"));
    loadPoster(a.largeImage);
    tick();
    updateProfile();
}

void NowPanel::tick() {
    refreshSources();   // 1 s while the popup is open
    const NowPlaying* np = m_ctx.nowPlaying;
    if (!np->active()) return;
    const Activity& a = np->activity();
    const double pos = np->positionNow();
    double dur = a.durationS;
    // Some sources only give Discord timestamps; derive from those when the UI fields are missing.
    double p = pos;
    if (p < 0 && a.start) {
        const double now = QDateTime::currentSecsSinceEpoch();
        p = now - double(*a.start);
        if (dur <= 0 && a.end) dur = double(*a.end - *a.start);
    }
    const bool known = p >= 0;
    m_bar->setVisible(known && dur > 0);
    m_bar->setFraction(dur > 0 ? p / dur : -1);
    m_bar->setDimmed(a.paused);
    m_elapsed->setVisible(known);
    m_total->setVisible(known);
    m_elapsed->setText(fmtTime(p));
    m_total->setText(dur > 0 ? fmtTime(dur) : QString());
}

void NowPanel::onStatus() {
    const NowPlaying* np = m_ctx.nowPlaying;
    const bool discord = np->discordConnected();
    updateProfile();
    refreshSources();

    const bool paused = np->presencePaused();
    m_pauseBtn->setText(paused ? QStringLiteral("Resume presence") : QStringLiteral("Pause presence"),
                        paused ? glyph::VIEW : glyph::HIDE);
    m_pauseBtn->setToolTip(paused ? QStringLiteral("Show your activity on Discord again")
                                  : QStringLiteral("Stop showing your activity on Discord"));
    m_pausedNote->setVisible(paused);

    QString status;
    if (paused) status = QStringLiteral("Presence paused. Nothing is shown on Discord until you resume.");
    else if (!discord) status = QStringLiteral("Discord not connected. MediaRPC keeps retrying in the background.");
    else status = QStringLiteral("Waiting for Emby, Plezy, Silo or the browser extension.");
    m_idleStatus->setFullText(status);
    m_idleTitle->setText(QStringLiteral("Nothing playing"));

    const QString ver = np->updateVersion();
    const bool had = m_banner->isVisible();
    m_bannerText->setText(ver.isEmpty() ? QString() : QStringLiteral("Update %1 available").arg(ver));
    m_banner->setVisible(!ver.isEmpty());
    if (had != !ver.isEmpty()) Q_EMIT contentResized();
}

void NowPanel::updateProfile() {
    const NowPlaying* np = m_ctx.nowPlaying;
    const DiscordUser& u = np->discordUser();
    const NowPlaying::DiscordState st = np->discordState();
    const char* dot = "#F23F43";
    QString stateText;
    switch (st) {
    case NowPlaying::DiscordState::Offline:
        dot = "#F23F43";
        stateText = QStringLiteral("Offline: Discord is not running or not reachable");
        break;
    case NowPlaying::DiscordState::Online:
        dot = "#23A55A";
        stateText = QStringLiteral("Online: connected, nothing shown");
        break;
    case NowPlaying::DiscordState::Live:
        dot = nullptr;   // panel accent (Discord's streaming purple is too dark here)
        stateText = QStringLiteral("Live: shown on your Discord profile");
        break;
    case NowPlaying::DiscordState::Held:
        dot = "#80848E";
        stateText = np->presencePaused() ? QStringLiteral("Held: presence paused")
                                         : QStringLiteral("Held: this item is hidden from Discord");
        break;
    }
    m_avatar->setDotColor(dot ? QColor::fromString(QLatin1StringView(dot)) : QColor::fromString(Theme::get().accent));

    if (u.valid()) {
        m_name->setText(u.displayName());
        m_statusLine->setText(np->statusLine());
    } else {
        m_name->setText(QStringLiteral("MediaRPC"));
        m_statusLine->setText(st == NowPlaying::DiscordState::Offline ? QStringLiteral("Discord not connected")
                                                                       : np->statusLine());
    }

    QStringList tip{stateText};
    if (u.valid()) {
        QString who = QStringLiteral("Discord: ") + u.displayName();
        if (!u.username.isEmpty() && u.username != u.displayName()) who += QStringLiteral(" (@%1)").arg(u.username);
        if (!np->discordConnected()) who += QStringLiteral(", last seen");
        tip << who;
    } else {
        tip << QStringLiteral("Discord: not connected yet");
    }
    if (np->active()) {
        const Activity& a = np->activity();
        QString src = QStringLiteral("Source: ") + np->sourceLabel();
        if (np->sourceId() == u"browser") src += QStringLiteral(" via browser extension");
        if (!a.name.isEmpty() && a.name != np->sourceLabel() && a.name != a.details) src += QStringLiteral(", shown as \"%1\"").arg(a.name);
        tip << src;
        if (!a.details.isEmpty()) tip << QStringLiteral("Item: ") + a.details;
    } else {
        tip << QStringLiteral("Source: nothing playing");
    }
    const QString tipText = tip.join(u'\n');
    m_avatar->setToolTip(tipText);
    m_name->setToolTip(tipText);
    m_statusLine->setToolTip(tipText);

    loadAvatar(u.avatarUrl());
}

void NowPanel::loadAvatar(const QString& url) {
    if (url == m_avatarUrl) return;
    if (url.isEmpty()) return;   // keep whatever is shown (last avatar, or the app icon)
    m_avatarUrl = url;
    if (m_avatarReply) m_avatarReply->abort();
    if (auto it = m_avatarCache.constFind(url); it != m_avatarCache.cend()) {
        m_avatar->setPixmap(*it);
        return;
    }
    if (!m_ctx.nam) return;
    QNetworkRequest req{QUrl(url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);
    QNetworkReply* reply = m_ctx.nam->get(req);
    m_avatarReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (url == m_avatarUrl) m_avatarUrl.clear();   // retry on the next status change
            return;
        }
        QPixmap pm;   // GIF avatars: first frame only
        if (!pm.loadFromData(reply->read(POSTER_MAX_BYTES))) return;
        m_avatarCache.insert(url, pm);
        if (url == m_avatarUrl) m_avatar->setPixmap(pm);
    });
}

void NowPanel::loadPoster(const QString& url) {
    if (url == m_posterUrl) return;
    m_posterUrl = url;
    if (m_posterReply) m_posterReply->abort();
    const QUrl u(url);
    const bool web = u.isValid() && (u.scheme() == u"http" || u.scheme() == u"https");
    if (!web) {
        m_poster->setPixmap({});
        return;
    }
    if (auto it = m_posterCache.constFind(url); it != m_posterCache.cend()) {
        m_poster->setPixmap(*it);
        return;
    }
    m_poster->setPixmap({});
    if (!m_ctx.nam) return;
    QNetworkRequest req(u);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);
    QNetworkReply* reply = m_ctx.nam->get(req);
    m_posterReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return;
        const QByteArray data = reply->read(POSTER_MAX_BYTES);
        QPixmap pm;
        if (!pm.loadFromData(data)) return;
        // Keep it small: the frame is ~96x144 logical; 3x covers high DPI.
        const QSize box = m_poster->size() * 3;
        if (pm.width() > box.width() || pm.height() > box.height())
            pm = pm.scaled(box, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        m_posterCache.insert(url, pm);
        m_posterOrder.removeAll(url);
        m_posterOrder.append(url);
        while (m_posterOrder.size() > POSTER_CACHE) m_posterCache.remove(m_posterOrder.takeFirst());
        if (url == m_posterUrl) m_poster->setPixmap(pm);
    });
}

void NowPanel::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        Q_EMIT closeRequested();
        return;
    }
    if (e->key() == Qt::Key_R && e->modifiers() == Qt::NoModifier) {
        if (m_ctx.refresh) m_ctx.refresh();
        return;
    }
    if (e->key() == Qt::Key_Comma && (e->modifiers() & Qt::ControlModifier)) {
        Q_EMIT closeRequested();
        if (m_ctx.openSettings) m_ctx.openSettings();
        return;
    }
    QWidget::keyPressEvent(e);
}

void NowPanel::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const int rad = t.px(12);
    QPainterPath path;
    path.addRoundedRect(r, rad, rad);
    p.fillPath(path, alpha(t.surface, bgOpacity));
    p.setPen(QPen(alpha(t.outline, 0.55), 1));
    p.drawPath(path);
}

}  // namespace mrpc::panel
