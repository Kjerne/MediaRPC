#pragma once
// Turns a MediaActivity into a Discord presence (source_browser.update_netflix_rpc).
// Shared by the browser bridge and Silage. Keeps the timer anchor between ticks so
// the progress bar only re-anchors on title/episode/pause change or a seek.

#include "mediaactivity.h"
#include "sources/source.h"

#include <optional>

namespace mrpc {

class MediaRenderer {
public:
    // source: template source id ("browser", or "silage" when Silage renders through it).
    explicit MediaRenderer(QString source = QStringLiteral("browser")) : m_source(std::move(source)) {}

    void render(const MediaActivity& activity, const SourceContext& ctx);
    void reset();

    static QString serviceLabel(const QString& service);
    static QString serviceLogo(const QString& service);

private:
    QString m_source;
    std::optional<QString> m_lastTitle, m_lastSubtitle;
    bool m_lastPaused = false;
    std::optional<qint64> m_start, m_end;
    bool m_browsingHidden = false;
};

}  // namespace mrpc
