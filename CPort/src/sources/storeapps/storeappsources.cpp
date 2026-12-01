// Microsoft Store Netflix and Disney+ apps.
//
// Both Store apps are Edge showing the website in an app window
//   Netflix:  msedge.exe --app-id=... --ip-aumid=4DF9E0F8.Netflix_...!Netflix.App
//   Disney+:  Edge web app, app id Disney.37853FC22B2CE_...!App
// so no extension sees them unless the user installs ours in Edge. Instead:
//   * AppMediaWatcher: play/pause/length/position from Windows media controls, and
//     the page URL (/watch/<id>, /play/<id>, /browse, ...) via UI Automation.
//   * NetflixTitles / DisneyTitles: the id in the URL -> movie or show + S/E, from
//     the services' public title pages.
// The result is a MediaActivity (service "netflix" / "disney") rendered by
// MediaRenderer, so it looks exactly like the same site in the browser: same TMDB
// lookup, templates and hide rule.

#include "app/config.h"
#include "app/log.h"
#include "appmediawatcher.h"
#include "disneytitles.h"
#include "netflixtitles.h"
#include "sources/browser/mediarenderer.h"
#include "sources/source.h"

#include <QDateTime>
#include <QRegularExpression>
#include <cmath>
#include <memory>

namespace mrpc {

class StoreAppSource : public Source {
public:
    int priority() const override { return StoreApp; }

    void start() override {
        m_enabled = cfg().flag(QStringLiteral("STORE_APPS_ENABLED"), true) && cfg().flag(enabledKey(), true);
        if (!m_enabled) return;
        startResolver();
        m_watcher = std::make_unique<AppMediaWatcher>(aumidNeedle(), host(), playMarker());
        connect(m_watcher.get(), &AppMediaWatcher::snapshot, this, [this](const AppMediaSnapshot& s) { onSnapshot(s); });
        m_watcher->start();
    }

    void stop() override { m_watcher.reset(); }
    bool active() override { return m_enabled && m_snap.session; }
    void render() override {
        if (active()) m_renderer.render(activity(), ctx);
    }
    void reset() override { m_renderer.reset(); }
    void setBackground(bool bg) override {
        if (m_watcher) m_watcher->setBackground(bg);
    }

protected:
    virtual QString enabledKey() const = 0;
    virtual QString aumidNeedle() const = 0;
    virtual QString host() const = 0;
    virtual QString playMarker() const = 0;      // "/watch/"
    virtual QString service() const = 0;         // MediaRenderer service key
    virtual void startResolver() = 0;
    // URL -> id (empty: not a playback page).
    virtual QString idFromUrl(const QString& url) const = 0;
    // Cached lookup; nullopt while it is fetched.
    virtual std::optional<StoreTitle> lookup(const QString& id) = 0;
    // Name from the media session: shown until the lookup answers. Disney+ puts the
    // real title there, so it also beats the page name (which can be localized).
    virtual QString fallbackTitle(const AppMediaSnapshot& s) const = 0;

    void titleResolved(const QString& id) {
        if (id == m_id) Q_EMIT changed();
    }

private:
    void onSnapshot(const AppMediaSnapshot& s) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (s.uiaMs >= 0) mrpcDebug() << QStringLiteral("[%1-app] url %2 (%3 ms)").arg(service(), s.url).arg(s.uiaMs);
        const bool big = s.session != m_snap.session || s.playing != m_snap.playing || s.url != m_snap.url ||
                         s.smtcTitle != m_snap.smtcTitle || std::abs(s.durationS - m_snap.durationS) > 1 ||
                         std::abs(s.positionAt(now) - m_snap.positionAt(now)) > 5;
        m_snap = s;
        m_id = idFromUrl(s.url);
        if (big) Q_EMIT changed();
    }

    MediaActivity activity() {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        MediaActivity a;
        a.service = service();
        a.active = true;
        a.receivedAtMs = now;   // position below is already "now"
        a.paused = !m_snap.playing;
        a.duration = m_snap.durationS;
        a.position = m_snap.positionAt(now);

        const QString fallback = fallbackTitle(m_snap);
        // No URL (UIA unreadable): trust the media session if it names something.
        const bool watching = !m_id.isEmpty() || (m_snap.url.isEmpty() && (m_snap.durationS > 300 || !fallback.isEmpty()));
        if (!watching) {
            a.mode = QStringLiteral("browsing");   // home, search, title pages, trailers
            return a;
        }
        a.mode = QStringLiteral("playing");
        a.title = fallback.isEmpty() ? MediaRenderer::serviceLabel(service()) : fallback;
        if (!m_id.isEmpty()) {
            if (const auto t = lookup(m_id); t && t->found && !t->name.isEmpty()) {
                a.title = fallback.isEmpty() ? t->name : fallback;
                a.year = t->year;
                a.mediaType = t->show ? QStringLiteral("tv") : QStringLiteral("movie");
                if (t->show && t->episode > 0) {
                    const QString se = QStringLiteral("S%1 E%2").arg(t->season).arg(t->episode);
                    a.subtitle = t->episodeTitle.isEmpty() ? se : QStringLiteral("%1 - %2").arg(se, t->episodeTitle);
                }
            }
        }
        return a;
    }

    bool m_enabled = true;
    std::unique_ptr<AppMediaWatcher> m_watcher;
    AppMediaSnapshot m_snap;
    QString m_id;
    MediaRenderer m_renderer{QStringLiteral("browser")};
};

// --- Netflix -------------------------------------------------------------------------

class NetflixAppSource : public StoreAppSource {
public:
    QString id() const override { return QStringLiteral("netflixapp"); }

protected:
    QString enabledKey() const override { return QStringLiteral("NETFLIX_APP_ENABLED"); }
    QString aumidNeedle() const override { return QStringLiteral("Netflix"); }
    QString host() const override { return QStringLiteral("netflix.com"); }
    QString playMarker() const override { return QStringLiteral("/watch/"); }
    QString service() const override { return QStringLiteral("netflix"); }

    void startResolver() override {
        m_titles = std::make_unique<NetflixTitles>(ctx.nam);
        connect(m_titles.get(), &NetflixTitles::resolved, this, [this](qint64 id) { titleResolved(QString::number(id)); });
    }
    QString idFromUrl(const QString& url) const override {
        static const QRegularExpression re(QStringLiteral(R"(/watch/(\d+))"));
        const auto m = re.match(url);
        return m.hasMatch() ? m.captured(1) : QString();
    }
    std::optional<StoreTitle> lookup(const QString& id) override { return m_titles->lookup(id.toLongLong()); }
    // While a video plays the page title is just "Netflix": nothing to show yet.
    QString fallbackTitle(const AppMediaSnapshot&) const override { return {}; }

private:
    std::unique_ptr<NetflixTitles> m_titles;
};

// --- Disney+ -------------------------------------------------------------------------

class DisneyAppSource : public StoreAppSource {
public:
    QString id() const override { return QStringLiteral("disneyapp"); }

protected:
    QString enabledKey() const override { return QStringLiteral("DISNEY_APP_ENABLED"); }
    QString aumidNeedle() const override { return QStringLiteral("Disney"); }
    QString host() const override { return QStringLiteral("disneyplus.com"); }
    QString playMarker() const override { return QStringLiteral("/play/"); }
    QString service() const override { return QStringLiteral("disney"); }

    void startResolver() override {
        m_titles = std::make_unique<DisneyTitles>(ctx.nam);
        connect(m_titles.get(), &DisneyTitles::resolved, this, [this](const QString& id) { titleResolved(id); });
    }
    QString idFromUrl(const QString& url) const override {
        // https://www.disneyplus.com/da-dk/play/<uuid>: remember the app's locale too.
        static const QRegularExpression re(QStringLiteral(R"(disneyplus\.com/(?:([a-z]{2}-[a-z]{2})/)?play/([0-9a-fA-F-]{36}))"),
                                           QRegularExpression::CaseInsensitiveOption);
        const auto m = re.match(url);
        if (!m.hasMatch()) return {};
        m_locale = m.captured(1).toLower();
        return m.captured(2).toLower();
    }
    std::optional<StoreTitle> lookup(const QString& id) override { return m_titles->lookup(id, m_locale); }
    // The player page title is the show or movie: "Not Dead Yet | Disney+".
    QString fallbackTitle(const AppMediaSnapshot& s) const override {
        QString t = s.smtcTitle;
        const int bar = t.indexOf(QStringLiteral(" | "));
        if (bar > 0) t = t.left(bar);
        t = t.trimmed();
        return t.compare(QStringLiteral("Disney+"), Qt::CaseInsensitive) == 0 ? QString() : t;
    }

private:
    std::unique_ptr<DisneyTitles> m_titles;
    mutable QString m_locale;
};

}  // namespace mrpc

using mrpc::DisneyAppSource;
using mrpc::NetflixAppSource;
MRPC_REGISTER_SOURCE(NetflixAppSource)
MRPC_REGISTER_SOURCE(DisneyAppSource)
