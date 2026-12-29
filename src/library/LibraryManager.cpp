#include "library/LibraryManager.h"

#include "common/DataCompatibility.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPdfDocument>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

#include <algorithm>

#include "pdf/PdfDocument.h"
#include "common/JsonUtils.h"
#include "exchange/PackageArchive.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

QString sanitizedDirectoryName(const QString &title)
{
    QString name = title.simplified().normalized(QString::NormalizationForm_C).left(80);
    if (!name.isEmpty() && name.back().isHighSurrogate())
        name.chop(1);
    static const QRegularExpression invalid(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f\\x7f-\\x9f]"));
    name.replace(invalid, QStringLiteral("-"));
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    return name;
}

bool validShelfName(const QString &name)
{
    const QString trimmed = name.trimmed();
    return !trimmed.isEmpty() && trimmed.size() <= 80 && !trimmed.contains(QLatin1Char('/'));
}

// A quarantine or book directory must stay under its expected parent, even
// when an intermediate path is a link or the final directory is absent.
bool validDirectoryPath(const QString &path)
{
    const QFileInfo info(path);
    const QString parent = info.absolutePath();
    const QString canonicalParent = QFileInfo(parent).canonicalFilePath();
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    return !info.isSymLink() && canonicalParent.compare(parent, pathCase) == 0
           && (!info.exists() || (info.isDir()
                                  && info.canonicalFilePath().compare(info.absoluteFilePath(), pathCase) == 0));
}

QString managedBookPath(const QString &root, const QString &relative)
{
    const QString normalized = QDir::cleanPath(relative);
    if (!isSafeLibraryRelativePath(relative) || normalized != relative
        || !normalized.startsWith(QStringLiteral("books/")))
        return {};
    const QString path = QDir(root).filePath(normalized);
    return validDirectoryPath(path) ? path : QString();
}

} // namespace

bool LibraryManager::saveCover(const QString &targetPath, const QImage &image, QString *errorMessage)
{
    const QFileInfo target(targetPath);
    QSaveFile file(targetPath);
    file.setDirectWriteFallback(false);
    if (!image.isNull() && !target.isSymLink() && (!target.exists() || target.isFile())
        && file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit())
        return true;
    if (errorMessage)
        *errorMessage = QStringLiteral("封面保存失败：%1").arg(targetPath);
    return false;
}

LibraryManager::LibraryManager(QObject *parent)
    : QObject(parent)
{
    m_store = new LibraryStore(this);
}

LibraryManager::~LibraryManager() = default;

bool LibraryManager::createLibrary(const QString &rootPath, QString *errorMessage)
{
    LibraryData data;
    if (!m_store->create(rootPath, &data, errorMessage))
        return false;
    m_verification.clear();
    m_data = data;
    m_recoveryDiagnostics.clear();
    ++m_generation;
    emit libraryChanged();
    emit libraryOpened();
    return true;
}

bool LibraryManager::openLibrary(const QString &rootPath, QString *errorMessage, const QString &expectedId)
{
    LibraryData data;
    if (!m_store->open(rootPath, &data, errorMessage, expectedId))
        return false;
    m_verification.clear();
    m_data = data;
    m_recoveryDiagnostics.clear();
    recoverPendingDeletes();
    ++m_generation;
    emit libraryChanged();
    emit libraryOpened();
    return true;
}

void LibraryManager::closeLibrary()
{
    m_store->close();
    m_verification.clear();
    m_data = LibraryData();
    m_recoveryDiagnostics.clear();
    ++m_generation;
    emit libraryChanged();
    emit libraryClosed();
}

bool LibraryManager::isOpen() const
{
    return m_store->isOpen();
}

QString LibraryManager::rootPath() const
{
    return m_store->rootPath();
}

QString LibraryManager::libraryId() const
{
    return m_data.id;
}

QStringList LibraryManager::diagnostics(bool includeBookDocuments) const
{
    QStringList messages = m_store->diagnostics() + m_recoveryDiagnostics;
    if (!includeBookDocuments)
        return messages;
    const QDir root(rootPath());
    const auto pending = QDir(root.filePath(QStringLiteral(".pending-import")))
        .entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QString &record : pending)
        messages.append(tr("书籍导入有待检查的事务记录：.pending-import/%1").arg(record));
    const auto stages = root.entryList({QStringLiteral(".pano-import-*")},
                                        QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QString &stage : stages)
        messages.append(tr("导入暂存目录待检查：%1").arg(stage));
    for (const BookRecord &record : m_data.books) {
        BookDocument document;
        QString error;
        if (!loadBookDocument(record, &document, &error)) {
            messages.append(error);
        } else {
            for (const auto &issue : std::as_const(document.issues))
                messages.append(QStringLiteral("%1 · %2").arg(issue.path, issue.message));
        }
        const QString path = managedBookPath(rootPath(), record.directory);
        if (path.isEmpty())
            continue;
        const QStringList backups = QDir(path).entryList({QStringLiteral("document.json.schema1-*.bak")},
                                                         QDir::Files | QDir::NoSymLinks);
        if (!backups.isEmpty())
            messages.append(tr("%1 · 原始清单备份：%2").arg(record.directory, backups.join(QStringLiteral("、"))));
    }
    return messages;
}

QVector<BookInfo> LibraryManager::books(bool includeDeleted, bool includeReadingCounts) const
{
    QVector<BookInfo> result;
    result.reserve(m_data.books.size());
    for (const BookRecord &record : m_data.books) {
        if (includeDeleted || record.deletedAt.isEmpty())
            result.append(readBookInfo(record, includeReadingCounts));
    }
    return result;
}

BookInfo LibraryManager::bookInfo(const QString &bookId, bool includeReadingCounts) const
{
    const BookRecord *record = m_data.book(bookId);
    return record ? readBookInfo(*record, includeReadingCounts) : BookInfo();
}

bool LibraryManager::loadBookDocument(const BookRecord &record, BookDocument *document,
                                      QString *error) const
{
    if (!m_store->readDocument(record.directory, document, error))
        return false;
    if (document->id == record.id)
        return true;
    if (error)
        *error = QStringLiteral("清单的书籍 ID 与书库索引不一致：%1").arg(record.directory);
    return false;
}

BookInfo LibraryManager::readBookInfo(const BookRecord &record, bool includeReadingCounts) const
{
    BookInfo info;
    info.id = record.id;
    info.directory = record.directory;
    info.favorite = record.favorite;
    info.deleted = !record.deletedAt.isEmpty();
    info.deletedAt = record.deletedAt;

    BookDocument document;
    QString error;
    const QString bookDirectory = m_store->absoluteBookDirectory(record.directory);
    if (!loadBookDocument(record, &document, &error)) {
        info.title = record.directory.section(QLatin1Char('/'), -1);
        info.sourceError = error;
        info.issues.append({QStringLiteral("document.core_invalid"), DataSeverity::Blocking,
            libraryId(), record.id, QDir(bookDirectory).filePath(QStringLiteral("document.json")),
            error, {DataOperation::ReadSource, DataOperation::EditMetadata, DataOperation::Relocate,
                    DataOperation::ExportFull, DataOperation::ExportLight}});
        return info;
    }
    static_cast<BookMetadata &>(info) = document;
    info.issues = document.issues;
    for (DataIssue &issue : info.issues)
        issue.libraryId = libraryId();
    info.documentValid = true;
    info.fingerprint = document.fingerprint;
    info.importedAt = document.importedAt;
    info.mode = document.mode;
    info.sourcePath = document.sourcePath;
    info.sourcePathHint = document.sourcePathHint;
    info.sourceUnbound = document.mode == ImportMode::Reference && document.sourcePath.isEmpty();
    info.sha256 = document.sha256;
    info.sizeBytes = document.sizeBytes;
    const QString cover = QDir(bookDirectory).filePath(QStringLiteral("cover.png"));
    if (QFileInfo(cover).isFile() && !QFileInfo(cover).isSymLink())
        info.coverPath = cover;

    refreshSourceStatus(&info);

    if (!info.sourceAvailable)
        info.issues.append({QStringLiteral("document.source_unavailable"), DataSeverity::Warning,
            libraryId(), record.id, info.resolvedSourcePath, info.sourceError,
            {DataOperation::ReadSource, DataOperation::ExportFull}});

    if (!includeReadingCounts)
        return info;

    QJsonArray annotations;
    QJsonArray notes;
    QJsonArray noteTree;
    QString readingError;
    if (m_store->readReadingData(record.directory, record.id, &annotations, &notes, &noteTree,
                                  &readingError)) {
        info.annotationCount = annotations.size();
        info.noteCount = notes.size();
    } else {
        info.readingDataError = readingError.isEmpty()
            ? QStringLiteral("标注与笔记数据无法读取。") : readingError;
    }
    return info;
}

bool LibraryManager::hasBook(const QString &bookId) const
{
    return m_data.bookIndex(bookId) >= 0;
}

QString LibraryManager::findBookBySha256(const QString &sha256) const
{
    const QString normalized = sha256.trimmed().toLower();
    if (normalized.isEmpty())
        return QString();
    for (const BookRecord &record : m_data.books) {
        BookDocument document;
        if (!loadBookDocument(record, &document, nullptr))
            continue;
        if (document.sha256.compare(normalized, Qt::CaseInsensitive) == 0)
            return record.id;
    }
    return QString();
}

QString LibraryManager::sha256ForFile(const QString &path, QString *errorMessage) const
{
    QByteArray digest;
    if (!sha256File(path, &digest, errorMessage))
        return QString();
    return QString::fromLatin1(digest.toHex());
}

bool LibraryManager::updateMetadata(const QString &bookId, const BookMetadata &metadata,
                                    const QByteArray &expectedFingerprint,
                                    QString *errorMessage)
{
    const BookRecord *record = m_data.book(bookId);
    if (!record || !record->deletedAt.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在或已在回收站。");
        return false;
    }
    BookDocument document;
    if (!loadBookDocument(*record, &document, errorMessage))
        return false;
    if (!expectedFingerprint.isEmpty() && document.fingerprint != expectedFingerprint) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍清单已变化，请重新打开编辑对话框。");
        return false;
    }
    if (metadata.title.trimmed().isEmpty() || metadata.title.contains(QChar::Null)
        || metadata.author.contains(QChar::Null) || metadata.remark.contains(QChar::Null)
        || (metadata.publicationYear && (*metadata.publicationYear < 1000 || *metadata.publicationYear > 9999))
        || readingStatusKey(metadata.readingStatus).isEmpty()
        || std::any_of(metadata.tags.cbegin(), metadata.tags.cend(),
                       [](const QString &tag) { return tag.contains(QChar::Null); })) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书名、年份、标签或阅读状态无效。");
        return false;
    }
    BookMetadata normalized = metadata;
    normalized.title = metadata.title.trimmed();
    normalized.author = metadata.author.trimmed();
    normalized.tags = normalizedBookTags(metadata.tags);
    if (static_cast<const BookMetadata &>(document) == normalized)
        return true;
    static_cast<BookMetadata &>(document) = normalized;
    if (!m_store->writeDocument(record->directory, document, errorMessage))
        return false;
    emit bookChanged(bookId, BookChange::Metadata);
    return true;
}

bool LibraryManager::extractPdfMetadata(const QString &bookId, BookMetadata *candidates,
                                       QString *errorMessage, const LibraryIo &io)
{
    const BookInfo book = bookInfo(bookId, false);
    if (!book.sourceAvailable) {
        if (errorMessage)
            *errorMessage = book.sourceError.isEmpty() ? QStringLiteral("源 PDF 不可用。") : book.sourceError;
        return false;
    }
    bool success = false;
    io.run([&] {
        PdfDocument pdf;
        if (io.isCancelled() || !pdf.load(book.pdfPath, errorMessage, book.sha256))
            return;
        candidates->title = pdf.pdf()->metaData(QPdfDocument::MetaDataField::Title).toString().trimmed();
        candidates->author = pdf.pdf()->metaData(QPdfDocument::MetaDataField::Author).toString().trimmed();
        success = true;
    });
    return success && !io.isCancelled();
}

bool LibraryManager::changeCover(const QString &bookId, const QString &imagePath,
                                 QString *errorMessage, const LibraryIo &io)
{
    const BookRecord *record = m_data.book(bookId);
    if (!record || !record->deletedAt.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在或已在回收站。");
        return false;
    }
    if (!m_store->checkLibraryWrite(errorMessage))
        return false;
    BookDocument document;
    if (!loadBookDocument(*record, &document, errorMessage))
        return false;
    const QString directory = managedBookPath(rootPath(), record->directory);
    if (directory.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍目录不安全。");
        return false;
    }

    QImage cover;
    if (imagePath.isEmpty()) {
        const QString source = absoluteSourcePath(*record, document, errorMessage);
        if (source.isEmpty())
            return false;
        io.run([&] {
            PdfDocument pdf;
            if (!io.isCancelled() && pdf.load(source, errorMessage, document.sha256))
                cover = renderCover(*pdf.pdf());
        });
    } else {
        io.run([&] {
            const QFileInfo file(imagePath);
            QImageReader reader(imagePath);
            reader.setAutoTransform(true);
            const QSize size = reader.size();
            if (!file.isFile() || file.size() > 32 * 1024 * 1024 || !size.isValid()
                || qint64(size.width()) * size.height() > 24000000) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("请选择可解码且不超过 32 MiB、2400 万像素的图片。");
                return;
            }
            const QImage decoded = reader.read();
            if (decoded.isNull() || qint64(decoded.width()) * decoded.height() > 24000000) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("无法安全解码封面图片：%1").arg(reader.errorString());
                return;
            }
            cover = decoded.width() > 1200 || decoded.height() > 1600
                ? decoded.scaled(1200, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation) : decoded;
        });
    }

    if (io.isCancelled())
        return false;
    if (cover.isNull()) {
        if (errorMessage && errorMessage->isEmpty())
            *errorMessage = QStringLiteral("无法生成封面图像。");
        return false;
    }
    if (!m_store->checkLibraryWrite(errorMessage))
        return false;
    BookDocument latest;
    if (!loadBookDocument(*record, &latest, errorMessage))
        return false;
    if (latest.fingerprint != document.fingerprint || managedBookPath(rootPath(), record->directory) != directory) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍清单或目录已变化，请重新操作。");
        return false;
    }
    if (!saveCover(QDir(directory).filePath(QStringLiteral("cover.png")), cover, errorMessage))
        return false;
    emit bookChanged(bookId, BookChange::Cover);
    return true;
}

bool LibraryManager::setFavorite(const QString &bookId, bool favorite, QString *errorMessage)
{
    LibraryData candidate = m_data;
    BookRecord *record = candidate.book(bookId);
    if (!record) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    if (record->favorite == favorite)
        return true;
    record->favorite = favorite;
    if (!commitLibrary(candidate, errorMessage))
        return false;
    emit bookChanged(bookId, BookChange::Organization);
    return true;
}

bool LibraryManager::moveToTrash(const QString &bookId, QString *errorMessage)
{
    LibraryData candidate = m_data;
    BookRecord *record = candidate.book(bookId);
    if (!record) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    if (!record->deletedAt.isEmpty())
        return true;
    record->deletedAt = utcNowIso();
    if (!commitLibrary(candidate, errorMessage))
        return false;
    emit bookChanged(bookId, BookChange::Organization);
    return true;
}

bool LibraryManager::restoreBook(const QString &bookId, QString *errorMessage)
{
    LibraryData candidate = m_data;
    BookRecord *record = candidate.book(bookId);
    if (!record) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    record->deletedAt.clear();
    if (!commitLibrary(candidate, errorMessage))
        return false;
    emit bookChanged(bookId, BookChange::Organization);
    return true;
}

bool LibraryManager::deletePermanently(const QString &bookId, QString *errorMessage)
{
    const int index = m_data.bookIndex(bookId);
    if (index < 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    const BookRecord record = m_data.books.at(index);
    if (record.deletedAt.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("只能永久删除回收站中的书籍。请先将书籍移入回收站。");
        return false;
    }

    for (const QString &path : {QStringLiteral("shelves/shelves.json"),
                                QStringLiteral("state/reading.json"), QStringLiteral("state/history.json")}) {
        if (!m_store->checkFileWrite(path, errorMessage))
            return false;
    }

    const QString directory = managedBookPath(rootPath(), record.directory);
    if (directory.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("拒绝删除书库受控目录之外的路径。");
        return false;
    }
    const bool hasDirectory = QFileInfo(directory).isDir();
    if (hasDirectory) {
        // The target's own manifest may be the corrupted one the user needs to
        // clear.  Deletion is explicit and only touches this book's managed
        // directory; every other book's binding is still verified below.
        BookDocument document;
        loadBookDocument(record, &document, nullptr);
        // Old libraries may contain references to PDFs managed by another
        // book. Moving that directory into quarantine would break the binding.
        for (const BookRecord &other : m_data.books) {
            BookDocument binding;
            if (!loadBookDocument(other, &binding, nullptr)) {
                // An unreadable manifest may still be a reference into this directory.
                // Fail closed instead of deleting a PDF another book may depend on.
                if (errorMessage)
                    *errorMessage = QStringLiteral("无法验证另一本书籍的源文件绑定，已停止永久删除：%1。"
                                                   "请先在“数据检查”中处理该书籍清单后再重试。")
                                        .arg(other.directory);
                return false;
            }
            if (binding.mode != ImportMode::Reference)
                continue;
            const QString override = m_store->sourceOverride(other.id);
            if (isPathInside(binding.sourcePath, directory)
                || (!override.isEmpty() && isPathInside(override, directory))) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("书籍目录中的 PDF 仍被映射引用，请先解除引用。");
                return false;
            }
        }
    }
    QString quarantinePath;
    QString markerPath;
    QJsonObject marker;
    if (hasDirectory) {
        const QString pendingRoot = QDir(rootPath()).filePath(QStringLiteral(".pending-delete"));
        if (!validDirectoryPath(pendingRoot)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("书库的永久删除隔离目录不可用。");
            return false;
        }
        if (!ensureDirectory(pendingRoot, errorMessage))
            return false;

        const QString operationId = newStableId();
        quarantinePath = QDir(pendingRoot).filePath(operationId);
        markerPath = QDir(pendingRoot).filePath(operationId + QStringLiteral(".operation.json"));
        writeHeader(marker, QStringLiteral("pano-delete-operation"));
        marker.insert(QStringLiteral("operation_id"), operationId);
        marker.insert(QStringLiteral("book_id"), bookId);
        marker.insert(QStringLiteral("directory"), record.directory);
        marker.insert(QStringLiteral("quarantine"), quarantinePath);
        marker.insert(QStringLiteral("stage"), QStringLiteral("prepared"));
        marker.insert(QStringLiteral("created_at"), utcNowIso());
        if (!writeJsonObjectAtomic(markerPath, marker, errorMessage))
            return false;
        if (!QDir().rename(directory, quarantinePath)) {
            QFile::remove(markerPath);
            if (errorMessage) {
                *errorMessage = QStringLiteral("无法将书籍目录移入隔离区，已取消删除：%1")
                                    .arg(directory);
            }
            return false;
        }
    }

    LibraryData candidate = m_data;
    candidate.books.removeAt(index);
    for (ShelfRecord &shelf : candidate.shelves)
        shelf.bookIds.removeAll(bookId);
    candidate.reading.remove(bookId);
    candidate.history.remove(bookId);

    QString writeError;
    const bool indexWritten = m_store->saveLibrary(candidate, &writeError);
    const bool shelvesWritten = indexWritten && m_store->saveShelves(candidate, &writeError);
    const bool readingWritten = shelvesWritten && m_store->saveReadingState(candidate, &writeError);
    if (!readingWritten || !m_store->saveHistory(candidate, &writeError)) {
        QStringList recoveryErrors;
        auto rollback = [&](bool written, auto save) {
            QString error;
            if (written && !(m_store->*save)(m_data, &error))
                recoveryErrors.append(error);
        };
        rollback(readingWritten, &LibraryStore::saveReadingState);
        rollback(shelvesWritten, &LibraryStore::saveShelves);
        rollback(indexWritten, &LibraryStore::saveLibrary);

        QString recoveryError;
        if (!quarantinePath.isEmpty()) {
            if (!restoreQuarantinedBook(quarantinePath, directory, &recoveryError))
                recoveryErrors.append(recoveryError);
            if (recoveryErrors.isEmpty())
                QFile::remove(markerPath);
        }
        if (errorMessage) {
            *errorMessage = QStringLiteral("永久删除失败：%1").arg(writeError);
            if (!recoveryErrors.isEmpty())
                *errorMessage += QStringLiteral("；部分恢复失败：%1").arg(recoveryErrors.join(QStringLiteral("；")));
        }
        return false;
    }

    m_data = std::move(candidate);

    // A committed deletion also ends any pending import record for this book.
    // Archived rather than left in .pending-import, where an index-less book
    // could never be recovered and would block every future exchange.
    const QString pendingImport = QDir(rootPath()).filePath(
        QStringLiteral(".pending-import/%1.json").arg(bookId));
    const QFileInfo pendingImportInfo(pendingImport);
    if (pendingImportInfo.exists() || pendingImportInfo.isSymLink()) {
        bool archived = false;
        const QString historyDirectory = QDir(rootPath()).filePath(QStringLiteral(".import-transaction-history"));
        const QFileInfo historyInfo(historyDirectory);
        if (!pendingImportInfo.isSymLink() && pendingImportInfo.isFile()
            && (!historyInfo.exists() || (historyInfo.isDir() && !historyInfo.isSymLink()))
            && ensureDirectory(historyDirectory, nullptr)) {
            const QString target = QDir(historyDirectory).filePath(
                QStringLiteral("%1-deleted-%2.json").arg(bookId, newStableId()));
            archived = !QFileInfo(target).isSymLink() && QFile::rename(pendingImport, target);
        }
        if (!archived && (QFileInfo::exists(pendingImport) || pendingImportInfo.isSymLink())) {
            if (pendingImportInfo.isSymLink() || !QFile::remove(pendingImport))
                reportRecoveryIssue(QStringLiteral("永久删除已提交，但待处理的导入记录未能归档或清理：%1")
                                        .arg(pendingImport));
        }
    }

    if (!markerPath.isEmpty()) {
        marker.insert(QStringLiteral("stage"), QStringLiteral("committed"));
        QString markerError;
        if (!writeJsonObjectAtomic(markerPath, marker, &markerError)) {
            reportRecoveryIssue(QStringLiteral("删除已提交，但提交标记写入失败，隔离内容已保留：%1")
                                    .arg(markerError));
        } else if (!validDirectoryPath(quarantinePath) || !QDir(quarantinePath).removeRecursively()) {
            reportRecoveryIssue(QStringLiteral("删除已提交，但隔离目录清理失败：%1").arg(quarantinePath));
        } else if (!QFile::remove(markerPath)) {
            reportRecoveryIssue(QStringLiteral("无法清理永久删除标记：%1").arg(markerPath));
        }
    }

    emit libraryChanged();
    return true;
}

bool LibraryManager::restoreQuarantinedBook(const QString &quarantinePath,
                                            const QString &originalPath,
                                            QString *errorMessage)
{
    if (!validDirectoryPath(quarantinePath) || !QFileInfo(quarantinePath).isDir()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("隔离目录不可用：%1").arg(quarantinePath);
        return false;
    }
    if (!validDirectoryPath(originalPath) || QFileInfo::exists(originalPath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("原书籍目录不可用于恢复：%1").arg(originalPath);
        return false;
    }
    if (!QDir().rename(quarantinePath, originalPath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("无法恢复书籍目录：%1").arg(originalPath);
        return false;
    }
    return true;
}

void LibraryManager::reportRecoveryIssue(const QString &message)
{
    m_recoveryDiagnostics.append(message);
    emit errorOccurred(message);
}

void LibraryManager::recoverPendingDeletes()
{
    const QString pendingRoot = QDir(rootPath()).filePath(QStringLiteral(".pending-delete"));
    if (!validDirectoryPath(pendingRoot)) {
        reportRecoveryIssue(QStringLiteral("永久删除隔离目录不可用，已跳过恢复：%1").arg(pendingRoot));
        return;
    }

    const QDir root(pendingRoot);
    // QSaveFile creates its temporary sibling next to the marker.  A crash
    // while writing a marker leaves a file that is neither a marker nor an
    // operation directory; such owned temporaries must not block exchange
    // silently (and are invisible to the marker scan below).
    const auto cleanOwnedTemporaries = [this](const QString &directoryPath, bool importDirectory) {
        const QDir directory(directoryPath);
        const QFileInfoList entries = directory.entryInfoList(
            QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
        for (const QFileInfo &entry : entries) {
            const QString name = entry.fileName();
            if (entry.isSymLink())
                continue;
            const bool isMarker = importDirectory
                ? (name.endsWith(QStringLiteral(".json")) && !name.contains(QStringLiteral(".json.")))
                : name.endsWith(QStringLiteral(".operation.json"));
            if (isMarker)
                continue;
            if (name.contains(QStringLiteral(".json.")) || name.startsWith(QLatin1Char('.'))) {
                if (!QFile::remove(entry.absoluteFilePath()))
                    reportRecoveryIssue(QStringLiteral("无法清理事务临时文件：%1").arg(entry.absoluteFilePath()));
            }
        }
    };
    cleanOwnedTemporaries(pendingRoot, false);
    const QString importPendingRoot = QDir(rootPath()).filePath(QStringLiteral(".pending-import"));
    if (QFileInfo(importPendingRoot).isDir() && !QFileInfo(importPendingRoot).isSymLink())
        cleanOwnedTemporaries(importPendingRoot, true);
    const QString suffix = QStringLiteral(".operation.json");
    const QFileInfoList markers = root.entryInfoList({QStringLiteral("*") + suffix},
                                                     QDir::Files, QDir::Name);
    for (const QFileInfo &markerFile : markers) {
        const QString markerPath = markerFile.absoluteFilePath();
        QJsonObject marker;
        QString error;
        if (markerFile.isSymLink() || !readJsonObject(markerPath, &marker, &error)) {
            reportRecoveryIssue(QStringLiteral("无法读取永久删除标记：%1").arg(markerPath));
            continue;
        }
        const QString operationId = marker.value(QStringLiteral("operation_id")).toString();
        const QString stage = marker.value(QStringLiteral("stage")).toString();
        const QString bookId = marker.value(QStringLiteral("book_id")).toString();
        const QString relative = marker.value(QStringLiteral("directory")).toString();
        const QUuid uuid(operationId);
        const QString original = managedBookPath(rootPath(), relative);
        if (!checkHeader(marker, QStringLiteral("pano-delete-operation"), &error, markerPath)) {
            reportRecoveryIssue(error);
            continue;
        }
        if (uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != operationId
            || markerFile.fileName() != operationId + suffix
            || bookId.isEmpty() || original.isEmpty()
            || (stage != QStringLiteral("committed") && stage != QStringLiteral("prepared"))) {
            reportRecoveryIssue(QStringLiteral("永久删除标记无效，已保留供检查：%1").arg(markerPath));
            continue;
        }

        // Derive the quarantine from the current library and operation ID.
        // The recorded path may refer to a different library location.
        const QString quarantine = root.filePath(operationId);
        if (!validDirectoryPath(quarantine)) {
            reportRecoveryIssue(QStringLiteral("永久删除隔离目录不可用，已保留标记：%1").arg(markerPath));
            continue;
        }
        const BookRecord *record = m_data.book(bookId);
        if (stage == QStringLiteral("committed")) {
            if (record) {
                reportRecoveryIssue(QStringLiteral("永久删除标记与当前索引冲突，已保留：%1").arg(markerPath));
                continue;
            }
            if (QFileInfo::exists(quarantine) && !QDir(quarantine).removeRecursively()) {
                reportRecoveryIssue(QStringLiteral("无法清理永久删除隔离目录：%1").arg(quarantine));
                continue;
            }
        } else if (!record) {
            // Crash after the index and sidecar writes but before the marker
            // was switched to "committed": the deletion is already committed.
            // Finish it instead of keeping an unrecoverable prepared marker.
            if (!QFileInfo::exists(quarantine) && !QFileInfo(quarantine).isSymLink()) {
                if (!QFile::remove(markerPath))
                    reportRecoveryIssue(QStringLiteral("无法清理已完成的永久删除标记：%1").arg(markerPath));
                continue;
            }
            BookDocument document;
            const QString relativeQuarantine = QStringLiteral(".pending-delete/") + operationId;
            if (!validDirectoryPath(quarantine) || !QFileInfo(quarantine).isDir()
                || !m_store->readDocument(relativeQuarantine, &document, nullptr)
                || document.id != bookId) {
                reportRecoveryIssue(QStringLiteral("永久删除隔离书籍无法核对，已保留：%1").arg(markerPath));
                continue;
            }
            LibraryData cleaned = m_data;
            bool shelvesChanged = false;
            for (ShelfRecord &shelf : cleaned.shelves) {
                const int before = int(shelf.bookIds.size());
                shelf.bookIds.removeAll(bookId);
                shelvesChanged = shelvesChanged || before != int(shelf.bookIds.size());
            }
            const bool readingChanged = cleaned.reading.remove(bookId) > 0;
            const bool historyChanged = cleaned.history.remove(bookId) > 0;
            bool sidecarsOk = true;
            if (shelvesChanged) {
                if (m_store->saveShelves(cleaned, &error))
                    m_data.shelves = cleaned.shelves;
                else
                    sidecarsOk = false;
            }
            if (sidecarsOk && readingChanged) {
                if (m_store->saveReadingState(cleaned, &error))
                    m_data.reading = cleaned.reading;
                else
                    sidecarsOk = false;
            }
            if (sidecarsOk && historyChanged) {
                if (m_store->saveHistory(cleaned, &error))
                    m_data.history = cleaned.history;
                else
                    sidecarsOk = false;
            }
            if (!sidecarsOk) {
                reportRecoveryIssue(QStringLiteral("已提交的永久删除仍残留辅助引用，无法完成恢复，已保留标记：%1（%2）")
                                        .arg(markerPath, error));
                continue;
            }
            if (!validDirectoryPath(quarantine) || !QDir(quarantine).removeRecursively()) {
                reportRecoveryIssue(QStringLiteral("无法清理已提交的永久删除隔离目录：%1").arg(quarantine));
                continue;
            }
            if (!QFile::remove(markerPath))
                reportRecoveryIssue(QStringLiteral("无法清理永久删除标记：%1").arg(markerPath));
            continue;
        } else if (record->directory != relative || record->deletedAt.isEmpty()) {
            reportRecoveryIssue(QStringLiteral("未提交的永久删除与当前索引不一致，已保留：%1").arg(markerPath));
            continue;
        } else if (!QFileInfo::exists(quarantine) && !QFileInfo(quarantine).isSymLink()) {
            // Crash between marker creation and the directory rename: the book
            // is still in place and was never moved, so the marker is stale.
            BookDocument document;
            if (loadBookDocument(*record, &document, nullptr) && QFileInfo(original).isDir()) {
                if (!QFile::remove(markerPath))
                    reportRecoveryIssue(QStringLiteral("无法清理已取消的永久删除标记：%1").arg(markerPath));
                continue;
            }
            reportRecoveryIssue(QStringLiteral("未提交的永久删除与当前索引不一致，已保留：%1").arg(markerPath));
            continue;
        } else {
            BookDocument document;
            const QString relativeQuarantine = QStringLiteral(".pending-delete/") + operationId;
            if (!m_store->readDocument(relativeQuarantine, &document, &error)
                || document.id != bookId) {
                reportRecoveryIssue(QStringLiteral("隔离书籍的文档信息缺失或 ID 不匹配：%1").arg(quarantine));
                continue;
            }
            if (!restoreQuarantinedBook(quarantine, original, &error)) {
                reportRecoveryIssue(error);
                continue;
            }
        }
        if (!QFile::remove(markerPath))
            reportRecoveryIssue(QStringLiteral("无法清理永久删除标记：%1").arg(markerPath));
    }
}

bool LibraryManager::createShelf(const QString &name, const QString &parentId,
                                 QString *errorMessage, QString *shelfId)
{
    if (!validShelfName(name)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架名称必须为 1–80 个字符，且不能包含斜杠。");
        return false;
    }
    if (!parentId.isEmpty() && !m_data.shelf(parentId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("上级书架不存在。");
        return false;
    }
    ShelfRecord shelf;
    shelf.id = newStableId();
    shelf.name = name.trimmed();
    shelf.parentId = parentId;
    LibraryData candidate = m_data;
    candidate.shelves.append(shelf);
    if (!commitShelves(candidate, errorMessage))
        return false;
    if (shelfId)
        *shelfId = shelf.id;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::renameShelf(const QString &shelfId, const QString &name, QString *errorMessage)
{
    LibraryData candidate = m_data;
    ShelfRecord *shelf = candidate.shelf(shelfId);
    if (!shelf) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架不存在。");
        return false;
    }
    if (!validShelfName(name)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架名称必须为 1–80 个字符，且不能包含斜杠。");
        return false;
    }
    shelf->name = name.trimmed();
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::moveShelf(const QString &shelfId, const QString &newParentId,
                                QString *errorMessage)
{
    LibraryData candidate = m_data;
    ShelfRecord *shelf = candidate.shelf(shelfId);
    if (!shelf) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架不存在。");
        return false;
    }
    if (shelf->parentId == newParentId)
        return true;
    if (!newParentId.isEmpty()) {
        if (!m_data.shelf(newParentId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("目标书架不存在。");
            return false;
        }
        if (shelfIsDescendant(shelfId, newParentId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("不能把书架移动到它自身或其子书架下。");
            return false;
        }
    }
    shelf->parentId = newParentId;
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::deleteShelf(const QString &shelfId, QString *errorMessage)
{
    const int index = m_data.shelfIndex(shelfId);
    if (index < 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架不存在。");
        return false;
    }
    LibraryData candidate = m_data;
    const QString parent = candidate.shelves.at(index).parentId;
    candidate.shelves.removeAt(index);
    for (ShelfRecord &shelf : candidate.shelves) {
        if (shelf.parentId == shelfId)
            shelf.parentId = parent;
    }
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::addBookToShelf(const QString &shelfId, const QString &bookId,
                                    QString *errorMessage)
{
    LibraryData candidate = m_data;
    ShelfRecord *shelf = candidate.shelf(shelfId);
    if (!shelf) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架不存在。");
        return false;
    }
    if (!m_data.book(bookId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    if (!shelf->bookIds.contains(bookId))
        shelf->bookIds.append(bookId);
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::moveBookBetweenShelves(const QString &fromId, const QString &toId,
                                            const QString &bookId, QString *errorMessage)
{
    LibraryData candidate = m_data;
    ShelfRecord *to = candidate.shelf(toId);
    ShelfRecord *from = candidate.shelf(fromId);
    const BookRecord *book = candidate.book(bookId);
    if (!from || !to || !book || !book->deletedAt.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架或书籍已不可用。");
        return false;
    }
    if (from == to)
        return true;
    if (!to->bookIds.contains(bookId))
        to->bookIds.append(bookId);
    from->bookIds.removeAll(bookId);
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::removeBookFromShelf(const QString &shelfId, const QString &bookId,
                                         QString *errorMessage)
{
    LibraryData candidate = m_data;
    ShelfRecord *shelf = candidate.shelf(shelfId);
    if (!shelf) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书架不存在。");
        return false;
    }
    shelf->bookIds.removeAll(bookId);
    if (!commitShelves(candidate, errorMessage))
        return false;
    emit shelvesChanged();
    return true;
}

bool LibraryManager::updateReadingState(const QString &bookId, const ReadingState &state,
                                        QString *errorMessage)
{
    if (!m_data.book(bookId)) {
        if (errorMessage)
            *errorMessage = tr("书籍记录不存在。");
        return false;
    }
    ReadingState updated = state;
    updated.valid = true;
    updated.updatedAt = utcNowIso();
    LibraryData candidate = m_data;
    candidate.reading.insert(bookId, updated);
    if (!m_store->saveReadingState(candidate, errorMessage))
        return false;
    m_data.reading = std::move(candidate.reading);
    return true;
}

ReadingState LibraryManager::readingState(const QString &bookId) const
{
    return m_data.reading.value(bookId);
}

bool LibraryManager::recordHistory(const QString &bookId, QString *errorMessage)
{
    if (!m_data.book(bookId)) {
        if (errorMessage)
            *errorMessage = tr("书籍记录不存在。");
        return false;
    }
    LibraryData candidate = m_data;
    candidate.history.insert(bookId, QDateTime::currentDateTimeUtc());
    if (!m_store->saveHistory(candidate, errorMessage))
        return false;
    m_data.history = std::move(candidate.history);
    emit bookChanged(bookId, BookChange::History);
    return true;
}

QString LibraryManager::absoluteSourcePath(const BookRecord &record, const BookDocument &document,
                                           QString *errorMessage) const
{
    if (document.mode == ImportMode::Reference) {
        if (document.sourcePath.isEmpty())
            return {};
        const QString override = m_store->sourceOverride(record.id);
        const QString path = override.isEmpty() ? document.sourcePath : override;
        if (!isPortableAbsolutePath(path)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("映射模式书籍的源路径无效。");
            return QString();
        }
        return QDir::isAbsolutePath(path) ? QFileInfo(path).absoluteFilePath() : QString();
    }

    const QString directory = m_store->absoluteBookDirectory(record.directory);
    if (directory.isEmpty() || !isSafeLibraryRelativePath(document.sourcePath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("拷贝模式书籍的源路径无效。");
        return QString();
    }
    const QString path = QDir(directory).filePath(document.sourcePath);
    const QFileInfo file(path);
    if (!validDirectoryPath(directory) || !validDirectoryPath(file.absolutePath())
        || file.isSymLink() || (file.exists() && !isPathInside(path, directory))) {
        if (errorMessage)
            *errorMessage = QStringLiteral("源路径逃逸出书籍目录，已拒绝。");
        return QString();
    }
    return path;
}

QString LibraryManager::targetDirectory(const QString &title, const QString &id) const
{
    const auto key = [](QString portable) {
        while (portable.endsWith(QLatin1Char('.')) || portable.endsWith(QLatin1Char(' ')))
            portable.chop(1);
        return portable.normalized(QString::NormalizationForm_C).toCaseFolded().normalized(QString::NormalizationForm_C);
    };
    const QDir root(rootPath());
    const QDir books(root.filePath(QStringLiteral("books")));
    QSet<QString> used;
    for (const QString &entry : books.entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot))
        used.insert(key(entry));
    for (const BookRecord &record : m_data.books)
        used.insert(key(record.directory.section(QLatin1Char('/'), 1, 1)));

    QString base = sanitizedDirectoryName(title);
    if (!PackageArchive::safeMember(base))
        base = QStringLiteral("book-%1").arg(id);
    QString name = base;
    for (quint64 suffix = 2; used.contains(key(name)); ++suffix)
        name = QStringLiteral("%1-%2").arg(base).arg(suffix);
    const QString path = QStringLiteral("books/%1").arg(name);
    return PackageArchive::safeMember(path) && validDirectoryPath(root.filePath(path))
        ? path : QString();
}

QImage LibraryManager::renderCover(QPdfDocument &pdf)
{
    const QSizeF pageSize = pdf.pagePointSize(0);
    if (pageSize.isEmpty())
        return {};
    const QSizeF bounded = pageSize.scaled(QSizeF(480, 960), Qt::KeepAspectRatio);
    const QSize size(qMax(1, qRound(bounded.width())), qMax(1, qRound(bounded.height())));
    return pdf.render(0, size, QPdfDocumentRenderOptions(),
                      QImage::Format_ARGB32_Premultiplied, QColor(Qt::white));
}

bool LibraryManager::shelfIsDescendant(const QString &shelfId, const QString &possibleChild) const
{
    QString cursor = possibleChild;
    QSet<QString> seen;
    while (!cursor.isEmpty()) {
        if (cursor == shelfId)
            return true;
        if (seen.contains(cursor))
            return false;
        seen.insert(cursor);
        const ShelfRecord *shelf = m_data.shelf(cursor);
        cursor = shelf ? shelf->parentId : QString();
    }
    return false;
}

bool LibraryManager::commitLibrary(const LibraryData &candidate, QString *errorMessage)
{
    if (!m_store->saveLibrary(candidate, errorMessage))
        return false;
    m_data.books = candidate.books;
    return true;
}

bool LibraryManager::commitShelves(const LibraryData &candidate, QString *errorMessage)
{
    if (!m_store->saveShelves(candidate, errorMessage))
        return false;
    m_data.shelves = candidate.shelves;
    return true;
}

} // namespace pano
