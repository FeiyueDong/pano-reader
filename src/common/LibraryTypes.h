#pragma once

#include <QDateTime>
#include <QHash>
#include <QPointF>
#include <QStringList>

#include <optional>
#include <QVector>

namespace pano {

enum class ImportMode {
    Copy,
    Reference
};

QString importModeToString(ImportMode mode);
bool importModeFromString(const QString &value, ImportMode *mode);
QString importModeDisplayName(ImportMode mode);

enum class ZoomMode {
    Fixed,
    FitWidth,
    FitPage
};

QString zoomModeToString(ZoomMode mode);
bool zoomModeFromString(const QString &value, ZoomMode *mode);
QString zoomModeDisplayName(ZoomMode mode);

struct BookRecord {
    QString id;
    QString directory; // library-relative, e.g. "books/Structure Dynamics"
    bool favorite = false;
    QString deletedAt; // empty == not in trash
};

struct ShelfRecord {
    QString id;
    QString name;
    QString parentId; // empty == top level
    QVector<QString> bookIds;
};

struct ReadingState {
    int pageIndex = 0;
    QPointF pagePoint;
    qreal zoom = 1.0;
    ZoomMode zoomMode = ZoomMode::FitPage;
    int rotation = 0;
    QString layoutMode = QStringLiteral("continuous");
    bool firstPageAlone = true;
    QString updatedAt;
    bool valid = false;
};

enum class DataSeverity { Information, Warning, Error, Blocking };
enum class DataOperation {
    ReadSource, EditMetadata, EditReading, EditShelves, SaveReadingPosition,
    RecordHistory, Relocate, ExportFull, ExportLight, Restore
};

struct DataIssue {
    QString code;
    DataSeverity severity = DataSeverity::Warning;
    QString libraryId;
    QString bookId;
    QString path;
    QString message;
    QVector<DataOperation> affected;
};

enum class ReadingStatus { Unread, Reading, Finished };
enum class SourceStatus { Unverified, Verified, Missing, Mismatch, Error };

QString readingStatusKey(ReadingStatus status);
QString readingStatusLabel(ReadingStatus status);
QString sourceStatusLabel(SourceStatus status);
QStringList normalizedBookTags(const QStringList &tags);
bool isPortableAbsolutePath(const QString &path);

struct BookMetadata {
    QString title;
    QString author;
    std::optional<int> publicationYear;
    QString remark;
    QStringList tags;
    ReadingStatus readingStatus = ReadingStatus::Unread;

    bool operator==(const BookMetadata &) const = default;
};

struct BookDocument : BookMetadata {
    QString id;
    int schemaVersion = 2;
    QByteArray fingerprint;
    QVector<DataIssue> issues;
    QString importedAt;
    ImportMode mode = ImportMode::Copy;
    QString sourcePath; // copy: book-relative; reference: absolute or empty when unbound
    QString sourcePathHint;
    QString sha256;
    qint64 sizeBytes = 0;
};

struct BookInfo : BookMetadata {
    QString id;
    QString directory;
    bool favorite = false;
    bool deleted = false;
    QString deletedAt;

    int schemaVersion = 0;
    QByteArray fingerprint;
    QVector<DataIssue> issues;
    QString importedAt;
    ImportMode mode = ImportMode::Copy;
    QString sourcePath;
    QString sourcePathHint;
    bool sourceUnbound = false;
    QString sha256;
    qint64 sizeBytes = 0;
    QString coverPath;   // absolute, empty when unavailable
    QString pdfPath;     // absolute, resolved and safe (not necessarily hash-verified)
    bool sourceAvailable = false;
    SourceStatus sourceStatus = SourceStatus::Error;
    QString resolvedSourcePath;
    QDateTime sourceModified;
    qint64 sourceActualSize = -1;
    bool sourceOverride = false;
    bool sourceVerified = false;
    QString sourceError;

    int annotationCount = 0; // lazily filled from annotations.json
    int noteCount = 0;
    QString readingDataError;
};

enum class BookChange { Metadata, Cover, Source, Organization, History };

struct LibraryData {
    QString id;
    QString rootPath;
    QVector<BookRecord> books;
    QVector<ShelfRecord> shelves;
    QHash<QString, ReadingState> reading;
    QHash<QString, QDateTime> history;

    int bookIndex(const QString &bookId) const;
    int shelfIndex(const QString &shelfId) const;
    BookRecord *book(const QString &bookId);
    const BookRecord *book(const QString &bookId) const;
    ShelfRecord *shelf(const QString &shelfId);
    const ShelfRecord *shelf(const QString &shelfId) const;
};

} // namespace pano
