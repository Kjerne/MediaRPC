#pragma once
// What MediaRPC is showing right now, for the UI (tray popup panel, taskbar pill).
// App updates it every tick from the Activity the active source asked Presence to
// show; the UI only listens to changed(). Presence logic never depends on it.

#include "discord/presence.h"

#include <QObject>

namespace mrpc {

class NowPlaying : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    bool active() const { return m_active; }
    QString sourceId() const { return m_sourceId; }       // emby | plezy | silage | browser | emby-browsing
    QString sourceLabel() const;                          // "Emby", "Plezy", "Netflix"...
    const Activity& activity() const { return m_activity; }
    // Live position now (advances while playing); -1 = unknown.
    double positionNow() const;

    bool discordConnected() const { return m_discord; }
    const DiscordUser& discordUser() const { return m_user; }
    bool hiddenFromDiscord() const { return m_hidden; }   // current item held back by DISCORD_HIDE

    // Discord-style status for the panel avatar dot and the extension popup:
    //   Offline  red    Discord not connected
    //   Online   green  connected, nothing shown
    //   Live     accent presence showing the current item
    //   Held     grey   presence paused by the user, or the item is hidden from Discord
    enum class DiscordState { Offline, Online, Live, Held };
    DiscordState discordState() const;
    static QString stateName(DiscordState s);   // "offline" | "online" | "live" | "held"
    QString statusLine() const;                 // "Watching Severance", "Online", ...
    bool presencePaused() const { return m_userPaused; }
    QString updateVersion() const { return m_update; }   // empty = none

    void set(const QString& sourceId, const Activity& a);
    void clear();
    void setDiscordConnected(bool on, const DiscordUser& user = {});
    void setHiddenFromDiscord(bool on);
    void setPresencePaused(bool on);
    void setUpdateVersion(const QString& v);

Q_SIGNALS:
    void changed();          // activity / source changed (not emitted for identical ticks)
    void statusChanged();    // discord (incl. user) / hidden / paused-by-user / update

private:
    bool m_active = false;
    QString m_sourceId;
    Activity m_activity;
    bool m_discord = false, m_userPaused = false, m_hidden = false;
    DiscordUser m_user;
    QString m_update;
};

}  // namespace mrpc
