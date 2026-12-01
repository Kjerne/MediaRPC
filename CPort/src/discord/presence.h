#pragma once
// Presence = discord_rpc.py: one Discord connection shared by every source, with
// the rate-limit guard (push only on change or heartbeat), clear-on-change with a
// settle delay, reconnect backoff, and the RPC_BUTTONS buttons.

#include "discordipc.h"

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QVariant>
#include <optional>

namespace mrpc {

struct Activity {
    QString name;          // header "<verb> <name>"; empty = Discord app name
    int type = 3;          // 2 Listening, 3 Watching
    QString details, state;
    QString largeImage, largeText, smallImage, smallText;
    std::optional<qint64> start, end;   // unix seconds
    QJsonArray buttons;

    // UI only (Now Playing panel / taskbar pill), never sent to Discord.
    QString serviceLabel;                     // "Netflix", "Plezy"... (empty = from source id)
    QString serviceKey;                       // tpl::SERVICE_KEYS entry, for DISCORD_HIDE
    QHash<QString, QString> tokens;           // template tokens (discord/template.h), for the settings preview
    bool paused = false;
    double positionS = -1, durationS = -1;   // -1 = unknown; position as of uiStampMs
    qint64 uiStampMs = 0;

    QJsonObject toJson() const;
};

// Ids of the item being watched, for the dynamic imdb/tmdb buttons.
struct ButtonContext {
    QString imdbId, tmdbId, mediaType;
};

class Presence : public QObject {
    Q_OBJECT
public:
    explicit Presence(QObject* parent = nullptr);

    void start();                 // first connect attempt (+ backoff afterwards)
    bool connected() const { return m_ipc.isReady(); }
    const DiscordUser& user() const { return m_ipc.user(); }
    // The current request is held back by DISCORD_HIDE (Discord shows nothing for it).
    bool hiddenNow() const { return m_hasRequested && m_hidden; }

    // Push only when `signature` changed or RPC_HEARTBEAT passed. Returns true if sent
    // (or queued behind a clear's settle delay).
    // When DISCORD_HIDE lists activity.serviceKey the activity is still recorded for
    // the UI (lastRequested) but Discord is cleared once instead; un-hiding re-pushes.
    bool push(const QString& signature, const Activity& activity);
    // Clear so Discord drops stale timestamps on an item/pause change; no-op if !changed.
    void clearForChange(bool changed);
    // Clear when switching away from a source (App's _leave_clear).
    void leaveClear();
    bool safeClear();
    void forgetSignature() { m_lastSig.clear(); }

    // The activity the current source last asked to show (even if rate-limited or
    // Discord is down), for the UI. Reset by safeClear / leaveClear.
    bool hasRequested() const { return m_hasRequested; }
    const Activity& lastRequested() const { return m_lastRequested; }

    QJsonArray buttons(const ButtonContext& ctx = {}) const;
    // Build a signature from the fields that matter (Python's payload_sig tuple).
    static QString signature(std::initializer_list<QVariant> parts);

public Q_SLOTS:
    void refresh();               // tray "Refresh": reconnect and re-push

Q_SIGNALS:
    void connectionChanged(bool connected);
    void refreshed();             // sources reset their timer caches

private:
    void tryConnect();
    void scheduleReconnect();
    void flushPending();

    DiscordIpc m_ipc;
    QString m_clientId;
    QTimer m_reconnect;
    int m_attempts = 0;
    QString m_lastSig;
    qint64 m_lastPushMs = 0;
    qint64 m_holdUntilMs = 0;
    std::optional<std::pair<QString, Activity>> m_pending;
    Activity m_lastRequested;
    bool m_hasRequested = false;
    QString m_loggedSig;          // last signature written to the debug log
    bool m_hidden = false;        // DISCORD_HIDE: Discord was cleared for the current service
    int m_heartbeatS = 15;
    int m_settleMs = 500;
};

}  // namespace mrpc
