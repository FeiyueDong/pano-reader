#pragma once

#include <QHash>
#include <QSet>

#include <memory>

#include "common/LibraryTypes.h"
#include "exchange/PackageArchive.h"

class QTemporaryDir;

namespace pano {

enum class ExchangeMode { Full, Light };

struct ExchangeSnapshot {
    QString root;
    QString libraryId;
    QByteArray indexFingerprint;
    QVector<BookInfo> books;
    QHash<QString, QSet<QString>> draftAssets;
};

struct BookPackage {
    std::shared_ptr<QTemporaryDir> staging;
    QString directory;
    BookDocument document;
    ReadingState reading;
    QDateTime history;
    QStringList warnings;
    bool protectedReading = false;
    bool protectedBookmarks = false;
};

struct LibraryStorage {
    qsizetype books = 0;
    qsizetype trashed = 0;
    qint64 pdf = 0;
    qint64 reading = 0;
    qint64 assets = 0;
    qint64 covers = 0;
    qint64 protocolBackups = 0;
    qint64 reports = 0;
    qint64 temporary = 0;
    qint64 other = 0;
    qint64 mappedLogical = 0;
    bool incomplete = false;
};

struct DataCheck {
    QVector<DataIssue> issues;
    LibraryStorage storage;
    qsizetype checked = 0;
    bool cancelled = false;
};

class DataExchange
{
public:
    static DataCheck check(const ExchangeSnapshot &snapshot, bool full, bool storage,
                           bool wholeLibrary, const ArchiveControl &control);
    static bool backupLibrary(const ExchangeSnapshot &snapshot, ExchangeMode mode, const QString &target,
                              bool allowWarnings, QStringList *warnings,
                              const ArchiveControl &control, QString *error);
    static bool restoreLibrary(const QString &archive, const QString &target, bool independent,
                               bool allowWarnings, QStringList *warnings,
                               const ArchiveControl &control, QString *error,
                               const QJsonObject &expectedManifest = {});
    static bool exportBook(const ExchangeSnapshot &snapshot, const QString &bookId, ExchangeMode mode,
                           const QString &target, bool includeHistory, bool allowWarnings,
                           QStringList *warnings, const ArchiveControl &control, QString *error);
    static bool prepareBook(const QString &archive, const QString &targetRoot, BookPackage *book,
                            const ArchiveControl &control, QString *error);
    static bool sameBook(const BookPackage &incoming, const QString &activeBookDirectory);
    static bool remapBook(BookPackage *package, const QString &newId, QString *error);
};

} // namespace pano
