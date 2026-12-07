#include "common/DataCompatibility.h"

#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "library/LibraryManager.h"
#include "common/JsonUtils.h"
#include "common/LibraryTypes.h"
#include "pdf/PdfDocument.h"
#include "storage/LibraryStore.h"

using namespace pano;

static int failures = 0;

static void check(bool condition, const QString &message)
{
    QTextStream out(stdout);
    out << (condition ? "PASS: " : "FAIL: ") << message << '\n';
    if (!condition)
        ++failures;
}

static QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QTextStream out(stdout);
    const QString root = QDir::current().filePath(QStringLiteral("build/probe/library-probe"));
    QDir(root).removeRecursively();
    QDir().mkpath(root);
    qputenv("PANO_CONFIG_DIR", QDir(root).filePath(QStringLiteral("config")).toUtf8());

    const QString sample = QStringLiteral(PANO_SAMPLE_PDF);
    check(QFileInfo::exists(sample), QStringLiteral("sample PDF exists"));

    LibraryManager manager;
    QString error;
    check(manager.createLibrary(QDir(root).filePath(QStringLiteral("library")), &error),
          QStringLiteral("create library: %1").arg(error));
    const QString libraryRoot = manager.rootPath();

    const QDir legacyIndexRoot(QDir(root).filePath(QStringLiteral("old-index")));
    const QString legacyIndex = legacyIndexRoot.filePath(QStringLiteral("library.json"));
    const QJsonObject oldLibrary{{QStringLiteral("format"), QStringLiteral("pano-library")},
                                 {QStringLiteral("schema_version"), 1}, {QStringLiteral("id"), newStableId()},
                                 {QStringLiteral("books"), QJsonArray{}}};
    check(writeJsonObjectAtomic(legacyIndex, oldLibrary, &error), QStringLiteral("prepare development index"));
    const auto indexBefore = readAll(legacyIndex);
    LibraryManager rejectedLibrary;
    check(!rejectedLibrary.openLibrary(legacyIndexRoot.path(), &error) && error.contains(QStringLiteral("schema_version"))
              && !rejectedLibrary.createLibrary(legacyIndexRoot.path(), &error)
              && readAll(legacyIndex) == indexBefore && !legacyIndexRoot.exists(QStringLiteral("books")),
          QStringLiteral("development index is preserved without creating a replacement"));
    auto conflictHeader = oldLibrary;
    writeHeader(conflictHeader, QStringLiteral("pano-library"));
    check(!checkHeader(conflictHeader, QStringLiteral("pano-library"), &error)
              && error.contains(QStringLiteral("冲突")),
          QStringLiteral("conflicting version fields are rejected"));
    conflictHeader.remove(QStringLiteral("schema_version"));
    conflictHeader.insert(QStringLiteral("format_version"), QStringLiteral("0.01.0"));
    check(!checkHeader(conflictHeader, QStringLiteral("pano-library"), &error),
          QStringLiteral("noncanonical version strings are rejected"));

    QStringList imported;
    QStringList duplicates;
    check(manager.importBooks({sample}, ImportMode::Copy, false, &imported, &duplicates, &error),
          QStringLiteral("import copy: %1").arg(error));
    check(imported.size() == 1, QStringLiteral("one imported book"));
    const QString bookId = imported.value(0);
    BookInfo book = manager.bookInfo(bookId);
    check(!book.title.isEmpty(), QStringLiteral("book title filled"));
    check(book.mode == ImportMode::Copy, QStringLiteral("copy mode stored"));
    check(book.sourceAvailable, QStringLiteral("copy source available"));
    check(QFileInfo::exists(book.coverPath), QStringLiteral("cover generated"));
    check(QFileInfo(book.coverPath).size() > 1024, QStringLiteral("cover has content"));
    check(book.sha256.size() == 64, QStringLiteral("sha256 recorded"));
    check(manager.verifySource(bookId, &error), QStringLiteral("source verifies: %1").arg(error));
    PdfDocument pdf;
    QString hashError;
    check(!pdf.load(book.pdfPath, &hashError, QString(64, QLatin1Char('0')))
              && !pdf.isLoaded() && hashError.contains(QStringLiteral("SHA-256")),
          QStringLiteral("PDF open rejects the wrong source identity"));

    check(manager.findBookBySha256(book.sha256) == bookId, QStringLiteral("find by sha256"));
    duplicates.clear();
    imported.clear();
    check(manager.importBooks({sample}, ImportMode::Copy, false, &imported, &duplicates, &error),
          QStringLiteral("duplicate import returns success: %1").arg(error));
    check(imported.isEmpty() && duplicates.size() == 1, QStringLiteral("duplicate reported, no import"));

    const QDir bookDir(QDir(libraryRoot).filePath(book.directory));
    const QString manifest = bookDir.filePath(QStringLiteral("document.json"));
    QJsonObject current = QJsonDocument::fromJson(readAll(manifest)).object();
    check(current.value(QStringLiteral("format_version")) == QStringLiteral("0.1.0")
              && !current.contains(QStringLiteral("schema_version")),
          QStringLiteral("new imports write the first public data version"));
    current.insert(QStringLiteral("extension"), QStringLiteral("keep"));
    QJsonObject legacy = current;
    legacy.remove(QStringLiteral("format_version"));
    legacy.insert(QStringLiteral("schema_version"), 1);
    for (const QString &field : {QStringLiteral("publication_year"), QStringLiteral("remark"),
                                 QStringLiteral("tags"), QStringLiteral("reading_status")})
        legacy.remove(field);
    check(writeJsonObjectAtomic(manifest, legacy, &error), QStringLiteral("prepare legacy manifest"));
    const QByteArray legacyBytes = readAll(manifest);
    BookMetadata edited = book;
    edited.title = QStringLiteral("Renamed title");
    edited.publicationYear = 2024;
    edited.remark = QStringLiteral("Reading notes");
    edited.tags = {QStringLiteral("教材"), QStringLiteral(" Qt "), QStringLiteral("qt")};
    edited.readingStatus = ReadingStatus::Reading;
    check(!manager.bookInfo(bookId, false).documentValid
              && !manager.updateMetadata(bookId, edited, book.fingerprint, &error)
              && readAll(manifest) == legacyBytes
              && bookDir.entryList({QStringLiteral("document.json.schema1-*.bak")}, QDir::Files).isEmpty(),
          QStringLiteral("legacy manifests cannot be edited or migrated"));
    check(writeJsonObjectAtomic(manifest, current, &error), QStringLiteral("restore current manifest"));
    book = manager.bookInfo(bookId, false);
    check(manager.updateMetadata(bookId, edited, book.fingerprint, &error),
          QStringLiteral("update current metadata: %1").arg(error));
    const BookInfo updated = manager.bookInfo(bookId, false);
    check(updated.documentValid && updated.title == edited.title && updated.id == bookId
              && updated.directory == book.directory && updated.publicationYear == 2024
              && updated.tags == QStringList({QStringLiteral("教材"), QStringLiteral("Qt")})
              && updated.readingStatus == ReadingStatus::Reading && updated.sha256 == book.sha256
              && QJsonDocument::fromJson(readAll(manifest)).object().value(QStringLiteral("extension"))
                    == QStringLiteral("keep"),
          QStringLiteral("metadata update preserves identity and unknown fields"));
    const QByteArray updatedBytes = readAll(manifest);
    check(!manager.updateMetadata(bookId, edited, book.fingerprint, &error)
              && readAll(manifest) == updatedBytes,
          QStringLiteral("outdated drafts cannot replace the manifest"));
    QJsonObject unknown = QJsonDocument::fromJson(updatedBytes).object();
    unknown.insert(QStringLiteral("format_version"), QStringLiteral("0.10.0"));
    check(writeJsonObjectAtomic(manifest, unknown, &error), QStringLiteral("prepare a future manifest"));
    const QByteArray unknownBytes = readAll(manifest);
    check(manager.bookInfo(bookId, false).sourceStatus == SourceStatus::Error
              && !manager.updateMetadata(bookId, edited, {}, &error)
              && readAll(manifest) == unknownBytes
              && writeJsonObjectAtomic(manifest, QJsonDocument::fromJson(updatedBytes).object(), &error),
          QStringLiteral("unknown manifests remain visible for diagnosis and reject writes"));
    const QString customCover = QDir(root).filePath(QStringLiteral("custom.png"));
    QImage testCover(16, 24, QImage::Format_RGB32);
    testCover.fill(Qt::red);
    check(testCover.save(customCover) && manager.changeCover(bookId, customCover, &error)
              && QImage(book.coverPath).size() == testCover.size(),
          QStringLiteral("custom cover uses the existing cover path"));
    const QByteArray customBytes = readAll(book.coverPath);
    check(!manager.changeCover(bookId, manifest, &error) && readAll(book.coverPath) == customBytes
              && manager.changeCover(bookId, {}, &error) && readAll(book.coverPath) != customBytes
              && readAll(manifest) == updatedBytes,
          QStringLiteral("failed cover update preserves old image and restore leaves manifest unchanged"));

    // Shelf hierarchy: 论文 -> 阅读 -> 本周.
    QString shelfA;
    QString shelfB;
    QString shelfC;
    check(manager.createShelf(QStringLiteral("论文"), QString(), &error, &shelfA),
          QStringLiteral("create root shelf: %1").arg(error));
    check(manager.createShelf(QStringLiteral("阅读"), shelfA, &error, &shelfB),
          QStringLiteral("create child shelf: %1").arg(error));
    check(manager.createShelf(QStringLiteral("本周"), shelfB, &error, &shelfC),
          QStringLiteral("create grandchild shelf: %1").arg(error));
    check(manager.addBookToShelf(shelfC, bookId, &error),
          QStringLiteral("add book to grandchild shelf: %1").arg(error));
    check(manager.data().shelf(shelfC) && manager.data().shelf(shelfC)->bookIds.contains(bookId),
          QStringLiteral("shelf membership stored"));
    check(manager.moveShelf(shelfC, QString(), &error),
          QStringLiteral("move shelf to root: %1").arg(error));
    check(manager.data().shelf(shelfC) && manager.data().shelf(shelfC)->parentId.isEmpty(),
          QStringLiteral("shelf parent cleared after move"));
    check(manager.moveShelf(shelfC, shelfB, &error),
          QStringLiteral("move shelf under parent: %1").arg(error));
    check(!manager.moveShelf(shelfA, shelfC, &error),
          QStringLiteral("cycle move rejected"));
    check(manager.deleteShelf(shelfB, &error), QStringLiteral("delete middle shelf: %1").arg(error));
    check(manager.data().shelf(shelfC) && manager.data().shelf(shelfC)->parentId == shelfA,
          QStringLiteral("grandchild promoted to deleted shelf parent"));

    // Trash, restore, permanent delete.
    check(manager.setFavorite(bookId, true, &error), QStringLiteral("favorite: %1").arg(error));
    check(manager.bookInfo(bookId).favorite, QStringLiteral("favorite visible"));
    check(manager.moveToTrash(bookId, &error), QStringLiteral("trash: %1").arg(error));
    check(manager.books(false).isEmpty() && manager.books(true).size() == 1,
          QStringLiteral("trashed book hidden from normal list"));
    check(manager.restoreBook(bookId, &error), QStringLiteral("restore: %1").arg(error));
    check(manager.books(false).size() == 1, QStringLiteral("restored book visible"));

    // External modification is detected and must not be overwritten.
    const QString libraryFile = QDir(libraryRoot).filePath(QStringLiteral("library.json"));
    const QByteArray before = readAll(libraryFile);
    QJsonObject changed = QJsonDocument::fromJson(before).object();
    changed.insert(QStringLiteral("test_external_marker"), true);
    QFile tamper(libraryFile);
    check(tamper.open(QIODevice::WriteOnly | QIODevice::Truncate), QStringLiteral("open library.json for tamper"));
    tamper.write(QJsonDocument(changed).toJson(QJsonDocument::Indented));
    tamper.close();
    check(!manager.setFavorite(bookId, false, &error) && manager.bookInfo(bookId).favorite,
          QStringLiteral("external change rejected and in-memory favorite retained"));
    const QDir books(QDir(libraryRoot).filePath(QStringLiteral("books")));
    const auto existingDirectories = books.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    check(!manager.importBooks({sample}, ImportMode::Copy, true, &imported, nullptr, &error)
              && imported.isEmpty() && manager.data().books.size() == 1
              && books.entryList(QDir::Dirs | QDir::NoDotAndDotDot) == existingDirectories,
          QStringLiteral("rejected import publishes no record, ID or new directory"));
    check(readAll(libraryFile) == QJsonDocument(changed).toJson(QJsonDocument::Indented),
          QStringLiteral("external file left untouched after rejected write"));
    QFile restoreFile(libraryFile);
    check(restoreFile.open(QIODevice::WriteOnly | QIODevice::Truncate), QStringLiteral("restore library.json"));
    restoreFile.write(before);
    restoreFile.close();
    // A second store must not acquire the lock.
    LibraryStore second;
    LibraryData lockData;
    QString lockError;
    check(!second.open(libraryRoot, &lockData, &lockError), QStringLiteral("second store lock rejected"));
    check(!lockError.isEmpty(), QStringLiteral("lock error has text"));

    // Reopen after the external-change drill; the store deliberately requires a
    // fresh open before it will write again.
    manager.closeLibrary();
    check(manager.openLibrary(libraryRoot, &error),
          QStringLiteral("reopen library after external-change drill: %1").arg(error));

    // Reference mode: missing source keeps metadata, and a different hash is rejected.
    const QString referenceSource = QDir(root).filePath(QStringLiteral("reference.pdf"));
    check(QFile::copy(sample, referenceSource), QStringLiteral("copy reference source"));
    QStringList referenceImported;
    check(manager.importBooks({referenceSource}, ImportMode::Reference, true,
                              &referenceImported, nullptr, &error),
          QStringLiteral("import reference: %1").arg(error));
    const QString referenceId = referenceImported.value(0);
    BookInfo reference = manager.bookInfo(referenceId);
    check(reference.mode == ImportMode::Reference && reference.sourceAvailable,
          QStringLiteral("reference source available"));
    check(QFile::remove(referenceSource), QStringLiteral("remove reference source"));
    reference = manager.bookInfo(referenceId);
    check(!reference.sourceAvailable, QStringLiteral("missing reference reported"));
    check(!reference.title.isEmpty(), QStringLiteral("metadata retained for missing source"));
    const QString altered = QDir(root).filePath(QStringLiteral("altered.pdf"));
    QFile alteredFile(altered);
    alteredFile.open(QIODevice::WriteOnly);
    alteredFile.write("not the same pdf");
    alteredFile.close();
    check(!manager.setSourcePath(referenceId, altered, &error), QStringLiteral("different hash source rejected"));

    const QDir replacementDir(QDir(root).filePath(QStringLiteral("replacement")));
    check(QDir().mkpath(replacementDir.path()), QStringLiteral("create replacement directory"));
    const QString replacement = replacementDir.filePath(QStringLiteral("reference.pdf"));
    const QString alias = replacementDir.filePath(QStringLiteral("alias.pdf"));
    check(QFile::copy(sample, replacement) && QFile::copy(sample, alias),
          QStringLiteral("create two content-identical candidates"));
    const auto ambiguous = manager.matchSources({reference}, replacementDir.path(), {}, false);
    auto foreign = reference;
    foreign.resolvedSourcePath = QStringLiteral("C:/old/reference.pdf");
    const auto mapped = manager.matchSources({foreign}, replacementDir.path(), QStringLiteral("c:/OLD"), false);
    check(ambiguous.size() == 1 && ambiguous.first().status == SourceMatchStatus::Ambiguous
              && ambiguous.first().paths.size() == 2 && mapped.size() == 1
              && mapped.first().status == SourceMatchStatus::Unique && mapped.first().paths.value(0) == replacement,
          QStringLiteral("source preview identifies ambiguous scans and maps Windows roots by components"));

    const QDir referenceDir(QDir(libraryRoot).filePath(reference.directory));
    const QString referenceManifest = referenceDir.filePath(QStringLiteral("document.json"));
    const QString bookmarks = referenceDir.filePath(QStringLiteral("bookmarks.json"));
    const QByteArray bookBytes = readAll(referenceManifest);
    const QByteArray sampleBytes = readAll(sample);
    const QByteArray referencePdfBytes = readAll(replacement);
    const QJsonArray empty;
    check(manager.store()->writeReadingData(reference.directory, referenceId, empty, empty, empty, &error),
          QStringLiteral("seed reading data before changing source"));
    check(writeJsonObjectAtomic(bookmarks, {{QStringLiteral("probe"), true}}, &error),
          QStringLiteral("seed sidecar before changing source"));
    const QString annotations = referenceDir.filePath(QStringLiteral("annotations.json"));
    const QByteArray annotationBytes = readAll(annotations);
    const QByteArray bookmarkBytes = readAll(bookmarks);
    check(manager.setSourcePath(referenceId, replacement, &error)
              && readAll(referenceManifest) == bookBytes
              && manager.verifySource(referenceId, &error)
              && manager.bookInfo(referenceId, false).sourceStatus == SourceStatus::Verified,
          QStringLiteral("reference remapping only writes local override and records verification"));
    QFile mismatch(replacement);
    const bool changedSource = mismatch.open(QIODevice::Append) && mismatch.write("\nmodified") == 9;
    mismatch.close();
    check(changedSource && manager.bookInfo(referenceId, false).sourceStatus == SourceStatus::Unverified
              && !manager.verifySource(referenceId, &error)
              && manager.bookInfo(referenceId, false).sourceStatus == SourceStatus::Mismatch
              && !manager.convertSource(referenceId, ImportMode::Copy, {}, false, false, &error)
              && readAll(referenceManifest) == bookBytes,
          QStringLiteral("source attribute changes invalidate verification and mismatches block conversion"));

    check(manager.setSourcePath(referenceId, alias, &error)
              && manager.convertSource(referenceId, ImportMode::Copy, {}, false, false, &error),
          QStringLiteral("reference converts to a verified internal copy: %1").arg(error));
    BookInfo copied = manager.bookInfo(referenceId, false);
    const QString internal = copied.pdfPath;
    check(copied.mode == ImportMode::Copy && readAll(internal) == sampleBytes
              && copied.id == referenceId && copied.directory == reference.directory
              && readAll(alias) == sampleBytes && readAll(replacement) != referencePdfBytes,
          QStringLiteral("mode conversion preserves identity and external files"));
    check(!manager.convertSource(referenceId, ImportMode::Reference, internal, false, false, &error)
              && QFile::remove(internal) && manager.relocateSource(referenceId, alias, &error)
              && readAll(internal) == sampleBytes && !manager.relocateSource(referenceId, alias, &error),
          QStringLiteral("copy recovery restores only missing internal PDFs and rejects managed external paths"));
    QString notice;
    check(manager.convertSource(referenceId, ImportMode::Reference, alias, false, false, &error, &notice)
              && QFileInfo::exists(internal) && !notice.isEmpty()
              && !manager.convertSource(referenceId, ImportMode::Copy, {}, false, false, &error)
              && manager.convertSource(referenceId, ImportMode::Copy, {}, true, false, &error)
              && manager.convertSource(referenceId, ImportMode::Reference, alias, false, true, &error)
              && !QFileInfo::exists(internal) && readAll(alias) == sampleBytes
              && readAll(annotations) == annotationBytes && readAll(bookmarks) == bookmarkBytes,
          QStringLiteral("round-trip conversion retains or explicitly cleans only the managed PDF"));

    const QString extra = QDir(root).filePath(QStringLiteral("extra.pdf"));
    {
        QPdfWriter writer(extra);
        QPainter draw(&writer);
        draw.drawText(20, 40, QStringLiteral("New PDF for batch import"));
    }
    QSet<QString> knownHashes = manager.importedHashes();
    const auto badItem = manager.importBook(altered, ImportMode::Copy, false, knownHashes);
    const auto goodItem = manager.importBook(extra, ImportMode::Copy, false, knownHashes);
    const auto duplicateItem = manager.importBook(extra, ImportMode::Copy, false, knownHashes);
    check(badItem.outcome == BatchOutcome::Failed && !badItem.stop
              && goodItem.outcome == BatchOutcome::Succeeded && manager.hasBook(goodItem.bookId)
              && duplicateItem.outcome == BatchOutcome::Skipped,
          QStringLiteral("batch import distinguishes a local failure, a valid import and an in-batch duplicate"));
    const auto pendingCancel = manager.importBook(sample, ImportMode::Copy, true, knownHashes,
        LibraryIo{{}, [] { return true; }});
    check(pendingCancel.outcome == BatchOutcome::Cancelled && pendingCancel.bookId.isEmpty(),
          QStringLiteral("cancelled import publishes no record"));

    QString deleteError;
    check(!manager.deletePermanently(bookId, &deleteError),
          QStringLiteral("permanent delete rejects non-trash book"));
    check(manager.moveToTrash(bookId, &deleteError), QStringLiteral("trash before permanent delete: %1").arg(deleteError));
    check(manager.data().book(bookId) && !manager.data().book(bookId)->deletedAt.isEmpty(),
          QStringLiteral("book marked trashed in memory"));
    // Recover a prepared deletion from a library that has changed location.
    const QString operationId = newStableId();
    const QDir library(libraryRoot);
    const QString quarantine = library.filePath(QStringLiteral(".pending-delete/") + operationId);
    const QString marker = quarantine + QStringLiteral(".operation.json");
    const QString original = library.filePath(book.directory);
    QJsonObject prepared{
        {"operation_id", operationId}, {"book_id", bookId}, {"directory", book.directory},
        {"quarantine", QDir(root).filePath(QStringLiteral("former-library/.pending-delete/") + operationId)},
        {"stage", "prepared"}
    };
    writeHeader(prepared, QStringLiteral("pano-delete-operation"));
    auto unsupportedDelete = prepared;
    unsupportedDelete.insert(QStringLiteral("format_version"), QStringLiteral("1.0.0"));
    check(QDir().mkpath(QFileInfo(quarantine).absolutePath())
              && writeJsonObjectAtomic(marker, unsupportedDelete, &error)
              && QDir().rename(original, quarantine),
          QStringLiteral("stage a deletion with an unsupported header"));
    const auto markerBefore = sha256File(marker);
    manager.closeLibrary();
    check(manager.openLibrary(libraryRoot, &error) && QFileInfo(quarantine).isDir()
              && !QFileInfo::exists(original) && sha256File(marker) == markerBefore,
          QStringLiteral("unsupported delete record does not restore or remove its quarantine"));
    check(writeJsonObjectAtomic(marker, prepared, &error), QStringLiteral("install the current prepared marker"));
    manager.closeLibrary();
    check(manager.openLibrary(libraryRoot, &error) && QFileInfo(original).isDir()
              && !QFileInfo::exists(quarantine) && !QFileInfo::exists(marker),
          QStringLiteral("prepared deletion recovered using the current library"));
    check(manager.deletePermanently(bookId, &deleteError),
          QStringLiteral("permanent delete: %1").arg(deleteError));
    check(manager.bookInfo(bookId).id.isEmpty(), QStringLiteral("permanent delete removes record"));

    const BookInfo healthy = manager.bookInfo(goodItem.bookId, false);
    const QString healthyManifest = QDir(libraryRoot).filePath(healthy.directory + QStringLiteral("/document.json"));
    QJsonObject optional = QJsonDocument::fromJson(readAll(healthyManifest)).object();
    optional.remove(QStringLiteral("title"));
    optional.remove(QStringLiteral("author"));
    optional.insert(QStringLiteral("tags"), QJsonArray{QStringLiteral("保留"), 42});
    optional.insert(QStringLiteral("imported_at"), QStringLiteral("invalid-date"));
    check(writeJsonObjectAtomic(healthyManifest, optional, &error), QStringLiteral("prepare optional metadata faults"));
    auto tolerant = manager.bookInfo(healthy.id, false);
    BookMetadata editedOptional = tolerant;
    editedOptional.remark = QStringLiteral("Explicitly edited");
    check(tolerant.sourceAvailable && !tolerant.title.isEmpty() && tolerant.importedAt.isEmpty()
              && tolerant.tags == QStringList{QStringLiteral("保留")} && tolerant.issues.size() == 2
              && manager.updateMetadata(healthy.id, editedOptional, tolerant.fingerprint, &error),
          QStringLiteral("metadata fallback leaves the verified source available"));
    const auto preserved = QJsonDocument::fromJson(readAll(healthyManifest)).object();
    check(preserved.value(QStringLiteral("tags")) == optional.value(QStringLiteral("tags"))
              && preserved.value(QStringLiteral("imported_at")) == optional.value(QStringLiteral("imported_at"))
              && !preserved.contains(QStringLiteral("title")),
          QStringLiteral("unrelated metadata edit preserves anomalous raw fields"));

    manager.closeLibrary();
    const QStringList protectedPaths{QStringLiteral("shelves/shelves.json"),
        QStringLiteral("state/reading.json"), QStringLiteral("state/history.json")};
    const QByteArray damaged = QByteArrayLiteral("{ damaged");
    for (const auto &relative : protectedPaths) {
        QFile file(QDir(libraryRoot).filePath(relative));
        check(file.open(QIODevice::WriteOnly) && file.write(damaged) == damaged.size(),
              QStringLiteral("prepare protected auxiliary file %1").arg(relative));
    }
    const QString localSources = QDir(appConfigDirectory()).filePath(QStringLiteral("sources.json"));
    {
        QFile file(localSources);
        check(file.open(QIODevice::WriteOnly) && file.write(damaged) == damaged.size(),
              QStringLiteral("prepare protected local overrides"));
    }
    check(manager.openLibrary(libraryRoot, &error) && manager.store()->issues().size() == 4
              && manager.bookInfo(healthy.id, false).sourceAvailable,
          QStringLiteral("malformed auxiliary files do not prevent opening a valid book"));
    check(!manager.createShelf(QStringLiteral("Must not persist"), {}, &error)
              && !manager.updateReadingState(healthy.id, ReadingState{}, &error)
              && !manager.relocateSource(referenceId, alias, &error)
              && manager.setFavorite(healthy.id, true, &error),
          QStringLiteral("auxiliary protections only block dependent writes"));
    manager.recordHistory(healthy.id);
    for (const auto &relative : protectedPaths)
        check(readAll(QDir(libraryRoot).filePath(relative)) == damaged,
              QStringLiteral("preserved auxiliary bytes %1").arg(relative));
    check(readAll(localSources) == damaged, QStringLiteral("preserved local override bytes"));

    out << (failures == 0 ? "library probe passed\n" : QStringLiteral("library probe failed: %1\n").arg(failures));
    return failures == 0 ? 0 : 1;
}
