#include "presence.h"

#include "app/config.h"
#include "app/log.h"
#include "template.h"

#include <QDateTime>

namespace mrpc {

namespace {
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
}

namespace {
// Discord rejects the WHOLE activity when a text field is shorter than 2 or longer
// than 128 characters ("details length must be at least 2 characters long"), so a
// 1-letter title would blank the presence. Pad / cut instead.
QString fit(const QString& s) {
    QString t = s.trimmed();
    if (t.isEmpty()) return {};
    if (t.size() < 2) t += QChar(0x200B);   // zero-width space
    if (t.size() > 128) t = t.left(127) + QChar(0x2026);
    return t;
}
}  // namespace

QJsonObject Activity::toJson() const {
    QJsonObject a{{QStringLiteral("type"), type}};
    const QString nameF = fit(name), detailsF = fit(details), stateF = fit(state);
    const QString largeTextF = fit(largeText), smallTextF = fit(smallText);
    if (!nameF.isEmpty()) a.insert(QStringLiteral("name"), nameF);
    if (!detailsF.isEmpty()) a.insert(QStringLiteral("details"), detailsF);
    if (!stateF.isEmpty()) a.insert(QStringLiteral("state"), stateF);
    if (start) {
        QJsonObject ts{{QStringLiteral("start"), *start}};
        if (end) ts.insert(QStringLiteral("end"), *end);
        a.insert(QStringLiteral("timestamps"), ts);
    }
    QJsonObject assets;
    if (!largeImage.isEmpty()) assets.insert(QStringLiteral("large_image"), largeImage);
    if (!largeTextF.isEmpty()) assets.insert(QStringLiteral("large_text"), largeTextF);
    if (!smallImage.isEmpty()) assets.insert(QStringLiteral("small_image"), smallImage);
    if (!smallTextF.isEmpty()) assets.insert(QStringLiteral("small_text"), smallTextF);
    if (!assets.isEmpty()) a.insert(QStringLiteral("assets"), assets);
    if (!buttons.isEmpty()) a.insert(QStringLiteral("buttons"), buttons);
    return a;
}

Presence::Presence(QObject* parent) : QObject(parent) {
    m_reconnect.setSingleShot(true);
    connect(&m_reconnect, &QTimer::timeout, this, &Presence::tryConnect);
    connect(&m_ipc, &DiscordIpc::ready, this, [this](const QString& user) {
        mrpcLog() << "Connected to Discord RPC as" << user;
        m_attempts = 0;
        m_lastSig.clear();   // re-push whatever is current
        Q_EMIT connectionChanged(true);
    });
    connect(&m_ipc, &DiscordIpc::disconnected, this, [this](const QString& reason) {
        mrpcLog() << "Discord RPC lost:" << reason;
        Q_EMIT connectionChanged(false);
        scheduleReconnect();
    });
}

void Presence::start() {
    m_clientId = cfg().str(QStringLiteral("DISCORD_CLIENT_ID"));
    m_heartbeatS = cfg().integer(QStringLiteral("RPC_HEARTBEAT"), 15);
    m_settleMs = static_cast<int>(cfg().number(QStringLiteral("CLEAR_SETTLE"), 0.5) * 1000);
    if (m_clientId.isEmpty()) {
        mrpcLog() << "DISCORD_CLIENT_ID not set - Discord presence disabled";
        return;
    }
    tryConnect();
}

void Presence::tryConnect() {
    if (m_clientId.isEmpty() || m_ipc.isReady()) return;
    if (!m_ipc.connectTo(m_clientId)) {
        ++m_attempts;
        mrpcDebug() << "Discord not reachable (attempt" << m_attempts << ")";
        scheduleReconnect();
        return;
    }
    // Pipe open; if READY never arrives, retry later.
    m_reconnect.start(10'000);
}

void Presence::scheduleReconnect() {
    // 5 s, 10, 20 ... capped at 5 min, like check_rpc_health.
    const int s = std::min(300, 5 * (1 << std::min(m_attempts, 6)));
    m_reconnect.start(s * 1000);
}

void Presence::refresh() {
    mrpcLog() << "Manually refreshing RPC";
    m_attempts = 0;
    m_lastSig.clear();
    m_lastPushMs = 0;
    m_pending.reset();
    Q_EMIT refreshed();
    m_ipc.close();
    tryConnect();
}

bool Presence::safeClear() {
    m_hasRequested = false;
    return m_ipc.clearActivity();
}

void Presence::clearForChange(bool changed) {
    if (!changed) return;
    if (safeClear()) m_holdUntilMs = nowMs() + m_settleMs;
    m_lastSig.clear();
}

void Presence::leaveClear() { clearForChange(true); }

bool Presence::push(const QString& sig, const Activity& activity) {
    m_lastRequested = activity;
    m_hasRequested = true;
    if (sig != m_loggedSig) {
        m_loggedSig = sig;
        mrpcDebug() << "[Presence] request:" << activity.serviceKey << "| details:" << activity.details
                    << "| state:" << activity.state;
    }

    // Hide from Discord: clear once on the way in, nothing while it stays hidden.
    if (tpl::hidden(activity.serviceKey)) {
        if (!m_hidden) {
            m_hidden = true;
            m_pending.reset();
            m_lastSig.clear();
            if (m_ipc.isReady()) m_ipc.clearActivity();
            mrpcLog() << "[Presence]" << activity.serviceKey << "is hidden from Discord (DISCORD_HIDE): cleared";
        }
        return false;
    }
    if (m_hidden) {
        m_hidden = false;
        m_lastSig.clear();   // force the re-push below
        mrpcLog() << "[Presence]" << (activity.serviceKey.isEmpty() ? QStringLiteral("activity") : activity.serviceKey)
                  << "no longer hidden: pushing to Discord";
    }

    if (!m_ipc.isReady()) return false;
    const qint64 now = nowMs();
    if (sig == m_lastSig && now - m_lastPushMs <= m_heartbeatS * 1000LL) return false;

    if (now < m_holdUntilMs) {
        // A clear just went out; let Discord drop the old activity first.
        const bool armed = m_pending.has_value();
        m_pending = std::make_pair(sig, activity);
        if (!armed) QTimer::singleShot(static_cast<int>(m_holdUntilMs - now), this, &Presence::flushPending);
        return true;
    }
    if (!m_ipc.setActivity(activity.toJson())) return false;
    m_lastSig = sig;
    m_lastPushMs = now;
    return true;
}

void Presence::flushPending() {
    if (!m_pending) return;
    auto [sig, act] = *m_pending;
    m_pending.reset();
    m_holdUntilMs = 0;
    push(sig, act);
}

QJsonArray Presence::buttons(const ButtonContext& ctx) const {
    const QString spec = cfg().str(QStringLiteral("RPC_BUTTONS"), QStringLiteral("letterboxd,serializd"));
    auto btn = [](const QString& label, const QString& url) {
        return QJsonObject{{QStringLiteral("label"), label}, {QStringLiteral("url"), url}};
    };
    QJsonArray out;
    for (QString tok : spec.split(u',')) {
        tok = tok.trimmed();
        if (tok.isEmpty()) continue;
        QJsonObject b;
        if (tok.contains(u'|')) {
            const QString label = tok.section(u'|', 0, 0).trimmed();
            const QString url = tok.section(u'|', 1).trimmed();
            if (!label.isEmpty() && !url.isEmpty()) b = btn(label, url);
        } else {
            const QString kind = tok.toLower();
            if (kind == QStringLiteral("letterboxd") || kind == QStringLiteral("serializd") || kind == QStringLiteral("trakt")) {
                const QString key = kind.toUpper() + QStringLiteral("_URL");
                const QString def = kind == QStringLiteral("letterboxd") ? QStringLiteral("https://letterboxd.com/Kjerne/")
                                  : kind == QStringLiteral("serializd")  ? QStringLiteral("https://www.serializd.com/user/Kjerne/profile")
                                                                         : QString();
                const QString url = cfg().str(key, def);
                const QString label = kind == QStringLiteral("letterboxd") ? QStringLiteral("Letterboxd")
                                    : kind == QStringLiteral("serializd")  ? QStringLiteral("Serializd")
                                                                           : QStringLiteral("Trakt");
                if (!url.isEmpty()) b = btn(label, url);
            } else if (kind == QStringLiteral("imdb") && !ctx.imdbId.isEmpty()) {
                const QString id = ctx.imdbId.startsWith(QStringLiteral("tt")) ? ctx.imdbId : QStringLiteral("tt") + ctx.imdbId;
                b = btn(QStringLiteral("IMDb"), QStringLiteral("https://www.imdb.com/title/%1/").arg(id));
            } else if (kind == QStringLiteral("tmdb") && !ctx.tmdbId.isEmpty()) {
                const QString mt = ctx.mediaType.toLower();
                const bool tv = mt == QStringLiteral("tv") || mt == QStringLiteral("episode") || mt == QStringLiteral("series");
                b = btn(QStringLiteral("TMDB"), QStringLiteral("https://www.themoviedb.org/%1/%2")
                                                    .arg(tv ? QStringLiteral("tv") : QStringLiteral("movie"), ctx.tmdbId));
            }
        }
        if (!b.isEmpty()) {
            out.append(b);
            if (out.size() >= 2) break;   // Discord's cap
        }
    }
    return out;
}

QString Presence::signature(std::initializer_list<QVariant> parts) {
    QStringList s;
    for (const QVariant& v : parts) s << (v.isNull() ? QStringLiteral("\x01") : v.toString());
    return s.join(u'\x1f');
}

}  // namespace mrpc
