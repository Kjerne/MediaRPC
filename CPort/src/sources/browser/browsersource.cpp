// Browser-extension source: Netflix, Disney+, TV 2 Play, Silo via the bridge.

#include "app/config.h"
#include "app/nowplaying.h"
#include "bridgeserver.h"
#include "version.h"
#include "mediarenderer.h"
#include "sources/source.h"

#include <QDateTime>

namespace mrpc {

class BrowserSource : public Source {
public:
    QString id() const override { return QStringLiteral("browser"); }
    int priority() const override { return Browser; }

    void start() override {
        m_enabled = cfg().flag(QStringLiteral("BRIDGE_ENABLED"), true);
        m_timeoutMs = cfg().integer(QStringLiteral("BRIDGE_ACTIVITY_TIMEOUT"), 3700) * 1000LL;
        m_bridge.bridgeEnabled = m_enabled;
        m_bridge.statusActivity = [this] { return current(); };
        m_bridge.statusExtra = [this] { return statusExtra(); };
        connect(&m_bridge, &BridgeServer::received, this, &Source::changed);
        // The server runs even when disabled so the popup can show "bridge off".
        m_bridge.listen(cfg().str(QStringLiteral("BRIDGE_HOST"), QStringLiteral("127.0.0.1")),
                        static_cast<quint16>(cfg().integer(QStringLiteral("BRIDGE_PORT"), 5678)));
    }

    bool active() override { return current().has_value(); }

    void render() override {
        if (const auto a = current()) m_renderer.render(*a, ctx);
    }

    void reset() override { m_renderer.reset(); }

    // The extension pings /status while the browser runs: every 10 s in Firefox,
    // every 30 s in Chrome (MV3 alarm; the service worker sleeps in between).
    std::optional<bool> peerOnline() const override {
        if (!m_enabled) return std::nullopt;
        const qint64 last = m_bridge.lastExtensionMs();
        return last > 0 && QDateTime::currentMSecsSinceEpoch() - last < 45'000;
    }

private:
    // /status additions for the extension popup's status chip. Older apps (Python
    // 1.x) do not send these, so the popup must treat them as optional.
    //   app:     {name, version, build: "cpp"}
    //   discord: {connected, state: offline|online|live|held, statusLine, user: {name, avatar} | null}
    //   shown:   {source, service, serviceKey, details, state, paused, hidden} | null
    QJsonObject statusExtra() const {
        QJsonObject out{{QStringLiteral("app"), QJsonObject{{QStringLiteral("name"), QStringLiteral("MediaRPC")},
                                                            {QStringLiteral("version"), QString::fromLatin1(VERSION)},
                                                            {QStringLiteral("build"), QStringLiteral("cpp")}}}};
        const NowPlaying* np = ctx.nowPlaying;
        if (!np) return out;
        const DiscordUser& u = np->discordUser();
        out.insert(QStringLiteral("discord"),
                   QJsonObject{{QStringLiteral("connected"), np->discordConnected()},
                               {QStringLiteral("state"), NowPlaying::stateName(np->discordState())},
                               {QStringLiteral("statusLine"), np->statusLine()},
                               {QStringLiteral("user"), u.valid() ? QJsonValue(QJsonObject{{QStringLiteral("name"), u.displayName()},
                                                                                           {QStringLiteral("avatar"), u.avatarUrl()}})
                                                                  : QJsonValue()}});
        if (np->active()) {
            const Activity& a = np->activity();
            out.insert(QStringLiteral("shown"), QJsonObject{{QStringLiteral("source"), np->sourceId()},
                                                            {QStringLiteral("service"), np->sourceLabel()},
                                                            {QStringLiteral("serviceKey"), a.serviceKey},
                                                            {QStringLiteral("details"), a.details},
                                                            {QStringLiteral("state"), a.state},
                                                            {QStringLiteral("paused"), a.paused},
                                                            {QStringLiteral("hidden"), np->hiddenFromDiscord()}});
        } else {
            out.insert(QStringLiteral("shown"), QJsonValue());
        }
        return out;
    }

    // get_netflix_activity: enabled, fresh, and its service not switched off.
    std::optional<MediaActivity> current() const {
        if (!m_enabled) return std::nullopt;
        auto a = m_bridge.latest();
        if (!a) return std::nullopt;
        if (QDateTime::currentMSecsSinceEpoch() - a->receivedAtMs > m_timeoutMs) return std::nullopt;
        const QString service = a->service.isEmpty() ? QStringLiteral("netflix") : a->service.toLower();
        if (!cfg().flag(service.toUpper() + QStringLiteral("_ENABLED"), true)) return std::nullopt;
        return a;
    }

    BridgeServer m_bridge;
    MediaRenderer m_renderer;
    bool m_enabled = true;
    qint64 m_timeoutMs = 3700'000;
};

}  // namespace mrpc

using mrpc::BrowserSource;
MRPC_REGISTER_SOURCE(BrowserSource)
