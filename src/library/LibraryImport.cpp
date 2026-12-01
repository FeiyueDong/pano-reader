#include "library/LibraryManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>

#include "common/JsonUtils.h"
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

    const QString directory = targetDirectory(document.title);
    const QString absoluteDirectory = QDir(rootPath()).filePath(directory);
    if (!QDir(rootPath()).mkdir(directory)) {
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
            result.stop = result.detail.contains(QStringLiteral("磁盘空间不足"))
                || !m_store->checkLibraryWrite(nullptr);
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
