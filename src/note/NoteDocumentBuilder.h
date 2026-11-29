#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "note/NoteModel.h"
#include "note/NoteTree.h"

namespace pano {

enum class NoteDocumentRangeKind { Book, Group, Note };

struct NoteDocumentRange
{
    NoteDocumentRangeKind kind = NoteDocumentRangeKind::Book;
    QString id; // group id or note id; empty for the whole book
};

struct NoteDocumentOptions
{
    bool chapterNumbering = false;
    bool showSourcePage = true;
    bool adjustHeadings = true;
};

struct NoteDocumentEntry
{
    QString nodeId;
    QString noteId;
    QString title;
    QString anchor;
    int level = 1;
    bool group = false;
};

struct NoteDocumentResult
{
    bool ok = false;
    QString error;
    QString markdown;
    QString title;
    QVector<NoteDocumentEntry> entries;
    QStringList warnings;
    int noteCount = 0;
    int groupCount = 0;
};

// Builds a self-contained Markdown report from formal Note/NoteTree snapshots.
// It deliberately has no widget, PDF or session dependency: callers provide
// the book title and an optional note->page map.  The map values are 0-based
// page indices; the builder adds one only when writing the human-readable
// source line.
class NoteDocumentBuilder
{
public:
    static QString anchorForNode(const QString &nodeId);
    static NoteDocumentResult build(const NoteTree &tree, const NoteModel &notes,
                                    const NoteDocumentRange &range,
                                    const NoteDocumentOptions &options,
                                    const QString &bookTitle,
                                    const QHash<QString, int> &notePages = {});
};

} // namespace pano
