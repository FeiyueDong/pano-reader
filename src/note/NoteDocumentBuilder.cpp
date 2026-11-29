#include "note/NoteDocumentBuilder.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace pano {

namespace {

QString escapeTitle(QString value)
{
    value = value.trimmed();
    if (value.isEmpty())
        value = QStringLiteral("未命名");
    QString escaped;
    for (const QChar ch : value) {
        if (QStringLiteral("\\`*_{}[]<>#|").contains(ch))
            escaped += QLatin1Char('\\');
        escaped += ch;
    }
    return escaped;
}

bool isFence(const QString &line, QString *marker)
{
    static const QRegularExpression fence(QStringLiteral(R"(^\s*(```+|~~~+))"));
    const auto match = fence.match(line);
    if (!match.hasMatch())
        return false;
    if (marker)
        *marker = match.captured(1);
    return true;
}

bool isMathFence(const QString &line)
{
    return line.trimmed() == QStringLiteral("$$");
}

bool isFenceClose(const QString &line, const QString &opening)
{
    QString marker;
    if (!isFence(line, &marker) || marker.isEmpty() || opening.isEmpty())
        return false;
    return marker.at(0) == opening.at(0) && marker.size() >= opening.size();
}

bool subtreeHasNote(const NoteTree &tree, const QString &groupId)
{
    for (const QString &childId : tree.childIds(groupId)) {
        const NoteTreeNode *child = tree.findNode(childId);
        if (!child)
            continue;
        if (child->type == NoteNodeType::Note)
            return true;
        if (subtreeHasNote(tree, child->id))
            return true;
    }
    return false;
}

struct HeadingLine
{
    QString text;
    QString markerIndent;
    QString contentIndent;
};

HeadingLine formatHeading(int logicalLevel, const QString &title)
{
    HeadingLine result;
    if (logicalLevel <= 6) {
        result.text = QString(logicalLevel, QLatin1Char('#')) + QLatin1Char(' ') + title;
        return result;
    }
    const int extra = logicalLevel - 7;
    result.markerIndent = QString(extra * 2, QLatin1Char(' '));
    result.contentIndent = QString(extra * 2 + 2, QLatin1Char(' '));
    result.text = result.markerIndent + QStringLiteral("- **") + title + QStringLiteral("**");
    return result;
}

QString adjustBody(const QString &markdown, int noteLevel, QStringList *warnings)
{
    const QStringList sourceLines = markdown.split(QLatin1Char('\n'));
    QStringList out;
    QString fence;
    bool inMath = false;
    const HeadingLine noteHeading = formatHeading(noteLevel, QString());
    QString containerIndent = noteHeading.contentIndent;
    static const QRegularExpression atx(QStringLiteral(R"(^ {0,3}(#{1,6})(?:[ \t]+(.*))?$)"));
    static const QRegularExpression setext(QStringLiteral(R"(^ {0,3}(=+|-+)[ \t]*$)"));
    static const QRegularExpression listLine(
        QStringLiteral(R"(^\s*([-+*]|\d+[.)])\s+)"));

    auto appendContainer = [&](const QString &line) {
        if (line.trimmed().isEmpty())
            out.append(QString());
        else
            out.append(containerIndent + line);
    };

    for (int i = 0; i < sourceLines.size(); ++i) {
        const QString line = sourceLines.at(i);
        if (!fence.isEmpty()) {
            appendContainer(line);
            if (isFenceClose(line, fence))
                fence.clear();
            continue;
        }
        if (inMath) {
            appendContainer(line);
            if (isMathFence(line))
                inMath = false;
            continue;
        }
        QString marker;
        if (isFence(line, &marker)) {
            fence = marker;
            appendContainer(line);
            continue;
        }
        if (isMathFence(line)) {
            inMath = true;
            appendContainer(line);
            continue;
        }

        int level = 0;
        QString title;
        const auto atxMatch = atx.match(line);
        if (atxMatch.hasMatch()) {
            level = atxMatch.capturedLength(1);
            title = atxMatch.captured(2).trimmed();
        } else if (i + 1 < sourceLines.size()) {
            const auto underline = setext.match(sourceLines.at(i + 1));
            if (underline.hasMatch() && !line.trimmed().isEmpty()
                && !line.startsWith(QLatin1Char('>')) && !line.startsWith(QLatin1Char('|'))
                && !listLine.match(line).hasMatch()) {
                level = underline.captured(1).startsWith(QLatin1Char('=')) ? 1 : 2;
                title = line.trimmed();
                ++i;
            }
        }

        if (level > 0) {
            const HeadingLine heading = formatHeading(noteLevel + level, title);
            if (noteLevel + level <= 6) {
                out.append(heading.text);
                containerIndent.clear();
            } else {
                out.append(heading.text);
                containerIndent = heading.contentIndent;
            }
            continue;
        }
        appendContainer(line);
    }
    if (!fence.isEmpty()) {
        if (warnings)
            warnings->append(QStringLiteral("笔记正文中的代码围栏未闭合，已安全补齐。"));
        out.append(containerIndent + fence);
    }
    if (inMath && warnings)
        warnings->append(QStringLiteral("笔记正文中的数学块未闭合，已保留原始内容。"));
    QString result = out.join(QLatin1Char('\n'));
    if (markdown.endsWith(QLatin1Char('\n')) && !result.endsWith(QLatin1Char('\n')))
        result += QLatin1Char('\n');
    return result;
}

} // namespace

QString NoteDocumentBuilder::anchorForNode(const QString &nodeId)
{
    QString safe = nodeId;
    safe.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
    return QStringLiteral("pano-") + safe;
}

NoteDocumentResult NoteDocumentBuilder::build(const NoteTree &tree, const NoteModel &notes,
                                               const NoteDocumentRange &range,
                                               const NoteDocumentOptions &options,
                                               const QString &bookTitle,
                                               const QHash<QString, int> &notePages)
{
    NoteDocumentResult result;
    result.title = bookTitle.trimmed().isEmpty() ? QStringLiteral("未命名书籍") : bookTitle.trimmed();
    if (range.kind == NoteDocumentRangeKind::Group) {
        const NoteTreeNode *group = tree.findNode(range.id);
        if (!group || group->type != NoteNodeType::Group) {
            result.error = QStringLiteral("所选分组已不存在。");
            return result;
        }
        result.title = group->title;
    } else if (range.kind == NoteDocumentRangeKind::Note) {
        const Note *note = notes.find(range.id);
        if (!note || !tree.containsNote(range.id)) {
            result.error = QStringLiteral("所选笔记已不存在。");
            return result;
        }
        result.title = note->displayTitle();
    }

    QStringList lines;
    QHash<QString, int> siblingCounters;
    auto numbering = [&](const QString &parentId) {
        if (!options.chapterNumbering)
            return QString();
        const int value = ++siblingCounters[parentId];
        return QStringLiteral("%1 ").arg(value);
    };

    auto appendNote = [&](const NoteTreeNode &node, int level) {
        const Note *note = notes.find(node.noteId);
        if (!note)
            return;
        ++result.noteCount;
        NoteDocumentEntry entry;
        entry.nodeId = node.noteId;
        entry.noteId = node.noteId;
        entry.title = note->displayTitle();
        entry.anchor = anchorForNode(node.noteId);
        entry.level = level;
        result.entries.append(entry);
        const HeadingLine heading = formatHeading(
            level, numbering(node.parentId) + escapeTitle(entry.title));
        lines.append(heading.markerIndent + QStringLiteral("<a name=\"%1\"></a>").arg(entry.anchor));
        lines.append(heading.text);
        if (options.showSourcePage) {
            const auto page = notePages.constFind(note->id);
            if (page != notePages.cend() && page.value() >= 0)
                lines.append(heading.contentIndent
                             + QStringLiteral("*原文：第 %1 页*").arg(page.value() + 1));
        }
        const QString body = options.adjustHeadings ? adjustBody(note->markdown, level, &result.warnings)
                                                    : note->markdown;
        if (!body.trimmed().isEmpty()) {
            lines.append(QString());
            lines.append(body);
        }
        lines.append(QString());
    };

    std::function<void(const QString &, int, bool)> appendChildren =
        [&](const QString &parentId, int level, bool selectedGroup) {
            if (selectedGroup && !subtreeHasNote(tree, parentId)) {
                lines.append(QStringLiteral("*（暂无笔记）*"));
                lines.append(QString());
                return;
            }
            const QVector<QString> childIds = tree.childIds(parentId);
            bool wrote = false;
            for (const QString &childId : childIds) {
                const NoteTreeNode *node = tree.findNode(childId);
                if (!node)
                    continue;
                if (node->type == NoteNodeType::Group) {
                    if (!subtreeHasNote(tree, node->id))
                        continue;
                    ++result.groupCount;
                    NoteDocumentEntry entry;
                    entry.nodeId = node->id;
                    entry.title = node->title;
                    entry.anchor = anchorForNode(node->id);
                    entry.level = level;
                    entry.group = true;
                    result.entries.append(entry);
                    const HeadingLine heading = formatHeading(
                        level, numbering(node->parentId) + escapeTitle(entry.title));
                    lines.append(heading.markerIndent
                                 + QStringLiteral("<a name=\"%1\"></a>").arg(entry.anchor));
                    lines.append(heading.text);
                    lines.append(QString());
                    appendChildren(node->id, level + 1, false);
                    wrote = true;
                } else {
                    appendNote(*node, level);
                    wrote = true;
                }
            }
            if (!wrote && selectedGroup) {
                lines.append(QStringLiteral("*（暂无笔记）*"));
                lines.append(QString());
            }
        };

    if (range.kind == NoteDocumentRangeKind::Book) {
        lines.append(QStringLiteral("# ") + escapeTitle(result.title));
        lines.append(QString());
        appendChildren(QString(), 2, false);
    } else if (range.kind == NoteDocumentRangeKind::Group) {
        lines.append(QStringLiteral("# ") + escapeTitle(result.title));
        lines.append(QString());
        appendChildren(range.id, 2, true);
    } else {
        const Note *note = notes.find(range.id);
        const NoteTreeNode *node = tree.findNode(range.id);
        if (note && node)
            appendNote(*node, 1);
    }
    if (result.noteCount == 0 && result.groupCount == 0) {
        lines.append(QStringLiteral("*（暂无笔记）*"));
        lines.append(QString());
    }
    result.markdown = lines.join(QLatin1Char('\n')).trimmed() + QLatin1Char('\n');
    result.ok = true;
    return result;
}

} // namespace pano
