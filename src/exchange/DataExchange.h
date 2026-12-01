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
};

class DataExchange
{
public:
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
