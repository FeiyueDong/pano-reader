#include "common/DataCompatibility.h"

#include "common/Version.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTextStream>

#include <algorithm>

#include "annotation/Annotation.h"
#include "common/JsonUtils.h"
#include "note/NoteModel.h"
#include "note/NoteTree.h"
#include "exchange/DataExchange.h"
#include "library/LibraryManager.h"
#include "storage/LibraryStore.h"

using namespace pano;

namespace {

int failures = 0;

bool check(bool ok, const QString &message)
{
    QTextStream(stdout) << (ok ? "PASS: " : "FAIL: ") << message << '\n';
    if (!ok)
        ++failures;
    return ok;
}

ExchangeSnapshot snapshot(LibraryManager &manager)
{
    return {manager.rootPath(), manager.libraryId(),
        sha256File(QDir(manager.rootPath()).filePath(QStringLiteral("library.json"))),
        manager.books(true, false), {}};
}

void largeZip64(const QDir &root)
{
    const qint64 length = (qint64(1) << 32) + 32768;
    const QString large = root.filePath(QStringLiteral("sparse.bin"));
    QFile data(large);
    if (!check(data.open(QIODevice::WriteOnly) && data.resize(length) && data.seek(length - 1)
                   && data.write("X", 1) == 1,
               QStringLiteral("create sparse source beyond 4 GiB")))
        return;
    data.close();
    const QString archive = root.filePath(QStringLiteral("大文件.panobook"));
    QJsonObject header = makeHeader(QStringLiteral("pano-book-package"));
    header.insert(QStringLiteral("mode"), QStringLiteral("light"));
    QString error;
    if (!check(PackageArchive::write(archive, header, {{QStringLiteral("book/大文件.bin"), large, {}, {}}}, {}, &error),
               QStringLiteral("ZIP64 streaming writes >4 GiB member: %1").arg(error)))
        return;
    QJsonObject manifest;
    const bool verified = PackageArchive::unpack(archive, {}, &manifest, {}, &error);
    const auto member = manifest.value(QStringLiteral("files")).toArray().at(0).toObject();
    check(verified && member.value(QStringLiteral("size_bytes")).toInteger() == length
              && member.value(QStringLiteral("sha256")).toString() == QString::fromLatin1(sha256File(large).toHex()),
          QStringLiteral("ZIP64 streaming validation reads >4 GiB and matches SHA-256: %1").arg(error));
}

} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);

    QTemporaryDir sandbox(QDir(QDir::tempPath()).filePath(QStringLiteral("pano-exchange-probe-XXXXXX")));
    if (!check(sandbox.isValid(), QStringLiteral("create isolated test workspace")))
        return 1;
    const QDir root(sandbox.path());
    qputenv("PANO_CONFIG_DIR", root.filePath(QStringLiteral("config")).toUtf8());
    if (app.arguments().contains(QStringLiteral("--large"))) {
        largeZip64(root);
        return failures ? 1 : 0;
    }
    QString error;
    LibraryManager manager;
    const QString library = root.filePath(QStringLiteral("origin"));
    if (!check(manager.createLibrary(library, &error), error))
        return 1;
    const QString pdf = QStringLiteral(PANO_SAMPLE_PDF);
    QStringList ids;
    if (!check(manager.importBooks({pdf}, ImportMode::Reference, false, &ids, nullptr, &error)
                   && ids.size() == 1, QStringLiteral("import the test reference: %1").arg(error)))
        return 1;
    const QString id = ids.first();
    const BookInfo original = manager.bookInfo(id, false);
    const QDir book(QDir(library).filePath(original.directory));
    check(book.mkpath(QStringLiteral("assets")), QStringLiteral("create formal resource directory"));
    QImage image(4, 3, QImage::Format_RGB32);
    image.fill(Qt::yellow);
    check(image.save(book.filePath(QStringLiteral("assets/图像.png")))
                  && image.save(book.filePath(QStringLiteral("assets/draft.png"))),
          QStringLiteral("create committed and draft resources"));
    Annotation illustration;
    illustration.id = newAnnotationId();
    illustration.type = AnnotationType::Image;
    illustration.rect = QRectF(30, 30, 160, 120);
    illustration.createdAt = illustration.modifiedAt = nowIsoUtc();
    illustration.content.asset = QStringLiteral("assets/图像.png");
    Note note;
    note.id = newNoteId();
    note.title = QStringLiteral("Note with a formal image");
    note.markdown = QStringLiteral("![saved](assets/图像.png)");
    note.annotationId = illustration.id;
    note.createdAt = note.modifiedAt = nowIsoUtc();
    NoteTree tree;
    check(tree.addNote({}, note.id, &error)
              && manager.store()->writeReadingData(original.directory, id, {illustration.toJson()},
                                                   {note.toJson()}, tree.toJson(), &error),
          QStringLiteral("seed linked annotation and note with a formal image reference"));
    ReadingState reading;
    reading.pageIndex = 1;
    check(manager.updateReadingState(id, reading, &error), QStringLiteral("seed reading position"));

    auto source = snapshot(manager);
    source.draftAssets[id].insert(QStringLiteral("assets/draft.png"));
    QStringList warnings;
    const QString full = root.filePath(QStringLiteral("完整.panobook"));
    const QString light = root.filePath(QStringLiteral("轻量.panobook"));
    check(DataExchange::exportBook(source, id, ExchangeMode::Full, full, false, false, &warnings, {}, &error),
          QStringLiteral("full reference export: %1").arg(error));
    if (!warnings.isEmpty())
        QTextStream(stdout) << warnings.join(QLatin1Char('\n')) << '\n';
    error.clear();
    check(DataExchange::exportBook(source, id, ExchangeMode::Light, light, false, false, &warnings, {}, &error),
          QStringLiteral("light reference export: %1").arg(error));
    check(!DataExchange::exportBook(source, id, ExchangeMode::Full, full, false, false, &warnings, {}, &error),
          QStringLiteral("export refuses to overwrite an existing archive"));
    const QString cancelled = root.filePath(QStringLiteral("cancelled.panobook"));
    check(!DataExchange::exportBook(source, id, ExchangeMode::Full, cancelled, false, false, &warnings,
                                   ArchiveControl{[] { return true; }, {}, {}}, &error)
              && !QFileInfo::exists(cancelled), QStringLiteral("cancelled export publishes nothing"));
    check(!PackageArchive::safeMember(QStringLiteral("../escape"))
              && !PackageArchive::safeMember(QStringLiteral("book/COM1.pdf"))
              && !PackageArchive::safeMember(QStringLiteral("book/record. ")),
          QStringLiteral("archive path rules reject traversal and nonportable names"));

    // Rename only existing test members in a private copy of the archive.
    // The archive reader must reject the noncanonical member before writing.
    QFile originalArchive(full);
    QByteArray malformed;
    if (originalArchive.open(QIODevice::ReadOnly))
        malformed = originalArchive.readAll();
    const QByteArray regular = QStringLiteral("book/assets/图像.png").toUtf8();
    const QByteArray traversal = QStringLiteral("book/../bad/图像.png").toUtf8();
    const QString invalidPath = root.filePath(QStringLiteral("invalid.panobook"));
    QFile malformedFile(invalidPath);
    const bool fixture = regular.size() == traversal.size() && malformed.count(regular) >= 2
        && malformedFile.open(QIODevice::WriteOnly)
        && (malformed.replace(regular, traversal), malformedFile.write(malformed) == malformed.size());
    malformedFile.close();
    QTemporaryDir rejected(root.filePath(QStringLiteral("rejected-XXXXXX")));
    QJsonObject invalidManifest;
    check(fixture && rejected.isValid()
              && !PackageArchive::unpack(invalidPath, rejected.path(), &invalidManifest, {}, &error)
              && QDir(rejected.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty(),
          QStringLiteral("ZIP reader refuses a traversal fixture before extraction"));

    LibraryManager target;
    const QString destination = root.filePath(QStringLiteral("destination"));
    if (!check(target.createLibrary(destination, &error), QStringLiteral("create an independent target library")))
        return 1;
    QTemporaryDir stagedFixture(root.filePath(QStringLiteral("version-members-XXXXXX")));
    QJsonObject currentManifest;
    if (check(stagedFixture.isValid() && PackageArchive::unpack(light, stagedFixture.path(), &currentManifest, {}, &error)
                  && currentManifest.value(QStringLiteral("application_version")) == Version::applicationVersion()
                  && checkHeader(currentManifest, QStringLiteral("pano-book-package")),
              QStringLiteral("archive manifest has current data and producer versions"))) {
        const QDir staged(stagedFixture.path());
        const auto annotationMember = QStringLiteral("book/annotations.json");
        const auto annotationPath = staged.filePath(annotationMember);
        QJsonObject previous;
        check(readJsonObject(annotationPath, &previous, &error), QStringLiteral("read staged annotation data"));
        previous.remove(QStringLiteral("format_version"));
        previous.insert(QStringLiteral("schema_version"), 4);
        check(writeJsonObjectAtomic(annotationPath, previous, &error),
              QStringLiteral("replace staged annotation header with development format"));
        QVector<ArchiveInput> members;
        for (const auto &entry : currentManifest.value(QStringLiteral("files")).toArray()) {
            const auto member = entry.toObject().value(QStringLiteral("path")).toString();
            members.append({member, staged.filePath(member), {}, {}});
        }
        const QString invalidMember = root.filePath(QStringLiteral("old-member.panobook"));
        const QByteArray targetIndex = sha256File(QDir(destination).filePath(QStringLiteral("library.json")));
        BookPackage rejectedBook;
        check(PackageArchive::write(invalidMember, currentManifest, members, {}, &error)
                  && !DataExchange::prepareBook(invalidMember, destination, &rejectedBook, {}, &error)
                  && error.contains(QStringLiteral("schema_version"))
                  && sha256File(QDir(destination).filePath(QStringLiteral("library.json"))) == targetIndex,
              QStringLiteral("a valid archive manifest cannot authorize an unsupported member"));
    }
    BookPackage incoming;
    if (check(DataExchange::prepareBook(full, destination, &incoming, {}, &error),
              QStringLiteral("prepare full book package: %1").arg(error))) {
        const QDir staged(incoming.directory);
        const QString formal = QStringLiteral("assets/图像.png");
        check(incoming.document.id == id && incoming.document.mode == ImportMode::Copy
                  && sha256File(staged.filePath(QStringLiteral("source.pdf"))) == sha256File(pdf)
                  && sha256File(staged.filePath(formal)) == sha256File(book.filePath(formal))
                  && !staged.exists(QStringLiteral("assets/draft.png")) && incoming.reading.pageIndex == 1,
              QStringLiteral("full package retains official resources and omits the draft"));
        QString notice;
        check(target.publishBookPackage(incoming, &notice, &error) && notice.isEmpty()
                  && target.bookInfo(id, false).sourceAvailable && target.readingState(id).pageIndex == 1,
              QStringLiteral("publish full book and its scoped reading state: %1").arg(error));
    }

    BookPackage unbound;
    if (check(DataExchange::prepareBook(light, destination, &unbound, {}, &error),
              QStringLiteral("prepare light book package: %1").arg(error))) {
        check(DataExchange::sameBook(unbound, QDir(destination).filePath(target.bookInfo(id, false).directory)),
              QStringLiteral("same-book check ignores different valid source modes"));
        const QString independentId = newStableId();
        check(DataExchange::remapBook(&unbound, independentId, &error)
              && target.store()->setSourceOverride(independentId, pdf, &error)
              && target.publishBookPackage(unbound, nullptr, &error),
              QStringLiteral("publish independent book with remapped sidecars"));
        const auto restored = target.bookInfo(independentId, false);
        check(restored.documentValid && restored.sourceUnbound && !restored.sourceAvailable
                  && target.relocateSource(independentId, pdf, &error)
                  && target.bookInfo(independentId, false).sourceAvailable,
              QStringLiteral("unbound references ignore stale overrides until explicit SHA-256 binding"));
    }

    // Recover only a published, identified book. Retry merges the missing
    // history and does not replace a newer local reading position.
    const QDir targetRoot(destination);
    const QString marker = targetRoot.filePath(QStringLiteral(".pending-import/%1.json").arg(id));
    const QJsonObject txReading{
        {QStringLiteral("page_index"), 0}, {QStringLiteral("zoom"), 1.0},
        {QStringLiteral("rotation"), 0}, {QStringLiteral("zoom_mode"), QStringLiteral("fixed")},
        {QStringLiteral("updated_at"), QStringLiteral("2020-01-01T00:00:00.000Z")}};
    QJsonObject tx{
        {QStringLiteral("book_id"), id},
        {QStringLiteral("directory"), target.bookInfo(id, false).directory},
        {QStringLiteral("created_at"), utcNowIso()}, {QStringLiteral("reading"), txReading},
        {QStringLiteral("history"), QStringLiteral("2020-01-01T00:00:00.000Z")}};
    writeHeader(tx, QStringLiteral("pano-book-import-operation"));
    const QString targetReading = targetRoot.filePath(QStringLiteral("state/reading.json"));
    const QString targetHistory = targetRoot.filePath(QStringLiteral("state/history.json"));
    const QByteArray localReading = sha256File(targetReading);
    check(writeJsonObjectAtomic(marker, tx, &error) && !target.checkExchangeReady(&error)
              && target.pendingBookImports().value(0).recoverable()
              && target.resolvePendingBookImport(target.pendingBookImports().value(0), false, &error)
              && target.checkExchangeReady(&error) && sha256File(targetReading) == localReading
              && target.data().history.contains(id),
          QStringLiteral("pending import merges the missing history and retains newer reading position: %1").arg(error));
    const QByteArray localHistory = sha256File(targetHistory);
    check(writeJsonObjectAtomic(marker, tx, &error)
              && target.resolvePendingBookImport(target.pendingBookImports().value(0), false, &error)
              && sha256File(targetReading) == localReading && sha256File(targetHistory) == localHistory,
          QStringLiteral("already applied import resolution leaves sidecars byte-identical"));
    QJsonObject conflict = tx;
    conflict.insert(QStringLiteral("format_version"), QStringLiteral("1.0.0"));
    conflict.insert(QStringLiteral("directory"), QStringLiteral("books/wrong"));
    check(writeJsonObjectAtomic(marker, conflict, &error)
              && !target.pendingBookImports().value(0).recoverable() && !target.checkExchangeReady(&error)
              && QFileInfo::exists(marker),
          QStringLiteral("untrusted transaction continues to block exchange"));
    QJsonObject ambiguous = tx;
    QJsonObject ambiguousReading = txReading;
    ambiguousReading.remove(QStringLiteral("updated_at"));
    ambiguous.insert(QStringLiteral("reading"), ambiguousReading);
    check(writeJsonObjectAtomic(marker, ambiguous, &error)
              && !target.resolvePendingBookImport(target.pendingBookImports().value(0), false, &error)
              && QFileInfo::exists(marker)
              && target.resolvePendingBookImport(target.pendingBookImports().value(0), true, &error)
              && target.checkExchangeReady(&error) && sha256File(targetReading) == localReading
              && sha256File(targetHistory) == localHistory
              && QDir(targetRoot.filePath(QStringLiteral(".import-transaction-history")))
                     .entryList({QStringLiteral("*-discarded-*.json")}).size() == 1,
          QStringLiteral("uncertain reading state is retained and explicit dismissal archives the record"));

    // An invalid relocation hint is optional and survives an unrelated update.
    const QString copiedDocument = QDir(targetRoot.filePath(target.bookInfo(id, false).directory))
        .filePath(QStringLiteral("document.json"));
    QJsonObject manifest;
    BookDocument decoded;
    check(LibraryStore::inspectDocument(copiedDocument, &manifest, &decoded, &error),
          QStringLiteral("read imported book manifest for hint case"));
    auto binding = manifest.value(QStringLiteral("source")).toObject();
    binding.insert(QStringLiteral("path_hint"), 42);
    manifest.insert(QStringLiteral("source"), binding);
    check(writeJsonObjectAtomic(copiedDocument, manifest, &error)
              && LibraryStore::inspectDocument(copiedDocument, &manifest, &decoded, &error)
              && decoded.sourcePathHint.isEmpty() && !decoded.issues.isEmpty() && target.bookInfo(id, false).sourceAvailable,
          QStringLiteral("invalid path hint is diagnosed while the core binding remains readable"));
    BookMetadata updated = decoded;
    updated.remark = QStringLiteral("unrelated change");
    check(target.updateMetadata(id, updated, decoded.fingerprint, &error)
              && LibraryStore::inspectDocument(copiedDocument, &manifest, &decoded, &error)
              && manifest.value(QStringLiteral("source")).toObject().value(QStringLiteral("path_hint")) == 42,
          QStringLiteral("metadata edits preserve the original auxiliary hint"));

    QStringList names;
    for (const QString &title : {QStringLiteral("CON"), QStringLiteral("论文"),
                                 QStringLiteral("论文. "), QString(500, QChar(0x6d4b))}) {
        BookPackage candidate;
        QJsonObject named;
        BookDocument namedDocument;
        const QString newId = newStableId();
        if (!check(DataExchange::prepareBook(light, destination, &candidate, {}, &error)
                       && DataExchange::remapBook(&candidate, newId, &error),
                   QStringLiteral("prepare independently named book")))
            return 1;
        const QString path = QDir(candidate.directory).filePath(QStringLiteral("document.json"));
        if (!check(LibraryStore::inspectDocument(path, &named, &namedDocument, &error),
                   QStringLiteral("read staged independent book")))
            return 1;
        named.insert(QStringLiteral("title"), title);
        const bool published = writeJsonObjectAtomic(path, named, &error)
            && target.publishBookPackage(candidate, nullptr, &error);
        const auto namedBook = target.bookInfo(newId, false);
        check(published && PackageArchive::safeMember(namedBook.directory)
                  && namedBook.title == title.trimmed() && !names.contains(namedBook.directory),
              QStringLiteral("book title yields a safe unique directory: %1").arg(error));
        names.append(namedBook.directory);
    }

    // Exercise both archive modes against the same mixed library.
    QStringList copyIds;
    QString shelfId;
    check(manager.importBooks({pdf}, ImportMode::Copy, true, &copyIds, nullptr, &error) && copyIds.size() == 1
              && manager.createShelf(QStringLiteral("测试书架"), {}, &error, &shelfId)
              && manager.addBookToShelf(shelfId, id, &error) && manager.setFavorite(id, true, &error)
              && manager.moveToTrash(copyIds.value(0), &error),
          QStringLiteral("prepare a copied book in trash and a shelved favorite"));
    const QString backupName = QStringLiteral("document.json.schema1-") + newStableId() + QStringLiteral(".bak");
    check(QFile::copy(book.filePath(QStringLiteral("document.json")), book.filePath(backupName))
              && image.save(book.filePath(QStringLiteral("cover.png"))),
          QStringLiteral("prepare a saved cover and original protocol backup"));
    manager.recordHistory(id);

    auto complete = snapshot(manager);
    complete.draftAssets[id] = {QStringLiteral("assets/draft.png")};
    const QString libraryBackup = root.filePath(QStringLiteral("书库.panolib"));
    const QString lightBackup = root.filePath(QStringLiteral("轻量书库.panolib"));
    check(DataExchange::backupLibrary(complete, ExchangeMode::Full, libraryBackup, false, &warnings, {}, &error)
              && DataExchange::backupLibrary(complete, ExchangeMode::Light, lightBackup, false, &warnings, {}, &error),
          QStringLiteral("backup all books in full and light modes: %1").arg(error));

    const QByteArray originalIndex = complete.indexFingerprint;
    const QString restoredRoot = root.filePath(QStringLiteral("restored"));
    const QString lightRoot = root.filePath(QStringLiteral("restored-light"));
    const auto sourceConfig = QDir(appConfigDirectory()).filePath(QStringLiteral("sources.json"));
    const auto sourcesBefore = sha256File(sourceConfig);
    check(DataExchange::restoreLibrary(libraryBackup, restoredRoot, true, false, &warnings, {}, &error)
              && DataExchange::restoreLibrary(lightBackup, lightRoot, false, false, &warnings, {}, &error)
              && sha256File(sourceConfig) == sourcesBefore && sha256File(QDir(library).filePath(QStringLiteral("library.json"))) == originalIndex,
          QStringLiteral("both restores publish new directories without writing the original index or local overrides"));
    const auto originalReading = sha256File(book.filePath(QStringLiteral("annotations.json")));
    LibraryManager restoredFull;
    if (check(restoredFull.openLibrary(restoredRoot, &error), QStringLiteral("open the independent recovery: %1").arg(error))) {
        const auto item = restoredFull.bookInfo(id, false);
        const auto deleted = restoredFull.bookInfo(copyIds.value(0), false);
        const QDir restoredBook(QDir(restoredRoot).filePath(item.directory));
        check(restoredFull.libraryId() != manager.libraryId() && item.favorite && deleted.deleted
                  && item.mode == ImportMode::Copy && deleted.mode == ImportMode::Copy
                  && restoredFull.data().shelf(shelfId) && restoredFull.data().shelf(shelfId)->bookIds.contains(id)
                  && restoredFull.readingState(id).pageIndex == 1 && restoredFull.data().history.contains(id)
                  && sha256File(restoredBook.filePath(QStringLiteral("annotations.json"))) == originalReading
                  && sha256File(restoredBook.filePath(backupName)) == sha256File(book.filePath(backupName))
                  && sha256File(restoredBook.filePath(QStringLiteral("cover.png"))) == sha256File(book.filePath(QStringLiteral("cover.png")))
                  && sha256File(item.pdfPath) == sha256File(pdf)
                  && !restoredBook.exists(QStringLiteral("assets/draft.png")),
              QStringLiteral("full recovery is self-contained and preserves identities, organization and formal files"));
    }
    LibraryManager restoredLight;
    if (check(restoredLight.openLibrary(lightRoot, &error), QStringLiteral("open the migrated logical library"))) {
        const auto mapped = restoredLight.bookInfo(id, false);
        const auto copied = restoredLight.bookInfo(copyIds.value(0), false);
        check(restoredLight.libraryId() == manager.libraryId() && mapped.sourceUnbound
                  && !mapped.sourceAvailable && copied.mode == ImportMode::Copy && !copied.sourceAvailable
                  && restoredLight.relocateSource(id, pdf, &error) && restoredLight.bookInfo(id, false).sourceAvailable,
              QStringLiteral("light recovery keeps identity and restores only a confirmed source binding"));
    }
    QJsonObject preview;
    const QString abortedRoot = root.filePath(QStringLiteral("aborted"));
    check(PackageArchive::inspect(libraryBackup, &preview, &error)
              && !DataExchange::restoreLibrary(lightBackup, abortedRoot, true, false, &warnings, {}, &error, preview)
              && !QFileInfo::exists(abortedRoot)
              && !DataExchange::restoreLibrary(libraryBackup, abortedRoot, true, false, &warnings,
                  ArchiveControl{[] { return true; }, {}, {}}, &error)
              && !QFileInfo::exists(abortedRoot)
              && !DataExchange::restoreLibrary(libraryBackup, library, true, false, &warnings, {}, &error),
          QStringLiteral("restore rejects preview replacement, cancellation and existing directories"));
    manager.store()->setSnapshotReadOnly(true);
    check(!manager.setFavorite(id, false, &error)
              && !manager.updateReadingState(id, reading, &error)
              && !manager.store()->writeReadingData(original.directory, id, {}, {}, {}, &error),
          QStringLiteral("snapshot guard blocks index, position and annotation writes"));
    manager.store()->setSnapshotReadOnly(false);
    check(manager.setFavorite(id, false, &error) && sha256File(book.filePath(QStringLiteral("annotations.json"))) == originalReading,
          QStringLiteral("snapshot guard releases normal writes without touching formal reading data"));

    const auto diagnosed = DataExchange::check(snapshot(manager), true, true, true, {});
    check(diagnosed.checked == 2 && diagnosed.storage.trashed == 1
              && diagnosed.storage.pdf == QFileInfo(pdf).size()
              && diagnosed.storage.mappedLogical == QFileInfo(pdf).size()
              && diagnosed.storage.assets > 0 && diagnosed.storage.protocolBackups > 0
              && sha256File(book.filePath(QStringLiteral("annotations.json"))) == originalReading,
          QStringLiteral("full check distinguishes internal and mapped PDF sizes and leaves source sidecars unchanged"));
    const auto quick = DataExchange::check(snapshot(manager), false, false, true, {});
    check(quick.checked == 2 && !quick.cancelled && quick.storage.pdf == 0,
          QStringLiteral("quick inspection does not run storage or hash scans"));
    const QString readingPath = QDir(library).filePath(QStringLiteral("state/reading.json"));
    const QString historyPath = QDir(library).filePath(QStringLiteral("state/history.json"));
    QJsonObject readingBefore;
    check(readJsonObject(readingPath, &readingBefore, &error), QStringLiteral("read current reading data fixture"));
    QFile corruptReading(readingPath);
    check(corruptReading.open(QIODevice::WriteOnly | QIODevice::Truncate) && corruptReading.write("{") == 1
              && QFile::remove(historyPath), QStringLiteral("corrupt position and absent history fixture"));
    corruptReading.close();
    const QByteArray corruptHash = sha256File(readingPath);
    for (const auto mode : {ExchangeMode::Full, ExchangeMode::Light}) {
        const QString package = QDir(root).filePath(mode == ExchangeMode::Full
            ? QStringLiteral("omitted-full.panobook") : QStringLiteral("omitted-light.panobook"));
        BookPackage prepared;
        check(!DataExchange::exportBook(snapshot(manager), id, mode, package, false, false, &warnings, {}, &error)
                  && warnings.size() == 1 && !QFileInfo::exists(package)
                  && DataExchange::exportBook(snapshot(manager), id, mode, package, false, true, &warnings, {}, &error)
                  && DataExchange::prepareBook(package, destination, &prepared, {}, &error)
                  && prepared.document.id == id && !prepared.reading.valid && !prepared.history.isValid()
                  && warnings.size() == 1 && warnings.first().contains(QStringLiteral("state/reading.json"))
                  && sha256File(readingPath) == corruptHash,
              QStringLiteral("single-book export warns, respects confirmation and preserves corrupt originals: %1").arg(error));
    }
    const QString damagedLibrary = QDir(root).filePath(QStringLiteral("bad-reading.panolib"));
    check(!DataExchange::backupLibrary(snapshot(manager), ExchangeMode::Light, damagedLibrary, true,
                                       &warnings, {}, &error)
              && !QFileInfo::exists(damagedLibrary) && sha256File(readingPath) == corruptHash
              && writeJsonObjectAtomic(readingPath, readingBefore, &error),
          QStringLiteral("a member without a readable header blocks library backup and remains intact"));
    const QString shelvesPath = QDir(library).filePath(QStringLiteral("shelves/shelves.json"));
    const QString noShelvesArchive = QDir(root).filePath(QStringLiteral("no-shelves.panolib"));
    const QString noShelvesRoot = QDir(root).filePath(QStringLiteral("no-shelves-restore"));
    LibraryManager noShelves;
    check(QFile::remove(shelvesPath)
              && !DataExchange::backupLibrary(snapshot(manager), ExchangeMode::Light, noShelvesArchive, false,
                                             &warnings, {}, &error)
              && DataExchange::backupLibrary(snapshot(manager), ExchangeMode::Light, noShelvesArchive, true,
                                            &warnings, {}, &error)
              && DataExchange::restoreLibrary(noShelvesArchive, noShelvesRoot, true, true, &warnings, {}, &error)
              && noShelves.openLibrary(noShelvesRoot, &error) && noShelves.hasBook(id)
              && !noShelves.store()->checkFileWrite(QStringLiteral("shelves/shelves.json"))
              && !QFileInfo::exists(shelvesPath)
              && !QFileInfo::exists(QDir(noShelvesRoot).filePath(QStringLiteral("shelves/shelves.json"))),
          QStringLiteral("backup and restoration preserve missing shelves and protect shelf writes: %1").arg(error));

    check(QFile::remove(book.filePath(QStringLiteral("assets/图像.png"))),
          QStringLiteral("simulate a missing resource in the temporary library"));
    const auto missingResource = DataExchange::check(snapshot(manager), true, true, true, {});
    check(std::any_of(missingResource.issues.cbegin(), missingResource.issues.cend(), [&](const DataIssue &issue) {
              return issue.bookId == id && issue.message.contains(QStringLiteral("assets/图像.png"));
          }) && sha256File(book.filePath(QStringLiteral("annotations.json"))) == originalReading,
          QStringLiteral("checks report a missing referenced image without deleting the reference"));

    return failures ? 1 : 0;
}
