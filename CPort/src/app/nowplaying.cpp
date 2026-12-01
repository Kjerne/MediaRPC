#include "nowplaying.h"

#include <QDateTime>
#include <algorithm>
#include <cmath>

namespace mrpc {

QString NowPlaying::sourceLabel() const {
    if (!m_activity.serviceLabel.isEmpty()) return m_activity.serviceLabel;
    if (m_sourceId.startsWith(QStringLiteral("emby"))) return QStringLiteral("Emby");
    if (m_sourceId == QStringLiteral("plezy")) return QStringLiteral("Plezy");
    if (m_sourceId == QStringLiteral("silage")) return QStringLiteral("Silo");
    if (m_sourceId == QStringLiteral("browser")) return QStringLiteral("Browser");
    return m_sourceId;
}

double NowPlaying::positionNow() const {
    const Activity& a = m_activity;
    if (a.positionS < 0) return -1;
    if (a.paused || !a.uiStampMs) return a.positionS;
    double p = a.positionS + (QDateTime::currentMSecsSinceEpoch() - a.uiStampMs) / 1000.0;
    if (a.durationS > 0) p = std::min(p, a.durationS);
    return p;
}

void NowPlaying::set(const QString& sourceId, const Activity& a) {
    // Same content as last tick (position just advanced as expected) -> no signal.
    const bool same = m_active && sourceId == m_sourceId && a.toJson() == m_activity.toJson() &&
                      a.paused == m_activity.paused && std::abs(positionNow() - a.positionS) < 3;
    m_activity = a;
    m_sourceId = sourceId;
    m_active = true;
    if (!same) Q_EMIT changed();
}

void NowPlaying::clear() {
    if (!m_active) return;
    m_active = false;
    m_sourceId.clear();
    m_activity = {};
    Q_EMIT changed();
}

void NowPlaying::setDiscordConnected(bool on, const DiscordUser& user) {
    const DiscordUser u = on ? user : m_user;   // keep the last user while offline (avatar stays)
    if (on == m_discord && u.id == m_user.id && u.avatar == m_user.avatar && u.globalName == m_user.globalName) return;
    m_discord = on;
    m_user = u;
    Q_EMIT statusChanged();
}

void NowPlaying::setHiddenFromDiscord(bool on) {
    if (on == m_hidden) return;
    m_hidden = on;
    Q_EMIT statusChanged();
}

NowPlaying::DiscordState NowPlaying::discordState() const {
    if (!m_discord) return DiscordState::Offline;
    if (m_userPaused || (m_active && m_hidden)) return DiscordState::Held;
    if (m_active) return DiscordState::Live;
    return DiscordState::Online;
}

QString NowPlaying::stateName(DiscordState s) {
    switch (s) {
    case DiscordState::Offline: return QStringLiteral("offline");
    case DiscordState::Online: return QStringLiteral("online");
    case DiscordState::Live: return QStringLiteral("live");
    case DiscordState::Held: return QStringLiteral("held");
    }
    return {};
}

QString NowPlaying::statusLine() const {
    switch (discordState()) {
    case DiscordState::Offline: return QStringLiteral("Discord not connected - retrying");
    case DiscordState::Online: return QStringLiteral("Online");
    case DiscordState::Held:
        return m_userPaused ? QStringLiteral("Presence paused")
                            : QStringLiteral("Hidden from Discord (%1)").arg(sourceLabel());
    case DiscordState::Live: {
        const QString what = m_activity.name.isEmpty() ? sourceLabel() : m_activity.name;
        return (m_activity.paused ? QStringLiteral("Paused: ") : QStringLiteral("Watching ")) + what;
    }
    }
    return {};
}

void NowPlaying::setPresencePaused(bool on) {
    if (on == m_userPaused) return;
    m_userPaused = on;
    Q_EMIT statusChanged();
}

void NowPlaying::setUpdateVersion(const QString& v) {
    if (v == m_update) return;
    m_update = v;
    Q_EMIT statusChanged();
}

}  // namespace mrpc
