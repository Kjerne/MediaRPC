#pragma once
// One playback report: what the browser extension POSTs to /bridge, and what
// Silage produces too (both render through MediaRenderer).

#include <QJsonObject>
#include <QString>

namespace mrpc {

struct MediaActivity {
    QString service;          // netflix | disney | tv2 | silo | ...
    QString mode;             // playing | browsing
    QString title, subtitle;
    bool active = false, paused = false, live = false, backgroundHeartbeat = false;
    double position = 0, duration = 0;   // seconds
    int year = 0;                        // release year when the source knows it (0 = unknown)
    QString mediaType;                   // "movie" | "tv" when the source knows it, else guessed from subtitle
    qint64 receivedAtMs = 0;             // when we got it (ms since epoch)

    QJsonObject toJson() const {
        return {{QStringLiteral("service"), service},   {QStringLiteral("mode"), mode},
                {QStringLiteral("title"), title},       {QStringLiteral("subtitle"), subtitle},
                {QStringLiteral("active"), active},     {QStringLiteral("paused"), paused},
                {QStringLiteral("live"), live},         {QStringLiteral("position"), position},
                {QStringLiteral("duration"), duration}, {QStringLiteral("_received_at"), receivedAtMs / 1000.0}};
    }
};

}  // namespace mrpc
