#include "library/LibraryManager.h"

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
#include <QScopeGuard>
#include <QSet>
#include <QUuid>
#include <QDebug>

#include <algorithm>

#include "pdf/PdfDocument.h"
#include "common/JsonUtils.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

QString displayTitle(const QString &title, const QString &fallback)
{
    const QString trimmed = title.trimmed();
    return trimmed.isEmpty() ? fallback : trimmed;
}

QString sanitizedDirectoryName(const QString &title)
{
    QString name = title.simplified();
    static const QRegularExpression invalid(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    name.replace(invalid, QStringLiteral("-"));
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    if (name.isEmpty())
        name = QStringLiteral("book");
    return name.left(80);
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

bool saveCover(const QString &targetPath, const QImage &image, QString *errorMessage)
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

} // namespace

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
    m_data = data;
    m_recoveryDiagnostics.clear();
    emit libraryChanged();
    emit libraryOpened();
    return true;
}

bool LibraryManager::openLibrary(const QString &rootPath, QString *errorMessage)
{
    LibraryData data;
    if (!m_store->open(rootPath, &data, errorMessage))
        return false;
    m_data = data;
    m_recoveryDiagnostics.clear();
    recoverPendingDeletes();
    emit libraryChanged();
    emit libraryOpened();
    return true;
}

void LibraryManager::closeLibrary()
{
    m_store->close();
    m_data = LibraryData();
    m_recoveryDiagnostics.clear();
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

QStringList LibraryManager::diagnostics() const
{
    return m_store->diagnostics() + m_recoveryDiagnostics;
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
        return info;
    }
    static_cast<BookMetadata &>(info) = document;
    info.schemaVersion = document.schemaVersion;
    info.fingerprint = document.fingerprint;
    info.importedAt = document.importedAt;
    info.mode = document.mode;
    info.sourcePath = document.sourcePath;
    info.sha256 = document.sha256;
    info.sizeBytes = document.sizeBytes;
    const QString cover = QDir(bookDirectory).filePath(QStringLiteral("cover.png"));
    if (QFileInfo(cover).isFile() && !QFileInfo(cover).isSymLink())
        info.coverPath = cover;

    QString sourceError;
    const QString source = absoluteSourcePath(record, document, &sourceError);
    const QString override = document.mode == ImportMode::Reference
        ? m_store->sourceOverride(record.id) : QString();
    info.sourceOverride = !override.isEmpty();
    info.resolvedSourcePath = source.isEmpty()
        ? (info.sourceOverride ? override : document.sourcePath) : source;
    const QFileInfo file(source);
    if (source.isEmpty() && !sourceError.isEmpty()) {
        info.sourceError = sourceError;
    } else if (!file.exists()) {
        info.sourceStatus = SourceStatus::Missing;
        info.sourceError = QStringLiteral("源 PDF 不存在或当前系统无法解析路径。");
    } else if (!file.isFile() || !file.isReadable()) {
        info.sourceError = QStringLiteral("源 PDF 不是可读的普通文件。");
    } else {
        info.sourceAvailable = true;
        info.pdfPath = source;
        info.sourceStatus = SourceStatus::Unverified;
    }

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

bool LibraryManager::importBooks(const QStringList &paths, ImportMode mode, bool allowDuplicate,
                                 QStringList *importedIds, QStringList *duplicates,
                                 QString *errorMessage)
{
    if (!isOpen()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("尚未打开书库。");
        return false;
    }
    if (importedIds)
        importedIds->clear();
    if (duplicates)
        duplicates->clear();

    const QString booksRoot = QDir(rootPath()).filePath(QStringLiteral("books"));
    const QFileInfo booksInfo(booksRoot);
    if (!booksInfo.isDir() || booksInfo.isSymLink()
        || !isPathInside(booksRoot, rootPath())) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库的 books 目录不可用。");
        return false;
    }

    bool importedAny = false;
    const auto notify = qScopeGuard([&] {
        if (importedAny)
            emit libraryChanged();
    });
    QSet<QString> batchHashes;
    for (const QString &path : paths) {
        const QFileInfo fileInfo(path);
        if (!fileInfo.isFile()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("文件不存在：%1").arg(path);
            return false;
        }
        const QString absolute = fileInfo.absoluteFilePath();

        QString hashError;
        QByteArray digest;
        if (!sha256File(absolute, &digest, &hashError)) {
            if (errorMessage)
                *errorMessage = hashError.isEmpty() ? QStringLiteral("无法读取文件：%1").arg(absolute) : hashError;
            return false;
        }
        const QString sha256 = QString::fromLatin1(digest.toHex());
        if (batchHashes.contains(sha256) || !findBookBySha256(sha256).isEmpty()) {
            if (duplicates)
                duplicates->append(absolute);
            if (!allowDuplicate)
                continue;
        }
        batchHashes.insert(sha256);

        QPdfDocument pdf;
        pdf.load(absolute);
        if (pdf.pageCount() <= 0) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("无法打开 PDF：%1").arg(
                    pdf.error() == QPdfDocument::Error::None ? absolute
                                                             : QStringLiteral("%1（%2）").arg(absolute, pdfErrorText(pdf.error())));
            }
            return false;
        }

        const QString fallback = fileInfo.completeBaseName();
        const QString title = displayTitle(pdf.metaData(QPdfDocument::MetaDataField::Title).toString(), fallback);
        const QString author = pdf.metaData(QPdfDocument::MetaDataField::Author).toString();
        const QString id = newStableId();
        const QString directory = targetDirectory(title);
        const QString absoluteDirectory = QDir(rootPath()).filePath(directory);
        if (!QDir(rootPath()).mkdir(directory)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("无法创建新书目录：%1").arg(absoluteDirectory);
            return false;
        }

        BookDocument document;
        document.id = id;
        document.title = title;
        document.author = author;
        document.importedAt = utcNowIso();
        document.mode = mode;
        document.sha256 = sha256;
        document.sizeBytes = fileInfo.size();

        bool success = false;
        if (mode == ImportMode::Copy) {
            const QString relative = QStringLiteral("source.pdf");
            const QString sourceTarget = QDir(absoluteDirectory).filePath(relative);
            if (copySource(absolute, sourceTarget, errorMessage)) {
                document.sourcePath = relative;
                success = true;
            }
        } else {
            document.sourcePath = absolute;
            success = true;
        }

        if (success) {
            const QString coverPath = QDir(absoluteDirectory).filePath(QStringLiteral("cover.png"));
            QString coverError;
            if (!writeCover(absolute, coverPath, &coverError))
                qWarning("cover generation failed for %s: %s", qPrintable(absolute), qPrintable(coverError));
            if (!m_store->writeDocument(directory, document, errorMessage))
                success = false;
        }

        BookRecord record;
        record.id = id;
        record.directory = directory;
        LibraryData candidate = m_data;
        candidate.books.append(record);
        if (!success || !commitLibrary(candidate, errorMessage)) {
            if (!QFileInfo(absoluteDirectory).isSymLink()
                && !QDir(absoluteDirectory).removeRecursively() && errorMessage) {
                *errorMessage += QStringLiteral("。未能清理新书目录：%1").arg(absoluteDirectory);
            }
            return false;
        }
        if (importedIds)
            importedIds->append(id);
        importedAny = true;
        emit bookChanged(id);
    }

    return true;
}

bool LibraryManager::updateMetadata(const QString &bookId, const BookMetadata &metadata,
                                    const QByteArray &expectedFingerprint, bool allowUpgrade,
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
    BookMetadata normalized = metadata;
    normalized.title = metadata.title.trimmed();
    normalized.author = metadata.author.trimmed();
    normalized.tags = normalizedBookTags(metadata.tags);
    if (static_cast<const BookMetadata &>(document) == normalized)
        return true;
    static_cast<BookMetadata &>(document) = normalized;
    if (!m_store->writeDocument(record->directory, document, errorMessage, allowUpgrade))
        return false;
    emit bookChanged(bookId);
    return true;
}

bool LibraryManager::extractPdfMetadata(const QString &bookId, BookMetadata *candidates,
                                       QString *errorMessage)
{
    if (!verifySource(bookId, errorMessage))
        return false;
    const BookInfo book = bookInfo(bookId, false);
    QPdfDocument pdf;
    pdf.load(book.pdfPath);
    if (pdf.pageCount() <= 0) {
        if (errorMessage)
            *errorMessage = pdfErrorText(pdf.error());
        return false;
    }
    candidates->title = pdf.metaData(QPdfDocument::MetaDataField::Title).toString().trimmed();
    candidates->author = pdf.metaData(QPdfDocument::MetaDataField::Author).toString().trimmed();
    return true;
}

bool LibraryManager::changeCover(const QString &bookId, const QString &imagePath,
                                 QString *errorMessage)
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
    const QString target = QDir(directory).filePath(QStringLiteral("cover.png"));
    if (imagePath.isEmpty()) {
        if (!verifySource(bookId, errorMessage)
            || !writeCover(absoluteSourcePath(*record, document), target, errorMessage))
            return false;
    } else {
        const QFileInfo file(imagePath);
        QImageReader reader(imagePath);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (!file.isFile() || file.size() > 32 * 1024 * 1024 || !size.isValid()
            || qint64(size.width()) * size.height() > 24000000) {
            if (errorMessage)
                *errorMessage = QStringLiteral("请选择可解码且不超过 32 MiB、2400 万像素的图片。");
            return false;
        }
        const QImage decoded = reader.read();
        if (decoded.isNull() || qint64(decoded.width()) * decoded.height() > 24000000) {
            if (errorMessage)
                *errorMessage = QStringLiteral("无法安全解码封面图片：%1").arg(reader.errorString());
            return false;
        }
        const QImage cover = decoded.width() > 1200 || decoded.height() > 1600
            ? decoded.scaled(1200, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation) : decoded;
        if (!saveCover(target, cover, errorMessage))
            return false;
    }
    emit bookChanged(bookId);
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
    emit bookChanged(bookId);
    emit libraryChanged();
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
    emit bookChanged(bookId);
    emit libraryChanged();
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
    emit bookChanged(bookId);
    emit libraryChanged();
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

    const QString directory = managedBookPath(rootPath(), record.directory);
    if (directory.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("拒绝删除书库受控目录之外的路径。");
        return false;
    }
    const bool hasDirectory = QFileInfo(directory).isDir();
    if (hasDirectory) {
        BookDocument document;
        if (!loadBookDocument(record, &document, errorMessage))
            return false;
        if (document.id != bookId) {
            if (errorMessage)
                *errorMessage = QStringLiteral("书籍目录的文档 ID 与当前索引不一致，已拒绝删除。");
            return false;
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
        marker.insert(QStringLiteral("format"), QStringLiteral("pano-delete-operation"));
        marker.insert(QStringLiteral("schema_version"), 1);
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
        if (marker.value(QStringLiteral("format")).toString() != QStringLiteral("pano-delete-operation")
            || marker.value(QStringLiteral("schema_version")).toInt(-1) != 1
            || uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != operationId
            || markerFile.fileName() != operationId + suffix
            || bookId.isEmpty() || original.isEmpty()
            || (stage != QStringLiteral("committed") && stage != QStringLiteral("prepared"))) {
            reportRecoveryIssue(QStringLiteral("永久删除标记无效，已保留供检查：%1").arg(markerPath));
            continue;
        }

        // Derive the quarantine from the current library and operation ID.
        // The path stored by older versions may refer to a different library location.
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
        } else if (!record || record->directory != relative || record->deletedAt.isEmpty()) {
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

bool LibraryManager::setSourcePath(const QString &bookId, const QString &absolutePath,
                                   QString *errorMessage)
{
    const int index = m_data.bookIndex(bookId);
    if (index < 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍不存在。");
        return false;
    }
    const BookRecord &record = m_data.books.at(index);
    BookDocument document;
    if (!loadBookDocument(record, &document, errorMessage))
        return false;
    const QFileInfo info(absolutePath);
    if (!info.isFile()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("指定的源文件不存在：%1").arg(absolutePath);
        return false;
    }
    const QString newHash = sha256ForFile(info.absoluteFilePath(), errorMessage);
    if (newHash.isEmpty())
        return false;
    if (newHash.compare(document.sha256, Qt::CaseInsensitive) != 0) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("新文件的 SHA-256 与书籍记录不一致，已拒绝替换。"
                                           "如需换书，请作为新书导入。");
        }
        return false;
    }
    if (document.mode == ImportMode::Copy) {
        if (errorMessage)
            *errorMessage = QStringLiteral("拷贝模式书籍不能指向外部文件。");
        return false;
    }
    if (!m_store->setSourceOverride(bookId, info.absoluteFilePath(), errorMessage))
        return false;
    emit bookChanged(bookId);
    return true;
}

bool LibraryManager::verifySource(const QString &bookId, QString *errorMessage)
{
    const BookInfo info = bookInfo(bookId, false);
    if (!info.sourceAvailable) {
        if (errorMessage)
            *errorMessage = info.sourceError.isEmpty() ? QStringLiteral("源文件不可用。") : info.sourceError;
        return false;
    }
    const QString hash = sha256ForFile(info.pdfPath, errorMessage);
    if (hash.isEmpty())
        return false;
    if (hash.compare(info.sha256, Qt::CaseInsensitive) != 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("源文件内容已变化（SHA-256 不匹配）。为避免错误绑定，本次不打开。");
        return false;
    }
    return true;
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
    emit libraryChanged();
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
    emit libraryChanged();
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
    emit libraryChanged();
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
    emit libraryChanged();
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
    emit libraryChanged();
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
    emit libraryChanged();
    return true;
}

bool LibraryManager::updateReadingState(const QString &bookId, const ReadingState &state,
                                        QString *errorMessage)
{
    if (!m_data.book(bookId))
        return false;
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

void LibraryManager::recordHistory(const QString &bookId)
{
    if (!m_data.book(bookId))
        return;
    m_data.history.insert(bookId, QDateTime::currentDateTimeUtc());
    QString error;
    m_store->saveHistory(m_data, &error);
    emit bookChanged(bookId);
}

QString LibraryManager::absoluteSourcePath(const BookRecord &record, const BookDocument &document,
                                           QString *errorMessage) const
{
    if (document.mode == ImportMode::Reference) {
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

QString LibraryManager::targetDirectory(const QString &title) const
{
    const QString base = QStringLiteral("books/%1").arg(sanitizedDirectoryName(title));
    QString candidate = base;
    int suffix = 2;
    const QDir root(rootPath());
    while (root.exists(candidate) || QFileInfo::exists(root.filePath(candidate))) {
        candidate = QStringLiteral("%1-%2").arg(base).arg(suffix++);
    }
    return candidate;
}

bool LibraryManager::copySource(const QString &sourcePath, const QString &targetPath,
                                QString *errorMessage) const
{
    if (!QFile::copy(sourcePath, targetPath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("复制 PDF 失败：%1 -> %2").arg(sourcePath, targetPath);
        return false;
    }
    return true;
}

bool LibraryManager::writeCover(const QString &pdfPath, const QString &targetPath,
                                QString *errorMessage) const
{
    QPdfDocument pdf;
    pdf.load(pdfPath);
    if (pdf.pageCount() <= 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("无法读取封面页。");
        return false;
    }
    const QSizeF pageSize = pdf.pagePointSize(0);
    if (pageSize.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("页面尺寸无效。");
        return false;
    }
    const QSizeF bounded = pageSize.scaled(QSizeF(480, 960), Qt::KeepAspectRatio);
    const QSize size(qMax(1, qRound(bounded.width())), qMax(1, qRound(bounded.height())));
    const QImage image = pdf.render(0, size, QPdfDocumentRenderOptions(),
                                         QImage::Format_ARGB32_Premultiplied, QColor(Qt::white));
    return saveCover(targetPath, image, errorMessage);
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
