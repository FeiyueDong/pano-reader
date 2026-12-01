#pragma once

#include <QString>
#include <QStringList>

namespace pano {

// Publishes generated Markdown reports and ZIP packages.  All paths are
// validated against the book directory; existing user files are never
// overwritten silently.
class NoteDocumentExporter
{
public:
    static QString reportDirectory(const QString &bookDirectory);
    static bool publishReport(const QString &bookDirectory, const QString &markdown,
                              QString *reportDirectory, QString *error);
    static bool createTemporaryReport(const QString &bookDirectory, const QString &markdown,
                                      QString *temporaryDirectory, QString *error);
    static bool removeTemporaryReport(const QString &bookDirectory, const QString &directory,
                                      QString *error);
    static bool writeZip(const QString &reportDirectory, const QString &zipPath,
                         const QString &rootName, QString *error);
    static QStringList referencedAssets(const QString &markdown);
    static bool copyReferencedAssets(const QString &bookDirectory, const QStringList &documents,
                                     const QString &targetDirectory, QString *error);
    static bool rewriteImagePaths(const QString &markdown, const QString &prefix,
                                  QString *result, QString *error);
    static bool writeNoteMarkdown(const QString &bookDirectory, const QString &title,
                                  const QString &markdown, const QString &path, QString *error);
};

} // namespace pano
