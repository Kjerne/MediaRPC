// Settings window pages (Basic: Discord, Sources, Look, General; Advanced:
// Metadata, Images, Tuning, Panel & pill, Debug) and their live parts: the
// Discord preview, source status dots, Test buttons and Emby sign-in.

#include "settingswindow.h"

#include "app/config.h"
#include "app/nowplaying.h"
#include "autostart.h"
#include "discord/template.h"
#include "firstrun.h"
#include "settingsprobe.h"
#include "settingswidgets.h"
#include "style.h"
#include "version.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace mrpc::ui {

namespace {

const char* const kExtensionUrl = "https://addons.mozilla.org/en-US/firefox/addon/mediarpc-browser-bridge/";

bool isTrue(const QString& v) { return v.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0; }

// Long paths have no spaces; let the label break after each backslash.
QString breakable(QString path) { return path.replace(u'\\', QStringLiteral("\\​")); }

// Template source selector: data = the .env infix ("" = default for all).
const QList<std::pair<QString, QString>> kTplSources{{QString(), QStringLiteral("Default (all sources)")},
                                                     {QStringLiteral("EMBY"), QStringLiteral("Emby")},
                                                     {QStringLiteral("PLEZY"), QStringLiteral("Plezy")},
                                                     {QStringLiteral("SILAGE"), QStringLiteral("Silo app")},
                                                     {QStringLiteral("BROWSER"), QStringLiteral("Browser")}};

QString tplKey(const QString& source, const QString& line) {
    return source.isEmpty() ? QStringLiteral("TPL_%1").arg(line) : QStringLiteral("TPL_%1_%2").arg(source, line);
}

QString tplSourceOf(const QString& sourceId) {
    if (sourceId == u"emby") return QStringLiteral("EMBY");
    if (sourceId == u"plezy") return QStringLiteral("PLEZY");
    if (sourceId == u"silage") return QStringLiteral("SILAGE");
    if (sourceId == u"browser") return QStringLiteral("BROWSER");
    return {};
}

const QHash<QString, QString>& tokenHelp() {
    static const QHash<QString, QString> h{
        {QStringLiteral("title"), QStringLiteral("Movie or show title")},
        {QStringLiteral("year"), QStringLiteral("Release year")},
        {QStringLiteral("episode"), QStringLiteral("Episode tag, e.g. S1E2")},
        {QStringLiteral("episode_title"), QStringLiteral("Episode name")},
        {QStringLiteral("season"), QStringLiteral("Season number")},
        {QStringLiteral("series"), QStringLiteral("Series name")},
        {QStringLiteral("rating"), QStringLiteral("Rating, e.g. 8.7")},
        {QStringLiteral("official_rating"), QStringLiteral("Age rating, e.g. TV-MA")},
        {QStringLiteral("genres"), QStringLiteral("First three genres")},
        {QStringLiteral("runtime"), QStringLiteral("Length, e.g. 1h 5min")},
        {QStringLiteral("service"), QStringLiteral("Netflix, Emby, ...")},
        {QStringLiteral("state"), QStringLiteral("Playing or Paused")}};
    return h;
}

tpl::Tokens sampleTokens(const QString& service) {
    return {{QStringLiteral("title"), QStringLiteral("Severance")},
            {QStringLiteral("year"), QStringLiteral("2022")},
            {QStringLiteral("episode"), QStringLiteral("S2E3")},
            {QStringLiteral("episode_title"), QStringLiteral("Who Is Alive?")},
            {QStringLiteral("season"), QStringLiteral("2")},
            {QStringLiteral("series"), QStringLiteral("Severance")},
            {QStringLiteral("rating"), QStringLiteral("8.7")},
            {QStringLiteral("official_rating"), QStringLiteral("TV-MA")},
            {QStringLiteral("genres"), QStringLiteral("Drama, Mystery, Sci-Fi")},
            {QStringLiteral("runtime"), QStringLiteral("52min")},
            {QStringLiteral("service"), service},
            {QStringLiteral("state"), QStringLiteral("Playing")}};
}

tpl::Tokens sampleMovieTokens(const QString& service) {
    return {{QStringLiteral("title"), QStringLiteral("Spirited")},
            {QStringLiteral("year"), QStringLiteral("2022")},
            {QStringLiteral("rating"), QStringLiteral("6.8")},
            {QStringLiteral("official_rating"), QStringLiteral("PG-13")},
            {QStringLiteral("genres"), QStringLiteral("Comedy, Family, Music")},
            {QStringLiteral("runtime"), QStringLiteral("2h 7min")},
            {QStringLiteral("service"), service},
            {QStringLiteral("state"), QStringLiteral("Playing")}};
}

const QList<std::pair<QString, QString>> kRatingSources{{QStringLiteral("emby"), QStringLiteral("Emby community rating")},
                                                        {QStringLiteral("tmdb"), QStringLiteral("TMDB")},
                                                        {QStringLiteral("omdb"), QStringLiteral("IMDb (via OMDB)")},
                                                        {QStringLiteral("critic"), QStringLiteral("Emby critic score (/10)")}};

const QList<std::pair<QString, QString>> kAccents{{QString(), QStringLiteral("#BCC2FF")},  // default
                                                  {QStringLiteral("#8AB4F8"), {}}, {QStringLiteral("#94E2D5"), {}},
                                                  {QStringLiteral("#A6E3A1"), {}}, {QStringLiteral("#F9E2AF"), {}},
                                                  {QStringLiteral("#FAB387"), {}}, {QStringLiteral("#F38BA8"), {}},
                                                  {QStringLiteral("#CBA6F7"), {}}};

QWidget* hbox(QBoxLayout** out, int spacing = 8) {
    auto* w = new QWidget();
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(spacing);
    *out = l;
    return w;
}

}  // namespace

// ── Discord ──────────────────────────────────────────────────────────────────

void SettingsWindow::buildDiscord() {
    page(QStringLiteral("Discord"));
    QVBoxLayout* p = block(QStringLiteral("Discord app"));
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        m_discordDot = new StatusDot();
        m_discordText = new QLabel();
        l->addWidget(m_discordDot);
        l->addWidget(m_discordText, 1);
        p->addWidget(row);
    }
    add({QStringLiteral("DISCORD_CLIENT_ID"), QStringLiteral("Discord application ID"), Kind::Str, {},
         QStringLiteral("From discord.com/developers/applications: your app's Application ID (digits only).")});
    hint(p, QStringLiteral("Create an application at discord.com/developers/applications. Its name is what Discord shows as "
                           "\"Watching ...\"."));
    add({QStringLiteral("BROWSING_ENABLED"), QStringLiteral("Show when I'm browsing (Emby library, Netflix menus)"), Kind::Bool,
         QStringLiteral("true"), QStringLiteral("Off: only actual playback shows on Discord.")});

    p = block(QStringLiteral("Preview"));
    {
        // Live = what is playing now (sample show when nothing is); Movie / Show =
        // fixed samples, to see how the text reads in each case.
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l, 4);
        auto* group = new QButtonGroup(row);
        group->setExclusive(true);
        for (const auto& [id, label] : {std::pair{QStringLiteral("live"), QStringLiteral("Live")},
                                        std::pair{QStringLiteral("movie"), QStringLiteral("Movie")},
                                        std::pair{QStringLiteral("show"), QStringLiteral("Show")}}) {
            auto* b = new QPushButton(label);
            b->setCheckable(true);
            b->setChecked(id == m_previewMode);
            b->setCursor(Qt::PointingHandCursor);
            group->addButton(b);
            l->addWidget(b);
            connect(b, &QPushButton::toggled, this, [this, id](bool on) {
                if (!on) return;
                m_previewMode = id;
                schedulePreview();
            });
        }
        l->addStretch(1);
        p->addWidget(row);
    }
    m_preview = new PresencePreview();
    p->addWidget(m_preview);
    m_previewCaption = hint(p, {});

    buildTemplates();
    buildDiscordButtons();
}

void SettingsWindow::buildTemplates() {
    QVBoxLayout* p = block(QStringLiteral("Customize text"));
    hint(p, QStringLiteral("Write your own Details and State lines. Click a token to insert it. Empty = the built-in text."));

    QBoxLayout* l = nullptr;
    QWidget* row = hbox(&l);
    auto* forLabel = new QLabel(QStringLiteral("Lines for"));
    forLabel->setFixedWidth(90);
    m_tplSource = new QComboBox();
    for (const auto& [val, text] : kTplSources) m_tplSource->addItem(text, val);
    m_tplSource->setToolTip(QStringLiteral("Default applies to every source. A source with its own lines uses those instead."));
    l->addWidget(forLabel);
    l->addWidget(m_tplSource);
    l->addStretch(1);
    p->addWidget(row);

    auto line = [&](const QString& label, QLineEdit*& edit, const QString& which) {
        QBoxLayout* rl = nullptr;
        QWidget* r = hbox(&rl);
        auto* lab = new QLabel(label);
        lab->setFixedWidth(90);
        edit = new QLineEdit();
        edit->setAccessibleName(label);
        edit->setClearButtonEnabled(true);
        rl->addWidget(lab);
        rl->addWidget(edit, 1);
        p->addWidget(r);
        connect(edit, &QLineEdit::textChanged, this, [this, which](const QString& text) {
            const QString key = tplKey(m_tplSource->currentData().toString(), which);
            m_tpl[key] = text;
            edited(key);
        });
    };
    line(QStringLiteral("Details"), m_tplDetails, QStringLiteral("DETAILS"));
    line(QStringLiteral("State"), m_tplState, QStringLiteral("STATE"));
    m_tplFocus = m_tplDetails;
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (now == m_tplDetails || now == m_tplState) m_tplFocus = static_cast<QLineEdit*>(now);
    });

    auto* chips = new QWidget();
    auto* grid = new QGridLayout(chips);
    grid->setContentsMargins(90 + 8, 0, 0, 0);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(6);
    int i = 0;
    for (const QString& t : tpl::TOKEN_NAMES) {
        auto* chip = new QPushButton(u'{' + t + u'}');
        chip->setProperty("chip", true);
        chip->setAutoDefault(false);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(tokenHelp().value(t));
        connect(chip, &QPushButton::clicked, this, [this, t] { insertToken(t); });
        grid->addWidget(chip, i / 4, i % 4);
        ++i;
    }
    grid->setColumnStretch(4, 1);
    p->addWidget(chips);

    QBoxLayout* bl = nullptr;
    QWidget* brow = hbox(&bl);
    auto* reset = smallButton(QStringLiteral("Reset to built-in"), QStringLiteral("Clear both lines for the selected source."));
    m_tplNote = new QLabel();
    m_tplNote->setProperty("hint", true);
    m_tplNote->setWordWrap(true);
    bl->addSpacing(90 + 8);
    bl->addWidget(reset);
    bl->addWidget(m_tplNote, 1);
    p->addWidget(brow);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_tplDetails->clear();
        m_tplState->clear();
    });
    connect(m_tplSource, &QComboBox::currentIndexChanged, this, [this] {
        showTemplateSource();
        schedulePreview();
    });

    for (const auto& src : kTplSources)
        for (const QString which : {QStringLiteral("DETAILS"), QStringLiteral("STATE")}) {
            const QString key = tplKey(src.first, which);
            addCustom(key, QStringLiteral("%1 line (%2)").arg(which.toLower(), src.second), {},
                      [this, key] { return m_tpl.value(key).trimmed(); },
                      [this, key](const QString& v) {
                          m_tpl[key] = v;
                          showTemplateSource();
                      },
                      QStringLiteral("template presence text tokens"));
        }
}

void SettingsWindow::showTemplateSource() {
    if (!m_tplSource) return;
    const QString src = m_tplSource->currentData().toString();
    {
        const QSignalBlocker b1(m_tplDetails), b2(m_tplState);
        const QString d = m_tpl.value(tplKey(src, QStringLiteral("DETAILS")));
        const QString s = m_tpl.value(tplKey(src, QStringLiteral("STATE")));
        if (m_tplDetails->text() != d) m_tplDetails->setText(d);
        if (m_tplState->text() != s) m_tplState->setText(s);
    }
    auto placeholder = [&](const QString& which) {
        if (src.isEmpty()) return QStringLiteral("Built-in text");
        const QString def = m_tpl.value(tplKey({}, which)).trimmed();
        return def.isEmpty() ? QStringLiteral("Built-in text") : QStringLiteral("Default: %1").arg(def);
    };
    m_tplDetails->setPlaceholderText(placeholder(QStringLiteral("DETAILS")));
    m_tplState->setPlaceholderText(placeholder(QStringLiteral("STATE")));
    QStringList own;
    for (const auto& [val, text] : kTplSources)
        if (!val.isEmpty() && (!m_tpl.value(tplKey(val, QStringLiteral("DETAILS"))).trimmed().isEmpty() ||
                               !m_tpl.value(tplKey(val, QStringLiteral("STATE"))).trimmed().isEmpty()))
            own << text;
    m_tplNote->setText(own.isEmpty() ? QString() : QStringLiteral("Own lines: %1").arg(own.join(QStringLiteral(", "))));
}

void SettingsWindow::insertToken(const QString& token) {
    QLineEdit* e = m_tplFocus ? m_tplFocus : m_tplDetails;
    e->insert(u'{' + token + u'}');
    e->setFocus();
}

void SettingsWindow::buildDiscordButtons() {
    QVBoxLayout* p = block(QStringLiteral("Buttons"));
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        m_buttonsNote = hintLabel(QStringLiteral("Pick up to two. Discord shows them in the order you tick them."));
        l->addWidget(m_buttonsNote, 1);
        p->addWidget(row);
        m_blocks.last().text += QStringLiteral("\npick up to two buttons letterboxd serializd trakt imdb tmdb custom");
        auto* reset = resetButton(QStringLiteral("RPC_BUTTONS"));
        reset->setToolTip(QStringLiteral("Reset to default: Letterboxd, Serializd"));
        l->addWidget(reset);
        // reset is attached to the field below.
        m_buttonKinds = {{QStringLiteral("letterboxd"), QStringLiteral("Letterboxd"), QStringLiteral("LETTERBOXD_URL")},
                         {QStringLiteral("serializd"), QStringLiteral("Serializd"), QStringLiteral("SERIALIZD_URL")},
                         {QStringLiteral("trakt"), QStringLiteral("Trakt"), QStringLiteral("TRAKT_URL")},
                         {QStringLiteral("imdb"), QStringLiteral("IMDb"), {}},
                         {QStringLiteral("tmdb"), QStringLiteral("TMDB"), {}},
                         {QStringLiteral("custom"), QStringLiteral("Custom link"), {}}};
        for (ButtonKind& b : m_buttonKinds) {
            QBoxLayout* bl = nullptr;
            QWidget* brow = hbox(&bl);
            b.box = new QCheckBox(b.label);
            b.box->setMinimumWidth(130);
            b.order = new QLabel();
            b.order->setProperty("order", true);
            b.order->setFixedSize(18, 18);
            b.order->setAlignment(Qt::AlignCenter);
            QSizePolicy sp = b.order->sizePolicy();
            sp.setRetainSizeWhenHidden(true);
            b.order->setSizePolicy(sp);
            bl->addWidget(b.order);
            bl->addWidget(b.box);
            if (b.kind == u"imdb" || b.kind == u"tmdb") {
                auto* h = hintLabel(QStringLiteral("Opens the movie or show you are watching (when known)."));
                bl->addWidget(h, 1);
            } else if (b.kind == u"trakt") {
                bl->addWidget(hintLabel(QStringLiteral("Your Trakt profile.")), 1);
            } else {
                bl->addStretch(1);
            }
            p->addWidget(brow);
            item(brow, b.label + QStringLiteral(" button"));
            const QString kind = b.kind;
            connect(b.box, &QCheckBox::toggled, this, [this, kind](bool on) {
                if (on && !m_buttonOrder.contains(kind)) m_buttonOrder << kind;
                if (!on) m_buttonOrder.removeAll(kind);
                updateButtonsUi();
                edited(QStringLiteral("RPC_BUTTONS"));
            });
            if (!b.urlKey.isEmpty()) {
                Field& f = add({b.urlKey, b.label + QStringLiteral(" profile"), Kind::Str, {},
                                QStringLiteral("Link for the %1 button.").arg(b.label), true});
                qobject_cast<QLineEdit*>(f.control)->setPlaceholderText(
                    b.kind == u"letterboxd" ? QStringLiteral("https://letterboxd.com/yourname/")
                    : b.kind == u"serializd" ? QStringLiteral("https://www.serializd.com/user/yourname/profile")
                                             : QStringLiteral("https://trakt.tv/users/yourname"));
                b.extra = f.row;
            } else if (b.kind == u"custom") {
                QBoxLayout* cl = nullptr;
                QWidget* crow = hbox(&cl);
                cl->setContentsMargins(22, 0, 0, 0);
                m_customLabel = new QLineEdit();
                m_customLabel->setPlaceholderText(QStringLiteral("Label"));
                m_customLabel->setMaxLength(32);
                m_customLabel->setFixedWidth(160);
                m_customLabel->setAccessibleName(QStringLiteral("Custom button label"));
                m_customUrl = new QLineEdit();
                m_customUrl->setPlaceholderText(QStringLiteral("https://..."));
                m_customUrl->setAccessibleName(QStringLiteral("Custom button link"));
                cl->addWidget(m_customLabel);
                cl->addWidget(m_customUrl, 1);
                p->addWidget(crow);
                item(crow, QStringLiteral("custom button label link url"));
                b.extra = crow;
                for (QLineEdit* e : {m_customLabel, m_customUrl})
                    connect(e, &QLineEdit::textChanged, this, [this] { edited(QStringLiteral("RPC_BUTTONS")); });
            }
        }
        Field& f = addCustom(
            QStringLiteral("RPC_BUTTONS"), QStringLiteral("Buttons"), QStringLiteral("letterboxd,serializd"),
            [this] {
                QStringList out;
                for (const QString& k : m_buttonOrder)
                    out << (k == u"custom" ? m_customLabel->text().trimmed() + u'|' + m_customUrl->text().trimmed() : k);
                return out.join(u',');
            },
            [this](const QString& v) {
                m_buttonOrder.clear();
                {
                    const QSignalBlocker b1(m_customLabel), b2(m_customUrl);
                    m_customLabel->clear();
                    m_customUrl->clear();
                    for (QString tok : v.split(u',')) {
                        tok = tok.trimmed();
                        if (tok.isEmpty() || m_buttonOrder.size() >= 2) continue;
                        if (tok.contains(u'|')) {
                            if (m_buttonOrder.contains(QStringLiteral("custom"))) continue;
                            m_customLabel->setText(tok.section(u'|', 0, 0).trimmed());
                            m_customUrl->setText(tok.section(u'|', 1).trimmed());
                            m_buttonOrder << QStringLiteral("custom");
                            continue;
                        }
                        const QString k = tok.toLower();
                        if (k != u"custom" && !m_buttonOrder.contains(k) &&
                            std::any_of(m_buttonKinds.begin(), m_buttonKinds.end(), [&](const ButtonKind& b) { return b.kind == k; }))
                            m_buttonOrder << k;
                    }
                }
                updateButtonsUi();
            },
            QStringLiteral("rpc buttons letterboxd serializd trakt imdb tmdb"));
        f.reset = reset;
    }
}

void SettingsWindow::updateButtonsUi() {
    if (m_buttonKinds.isEmpty()) return;
    for (ButtonKind& b : m_buttonKinds) {
        const qsizetype idx = m_buttonOrder.indexOf(b.kind);
        {
            const QSignalBlocker block(b.box);
            b.box->setChecked(idx >= 0);
        }
        b.box->setEnabled(idx >= 0 || m_buttonOrder.size() < 2);
        b.order->setText(idx >= 0 ? QString::number(idx + 1) : QString());
        b.order->setVisible(idx >= 0);
        if (b.extra) {
            if (idx >= 0) m_condHidden.remove(b.extra);
            else m_condHidden.insert(b.extra);
        }
    }
    m_buttonsNote->setText(m_buttonOrder.size() >= 2 ? QStringLiteral("Two buttons picked (Discord's limit). Untick one to pick another.")
                                                     : QStringLiteral("Pick up to two. Discord shows them in the order you tick them."));
    if (!m_pages.isEmpty() && m_noResults) refreshVisibility();
}

void SettingsWindow::refreshDiscordStatus() {
    if (!m_discordDot) return;
    const bool on = m_ctx.nowPlaying && m_ctx.nowPlaying->discordConnected();
    m_discordDot->setColor(on ? QColor(0xA6, 0xE3, 0xA1) : color(Palette::error));
    m_discordText->setText(on ? QStringLiteral("Connected to Discord")
                              : QStringLiteral("Not connected to Discord (is the Discord app running and the ID right?)"));
}

void SettingsWindow::schedulePreview() {
    if (m_preview) m_previewTimer.start();
}

void SettingsWindow::fetchPoster(const QString& url) {
    if (url == m_posterUrl) return;
    m_posterUrl = url;
    m_poster = {};
    if (m_posterReply) m_posterReply->abort();
    if (!m_ctx.nam || url.isEmpty()) return;
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(10000);
    QNetworkReply* r = m_ctx.nam->get(req);
    m_posterReply = r;
    connect(r, &QNetworkReply::finished, this, [this, r, url] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError || url != m_posterUrl) return;
        QPixmap pm;
        if (pm.loadFromData(r->readAll())) {
            m_poster = pm;
            schedulePreview();
        }
    });
}

void SettingsWindow::updatePreview() {
    if (!m_preview) return;
    const QString sel = m_tplSource ? m_tplSource->currentData().toString() : QString();
    auto effective = [this](const QString& src, const QString& which) {
        const QString own = src.isEmpty() ? QString() : m_tpl.value(tplKey(src, which)).trimmed();
        return own.isEmpty() ? m_tpl.value(tplKey({}, which)).trimmed() : own;
    };
    // Buttons as the form has them.
    QStringList buttons;
    for (const QString& k : m_buttonOrder) {
        if (k == u"custom") {
            buttons << (m_customLabel->text().trimmed().isEmpty() ? QStringLiteral("Custom") : m_customLabel->text().trimmed());
            continue;
        }
        for (const ButtonKind& b : m_buttonKinds)
            if (b.kind == k) buttons << b.label;
    }

    PreviewData d;
    const NowPlaying* np = m_ctx.nowPlaying;
    const bool live = np && np->active();
    const QString liveSrc = live ? tplSourceOf(np->sourceId()) : QString();
    const bool useLive = m_previewMode == u"live" && live && (sel.isEmpty() || sel == liveSrc);
    QString caption;
    if (useLive) {
        const Activity& a = np->activity();
        d.name = a.name.isEmpty() ? QStringLiteral("MediaRPC") : a.name;
        d.header = (a.type == 2 ? QStringLiteral("Listening to ") : QStringLiteral("Watching ")) + d.name;
        d.details = a.details;
        d.state = a.state;
        if (!liveSrc.isEmpty() && !a.tokens.isEmpty()) {
            const QString td = effective(liveSrc, QStringLiteral("DETAILS")), ts = effective(liveSrc, QStringLiteral("STATE"));
            if (!td.isEmpty()) d.details = tpl::render(td, a.tokens);
            if (!ts.isEmpty()) d.state = tpl::render(ts, a.tokens);
        }
        d.paused = a.paused;
        d.showSmall = !a.smallImage.isEmpty();
        d.start = a.start;
        d.end = a.end;
        if (a.largeImage.startsWith(QStringLiteral("http"))) fetchPoster(a.largeImage);
        if (!m_posterUrl.isEmpty() && m_posterUrl == a.largeImage) d.large = m_poster;
        d.buttons = a.buttons.isEmpty() && buttons.isEmpty() ? QStringList() : buttons;
        if (auto* box = m_showOn.value(a.serviceKey)) d.hidden = !box->isChecked();
        caption = QStringLiteral("Live: %1 is playing now. The preview uses the text and buttons in this window.")
                      .arg(np->sourceLabel());
    } else {
        QString service = QStringLiteral("Emby"), key = QStringLiteral("emby");
        if (sel == u"PLEZY") service = QStringLiteral("Plex"), key = QStringLiteral("plex");
        else if (sel == u"SILAGE") service = QStringLiteral("Silo"), key = QStringLiteral("silage");
        else if (sel == u"BROWSER") service = QStringLiteral("Netflix"), key = QStringLiteral("netflix");
        const bool movie = m_previewMode == u"movie";
        const tpl::Tokens tokens = movie ? sampleMovieTokens(service) : sampleTokens(service);
        // Built-in text when no template is set (what the renderers send today).
        d.name = tokens.value(QStringLiteral("title"));
        d.header = QStringLiteral("Watching ") + d.name;
        const QString td = effective(sel, QStringLiteral("DETAILS")), ts = effective(sel, QStringLiteral("STATE"));
        d.details = td.isEmpty() ? QStringLiteral("%1 (%2)").arg(d.name, tokens.value(QStringLiteral("year")))
                                 : tpl::render(td, tokens);
        d.state = ts.isEmpty() ? (movie ? QStringLiteral("Comedy, Family, Music • ⭐ 6.8")
                                        : QStringLiteral("S2E3 - Who Is Alive? • ⭐ 8.7"))
                               : tpl::render(ts, tokens);
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        d.start = now - (movie ? 2411 : 1421);
        d.end = *d.start + (movie ? 7620 : 3130);
        d.buttons = buttons;
        if (!sel.isEmpty())
            if (auto* box = m_showOn.value(key)) d.hidden = !box->isChecked();
        if (m_previewMode == u"live")
            caption = live ? QStringLiteral("Sample show: what is playing now comes from another source than the one picked above.")
                           : QStringLiteral("Sample show: nothing is playing right now. Pick Movie or Show to compare.");
        else
            caption = movie ? QStringLiteral("Sample movie, with the text and buttons in this window.")
                            : QStringLiteral("Sample show episode, with the text and buttons in this window.");
    }
    m_preview->setData(d);
    m_previewCaption->setText(caption);
}

// ── Sources ──────────────────────────────────────────────────────────────────

void SettingsWindow::buildSources() {
    page(QStringLiteral("Sources"));
    QVBoxLayout* p = block({});
    hint(p, QStringLiteral("Turn on what you use. The dot shows what MediaRPC sees right now, Test checks the values in this "
                           "window (no need to save first)."));

    p = card(QStringLiteral("Emby"), QStringLiteral("EMBY_ENABLED"), QStringLiteral("emby"),
             QStringLiteral("Your Emby server, as seen by the Emby app or web player."));
    add({QStringLiteral("EMBY_SERVER"), QStringLiteral("Server address"), Kind::Str, {}, QStringLiteral("e.g. http://192.168.1.10:8096")});
    qobject_cast<QLineEdit*>(m_fields[QStringLiteral("EMBY_SERVER")].control)->setPlaceholderText(QStringLiteral("http://192.168.1.10:8096"));
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        auto* signIn = smallButton(QStringLiteral("Sign in..."), QStringLiteral("Sign in with your Emby user name and password. "
                                                                                 "MediaRPC keeps only the access token."));
        m_embyAccount = new QLabel();
        m_embyAccount->setProperty("status", true);
        l->addSpacing(200 + 8);
        l->addWidget(signIn);
        l->addWidget(m_embyAccount, 1);
        p->addWidget(row);
        item(row, QStringLiteral("sign in emby account user password login"));
        connect(signIn, &QPushButton::clicked, this, &SettingsWindow::embySignIn);
    }
    add({QStringLiteral("AUTO_PAUSE_WHEN_CLOSED"), QStringLiteral("Show as paused when the Emby app is closed"), Kind::Bool,
         QStringLiteral("true")});
    add({QStringLiteral("TOKEN"), QStringLiteral("Access token"), Kind::Secret, {},
         QStringLiteral("Emby access token. Sign in fills it; or ApiClient.accessToken() in the web app's console.")});
    advancedOnly(QStringLiteral("TOKEN"));
    add({QStringLiteral("EMBY_USER_ID"), QStringLiteral("User ID"), Kind::Str, {},
         QStringLiteral("Your Emby user id. Sign in fills it; or ApiClient._serverInfo.UserId.")});
    advancedOnly(QStringLiteral("EMBY_USER_ID"));

    p = card(QStringLiteral("Plezy"), QStringLiteral("PLEZY_ENABLED"), QStringLiteral("plezy"),
             QStringLiteral("Playback in the Plezy app, read from its built-in player."));
    add({QStringLiteral("PLEZY_PLEX_ENABLED"), QStringLiteral("Plex libraries"), Kind::Bool, QStringLiteral("true")});
    add({QStringLiteral("PLEZY_EMBY_ENABLED"), QStringLiteral("Emby libraries"), Kind::Bool, QStringLiteral("true")});
    add({QStringLiteral("PLEZY_MPV_PIPE"), QStringLiteral("mpv IPC pipe"), Kind::Str, QStringLiteral(R"(\\.\pipe\plezympv)")});
    advancedOnly(QStringLiteral("PLEZY_MPV_PIPE"));

    p = card(QStringLiteral("Silo app"), QStringLiteral("SILAGE_ENABLED"), QStringLiteral("silage"),
             QStringLiteral("The Silo desktop app (Silage). The first time, you approve a sign-in code on the Silo web page."));
    add({QStringLiteral("SILAGE_SERVER"), QStringLiteral("Silo server (blank = auto)"), Kind::Str, {},
         QStringLiteral("Found automatically from Silage when blank.")});
    advancedOnly(QStringLiteral("SILAGE_SERVER"));
    add({QStringLiteral("SILAGE_API_KEY"), QStringLiteral("Silo API key (blank = sign-in code)"), Kind::Secret, {},
         QStringLiteral("Blank: the first run asks you to approve a sign-in code in the Silo web UI.")});
    advancedOnly(QStringLiteral("SILAGE_API_KEY"));
    add({QStringLiteral("SILAGE_HOME"), QStringLiteral("Silage folder (blank = auto)"), Kind::Str, {}});
    advancedOnly(QStringLiteral("SILAGE_HOME"));

    p = card(QStringLiteral("Browser extension"), QStringLiteral("BRIDGE_ENABLED"), QStringLiteral("browser"),
             QStringLiteral("Netflix, Disney+, TV 2 Play and Silo in Firefox, through the MediaRPC Browser Bridge add-on."));
    {
        auto* get = new QPushButton(QStringLiteral("Get the extension for Firefox"));
        get->setProperty("link", true);
        get->setCursor(Qt::PointingHandCursor);
        get->setAutoDefault(false);
        get->setToolTip(QString::fromLatin1(kExtensionUrl));
        connect(get, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kExtensionUrl))); });
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        l->addWidget(get);
        l->addStretch(1);
        p->addWidget(row);
        item(row, QStringLiteral("get browser extension firefox add-on"));
    }
    {
        auto* grid = new QWidget();
        auto* g = new QGridLayout(grid);
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(16);
        p->addWidget(grid);
        const std::pair<const char*, const char*> svc[] = {
            {"NETFLIX_ENABLED", "Netflix"}, {"DISNEY_ENABLED", "Disney+"}, {"TV2_ENABLED", "TV 2 Play"}, {"SILO_ENABLED", "Silo (web)"}};
        int i = 0;
        for (const auto& [key, label] : svc) {
            QBoxLayout* cell = nullptr;
            QWidget* cw = hbox(&cell, 0);
            g->addWidget(cw, i / 2, i % 2);
            add({QString::fromLatin1(key), QString::fromLatin1(label), Kind::Bool, QStringLiteral("true")}, cell);
            ++i;
        }
    }

    // Microsoft Store apps: Edge web app windows, read without any extension.
    p = card(QStringLiteral("Netflix and Disney+ apps"), QStringLiteral("STORE_APPS_ENABLED"), QStringLiteral("storeapps"),
             QStringLiteral("The Netflix and Disney+ apps from the Microsoft Store. Read from Windows media controls and the app "
                            "window, no extension needed."));
    if (!m_cards.isEmpty()) m_cards.last().test->hide();   // nothing to test: they work once an app plays
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        add({QStringLiteral("NETFLIX_APP_ENABLED"), QStringLiteral("Netflix app"), Kind::Bool, QStringLiteral("true")}, l);
        add({QStringLiteral("DISNEY_APP_ENABLED"), QStringLiteral("Disney+ app"), Kind::Bool, QStringLiteral("true")}, l);
        l->addStretch(1);
        p->addWidget(row);
        item(row, QStringLiteral("netflix disney store app microsoft windows media"));
    }

    buildHide();
}

void SettingsWindow::buildHide() {
    QVBoxLayout* p = block(QStringLiteral("Show on Discord"));
    QBoxLayout* hl = nullptr;
    QWidget* hrow = hbox(&hl);
    hl->addWidget(hintLabel(QStringLiteral("Unticked services never reach Discord. They still show in the Now Playing panel and "
                                           "the taskbar pill.")),
                  1);
    auto* reset = resetButton(QStringLiteral("DISCORD_HIDE"));
    reset->setToolTip(QStringLiteral("Reset: show every service"));
    hl->addWidget(reset);
    p->addWidget(hrow);
    auto* grid = new QWidget();
    auto* g = new QGridLayout(grid);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(16);
    int i = 0;
    QString words;
    for (const QString& key : tpl::SERVICE_KEYS) {
        auto* box = new QCheckBox(tpl::serviceLabel(key));
        box->setToolTip(QStringLiteral("Show %1 on Discord").arg(tpl::serviceLabel(key)));
        g->addWidget(box, i / 2, i % 2);
        m_showOn.insert(key, box);
        connect(box, &QCheckBox::toggled, this, [this] { edited(QStringLiteral("DISCORD_HIDE")); });
        words += tpl::serviceLabel(key) + u' ';
        ++i;
    }
    p->addWidget(grid);
    Field& f = addCustom(
        QStringLiteral("DISCORD_HIDE"), QStringLiteral("Hide from Discord"), {},
        [this] {
            QStringList out;
            for (const QString& key : tpl::SERVICE_KEYS)
                if (!m_showOn.value(key)->isChecked()) out << key;
            out += m_hideExtra;
            return out.join(u',');
        },
        [this](const QString& v) {
            QStringList list;
            for (const QString& s : v.toLower().split(u',', Qt::SkipEmptyParts)) list << s.trimmed();
            m_hideExtra.clear();
            for (const QString& s : std::as_const(list))
                if (!tpl::SERVICE_KEYS.contains(s) && !s.isEmpty()) m_hideExtra << s;
            for (auto it = m_showOn.begin(); it != m_showOn.end(); ++it) {
                const QSignalBlocker b(it.value());
                it.value()->setChecked(!list.contains(it.key()));
            }
        },
        QStringLiteral("hide privacy show on discord ") + words.toLower());
    f.reset = reset;
}

void SettingsWindow::refreshStatuses() {
    if (m_cards.isEmpty()) return;
    const QList<SourceStatus> st = m_ctx.sourceStatuses ? m_ctx.sourceStatuses() : QList<SourceStatus>{};
    const QColor green(0xA6, 0xE3, 0xA1), amber(0xF9, 0xE2, 0xAF), grey = color(Palette::outline);
    for (SourceCard& c : m_cards) {
        auto* box = qobject_cast<QCheckBox*>(m_fields.value(c.enableKey).control);
        const bool formOn = box && box->isChecked();
        const QString saved = m_current.value(c.enableKey, c.enableKey == u"PLEZY_ENABLED"
                                                               ? m_current.value(QStringLiteral("PLEX_ENABLED"), QStringLiteral("true"))
                                                               : QStringLiteral("true"));
        const bool savedOn = saved.isEmpty() || isTrue(saved);
        QColor dot = grey;
        QString text;
        if (!formOn) {
            text = savedOn ? QStringLiteral("Off after save") : QStringLiteral("Off");
        } else if (!savedOn) {
            dot = color(Palette::accent);
            text = QStringLiteral("Starts after save");
        } else {
            auto it = std::find_if(st.begin(), st.end(), [&](const SourceStatus& s) { return s.id == c.id; });
            // One card for both Store app sources: the active one, else either.
            if (c.id == u"storeapps") {
                it = std::find_if(st.begin(), st.end(), [](const SourceStatus& s) {
                    return (s.id == u"netflixapp" || s.id == u"disneyapp") && s.active;
                });
                if (it == st.end())
                    it = std::find_if(st.begin(), st.end(), [](const SourceStatus& s) { return s.id == u"netflixapp" || s.id == u"disneyapp"; });
            }
            if (it == st.end()) {
                text = m_ctx.sourceStatuses ? QStringLiteral("Not running") : QString();
            } else if (it->active) {
                dot = green;
                text = QStringLiteral("Showing now");
            } else if (!it->problem.isEmpty()) {
                dot = amber;
                text = it->problem;
            } else if (it->peerOnline.has_value()) {
                // Browser bridge: green once the extension is talking to the app.
                dot = *it->peerOnline ? green : amber;
                text = *it->peerOnline ? QStringLiteral("Extension connected")
                                       : QStringLiteral("Waiting for the browser extension");
            } else {
                dot = color(Palette::accent);
                text = QStringLiteral("Ready");
            }
            if (it != st.end() && it->active && it->peerOnline.value_or(false))
                text = QStringLiteral("Showing now (extension connected)");
            // Emby browsing counts as Emby being active.
            if (c.id == u"emby" && !(it != st.end() && it->active))
                for (const SourceStatus& s : st)
                    if (s.id == u"emby-browsing" && s.active) {
                        dot = green;
                        text = QStringLiteral("Showing browsing");
                    }
        }
        c.dot->setColor(dot);
        c.status->setText(text);
    }
}

void SettingsWindow::testSource(const QString& id) {
    auto it = std::find_if(m_cards.begin(), m_cards.end(), [&](const SourceCard& c) { return c.id == id; });
    if (it == m_cards.end()) return;
    QLabel* result = it->result;
    QPushButton* btn = it->test;
    if (!m_ctx.nam && id != u"plezy") {
        setResult(result, false, QStringLiteral("Network is not available in this window."));
        return;
    }
    setResult(result, true, QStringLiteral("Testing..."), true);
    btn->setEnabled(false);
    QPointer<QPushButton> guard(btn);
    auto done = [this, result, guard](bool ok, const QString& msg) {
        if (guard) guard->setEnabled(true);
        setResult(result, ok, msg);
    };
    auto text = [this](const char* key) { return formValue(QString::fromLatin1(key)); };
    if (id == u"emby") {
        probe::emby(m_ctx.nam, this, text("EMBY_SERVER"), text("TOKEN"), done);
    } else if (id == u"plezy") {
        probe::pipe(this, text("PLEZY_MPV_PIPE"), done);
    } else if (id == u"silage") {
        QString server = text("SILAGE_SERVER");
        if (server.isEmpty()) {
            QFile f(QDir(cfg().settingsDir()).filePath(QStringLiteral("silage_auth.json")));
            if (f.open(QIODevice::ReadOnly))
                server = QJsonDocument::fromJson(f.read(64 * 1024)).object().value(QStringLiteral("origin")).toString();
        }
        if (server.isEmpty()) {
            done(false, QStringLiteral("No Silo server known yet. Start Silage and play something (MediaRPC finds the server "
                                       "then), or set it under Advanced."));
            return;
        }
        probe::reachable(m_ctx.nam, this, server, done);
    } else if (id == u"browser") {
        const auto* port = qobject_cast<QSpinBox*>(m_fields.value(QStringLiteral("BRIDGE_PORT")).control);
        probe::bridge(m_ctx.nam, this, text("BRIDGE_HOST"), port ? port->value() : 5678, done);
    }
}

void SettingsWindow::updateEmbyAccount() {
    if (!m_embyAccount) return;
    const QString token = formValue(QStringLiteral("TOKEN")), uid = formValue(QStringLiteral("EMBY_USER_ID"));
    const bool changed = token != m_current.value(QStringLiteral("TOKEN")) || uid != m_current.value(QStringLiteral("EMBY_USER_ID"));
    const QString who = m_embyAccount->property("user").toString();
    QString text;
    if (token.isEmpty() || uid.isEmpty()) text = QStringLiteral("Not signed in");
    else if (changed) text = (who.isEmpty() ? QStringLiteral("Signed in") : QStringLiteral("Signed in as %1").arg(who)) +
                             QStringLiteral(" (press Save to keep it)");
    else text = QStringLiteral("Signed in");
    m_embyAccount->setText(text);
}

void SettingsWindow::embySignIn() {
    const QString server = formValue(QStringLiteral("EMBY_SERVER"));
    if (server.isEmpty()) {
        QMessageBox::information(this, QLatin1StringView(APP_TITLE), QStringLiteral("Enter the Emby server address first."));
        return;
    }
    if (!m_ctx.nam) return;
    auto* dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(QStringLiteral("Sign in to Emby"));
    dlg->setObjectName(QStringLiteral("settingsWindow"));
    dlg->setAttribute(Qt::WA_StyledBackground, true);
    dlg->setMinimumWidth(380);
    auto* lay = new QVBoxLayout(dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);
    lay->addWidget(hintLabel(QStringLiteral("Server: %1\nYour password is sent to the server once and never saved.").arg(server)));
    auto* user = new QLineEdit();
    user->setPlaceholderText(QStringLiteral("User name"));
    user->setAccessibleName(QStringLiteral("Emby user name"));
    auto* pw = new QLineEdit();
    pw->setEchoMode(QLineEdit::Password);
    pw->setPlaceholderText(QStringLiteral("Password"));
    pw->setAccessibleName(QStringLiteral("Emby password"));
    auto* status = new QLabel();
    status->setWordWrap(true);
    status->hide();
    lay->addWidget(user);
    lay->addWidget(pw);
    lay->addWidget(status);
    auto* bar = new QHBoxLayout();
    bar->addStretch(1);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    auto* ok = new QPushButton(QStringLiteral("Sign in"));
    cancel->setAutoDefault(false);
    ok->setDefault(true);
    bar->addWidget(cancel);
    bar->addWidget(ok);
    lay->addLayout(bar);
    connect(cancel, &QPushButton::clicked, dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dlg, [this, dlg, user, pw, ok, status, server] {
        if (user->text().trimmed().isEmpty()) {
            user->setFocus();
            return;
        }
        ok->setEnabled(false);
        setResult(status, true, QStringLiteral("Signing in..."), true);
        QPointer<QDialog> guard(dlg);
        probe::embySignIn(m_ctx.nam, dlg, server, user->text().trimmed(), pw->text(), [this, guard, ok, status, pw](const probe::EmbyLogin& r) {
            if (!guard) return;
            pw->clear();
            if (!r.ok) {
                ok->setEnabled(true);
                setResult(status, false, r.message);
                return;
            }
            qobject_cast<QLineEdit*>(m_fields[QStringLiteral("TOKEN")].control)->setText(r.token);
            qobject_cast<QLineEdit*>(m_fields[QStringLiteral("EMBY_USER_ID")].control)->setText(r.userId);
            m_embyAccount->setProperty("user", r.userName);
            updateEmbyAccount();
            auto it = std::find_if(m_cards.begin(), m_cards.end(), [](const SourceCard& c) { return c.id == u"emby"; });
            if (it != m_cards.end()) setResult(it->result, true, r.message + QStringLiteral(" Press Save to keep it."));
            guard->accept();
        });
    });
    darkTitleBar(dlg);
    dlg->open();
    user->setFocus();
}

// ── Look ─────────────────────────────────────────────────────────────────────

void SettingsWindow::buildLook() {
    page(QStringLiteral("Look"));
    QVBoxLayout* p = block(QStringLiteral("Now Playing panel"));
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l, 6);
        auto* label = new QLabel(QStringLiteral("Accent colour"));
        label->setFixedWidth(200);
        l->addWidget(label);
        for (const auto& [value, shown] : kAccents) {
            auto* sw = new QPushButton();
            sw->setProperty("swatch", true);
            sw->setCheckable(true);
            sw->setAutoDefault(false);
            sw->setCursor(Qt::PointingHandCursor);
            const QString c = value.isEmpty() ? shown : value;
            sw->setStyleSheet(QStringLiteral("QPushButton { background:%1; }").arg(c));
            sw->setToolTip(value.isEmpty() ? QStringLiteral("Default (%1)").arg(c) : c);
            sw->setAccessibleName(QStringLiteral("Accent %1").arg(value.isEmpty() ? QStringLiteral("default") : c));
            connect(sw, &QPushButton::clicked, this, [this, value] {
                m_fields[QStringLiteral("PANEL_ACCENT")].set(value);
                edited(QStringLiteral("PANEL_ACCENT"));
            });
            l->addWidget(sw);
            m_swatches.append({value, sw});
        }
        m_customSwatch = smallButton(QStringLiteral("Custom..."), QStringLiteral("Pick any colour"));
        connect(m_customSwatch, &QPushButton::clicked, this, [this] {
            const QColor start = QColor::isValidColorName(m_accent) ? QColor::fromString(m_accent) : color(Palette::accent);
            const QColor c = QColorDialog::getColor(start, this, QStringLiteral("Panel accent colour"));
            if (!c.isValid()) return;
            m_fields[QStringLiteral("PANEL_ACCENT")].set(c.name().toUpper());
            edited(QStringLiteral("PANEL_ACCENT"));
        });
        l->addWidget(m_customSwatch);
        auto* reset = resetButton(QStringLiteral("PANEL_ACCENT"));
        reset->setToolTip(QStringLiteral("Reset to the default accent"));
        l->addStretch(1);
        l->addWidget(reset);
        p->addWidget(row);
        item(row, QStringLiteral("accent colour color panel_accent"));
        Field& f = addCustom(
            QStringLiteral("PANEL_ACCENT"), QStringLiteral("Accent colour"), {}, [this] { return m_accent; },
            [this](const QString& v) {
                m_accent = v.trimmed();
                bool preset = false;
                for (auto& [value, sw] : m_swatches) {
                    const bool on = value.compare(m_accent, Qt::CaseInsensitive) == 0;
                    sw->setChecked(on);
                    preset = preset || on;
                }
                m_customSwatch->setText(preset || m_accent.isEmpty() ? QStringLiteral("Custom...") : m_accent);
                updatePillPreview();
            });
        f.reset = reset;
        hint(p, QStringLiteral("Used by the Now Playing panel and the pill's progress line. Applies after restart."));
    }
    add({QStringLiteral("PANEL_SOURCE_DOTS"), QStringLiteral("Show source status dots in the Now Playing panel"), Kind::Bool,
         QStringLiteral("false"),
         QStringLiteral("A row of Emby / Plezy / Silo / Browser dots under the card (green = showing or connected, "
                        "amber = problem, grey = idle). Sources > each card always shows them. Applies after restart.")});

    p = block(QStringLiteral("Taskbar pill"));
    add({QStringLiteral("PILL_ENABLED"), QStringLiteral("Show the taskbar pill"), Kind::Bool, QStringLiteral("false"),
         QStringLiteral("A small now-playing pill next to the tray.")});
    add({QStringLiteral("PILL_STYLE"), QStringLiteral("Style"), Kind::Choice, QStringLiteral("full"), {}, true,
         {{QStringLiteral("full"), QStringLiteral("Title and time")},
          {QStringLiteral("compact"), QStringLiteral("Title only")},
          {QStringLiteral("progress"), QStringLiteral("Progress bar only")}}});
    m_pillPreview = new PillPreview();
    {
        auto* wrap = new QWidget();
        auto* wl = new QHBoxLayout(wrap);
        wl->setContentsMargins(22, 0, 0, 0);
        wl->addWidget(m_pillPreview);
        p->addWidget(wrap);
        item(wrap, QStringLiteral("pill preview style"));
    }
    add({QStringLiteral("PILL_SHOW_IDLE"), QStringLiteral("Keep it visible when nothing is playing"), Kind::Bool,
         QStringLiteral("false"), {}, true});
    for (const QString key : {QStringLiteral("PILL_STYLE"), QStringLiteral("PILL_SHOW_IDLE")})
        dependsOn(QStringLiteral("PILL_ENABLED"), m_fields[key].row);
}

void SettingsWindow::updatePillPreview() {
    if (!m_pillPreview) return;
    auto* style = qobject_cast<QComboBox*>(m_fields.value(QStringLiteral("PILL_STYLE")).control);
    auto* on = qobject_cast<QCheckBox*>(m_fields.value(QStringLiteral("PILL_ENABLED")).control);
    auto* font = qobject_cast<QSpinBox*>(m_fields.value(QStringLiteral("PILL_FONT_PX")).control);
    const QColor accent = QColor::isValidColorName(m_accent) ? QColor::fromString(m_accent) : color(Palette::accent);
    m_pillPreview->setLook(style ? style->currentData().toString() : QStringLiteral("full"), accent, font ? font->value() : 12,
                           !on || on->isChecked());
}

// ── General ──────────────────────────────────────────────────────────────────

void SettingsWindow::buildGeneral() {
    page(QStringLiteral("General"));
    QVBoxLayout* p = block(QStringLiteral("Start-up"));
    m_autostartInitial = autostart::isEnabled();
    m_autostart = new Toggle(QStringLiteral("Start with Windows"), m_autostartInitial);
    m_autostart->setToolTip(QStringLiteral("Adds MediaRPC to your Windows sign-in (current user, no admin rights)."));
    p->addWidget(m_autostart);
    item(m_autostart, QStringLiteral("start with windows autostart login"));
    if (m_autostartInitial && !autostart::pointsHere())
        hint(p, QStringLiteral("Windows currently starts: %1\nSaving with this on points it at this copy instead.")
                    .arg(breakable(autostart::currentCommand())),
             true);

    p = block(QStringLiteral("Updates"));
    add({QStringLiteral("UPDATE_CHECK"), QStringLiteral("Check GitHub for updates daily"), Kind::Bool, QStringLiteral("true"),
         QStringLiteral("Only signed releases from GitHub are offered. Nothing installs without you choosing it.")});
    {
        QBoxLayout* l = nullptr;
        QWidget* row = hbox(&l);
        auto* check = smallButton(QStringLiteral("Check now"));
        check->setEnabled(static_cast<bool>(m_ctx.checkUpdates));
        connect(check, &QPushButton::clicked, this, [this] {
            if (m_ctx.checkUpdates) m_ctx.checkUpdates();
        });
        l->addWidget(check);
        l->addWidget(hintLabel(QStringLiteral("You are running MediaRPC %1.").arg(QLatin1StringView(VERSION))), 1);
        p->addWidget(row);
        item(row, QStringLiteral("check for updates now version"));
    }

    // Import old settings: always here, so an older MediaRPC folder can be pulled in later too.
    p = block(QStringLiteral("Import old settings"));
    {
        const bool fresh = !QFile::exists(cfg().envPath());
        const QStringList found = firstrun::legacyCandidates();
        QString text = fresh ? QStringLiteral("Import copies the old .env, silage_auth.json and image_cache.json here.")
                             : QStringLiteral("Import fills this window with the old .env values (review, then Save). "
                                              "silage_auth.json and image_cache.json are copied if missing here.");
        if (found.isEmpty()) text = QStringLiteral("No earlier MediaRPC settings were found automatically. Use Browse to pick a "
                                                   "folder that holds an old .env file. ") + text;
        hint(p, text);
        auto* row = new QWidget();
        auto* lay = new QHBoxLayout(row);
        lay->setContentsMargins(0, 0, 0, 0);
        auto* pick = new QComboBox();
        pick->addItems(found);
        pick->setMinimumWidth(240);
        pick->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto* search = smallButton(QStringLiteral("Search"),
                                   QStringLiteral("Look through Desktop, Documents, Downloads and AppData for an older MediaRPC .env"));
        auto* browse = smallButton(QStringLiteral("Browse..."), QStringLiteral("Pick the folder that holds your old .env"));
        auto* importBtn = smallButton(QStringLiteral("Import"));
        importBtn->setEnabled(!found.isEmpty());
        lay->addWidget(pick, 1);
        lay->addWidget(search);
        lay->addWidget(browse);
        lay->addWidget(importBtn);
        p->addWidget(row);
        connect(search, &QPushButton::clicked, this, [this, pick, importBtn, search] {
            search->setEnabled(false);
            search->setText(QStringLiteral("Searching..."));
            QApplication::setOverrideCursor(Qt::WaitCursor);
            QApplication::processEvents();
            const QStringList more = firstrun::searchDeep();
            QApplication::restoreOverrideCursor();
            search->setText(QStringLiteral("Search"));
            search->setEnabled(true);
            int added = 0;
            for (const QString& d : more)
                if (pick->findText(d) < 0) {
                    pick->addItem(d);
                    ++added;
                }
            importBtn->setEnabled(pick->count() > 0);
            setMessage(pick->count() == 0 ? QStringLiteral("No older MediaRPC settings found. Use Browse to pick the folder.")
                                          : QStringLiteral("Found %1 folder(s) with MediaRPC settings (%2 new). Pick one and press Import.")
                                                .arg(pick->count()).arg(added),
                       false);
            if (added) pick->showPopup();
        });
        connect(browse, &QPushButton::clicked, this, [this, pick, importBtn] {
            const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Folder with your old MediaRPC .env"),
                                                                pick->currentText().isEmpty() ? QDir::homePath() : pick->currentText());
            if (d.isEmpty()) return;
            if (!QFileInfo(QDir(d).filePath(QStringLiteral(".env"))).isFile()) {
                QMessageBox::warning(this, QLatin1StringView(APP_TITLE), QStringLiteral("That folder has no .env file."));
                return;
            }
            const QString nd = QDir::toNativeSeparators(d);
            if (pick->findText(nd) < 0) pick->insertItem(0, nd);
            pick->setCurrentIndex(pick->findText(nd));
            importBtn->setEnabled(true);
        });
        connect(importBtn, &QPushButton::clicked, this, [this, pick] { importLegacy(pick->currentText()); });
    }

    p = block(QStringLiteral("Settings file"));
    hint(p, breakable(QDir::toNativeSeparators(cfg().envPath())));
}

// ── Advanced pages ───────────────────────────────────────────────────────────

void SettingsWindow::buildMetadata() {
    page(QStringLiteral("Metadata"), true);
    QVBoxLayout* p = block(QStringLiteral("Ratings"));
    auto keyTest = [this, &p](const QString& key, const QString& label, const QString& tip,
                              void (*fn)(QNetworkAccessManager*, QObject*, const QString&, probe::Done)) {
        add({key, label, Kind::Secret, {}, tip});
        auto* result = new QLabel();
        auto* test = smallButton(QStringLiteral("Test"), QStringLiteral("Check this key (no need to save)"));
        QWidget* row = testRow(test, result);
        row->layout()->setContentsMargins(200 + 8, 0, 0, 0);
        result->hide();
        p->addWidget(row);
        item(row, label + QStringLiteral(" test"), true);
        connect(test, &QPushButton::clicked, this, [this, key, fn, test, result] {
            if (!m_ctx.nam) return;
            setResult(result, true, QStringLiteral("Testing..."), true);
            test->setEnabled(false);
            QPointer<QPushButton> guard(test);
            fn(m_ctx.nam, this, formValue(key), [this, guard, result](bool ok, const QString& msg) {
                if (guard) guard->setEnabled(true);
                setResult(result, ok, msg);
            });
        });
    };
    keyTest(QStringLiteral("TMDB_KEY"), QStringLiteral("TMDB API key"),
            QStringLiteral("Primary external rating and poster source (themoviedb.org)."), &probe::tmdb);
    keyTest(QStringLiteral("OMDB_KEY"), QStringLiteral("OMDB API key"), QStringLiteral("IMDb ratings fallback (omdbapi.com)."),
            &probe::omdb);

    p = block(QStringLiteral("Rating order"));
    QBoxLayout* hl = nullptr;
    QWidget* hrow = hbox(&hl);
    hl->addWidget(hintLabel(QStringLiteral("Drag to reorder. The first ticked source with a rating wins; unticked ones are skipped.")), 1);
    auto* reset = resetButton(QStringLiteral("RATING_ORDER"));
    reset->setToolTip(QStringLiteral("Reset to default: emby, tmdb, omdb, critic"));
    hl->addWidget(reset);
    p->addWidget(hrow);
    m_ratingList = new QListWidget();
    m_ratingList->setDragDropMode(QAbstractItemView::InternalMove);
    m_ratingList->setDefaultDropAction(Qt::MoveAction);
    m_ratingList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_ratingList->setFixedHeight(4 * 30 + 12);
    m_ratingList->setMaximumWidth(360);
    m_ratingList->setAccessibleName(QStringLiteral("RATING_ORDER"));
    p->addWidget(m_ratingList);
    connect(m_ratingList->model(), &QAbstractItemModel::rowsMoved, this, [this] { edited(QStringLiteral("RATING_ORDER")); });
    connect(m_ratingList, &QListWidget::itemChanged, this, [this] { edited(QStringLiteral("RATING_ORDER")); });
    Field& f = addCustom(
        QStringLiteral("RATING_ORDER"), QStringLiteral("Rating order"), QStringLiteral("emby,tmdb,omdb,critic"),
        [this] {
            QStringList out;
            for (int i = 0; i < m_ratingList->count(); ++i)
                if (m_ratingList->item(i)->checkState() == Qt::Checked) out << m_ratingList->item(i)->data(Qt::UserRole).toString();
            return out.join(u',');
        },
        [this](const QString& v) {
            const QSignalBlocker b(m_ratingList);
            m_ratingList->clear();
            QStringList seen;
            auto addItem = [this, &seen](const QString& key, bool on) {
                if (key.isEmpty() || seen.contains(key)) return;
                seen << key;
                QString text = key;
                for (const auto& [k, label] : kRatingSources)
                    if (k == key) text = label;
                auto* it = new QListWidgetItem(QStringLiteral("≡  ") + text);
                it->setData(Qt::UserRole, key);
                it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
                it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
                m_ratingList->addItem(it);
            };
            for (const QString& t : v.toLower().split(u',', Qt::SkipEmptyParts)) addItem(t.trimmed(), true);
            for (const auto& [k, label] : kRatingSources) addItem(k, false);
        },
        QStringLiteral("rating order emby tmdb omdb imdb critic"));
    f.reset = reset;
}

void SettingsWindow::buildImages() {
    page(QStringLiteral("Images"), true);
    QVBoxLayout* p = block(QStringLiteral("Image hosting"));
    hint(p, QStringLiteral("Discord needs public image URLs, so local posters are uploaded to Zipline, or ImgBB as fallback."));
    add({QStringLiteral("ZIPLINE_URL"), QStringLiteral("Zipline URL"), Kind::Str, {}});
    add({QStringLiteral("ZIPLINE_TOKEN"), QStringLiteral("Zipline token"), Kind::Secret, {}});
    add({QStringLiteral("ZIPLINE_EXPIRES"), QStringLiteral("Zipline expiry"), Kind::Str, QStringLiteral("7d")});
    add({QStringLiteral("ZIPLINE_FOLDER"), QStringLiteral("Zipline folder"), Kind::Str, QStringLiteral("MediaRPC")});
    add({QStringLiteral("IMGBB_KEY"), QStringLiteral("ImgBB key (fallback)"), Kind::Secret, {}});
    auto* result = new QLabel();
    auto* test = smallButton(QStringLiteral("Test upload"),
                             QStringLiteral("Uploads a tiny test image with the values above (Zipline first, else ImgBB). "
                                            "It expires after an hour (Zipline) or 10 minutes (ImgBB)."));
    QWidget* row = testRow(test, result);
    result->hide();
    p->addWidget(row);
    item(row, QStringLiteral("test upload image"), true);
    connect(test, &QPushButton::clicked, this, [this, test, result] {
        if (!m_ctx.nam) return;
        setResult(result, true, QStringLiteral("Uploading..."), true);
        test->setEnabled(false);
        QPointer<QPushButton> guard(test);
        probe::upload(m_ctx.nam, this, formValue(QStringLiteral("ZIPLINE_URL")), formValue(QStringLiteral("ZIPLINE_TOKEN")),
                      formValue(QStringLiteral("IMGBB_KEY")), [this, guard, result](bool ok, const QString& msg) {
                          if (guard) guard->setEnabled(true);
                          setResult(result, ok, ok ? QStringLiteral("Uploaded: <a href=\"%1\">%1</a>").arg(msg.toHtmlEscaped()) : msg.toHtmlEscaped());
                      });
    });
}

void SettingsWindow::buildTuning() {
    page(QStringLiteral("Tuning"), true);
    QVBoxLayout* p = block(QStringLiteral("Polling"));
    hint(p, QStringLiteral("Defaults suit almost everyone."));
    add({QStringLiteral("UPDATE_INTERVAL"), QStringLiteral("Emby poll interval (s)"), Kind::Int, QStringLiteral("15"),
         QStringLiteral("How often Emby is polled when the live feed is not available."), false, {}, 1, 3600});
    add({QStringLiteral("PLEZY_POLL_INTERVAL"), QStringLiteral("Plezy poll interval (s)"), Kind::Int, QStringLiteral("3"), {}, false, {}, 1, 3600});
    add({QStringLiteral("SILAGE_POLL_INTERVAL"), QStringLiteral("Silo app poll interval (s)"), Kind::Int, QStringLiteral("5"), {}, false, {}, 1, 3600});

    p = block(QStringLiteral("Browser bridge"));
    add({QStringLiteral("BRIDGE_HOST"), QStringLiteral("Bridge host"), Kind::Str, QStringLiteral("127.0.0.1")});
    add({QStringLiteral("BRIDGE_PORT"), QStringLiteral("Bridge port"), Kind::Int, QStringLiteral("5678"),
         QStringLiteral("Must match the port in the browser extension."), false, {}, 1, 65535});
    add({QStringLiteral("BRIDGE_ACTIVITY_TIMEOUT"), QStringLiteral("Clear stale session after (s)"), Kind::Int,
         QStringLiteral("3700"), {}, false, {}, 1, 9'999'999});

    p = block(QStringLiteral("Discord and Emby timing"));
    add({QStringLiteral("RPC_HEARTBEAT"), QStringLiteral("Force presence refresh every (s)"), Kind::Int, QStringLiteral("15")});
    add({QStringLiteral("CLEAR_SETTLE"), QStringLiteral("Wait after clearing presence (s)"), Kind::Float, QStringLiteral("0.5")});
    add({QStringLiteral("PAUSED_SESSION_HOLD"), QStringLiteral("Hold vanished paused Emby session (s)"), Kind::Int, QStringLiteral("8")});
    add({QStringLiteral("RECONCILE_TIMEOUT"), QStringLiteral("Emby re-check timeout (s)"), Kind::Int, QStringLiteral("4")});

    p = block(QStringLiteral("Caches"));
    add({QStringLiteral("POSTER_NULL_TTL"), QStringLiteral("Retry failed poster after (s)"), Kind::Int, QStringLiteral("300")});
    add({QStringLiteral("CACHE_MAX_SIZE"), QStringLiteral("Max entries per cache"), Kind::Int, QStringLiteral("300")});
    add({QStringLiteral("IMG_CACHE_SAVE_INTERVAL"), QStringLiteral("Image cache save interval (s)"), Kind::Int, QStringLiteral("15")});
}

void SettingsWindow::buildPanelExtras() {
    page(QStringLiteral("Panel & pill"), true);
    QVBoxLayout* p = block(QStringLiteral("Now Playing panel"));
    add({QStringLiteral("PANEL_SCALE"), QStringLiteral("Panel size (%)"), Kind::Int, QStringLiteral("100"),
         QStringLiteral("70 to 200. Applies after restart."), false, {}, 70, 200});
    add({QStringLiteral("PANEL_ANIMATIONS"), QStringLiteral("Slide and fade animations"), Kind::Bool, QStringLiteral("true")});
    p = block(QStringLiteral("Taskbar pill"));
    add({QStringLiteral("PILL_LOOK"), QStringLiteral("Colours"), Kind::Choice, QStringLiteral("taskbar"), {}, false,
         {{QStringLiteral("taskbar"), QStringLiteral("Windows taskbar")}, {QStringLiteral("panel"), QStringLiteral("Panel (accent)")}}});
    add({QStringLiteral("PILL_FONT_PX"), QStringLiteral("Font size (px)"), Kind::Int, QStringLiteral("12"), {}, false, {}, 8, 24});
    add({QStringLiteral("PILL_AUTO_DOCK"), QStringLiteral("Dock beside other taskbar widgets"), Kind::Bool, QStringLiteral("true")});
    add({QStringLiteral("PILL_OFFSET"), QStringLiteral("Position offset (px)"), Kind::Int, QStringLiteral("0"),
         QStringLiteral("Set by dragging the pill. 0 = its default spot."), false, {}, -10000, 10000});
}

void SettingsWindow::buildDebug() {
    page(QStringLiteral("Debug"), true);
    QVBoxLayout* p = block(QStringLiteral("Logging"));
    add({QStringLiteral("DEBUG"), QStringLiteral("Verbose debug logging"), Kind::Bool, QStringLiteral("false"),
         QStringLiteral("Per-tick logging (rating chains, timer recalcs). Turn on only when debugging.")});
    QBoxLayout* l = nullptr;
    QWidget* row = hbox(&l);
    auto* openLog = smallButton(QStringLiteral("Open log file"));
    connect(openLog, &QPushButton::clicked, this, [] {
        const QString log = QDir(cfg().settingsDir()).filePath(QStringLiteral("mediarpc-cport.log"));
        if (QFile::exists(log)) QDesktopServices::openUrl(QUrl::fromLocalFile(log));
    });
    l->addWidget(openLog);
    l->addWidget(hintLabel(breakable(QDir::toNativeSeparators(QDir(cfg().settingsDir()).filePath(QStringLiteral("mediarpc-cport.log"))))), 1);
    p->addWidget(row);
    item(row, QStringLiteral("open log file"), true);
}

}  // namespace mrpc::ui
