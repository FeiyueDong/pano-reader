#pragma once

#include <QObject>
#include <QVector>
#include <QSet>

#include <functional>

#include "common/LibraryTypes.h"

class QImage;
class QPdfDocument;

namespace pano {

class LibraryStore;
struct BookPackage;

struct LibraryIo {
    std::function<void(const std::function<void()> &)> dispatch;
    std::function<bool()> cancelled;
    std::function<void(const QString &, qint64, qint64)> progress;

    void run(const std::function<void()> &work) const
    {
        if (dispatch)
            dispatch(work);
        else
            work();
    }
    bool isCancelled() const { return cancelled && cancelled(); }
};

enum class BatchOutcome { Succeeded, Skipped, Failed, Cancelled, Unprocessed };
struct BatchResult {
    QString target;
    BatchOutcome outcome = BatchOutcome::Failed;
    QString detail;
    QString bookId;
    bool stop = false;
};

struct PendingBookImport {
    QString bookId;
    QString title;
    QString detail;
    QByteArray recordFingerprint;
    QByteArray manifestFingerprint;
    // False when the crash happened before the book directory and index were
    // published.  The auxiliary record can then only be archived, never merged.
    bool bodyPublished = false;

    bool recoverable() const { return !recordFingerprint.isEmpty(); }
};

enum class SourceMatchStatus { Unique, Ambiguous, Missing, Mismatch, ReadError };
struct SourceMatch {
    QString bookId;
    SourceMatchStatus status = SourceMatchStatus::Missing;
    QStringList paths;
    QString detail;
};

// High-level library operations used by the UI. It keeps the in-memory index
// and the on-disk store in sync and never modifies a source PDF.
class LibraryManager : public QObject
{
    Q_OBJECT

public:
    explicit LibraryManager(QObject *parent = nullptr);
    ~LibraryManager() override;

    bool createLibrary(const QString &rootPath, QString *errorMessage);
    bool openLibrary(const QString &rootPath, QString *errorMessage, const QString &expectedId = {});
    void closeLibrary();

    bool isOpen() const;
    const LibraryData &data() const { return m_data; }
    LibraryStore *store() const { return m_store; }
    QString rootPath() const;
    QString libraryId() const;
    quint64 generation() const { return m_generation; }
    QStringList diagnostics(bool includeBookDocuments = false) const;

    QVector<BookInfo> books(bool includeDeleted = false, bool includeReadingCounts = true) const;
    BookInfo bookInfo(const QString &bookId, bool includeReadingCounts = true) const;
    bool hasBook(const QString &bookId) const;
    QString findBookBySha256(const QString &sha256) const;
    QString sha256ForFile(const QString &path, QString *errorMessage) const;

    bool importBooks(const QStringList &paths, ImportMode mode, bool allowDuplicate,
                     QStringList *importedIds, QStringList *duplicates,
                     QString *errorMessage);
    bool publishBookPackage(const BookPackage &book, QString *notice, QString *error);
    bool checkExchangeReady(QString *error) const;
    QVector<PendingBookImport> pendingBookImports() const;
    bool resolvePendingBookImport(const PendingBookImport &pending, bool discardAuxiliary, QString *error);
    QSet<QString> importedHashes() const;
    BatchResult importBook(const QString &path, ImportMode mode, bool allowDuplicate,
                           QSet<QString> &knownHashes, const LibraryIo &io = {});
    bool updateMetadata(const QString &bookId, const BookMetadata &metadata,
                        const QByteArray &expectedFingerprint,
                        QString *errorMessage);
    bool extractPdfMetadata(const QString &bookId, BookMetadata *candidates, QString *errorMessage,
                            const LibraryIo &io = {});
    bool changeCover(const QString &bookId, const QString &imagePath, QString *errorMessage,
                     const LibraryIo &io = {});
    bool setFavorite(const QString &bookId, bool favorite, QString *errorMessage);
    bool moveToTrash(const QString &bookId, QString *errorMessage);
    bool restoreBook(const QString &bookId, QString *errorMessage);
    bool deletePermanently(const QString &bookId, QString *errorMessage);
    bool setSourcePath(const QString &bookId, const QString &absolutePath,
                       QString *errorMessage);
    bool verifySource(const QString &bookId, QString *errorMessage, const LibraryIo &io = {});
    bool relocateSource(const QString &bookId, const QString &path, QString *errorMessage,
                        const LibraryIo &io = {}, const QByteArray &expectedManifest = {});
    bool convertSource(const QString &bookId, ImportMode targetMode, const QString &externalPath,
                       bool reuseCopy, bool removeCopy, QString *errorMessage,
                       QString *notice = nullptr, const LibraryIo &io = {},
                       const QByteArray &expectedManifest = {});
    QVector<SourceMatch> matchSources(const QVector<BookInfo> &books, const QString &directory,
                                     const QString &oldRoot, bool recursive, const LibraryIo &io = {}) const;
    void refreshSourceStatus(BookInfo *book) const;

    bool createShelf(const QString &name, const QString &parentId,
                     QString *errorMessage, QString *shelfId = nullptr);
    bool renameShelf(const QString &shelfId, const QString &name, QString *errorMessage);
    bool moveShelf(const QString &shelfId, const QString &newParentId, QString *errorMessage);
    bool deleteShelf(const QString &shelfId, QString *errorMessage);
    bool addBookToShelf(const QString &shelfId, const QString &bookId, QString *errorMessage);
    bool moveBookBetweenShelves(const QString &fromId, const QString &toId, const QString &bookId,
                               QString *errorMessage);
    bool removeBookFromShelf(const QString &shelfId, const QString &bookId, QString *errorMessage);

    bool updateReadingState(const QString &bookId, const ReadingState &state,
                            QString *errorMessage);
    ReadingState readingState(const QString &bookId) const;
    bool recordHistory(const QString &bookId, QString *errorMessage = nullptr);

signals:
    void libraryChanged();
    void libraryOpened();
    void libraryClosed();
    void shelvesChanged();
    void bookChanged(const QString &bookId, BookChange change);
    void errorOccurred(const QString &message);

private:
    bool loadBookDocument(const BookRecord &record, BookDocument *document, QString *error) const;
    BookInfo readBookInfo(const BookRecord &record, bool includeReadingCounts) const;
    QString absoluteSourcePath(const BookRecord &record, const BookDocument &document,
                               QString *errorMessage = nullptr) const;
    static QString hashSourceFile(const QString &path, const LibraryIo &io, QString *error);
    bool isManagedReferencePath(const QString &canonicalPath) const;
    static QImage renderCover(QPdfDocument &pdf);
    static bool saveCover(const QString &targetPath, const QImage &image, QString *error);
    QString targetDirectory(const QString &title, const QString &id) const;
    bool copyVerifiedSource(const QString &source, const QString &target, const QString &hash,
                            qint64 size, QString *errorMessage, const LibraryIo &io) const;
    struct Verification {
        QString path;
        QString canonicalPath;
        QDateTime modified;
        qint64 size = -1;
        QByteArray manifest;
        SourceStatus status = SourceStatus::Unverified;
        QString error;
    };
    bool shelfIsDescendant(const QString &shelfId, const QString &possibleChild) const;
    bool commitLibrary(const LibraryData &candidate, QString *errorMessage);
    bool commitShelves(const LibraryData &candidate, QString *errorMessage);
    void recoverPendingDeletes();
    void reportRecoveryIssue(const QString &message);
    bool restoreQuarantinedBook(const QString &quarantinePath, const QString &originalPath,
                                QString *errorMessage);

    QHash<QString, Verification> m_verification;
    LibraryStore *m_store = nullptr;
    LibraryData m_data;
    QStringList m_recoveryDiagnostics;
    quint64 m_generation = 0;
};

} // namespace pano
