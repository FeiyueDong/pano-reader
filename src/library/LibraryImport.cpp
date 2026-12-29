#include "library/LibraryManager.h"

#include "common/DataCompatibility.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QUuid>

#include "common/JsonUtils.h"
#include "exchange/DataExchange.h"
#include "pdf/PdfDocument.h"
#include "storage/LibraryStore.h"

namespace pano {

QSet<QString> LibraryManager::importedHashes() const
{
    QSet<QString> hashes;
    for (const BookRecord &record : m_data.books) {
        BookDocument document;
        if (loadBookDocument(record, &document, nullptr))
            hashes.insert(document.sha256);
    }
    return hashes;
}

bool LibraryManager::importBooks(const QStringList &paths, ImportMode mode, bool allowDuplicate,
                                 QStringList *importedIds, QStringList *duplicates,
                                 QString *errorMessage)
{
    if (importedIds)
        importedIds->clear();
    if (duplicates)
        duplicates->clear();
    const QString library = libraryId();
    if (library.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库未打开。");
        return false;
    }
    QSet<QString> knownHashes = importedHashes();
    QStringList errors;
    for (const QString &path : paths) {
        const BatchResult result = importBook(path, mode, allowDuplicate, knownHashes);
        if (result.outcome == BatchOutcome::Succeeded) {
            if (importedIds)
                importedIds->append(result.bookId);
        } else if (result.outcome == BatchOutcome::Skipped) {
            if (duplicates)
                duplicates->append(result.target);
        } else {
            errors.append(QStringLiteral("%1：%2").arg(result.target, result.detail));
        }
        if (result.stop || library != libraryId())
            break;
    }
    if (errorMessage)
        *errorMessage = errors.join(QLatin1Char('\n'));
    return errors.isEmpty();
}

BatchResult LibraryManager::importBook(const QString &path, ImportMode mode, bool allowDuplicate,
                                       QSet<QString> &knownHashes, const LibraryIo &io)
{
    const QFileInfo file(path);
    BatchResult result;
    result.target = file.absoluteFilePath();
    if (!m_store->checkLibraryWrite(&result.detail)) {
        result.stop = true;
        return result;
    }
    const QString books = QDir(rootPath()).filePath(QStringLiteral("books"));
    const QFileInfo booksInfo(books);
    if (!booksInfo.isDir() || booksInfo.isSymLink() || !isPathInside(books, rootPath())) {
        result.stop = true;
        result.detail = QStringLiteral("书库的 books 目录不可用。");
        return result;
    }
    if (!file.isFile()) {
        result.detail = QStringLiteral("找不到可读取的 PDF 文件。");
        return result;
    }

    const qint64 size = file.size();
    const QDateTime modified = file.lastModified();
    const QString canonical = file.canonicalFilePath();
    if (mode == ImportMode::Reference && isManagedReferencePath(canonical)) {
        result.detail = QStringLiteral("映射模式要求 PDF 位于书库管理目录之外。");
        return result;
    }
    BookDocument document;
    document.id = newStableId();
    document.importedAt = utcNowIso();
    document.mode = mode;
    document.sizeBytes = size;
    QImage cover;
    io.run([&] {
        document.sha256 = hashSourceFile(canonical, io, &result.detail);
        if (document.sha256.isEmpty() || io.isCancelled())
            return;
        if (knownHashes.contains(document.sha256) && !allowDuplicate) {
            result.outcome = BatchOutcome::Skipped;
            result.detail = QStringLiteral("书库或本批已包含相同内容。");
            return;
        }
        QPdfDocument pdf;
        pdf.load(canonical);
        if (pdf.pageCount() <= 0) {
            result.detail = QStringLiteral("无法打开 PDF（%1）。").arg(pdfErrorText(pdf.error()));
            return;
        }
        document.title = pdf.metaData(QPdfDocument::MetaDataField::Title).toString().trimmed();
        if (document.title.isEmpty())
            document.title = file.completeBaseName().trimmed();
        if (document.title.isEmpty())
            document.title = QStringLiteral("未命名书籍");
        document.author = pdf.metaData(QPdfDocument::MetaDataField::Author).toString().trimmed();
        cover = renderCover(pdf);
    });
    if (io.isCancelled()) {
        result.outcome = BatchOutcome::Cancelled;
        result.detail = QStringLiteral("已取消导入。");
        return result;
    }
    if (result.outcome == BatchOutcome::Skipped || document.title.isEmpty())
        return result;
    const QFileInfo latest(path);
    if (latest.canonicalFilePath() != canonical || latest.size() != size || latest.lastModified() != modified) {
        result.detail = QStringLiteral("读取期间源 PDF 发生变化，请重试。");
        return result;
    }

    const QString directory = targetDirectory(document.title, document.id);
    const QString absoluteDirectory = QDir(rootPath()).filePath(directory);
    if (directory.isEmpty() || !QDir(rootPath()).mkdir(directory)) {
        result.stop = true;
        result.detail = QStringLiteral("无法创建新书目录：%1").arg(absoluteDirectory);
        return result;
    }
    const QDir target(absoluteDirectory);
    QStringList created;
    const auto cleanup = [&] {
        if (QFileInfo(absoluteDirectory).canonicalFilePath() == absoluteDirectory) {
            for (const QString &owned : std::as_const(created))
                QFile::remove(target.filePath(owned));
            if (QDir(rootPath()).rmdir(directory))
                return;
        }
        result.detail += QStringLiteral("。新书目录需要人工检查：%1").arg(absoluteDirectory);
        result.stop = true;
    };
    if (mode == ImportMode::Copy) {
        document.sourcePath = QStringLiteral("source.pdf");
        if (!copyVerifiedSource(canonical, target.filePath(document.sourcePath),
                                document.sha256, document.sizeBytes, &result.detail, io)) {
            if (io.isCancelled())
                result.outcome = BatchOutcome::Cancelled;
            result.stop = m_store->storageExhausted() || !m_store->checkLibraryWrite(nullptr);
            cleanup();
            return result;
        }
        created.append(document.sourcePath);
    } else {
        document.sourcePath = canonical;
    }
    if (!cover.isNull() && saveCover(target.filePath(QStringLiteral("cover.png")), cover, nullptr))
        created.append(QStringLiteral("cover.png"));
    if (!m_store->writeDocument(directory, document, &result.detail)) {
        result.stop = true;
        cleanup();
        return result;
    }
    created.append(QStringLiteral("document.json"));

    BookRecord record;
    record.id = document.id;
    record.directory = directory;
    LibraryData candidate = m_data;
    candidate.books.append(record);
    if (!commitLibrary(candidate, &result.detail)) {
        result.stop = true;
        cleanup();
        return result;
    }
    knownHashes.insert(document.sha256);
    result.bookId = document.id;
    result.outcome = BatchOutcome::Succeeded;
    result.detail.clear();
    emit libraryChanged();
    return result;
}

} // namespace pano

namespace pano {

bool LibraryManager::checkExchangeReady(QString *error) const
{
    if (!m_store->checkLibraryWrite(error))
        return false;
    for (const QString &name : {QStringLiteral(".pending-delete"), QStringLiteral(".pending-import")}) {
        const QString path = QDir(rootPath()).filePath(name);
        const QFileInfo info(path);
        if (info.isSymLink() || (info.exists() && (!info.isDir()
            || !QDir(path).entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty()))) {
            if (error)
                *error = QStringLiteral("有待检查的书库事务，请查看诊断：%1").arg(path);
            return false;
        }
    }
    return true;
}

namespace {

const QString PendingDirectory = QStringLiteral(".pending-import");
const QString ImportHistoryDirectory = QStringLiteral(".import-transaction-history");
const QString ReadingStateFile = QStringLiteral("state/reading.json");
const QString ReadingHistoryFile = QStringLiteral("state/history.json");

bool safeImportPath(const QFileInfo &info)
{
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    return !info.isSymLink()
        && info.canonicalFilePath().compare(info.absoluteFilePath(), pathCase) == 0;
}

bool stableBookId(const QString &id)
{
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

struct ImportRecord {
    QString path;
    QString directory;
    QByteArray fingerprint;
    ReadingState reading;
    QDateTime history;
};

bool readImportRecord(const QDir &root, const QString &id, ImportRecord *record, QString *error = nullptr)
{
    if (!stableBookId(id))
        return false;
    const QString path = root.filePath(PendingDirectory + QLatin1Char('/') + id + QStringLiteral(".json"));
    const QFileInfo info(path);
    constexpr qint64 limit = 64 * 1024;
    QFile file(path);
    if (!info.isFile() || !safeImportPath(info) || info.size() > limit || !file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > limit)
        return false;
    const QJsonObject json = QJsonDocument::fromJson(bytes).object();
    const QString directory = json.value(QStringLiteral("directory")).toString();
    if (!checkHeader(json, QStringLiteral("pano-book-import-operation"), error, path))
        return false;
    if (json.value(QStringLiteral("book_id")) != id || !PackageArchive::safeMember(directory)
        || !directory.startsWith(QStringLiteral("books/")) || directory.count(QLatin1Char('/')) != 1
        || !QDateTime::fromString(json.value(QStringLiteral("created_at")).toString(), Qt::ISODateWithMs).isValid())
        return false;

    LibraryData states;
    const auto stateObject = [&](const QString &field, const QString &format) {
        QJsonObject object = makeHeader(format);
        object.insert(QStringLiteral("books"), QJsonObject{{id, json.value(field)}});
        return object;
    };
    if (json.contains(QStringLiteral("reading"))
        && !LibraryStore::decodeReading(stateObject(QStringLiteral("reading"),
                              QStringLiteral("pano-reading-state")), &states, nullptr))
        return false;
    if (json.contains(QStringLiteral("history"))
        && !LibraryStore::decodeHistory(stateObject(QStringLiteral("history"),
                              QStringLiteral("pano-reading-history")), &states, nullptr))
        return false;
    *record = {path, directory, QCryptographicHash::hash(bytes, QCryptographicHash::Sha256),
               states.reading.value(id), states.history.value(id)};
    return true;
}

bool sameReading(const ReadingState &a, const ReadingState &b)
{
    return a.pageIndex == b.pageIndex && a.pagePoint == b.pagePoint && a.zoom == b.zoom
        && a.zoomMode == b.zoomMode && a.rotation == b.rotation && a.layoutMode == b.layoutMode
        && a.firstPageAlone == b.firstPageAlone && a.updatedAt == b.updatedAt;
}

} // namespace

QVector<PendingBookImport> LibraryManager::pendingBookImports() const
{
    QVector<PendingBookImport> result;
    if (!isOpen())
        return result;
    const QDir root(rootPath());
    const QFileInfo directory(root.filePath(PendingDirectory));
    if (directory.isSymLink() || (directory.exists() && (!directory.isDir() || !safeImportPath(directory)))) {
        result.append({{}, {}, tr("导入事务目录路径不安全。请保留原件并人工检查。"), {}, {}});
        return result;
    }
    const QStringList files = QDir(directory.absoluteFilePath())
        .entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
    QString writeError;
    m_store->checkLibraryWrite(&writeError);
    for (const QString &file : files) {
        PendingBookImport pending;
        pending.bookId = file.endsWith(QStringLiteral(".json")) ? file.chopped(5) : QString();
        ImportRecord record;
        BookDocument document;
        const auto *indexed = m_data.book(pending.bookId);
        QString error;
        if (!readImportRecord(root, pending.bookId, &record, &error)) {
            pending.detail = error.isEmpty()
                ? tr("事务记录或路径无效。请保留原件并人工检查：%1").arg(file) : error;
        } else if (indexed && indexed->directory == record.directory
                   && loadBookDocument(*indexed, &document, nullptr)
                   && document.id == pending.bookId) {
            pending.title = document.title;
            pending.bodyPublished = true;
            pending.recordFingerprint = record.fingerprint;
            if (writeError.isEmpty())
                pending.manifestFingerprint = document.fingerprint;
            pending.detail = writeError.isEmpty()
                ? tr("书籍主体已发布。待核对辅助数据：%1。")
                      .arg(record.reading.valid && record.history.isValid() ? tr("阅读位置、阅读历史")
                         : record.reading.valid ? tr("阅读位置") : record.history.isValid() ? tr("阅读历史") : tr("无"))
                : writeError;
        } else if (!indexed) {
            // The record is written before the directory is moved into books/
            // and the index is committed. Inspect the published directory to
            // decide whether publication can still be completed or the record
            // has to be archived as never published.
            const QFileInfo publishedDir(root.filePath(record.directory));
            if (publishedDir.exists() || publishedDir.isSymLink()) {
                BookRecord probe;
                probe.id = pending.bookId;
                probe.directory = record.directory;
                if (!publishedDir.isDir() || publishedDir.isSymLink() || !safeImportPath(publishedDir)) {
                    pending.detail = tr("已发布目录不安全，请保留索引、目录及事务记录并人工检查：%1").arg(file);
                } else if (!loadBookDocument(probe, &document, nullptr)) {
                    pending.detail = tr("书籍目录存在但无法核对，请保留索引、目录及事务记录并人工检查：%1").arg(file);
                } else {
                    pending.title = document.title;
                    pending.bodyPublished = true;
                    pending.recordFingerprint = record.fingerprint;
                    if (writeError.isEmpty())
                        pending.manifestFingerprint = document.fingerprint;
                    pending.detail = tr("书籍目录已发布但索引尚未登记。可核对并重试完成登记。");
                }
            } else {
                // Directory was never published. Nothing can be merged, but the
                // stale record can be archived so it stops blocking exchange.
                pending.recordFingerprint = record.fingerprint;
                pending.bodyPublished = false;
                pending.detail = tr("书籍主体尚未发布，可确认结束该待处理事项并归档原记录。");
            }
        } else {
            pending.detail = tr("索引中的书籍与事务记录不一致，请保留索引、目录及事务记录并人工检查：%1").arg(file);
        }
        result.append(pending);
    }
    return result;
}

bool LibraryManager::resolvePendingBookImport(const PendingBookImport &pending, bool discardAuxiliary, QString *error)
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };
    if (!pending.recoverable() || !m_store->checkLibraryWrite(error))
        return false;

    const QDir root(rootPath());
    ImportRecord record;
    if (!readImportRecord(root, pending.bookId, &record) || record.fingerprint != pending.recordFingerprint)
        return fail(tr("事务记录已变化，或无法安全读取。请重新检查。"));

    const QString archivedDirectory = root.filePath(ImportHistoryDirectory);
    const QFileInfo archiveInfo(archivedDirectory);
    if ((archiveInfo.exists() || archiveInfo.isSymLink())
        && (!archiveInfo.isDir() || !safeImportPath(archiveInfo)))
        return fail(tr("事务历史目录不安全，活动记录已保留。"));
    if (!root.mkpath(ImportHistoryDirectory) || !safeImportPath(QFileInfo(archivedDirectory)))
        return fail(tr("无法创建安全的事务历史目录，活动记录已保留。"));

    const QString &id = pending.bookId;
    if (!pending.bodyPublished) {
        if (!discardAuxiliary)
            return fail(tr("书籍主体尚未发布，无法恢复辅助数据。可确认结束待处理事项并归档原记录。"));
        const QString archived = QDir(archivedDirectory).filePath(
            QStringLiteral("%1-unpublished-%2.json").arg(id, newStableId()));
        if (QFileInfo(archived).isSymLink() || !QFile::rename(record.path, archived))
            return fail(tr("无法归档事务原件，活动记录已保留。"));
        emit bookChanged(id, BookChange::History);
        return true;
    }
    // The directory was already moved into books/ but the index commit was
    // interrupted. Completing the registration makes the record recoverable.
    if (!m_data.book(id)) {
        const QFileInfo publishedDir(root.filePath(record.directory));
        if (!safeImportPath(publishedDir))
            return fail(tr("书籍目录已变化，无法完成发布登记。请重新检查。"));
        BookRecord probe;
        probe.id = id;
        probe.directory = record.directory;
        BookDocument document;
        if (!loadBookDocument(probe, &document, nullptr)
            || document.fingerprint != pending.manifestFingerprint)
            return fail(tr("书籍清单已变化，无法完成发布登记。请重新检查。"));
        LibraryData candidate = m_data;
        candidate.books.append(probe);
        if (!commitLibrary(candidate, error))
            return false;
        emit libraryChanged();
    }
    const auto verify = [&] {
        const auto *indexed = m_data.book(pending.bookId);
        BookDocument document;
        ImportRecord latest;
        return m_store->checkLibraryWrite(error)
            && indexed && indexed->directory == record.directory
            && loadBookDocument(*indexed, &document, error) && document.id == pending.bookId
            && document.fingerprint == pending.manifestFingerprint
            && readImportRecord(root, pending.bookId, &latest) && latest.fingerprint == record.fingerprint;
    };
    if (!verify())
        return fail(tr("书库、书籍清单或事务记录发生变化。请保留原件并重新检查。"));

    if (!discardAuxiliary) {
        if ((record.reading.valid && !m_store->checkFileWrite(ReadingStateFile, error))
            || (record.history.isValid() && !m_store->checkFileWrite(ReadingHistoryFile, error)))
            return false;

        const ReadingState currentReading = m_data.reading.value(id);
        bool writeReading = record.reading.valid && !currentReading.valid;
        if (record.reading.valid && currentReading.valid && !sameReading(currentReading, record.reading)) {
            const auto currentTime = QDateTime::fromString(currentReading.updatedAt, Qt::ISODateWithMs);
            const auto pendingTime = QDateTime::fromString(record.reading.updatedAt, Qt::ISODateWithMs);
            if (!currentTime.isValid() || !pendingTime.isValid() || currentTime == pendingTime
                || currentTime.timeSpec() == Qt::LocalTime || pendingTime.timeSpec() == Qt::LocalTime)
                return fail(tr("现有阅读位置与待导入位置不同，无法判断先后。请保留记录或明确选择结束待处理事项。"));
            writeReading = currentTime < pendingTime;
        }
        const QDateTime currentHistory = m_data.history.value(id);
        const bool writeHistory = record.history.isValid()
            && (!currentHistory.isValid() || currentHistory < record.history);
        if (writeReading) {
            LibraryData candidate = m_data;
            candidate.reading.insert(id, record.reading);
            if (!verify())
                return fail(tr("书库、书籍清单或事务记录发生变化。活动记录已保留。"));
            if (!m_store->saveReadingState(candidate, error))
                return false;
            m_data.reading = std::move(candidate.reading);
        }
        if (writeHistory) {
            LibraryData candidate = m_data;
            candidate.history.insert(id, record.history);
            if (!verify())
                return fail(tr("书库、书籍清单或事务记录发生变化。活动记录已保留。"));
            if (!m_store->saveHistory(candidate, error))
                return false;
            m_data.history = std::move(candidate.history);
        }
    }
    if (!verify())
        return fail(tr("书库、书籍清单或事务记录发生变化。活动记录已保留。"));

    const QString archived = QDir(archivedDirectory).filePath(
        QStringLiteral("%1-%2-%3.json").arg(id,
            discardAuxiliary ? QStringLiteral("discarded") : QStringLiteral("resolved"), newStableId()));
    if (!safeImportPath(QFileInfo(archivedDirectory)) || QFileInfo(archived).isSymLink()
        || !QFile::rename(record.path, archived))
        return fail(tr("无法归档事务原件，活动记录已保留。"));
    emit bookChanged(id, BookChange::History);
    return true;
}

bool LibraryManager::publishBookPackage(const BookPackage &book, QString *notice, QString *error)
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };
    if (!checkExchangeReady(error))
        return false;
    const QFileInfo stage(book.directory);
    if (!book.staging || stage.absolutePath() != book.staging->path() || stage.isSymLink()
        || stage.canonicalFilePath() != stage.absoluteFilePath() || !isPathInside(stage.absolutePath(), rootPath())
        || QFileInfo(stage.absolutePath()).absolutePath() != rootPath())
        return fail(QStringLiteral("导入暂存目录不安全。"));
    QJsonObject raw;
    BookDocument verified;
    if (!LibraryStore::inspectDocument(QDir(book.directory).filePath(QStringLiteral("document.json")),
                                        &raw, &verified, error))
        return false;
    if (verified.id != book.document.id || hasBook(verified.id))
        return fail(QStringLiteral("书籍 ID 已存在或导入预检已失效。"));

    const QString directory = targetDirectory(verified.title, verified.id);
    const QString target = QDir(rootPath()).filePath(directory);
    if (directory.isEmpty())
        return fail(QStringLiteral("无法生成安全且可移植的书籍目录。"));
    const QString books = QDir(rootPath()).filePath(QStringLiteral("books"));
    if (QFileInfo(books).canonicalFilePath() != books || QFileInfo(books).isSymLink())
        return fail(QStringLiteral("目标书籍目录不安全。"));

    const QDir root(rootPath());
    if (!root.mkpath(QStringLiteral(".pending-import")))
        return fail(QStringLiteral("无法创建导入事务记录目录。"));
    const QString marker = root.filePath(QStringLiteral(".pending-import/%1.json").arg(verified.id));
    QJsonObject recorded = makeHeader(QStringLiteral("pano-book-import-operation"));
    recorded.insert(QStringLiteral("book_id"), verified.id);
    recorded.insert(QStringLiteral("directory"), directory);
    recorded.insert(QStringLiteral("created_at"), utcNowIso());
    if (book.reading.valid) {
        recorded.insert(QStringLiteral("reading"), QJsonObject{
            {QStringLiteral("page_index"), book.reading.pageIndex},
            {QStringLiteral("page_point"), QJsonArray{book.reading.pagePoint.x(), book.reading.pagePoint.y()}},
            {QStringLiteral("zoom"), book.reading.zoom}, {QStringLiteral("zoom_mode"), zoomModeToString(book.reading.zoomMode)},
            {QStringLiteral("rotation"), book.reading.rotation}, {QStringLiteral("layout_mode"), book.reading.layoutMode},
            {QStringLiteral("first_page_alone"), book.reading.firstPageAlone},
            {QStringLiteral("updated_at"), book.reading.updatedAt}});
    }
    if (book.history.isValid())
        recorded.insert(QStringLiteral("history"), utcIso(book.history));
    if (QFileInfo::exists(marker) || QFileInfo(marker).isSymLink()
        || !writeJsonObjectAtomic(marker, recorded, error))
        return false;

    if (QFileInfo::exists(target) || QFileInfo(target).isSymLink() || !QDir().rename(book.directory, target)) {
        QFile::remove(marker);
        return fail(QStringLiteral("无法无覆盖发布书籍目录：%1").arg(target));
    }
    LibraryData candidate = m_data;
    BookRecord record;
    record.id = verified.id;
    record.directory = directory;
    candidate.books.append(record);
    if (!commitLibrary(candidate, error)) {
        if (QDir().rename(target, book.directory)) {
            QFile::remove(marker);
        } else if (error) {
            *error += QStringLiteral("。未能撤回新目录，请保留事务记录并检查：%1").arg(target);
        }
        return false;
    }

    QStringList issues;
    QString auxError;
    if (book.reading.valid) {
        candidate = m_data;
        candidate.reading.insert(record.id, book.reading);
        if (m_store->saveReadingState(candidate, &auxError))
            m_data.reading = std::move(candidate.reading);
        else
            issues.append(auxError);
    }
    if (book.history.isValid()) {
        candidate = m_data;
        candidate.history.insert(record.id, book.history);
        if (m_store->saveHistory(candidate, &auxError))
            m_data.history = std::move(candidate.history);
        else
            issues.append(auxError);
    }
    if (issues.isEmpty() && !QFile::remove(marker))
        issues.append(QStringLiteral("未能清理导入记录"));
    if (!issues.isEmpty() && notice)
        *notice = QStringLiteral("书籍已导入，部分辅助状态待恢复。事务记录：%1。%2")
            .arg(marker, issues.join(QStringLiteral("；")));
    emit libraryChanged();
    return true;
}

} // namespace pano
