#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include "common/LibraryTypes.h"

class QLockFile;

namespace pano {

// Owns the on-disk library root: index, shelves, reading state, per-book
// manifests and the local source-path overrides. It never writes PDF files.
class LibraryStore : public QObject
{
    Q_OBJECT

public:
    explicit LibraryStore(QObject *parent = nullptr);
    ~LibraryStore() override;

    bool create(const QString &rootPath, LibraryData *data, QString *errorMessage);
    bool open(const QString &rootPath, LibraryData *data, QString *errorMessage, const QString &expectedId = {});
    void close();

    bool isOpen() const { return m_open; }
    QString rootPath() const { return m_rootPath; }
    QString libraryId() const { return m_libraryId; }
    QString lockPath() const;
    QStringList diagnostics() const { return m_diagnostics; }
    const QVector<DataIssue> &issues() const { return m_issues; }
    bool checkFileWrite(const QString &relativePath, QString *errorMessage = nullptr) const;
    // True when a library-wide shared state file (index, shelves, reading
    // state, history or local source overrides) is protected.  Batch writers
    // use this structured signal to stop instead of parsing error text.
    bool hasProtectedSharedState() const;
    // Set by copy/write paths when the target volume is full; reset by a new
    // batch attempt.
    void noteStorageExhausted() const { m_storageExhausted = true; }
    bool storageExhausted() const { return m_storageExhausted; }
    void resetStorageExhausted() const { m_storageExhausted = false; }

    bool saveLibrary(const LibraryData &data, QString *errorMessage);
    bool saveShelves(const LibraryData &data, QString *errorMessage);
    bool saveReadingState(const LibraryData &data, QString *errorMessage);
    bool saveHistory(const LibraryData &data, QString *errorMessage);

    static bool inspectDocument(const QString &filePath, QJsonObject *raw, BookDocument *document,
                                QString *error);
    static bool loadLibraryFile(const QString &path, LibraryData *data, QString *errorMessage);
    static bool loadShelvesFile(const QString &path, LibraryData *data, QString *errorMessage);
    static bool decodeShelves(const QJsonObject &root, LibraryData *data, QString *errorMessage);
    static bool loadReadingFile(const QString &path, LibraryData *data, QString *errorMessage);
    static bool decodeReading(const QJsonObject &root, LibraryData *data, QString *errorMessage);
    static bool loadHistoryFile(const QString &path, LibraryData *data, QString *errorMessage);
    static bool decodeHistory(const QJsonObject &root, LibraryData *data, QString *errorMessage);
    static bool validateBookmarkEntries(const QJsonValue &entries, QString *errorMessage);
    bool readDocument(const QString &bookDirectory, BookDocument *document,
                      QString *errorMessage) const;
    bool writeDocument(const QString &bookDirectory, const BookDocument &document,
                       QString *errorMessage);
    bool checkLibraryWrite(QString *errorMessage) const;
    bool snapshotReadOnly() const { return m_snapshotReadOnly; }
    void setSnapshotReadOnly(bool locked) { m_snapshotReadOnly = locked; }

    bool readReadingData(const QString &bookDirectory, const QString &bookId,
                         QJsonArray *annotations, QJsonArray *notes, QJsonArray *noteTree,
                         QString *errorMessage) const;
    bool writeReadingData(const QString &bookDirectory, const QString &bookId,
                          const QJsonArray &annotations, const QJsonArray &notes,
                          const QJsonArray &noteTree, QString *errorMessage,
                          const QByteArray &expectedFingerprint = {});

    QString absoluteBookDirectory(const QString &bookDirectory) const;
    bool isManagedBookDirectory(const QString &absolutePath) const;

    QString sourceOverride(const QString &bookId) const;
    bool setSourceOverride(const QString &bookId, const QString &absolutePath,
                           QString *errorMessage);
    bool clearSourceOverride(const QString &bookId, QString *errorMessage);

private:
    bool acquireLock(const QString &rootPath, QString *errorMessage);
    void releaseLock();
    bool loadSources(QString *errorMessage);
    bool updateSourceOverride(const QString &bookId, const QString &path, QString *errorMessage);

    bool writeChecked(const QString &path, const QJsonObject &object, QString *errorMessage);
    void rememberHash(const QString &path);
    QByteArray currentHash(const QString &path) const;
    bool checkExternalChange(const QString &path, QString *errorMessage) const;

    bool m_open = false;
    bool m_snapshotReadOnly = false;
    QString m_rootPath;
    QString m_libraryId;
    QLockFile *m_lock = nullptr;
    QHash<QString, QByteArray> m_fileHashes;
    QStringList m_diagnostics;
    QVector<DataIssue> m_issues;
    QHash<QString, QString> m_protectedFiles;
    mutable bool m_storageExhausted = false;

    // Local (not library) source overrides for the currently open library.
    QString m_sourcesPath;
    QHash<QString, QString> m_sourceOverrides;
    QJsonObject m_sourcesRoot;
    QByteArray m_sourcesFingerprint;
    bool m_sourcesLoaded = false;
};

} // namespace pano
