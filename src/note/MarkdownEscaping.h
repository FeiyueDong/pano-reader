#pragma once

#include <QChar>
#include <QString>
#include <QStringList>

namespace pano::MarkdownText {

// Escape characters that would otherwise be interpreted as Markdown syntax when
// untrusted text (PDF excerpts, note titles, file names) is embedded in a note.
inline bool needsInlineEscape(QChar ch)
{
    switch (ch.unicode()) {
    case '\\': case '`': case '*': case '_': case '{': case '}':
    case '[': case ']': case '<': case '>': case '#': case '+':
    case '-': case '=': case '!': case '|': case '~': case '$':
    case '&':
        return true;
    default:
        return false;
    }
}

inline QString escapeInline(const QString &value)
{
    QString escaped;
    escaped.reserve(value.size() + 8);
    for (const QChar ch : value) {
        if (ch == QLatin1Char('\r') || ch == QLatin1Char('\n')) {
            escaped += QLatin1Char(' ');
            continue;
        }
        if (needsInlineEscape(ch))
            escaped += QLatin1Char('\\');
        escaped += ch;
    }
    return escaped;
}

inline QString escapeHeading(const QString &value)
{
    QString title = value.simplified();
    if (title.isEmpty())
        title = QStringLiteral("未命名");
    return escapeInline(title);
}

inline QString quoteBlock(const QString &text)
{
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    QStringList quoted;
    quoted.reserve(lines.size());
    for (const QString &line : lines) {
        QString escaped = escapeInline(line);
        // Block quotes still allow ordered lists ("1. item") inside them.
        qsizetype index = 0;
        while (index < escaped.size() && index < 4
               && (escaped.at(index) == QLatin1Char(' ') || escaped.at(index) == QLatin1Char('\t')))
            ++index;
        const qsizetype digits = index;
        while (index < escaped.size() && escaped.at(index).isDigit())
            ++index;
        if (index > digits && index < escaped.size()
            && (escaped.at(index) == QLatin1Char('.') || escaped.at(index) == QLatin1Char(')'))) {
            escaped.insert(index, QLatin1Char('\\'));
        }
        quoted.append(QStringLiteral("> ") + escaped);
    }
    return quoted.join(QLatin1Char('\n'));
}

} // namespace pano::MarkdownText
