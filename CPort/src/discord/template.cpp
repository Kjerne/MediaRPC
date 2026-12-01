#include "template.h"

#include "app/config.h"
#include "app/log.h"

#include <QRegularExpression>

namespace mrpc::tpl {

QString serviceLabel(const QString& key) {
    static const QHash<QString, QString> labels{
        {QStringLiteral("emby"), QStringLiteral("Emby")},          {QStringLiteral("plex"), QStringLiteral("Plezy (Plex)")},
        {QStringLiteral("plezy-emby"), QStringLiteral("Plezy (Emby)")}, {QStringLiteral("silage"), QStringLiteral("Silo app")},
        {QStringLiteral("netflix"), QStringLiteral("Netflix")},    {QStringLiteral("disney"), QStringLiteral("Disney+")},
        {QStringLiteral("tv2"), QStringLiteral("TV 2 Play")},      {QStringLiteral("silo"), QStringLiteral("Silo (web)")}};
    return labels.value(key, key);
}

// ---------------------------------------------------------------------------------
// render()
//
// Token values never take part in the tidy-up: each one is swapped for a private-use
// placeholder char first, so only the template's own literal text is tidied and a
// value like "Drama, Comedy" or "Spider-Man" comes out exactly as given.
//   EMPTY  a token that rendered as nothing (marks its piece as droppable)
//   VAL    a non-empty value, or a kept bracket group holding one
//   BLOB   a kept bracket group of literal text only ("(HD)")
// A separator-delimited piece is dropped when it had tokens and all were empty, so
// "{title} • ⭐ {rating}" without a rating gives "Title", not "Title • ⭐".
// ---------------------------------------------------------------------------------
namespace {

constexpr char16_t EMPTY = 0xE000;
constexpr char16_t VAL0 = 0xE001, VAL_END = 0xF000;
constexpr char16_t BLOB0 = 0xF001, BLOB_END = 0xF8FF;
constexpr qsizetype MAX_STORE = VAL_END - VAL0;

bool isVal(QChar c) { return c.unicode() >= VAL0 && c.unicode() < VAL_END; }
bool isBlob(QChar c) { return c.unicode() >= BLOB0 && c.unicode() < BLOB_END; }

// Has something to show: a value, or literal text in a piece without empty tokens.
bool visible(QStringView s) {
    bool lit = false, mark = false;
    for (QChar c : s) {
        if (isVal(c)) return true;
        if (c == QChar(EMPTY)) mark = true;
        else if (isBlob(c) || !c.isSpace()) lit = true;
    }
    return lit && !mark;
}

QString withoutMarks(QString s) {
    s.remove(QChar(EMPTY));
    return s;
}

// Drop pieces with nothing to show; between two kept pieces use the first separator
// that followed the left one (verbatim). Leading/trailing separators go away.
QString collapse(const QString& s) {
    // " • ", " · ", " | ", ", " (any spacing) and " - " (dash only between spaces,
    // so a hyphen inside literal text is kept). EMPTY counts as space for the dash
    // test but stays in its piece, which then knows it lost a token.
    static const QRegularExpression sepRe(QStringLiteral(
        R"(\s*(?:[•·|,]|(?<=^|[\s\x{E000}])-(?=[\s\x{E000}]|$))\s*)"));
    QString out, sep;
    bool any = false;
    qsizetype last = 0;
    auto take = [&](QStringView piece, QStringView nextSep) {
        if (visible(piece)) {
            if (any) out += sep;
            out += piece.trimmed();
            any = true;
            sep.clear();
        }
        if (any && sep.isEmpty() && !nextSep.isEmpty()) {
            sep = withoutMarks(nextSep.toString());
            if (sep.isEmpty()) sep = QStringLiteral(" ");
        }
    };
    for (auto it = sepRe.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        if (m.capturedLength() == 0) continue;
        take(QStringView(s).mid(last, m.capturedStart() - last), m.capturedView());
        last = m.capturedEnd();
    }
    take(QStringView(s).mid(last), {});
    return out;
}

QString tidySpaces(QString s) {
    static const QRegularExpression spaces(QStringLiteral(R"(\s{2,})"));
    return withoutMarks(std::move(s)).replace(spaces, QStringLiteral(" ")).trimmed();
}

void expandInto(QString& out, QStringView w, const QStringList& store, int depth) {
    for (QChar c : w) {
        const char16_t u = c.unicode();
        qsizetype i = -1;
        if (isVal(c)) i = u - VAL0;
        else if (isBlob(c)) i = u - BLOB0;
        if (i >= 0 && i < store.size() && depth < 16) expandInto(out, store.at(i), store, depth + 1);
        else if (u != EMPTY) out += c;
    }
}

}  // namespace

QString render(const QString& tmpl, const Tokens& tokens) {
    if (tmpl.trimmed().isEmpty()) return {};

    // 1. Tokens -> placeholders (unknown / empty -> EMPTY).
    static const QRegularExpression tokRe(QStringLiteral(R"(\{([A-Za-z_]+)\})"));
    QStringList store;
    QString w;
    qsizetype last = 0;
    for (auto it = tokRe.globalMatch(tmpl); it.hasNext();) {
        const auto m = it.next();
        w += QStringView(tmpl).mid(last, m.capturedStart() - last);
        const QString v = tokens.value(m.captured(1).toLower()).trimmed();
        if (!v.isEmpty() && store.size() < MAX_STORE) {
            w += QChar(static_cast<char16_t>(VAL0 + store.size()));
            store << v;
        } else {
            w += QChar(EMPTY);
        }
        last = m.capturedEnd();
    }
    w += QStringView(tmpl).mid(last);

    // 2. Bracket groups, innermost first: tidy the inside; drop the group when it
    //    has nothing to show, else freeze it into one placeholder.
    static const QRegularExpression groupRe(QStringLiteral(R"(\(([^()\[\]]*)\)|\[([^()\[\]]*)\])"));
    for (QRegularExpressionMatch m = groupRe.match(w); m.hasMatch() && store.size() < MAX_STORE; m = groupRe.match(w)) {
        const bool round = m.capturedView(0).front() == u'(';
        const QString inner = round ? m.captured(1) : m.captured(2);
        const QString kept = collapse(inner);
        QString repl;
        if (visible(kept)) {
            bool hasVal = false;
            for (QChar c : kept) hasVal = hasVal || isVal(c);
            repl = QChar(static_cast<char16_t>((hasVal ? VAL0 : BLOB0) + store.size()));
            store << QChar(round ? u'(' : u'[') + tidySpaces(kept) + QChar(round ? u')' : u']');
        } else if (inner.contains(QChar(EMPTY))) {
            repl = QChar(EMPTY);   // emptied by tokens: its piece may go too
        }
        w.replace(m.capturedStart(), m.capturedLength(), repl);
    }

    // 3. Separators at top level, spaces, then the values back in.
    w = tidySpaces(collapse(w));
    QString out;
    expandInto(out, w, store, 0);
    return out.trimmed();
}

// ---------------------------------------------------------------------------------

namespace {

#ifndef NDEBUG
// Debug builds: check render() once against known cases, log any mismatch.
void selfTest() {
    struct Case {
        const char* tmpl;
        Tokens tokens;
        const char* want;
    };
    const Tokens full{{QStringLiteral("title"), QStringLiteral("Severance")},
                      {QStringLiteral("year"), QStringLiteral("2022")},
                      {QStringLiteral("episode"), QStringLiteral("S1E2")},
                      {QStringLiteral("episode_title"), QStringLiteral("Half Loop")},
                      {QStringLiteral("genres"), QStringLiteral("Drama, Mystery")},
                      {QStringLiteral("rating"), QStringLiteral("8.7")}};
    const Tokens bare{{QStringLiteral("title"), QStringLiteral("Spider-Man")}};
    const Case cases[] = {
        {"{title} ({year})", full, "Severance (2022)"},
        {"{title} ({year})", bare, "Spider-Man"},
        {"{title} • {episode} - {episode_title}", full, "Severance • S1E2 - Half Loop"},
        {"{title} • {episode} - {episode_title}", bare, "Spider-Man"},
        {"{episode} - {episode_title} • ⭐ {rating}", full, "S1E2 - Half Loop • ⭐ 8.7"},
        {"{episode} - {episode_title} • ⭐ {rating}", bare, ""},
        {"{title} • ⭐ {rating} • {genres}", bare, "Spider-Man"},
        {"{genres} | {nope} | {title}", full, "Drama, Mystery | Severance"},
        {"[{year}, {rating}] {title}", bare, "Spider-Man"},
        {"{title} ({year}, {rating})", full, "Severance (2022, 8.7)"},
        {"{title} ({year}, ⭐ {rating})", bare, "Spider-Man"},
        {"{title}  -  ({year}) ·", bare, "Spider-Man"},
        {"Watching {title} (HD)", bare, "Watching Spider-Man (HD)"},
        {"", full, ""},
    };
    int bad = 0;
    for (const Case& c : cases) {
        const QString got = render(QString::fromUtf8(c.tmpl), c.tokens);
        if (got != QString::fromUtf8(c.want)) {
            ++bad;
            mrpcLog() << "[tpl] self-test FAIL:" << c.tmpl << "->" << got << "want" << c.want;
        }
    }
    mrpcDebug() << "[tpl] self-test:" << (bad ? "FAILED" : "ok");
}
#endif

}  // namespace

QString configured(const QString& source, const QString& line) {
#ifndef NDEBUG
    static const bool tested = (selfTest(), true);
    Q_UNUSED(tested);
#endif
    const QString l = line.toUpper();
    const QString own = cfg().str(QStringLiteral("TPL_%1_%2").arg(source.toUpper(), l));
    return own.isEmpty() ? cfg().str(QStringLiteral("TPL_") + l) : own;
}

bool hidden(const QString& serviceKey) {
    if (serviceKey.isEmpty()) return false;
    const QStringList list = cfg().str(QStringLiteral("DISCORD_HIDE")).toLower().split(u',', Qt::SkipEmptyParts);
    for (const QString& s : list)
        if (s.trimmed() == serviceKey) return true;
    return false;
}

EpisodeParts parseEpisode(const QString& subtitle) {
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*(?:S(?:eason)?\s*(\d+)[\s:.,]*)?E(?:p(?:isode)?)?\.?\s*(\d+)\b\s*(?:[-–:.|•]\s*)?(.*)$)"),
        QRegularExpression::CaseInsensitiveOption);
    EpisodeParts p;
    const auto m = re.match(subtitle);
    if (!m.hasMatch()) {
        p.title = subtitle.trimmed();
        return p;
    }
    p.season = m.captured(1).toInt();
    const int ep = m.captured(2).toInt();
    p.episode = m.captured(1).isEmpty() ? QStringLiteral("E%1").arg(ep) : QStringLiteral("S%1E%2").arg(p.season).arg(ep);
    p.title = m.captured(3).trimmed();
    if (p.title.size() >= 2 && p.title.front() == u'"' && p.title.back() == u'"') p.title = p.title.mid(1, p.title.size() - 2);
    return p;
}

QString ratingText(double rating) { return rating > 0 ? QString::number(rating, 'f', 1) : QString(); }

bool apply(const QString& source, const Tokens& tokens, QString& details, QString& state) {
    // Discord rejects 1-char lines; a template that renders to (almost) nothing
    // keeps the built-in text instead of blanking the line.
    auto one = [&](const char* line, QString& target) {
        const QString t = configured(source, QString::fromLatin1(line));
        if (t.isEmpty()) return false;
        const QString r = render(t, tokens);
        if (r.size() < 2 || r == target) return false;
        target = r;
        return true;
    };
    const bool d = one("details", details);
    const bool s = one("state", state);
    return d || s;
}

}  // namespace mrpc::tpl
