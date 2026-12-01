#include "pilltext.h"

#include "theme.h"

#include <QRegularExpression>

namespace mrpc::panel::pill {

Style parseStyle(const QString& s) {
    const QString v = s.trimmed().toLower();
    if (v == u"compact") return Style::Compact;
    if (v == u"progress") return Style::Progress;
    return Style::Full;
}

QString episodeTag(const QString& title, const QString& state) {
    static const QRegularExpression RX(QStringLiteral(R"(\bS(\d{1,3})\s*[·:,.\-]?\s*E(\d{1,4})\b)"),
                                       QRegularExpression::CaseInsensitiveOption);
    auto norm = [](const QRegularExpressionMatch& m) {
        return QStringLiteral("S%1E%2").arg(m.captured(1).toInt()).arg(m.captured(2).toInt());
    };
    if (RX.match(title).hasMatch()) return {};   // already in the title
    const auto m = RX.match(state);
    return m.hasMatch() ? norm(m) : QString();
}

State state(const Input& in, Style style, bool showIdle) {
    State st;
    if (!in.active) {
        st.visible = showIdle;
        st.top = QStringLiteral("MediaRPC");
        st.bottom = style == Style::Full ? QStringLiteral("Nothing playing") : QString();
        st.tooltip = QStringLiteral("MediaRPC: nothing playing");
        if (in.presencePaused) st.tooltip += QStringLiteral(" (presence paused)");
        return st;
    }
    st.visible = true;
    st.idle = false;
    st.paused = in.paused;
    const QString g = in.paused ? QStringLiteral("❚❚") : QStringLiteral("▶");   // ❚❚ / ▶
    st.glyph = g;
    QString title = in.title.isEmpty() ? in.service : in.title;
    const QString ep = episodeTag(in.title, in.state);
    if (!ep.isEmpty()) title += u' ' + ep;
    const bool hasPos = in.position >= 0;
    if (hasPos && in.duration > 0) st.fraction = std::clamp(in.position / in.duration, 0.0, 1.0);
    QString time;
    if (hasPos) time = in.duration > 0 ? fmtTime(in.position) + QStringLiteral(" / ") + fmtTime(in.duration) : fmtTime(in.position);

    switch (style) {
    case Style::Full:
        st.top = g + u' ' + title;
        st.bottom = time.isEmpty() ? in.service : time;
        break;
    case Style::Compact:
        st.top = g + u' ' + title;
        break;
    case Style::Progress:
        st.top = g;
        break;
    }
    QStringList tip{in.title};
    if (!in.state.isEmpty()) tip << in.state;
    QString line = in.service;
    if (!time.isEmpty()) line += (line.isEmpty() ? QString() : QStringLiteral(" · ")) + time;
    if (in.paused) line += QStringLiteral(" (paused)");
    if (!line.isEmpty()) tip << line;
    if (in.presencePaused) tip << QStringLiteral("Discord presence paused");
    tip << QString() << QStringLiteral("Click: Now Playing panel · Drag: move · Right-click: menu");
    st.tooltip = tip.join(u'\n');
    return st;
}

}  // namespace mrpc::panel::pill
