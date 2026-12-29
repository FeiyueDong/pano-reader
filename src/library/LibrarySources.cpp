#include "library/LibraryManager.h"

#include "common/PerformanceTrace.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <algorithm>

#include "common/JsonUtils.h"
#include "exchange/DataExchange.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

QString hashFile(const QString &path, const LibraryIo &io, QString *error)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        fail(error, QStringLiteral("无法读取源文件：%1").arg(path));
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (!io.isCancelled()) {
        const qint64 count = file.read(buffer.data(), buffer.size());
        if (count < 0) {
            fail(error, QStringLiteral("读取源文件失败：%1（%2）").arg(path, file.errorString()));
            return {};
        }
        if (count == 0)
            return QString::fromLatin1(hash.result().toHex());
        hash.addData(QByteArrayView(buffer.constData(), count));
    }
    fail(error, QStringLiteral("已取消读取。"));
    return {};
}

struct FileStamp {
    QString canonicalPath;
    QDateTime modified;
    qint64 size = -1;

    explicit FileStamp(const QString &path)
    {
        const QFileInfo file(path);
        if (file.isFile()) {
            canonicalPath = file.canonicalFilePath();
            modified = file.lastModified();
            size = file.size();
        }
    }

    bool operator==(const FileStamp &) const = default;
};

bool verifyFile(const QString &path, const QString &expected, const LibraryIo &io, QString *error)
{
    const FileStamp before(path);
    QString digest;
    io.run([&] { digest = hashFile(path, io, error); });
    if (digest.isEmpty())
        return false;
    if (before != FileStamp(path))
        return fail(error, QStringLiteral("校验期间源文件发生变化，请重试。"));
    if (digest != expected)
        return fail(error, QStringLiteral("文件 SHA-256 与书籍记录不一致。如需使用不同版本，请作为新书导入。"));
    return true;
}

bool safeParent(const QString &target)
{
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    const QString directory = QFileInfo(target).absolutePath();
    return QFileInfo(directory).canonicalFilePath().compare(directory, pathCase) == 0;
}

QString relativeToPortableRoot(QString path, QString oldRoot)
{
    if (!isPortableAbsolutePath(path) || !isPortableAbsolutePath(oldRoot))
        return {};
    const bool windows = oldRoot.startsWith(QStringLiteral("//"))
        || oldRoot.startsWith(QStringLiteral("\\"))
        || (oldRoot.size() > 1 && oldRoot.at(1) == QLatin1Char(':'));
    if (windows) {
        oldRoot.replace(QLatin1Char(92), QLatin1Char('/'));
        path.replace(QLatin1Char(92), QLatin1Char('/'));
    }
    if (path.startsWith(QStringLiteral("//")) != oldRoot.startsWith(QStringLiteral("//")))
        return {};
    const auto components = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const auto prefix = oldRoot.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (prefix.size() >= components.size() || components.contains(QStringLiteral(".."))
        || components.contains(QStringLiteral(".")) || prefix.contains(QStringLiteral(".."))
        || prefix.contains(QStringLiteral(".")))
        return {};
    const Qt::CaseSensitivity comparison = windows ? Qt::CaseInsensitive : Qt::CaseSensitive;
    for (qsizetype i = 0; i < prefix.size(); ++i) {
        if (prefix[i].compare(components[i], comparison) != 0)
            return {};
    }
    const QString relative = components.mid(prefix.size()).join(QLatin1Char('/'));
    return isSafeLibraryRelativePath(relative) && !relative.contains(QLatin1Char(':'))
        ? relative : QString();
}

} // namespace

QString LibraryManager::hashSourceFile(const QString &path, const LibraryIo &io, QString *error)
{
    return hashFile(path, io, error);
}

bool LibraryManager::isManagedReferencePath(const QString &canonicalPath) const
{
    if (canonicalPath.isEmpty())
        return true;
    for (QDir dir(QFileInfo(canonicalPath).absolutePath());; ) {
        if (dir.exists(QStringLiteral("library.json"))
            && (isPathInside(canonicalPath, dir.filePath(QStringLiteral("books")))
                || isPathInside(canonicalPath, dir.filePath(QStringLiteral(".pending-delete")))))
            return true;
        if (!dir.cdUp())
            return false;
    }
}

void LibraryManager::refreshSourceStatus(BookInfo *book) const
{
    PerformanceTrace::count("library_source_status_checks");
    if (!book->documentValid)
        return;
    BookDocument document;
    document.mode = book->mode;
    document.sourcePath = book->sourcePath;
    BookRecord record;
    record.id = book->id;
    record.directory = book->directory;
    const QString override = document.mode == ImportMode::Reference && !book->sourceUnbound
        ? m_store->sourceOverride(book->id) : QString();
    QString error;
    const QString path = absoluteSourcePath(record, document, &error);
    book->sourceOverride = !override.isEmpty();
    book->resolvedSourcePath = path.isEmpty()
        ? (book->sourceOverride ? override : book->sourceUnbound ? book->sourcePathHint : document.sourcePath) : path;
    book->pdfPath.clear();
    book->sourceAvailable = false;
    book->sourceVerified = false;
    book->sourceModified = {};
    book->sourceActualSize = -1;
    book->sourceStatus = SourceStatus::Error;
    book->sourceError = error;
    if (!error.isEmpty())
        return;
    const QFileInfo file(path);
    if (!file.exists()) {
        book->sourceStatus = SourceStatus::Missing;
        book->sourceError = book->sourceUnbound ? QStringLiteral("此书尚未绑定 PDF，请重新定位。")
            : QStringLiteral("源 PDF 不存在或当前系统无法解析路径。");
        return;
    }
    if (!file.isFile() || !file.isReadable()) {
        book->sourceError = QStringLiteral("源 PDF 不是可读的普通文件。");
        return;
    }
    book->pdfPath = path;
    book->sourceModified = file.lastModified();
    book->sourceActualSize = file.size();
    book->sourceAvailable = true;
    book->sourceStatus = SourceStatus::Unverified;
    const auto found = m_verification.constFind(book->id);
    if (found == m_verification.cend())
        return;
    const FileStamp stamp(path);
    if (found->path == path && found->canonicalPath == stamp.canonicalPath && found->size == stamp.size
        && found->modified == stamp.modified && found->manifest == book->fingerprint) {
        book->sourceStatus = found->status;
        book->sourceError = found->error;
        book->sourceVerified = found->status == SourceStatus::Verified;
    }
}

bool LibraryManager::verifySource(const QString &bookId, QString *errorMessage, const LibraryIo &io)
{
    const BookInfo book = bookInfo(bookId, false);
    if (!book.sourceAvailable) {
        if (!book.id.isEmpty())
            emit bookChanged(bookId, BookChange::Source);
        return fail(errorMessage, book.sourceError.isEmpty()
            ? QStringLiteral("源文件不可用。") : book.sourceError);
    }
    const FileStamp stamp(book.pdfPath);
    QString error;
    QString hash;
    io.run([&] { hash = hashFile(book.pdfPath, io, &error); });
    if (io.isCancelled())
        return fail(errorMessage, QStringLiteral("已取消源文件检查。"));
    if (stamp != FileStamp(book.pdfPath)) {
        m_verification.remove(bookId);
        emit bookChanged(bookId, BookChange::Source);
        return fail(errorMessage, QStringLiteral("校验期间源文件发生变化，请重试。"));
    }
    SourceStatus status = SourceStatus::Verified;
    if (hash.isEmpty()) {
        status = SourceStatus::Error;
    } else if (hash != book.sha256) {
        status = SourceStatus::Mismatch;
        error = QStringLiteral("源 PDF 内容与记录不一致（SHA-256 不匹配）。");
    }
    m_verification.insert(bookId, {book.pdfPath, stamp.canonicalPath, stamp.modified, stamp.size,
                                  book.fingerprint, status, error});
    emit bookChanged(bookId, BookChange::Source);
    return status == SourceStatus::Verified || fail(errorMessage, error);
}

bool LibraryManager::copyVerifiedSource(const QString &source, const QString &target,
                                        const QString &hash, qint64 size, QString *error,
                                        const LibraryIo &io) const
{
    const QFileInfo targetInfo(target);
    if (targetInfo.exists() || targetInfo.isSymLink() || !safeParent(target)
        || !m_store->isManagedBookDirectory(targetInfo.absolutePath()))
        return fail(error, QStringLiteral("内部 PDF 路径不安全或已存在：%1").arg(target));
    const QStorageInfo volume(targetInfo.absolutePath());
    if (volume.isValid() && volume.bytesAvailable() >= 0 && volume.bytesAvailable() < size) {
        m_store->noteStorageExhausted();
        return fail(error, QStringLiteral("书库磁盘空间不足。"));
    }

    QTemporaryFile stage(QDir(targetInfo.absolutePath()).filePath(QStringLiteral(".pano-source-XXXXXX")));
    if (!stage.open())
        return fail(error, QStringLiteral("无法创建 PDF 临时文件：%1").arg(stage.errorString()));
    const QString stagedPath = stage.fileName();
    stage.close();
    bool complete = false;
    io.run([&] {
        QFile input(source);
        QFile output(stagedPath);
        if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) {
            fail(error, QStringLiteral("无法打开待复制的 PDF 或临时文件。"));
            return;
        }
        QByteArray buffer(1024 * 1024, Qt::Uninitialized);
        qint64 total = 0;
        while (!io.isCancelled()) {
            const qint64 count = input.read(buffer.data(), buffer.size());
            if (count < 0 || total + count > size) {
                fail(error, QStringLiteral("复制期间源 PDF 无法读取或大小变化。"));
                return;
            }
            if (count == 0)
                break;
            if (output.write(buffer.constData(), count) != count) {
                if (output.error() == QFileDevice::ResourceError) {
                    m_store->noteStorageExhausted();
                    fail(error, QStringLiteral("书库磁盘空间不足。"));
                } else {
                    fail(error, QStringLiteral("无法写入 PDF 临时文件：%1").arg(output.errorString()));
                }
                return;
            }
            total += count;
        }
        if (io.isCancelled())
            return;
        if (total != size || !output.flush()) {
            fail(error, QStringLiteral("无法完成 PDF 副本写入。"));
            return;
        }
        output.close();
        const QString copiedHash = hashFile(stagedPath, io, error);
        complete = copiedHash == hash;
        if (!complete && !io.isCancelled())
            fail(error, QStringLiteral("复制后的 PDF 校验失败。"));
    });
    if (io.isCancelled())
        return fail(error, QStringLiteral("已取消复制 PDF。"));
    if (!complete)
        return false;
    if (!m_store->checkLibraryWrite(error))
        return false;
    if (!safeParent(target) || QFileInfo(target).exists() || QFileInfo(target).isSymLink()
        || !stage.rename(target))
        return fail(error, QStringLiteral("无法发布内部 PDF：%1").arg(target));
    stage.setAutoRemove(false);
    return true;
}

bool LibraryManager::setSourcePath(const QString &bookId, const QString &absolutePath,
                                   QString *errorMessage)
{
    return relocateSource(bookId, absolutePath, errorMessage);
}

bool LibraryManager::relocateSource(const QString &bookId, const QString &path, QString *error,
                                    const LibraryIo &io, const QByteArray &expectedManifest)
{
    const BookRecord *record = m_data.book(bookId);
    if (!record || !record->deletedAt.isEmpty())
        return fail(error, QStringLiteral("书籍不存在或已在回收站。"));
    if (!m_store->checkLibraryWrite(error))
        return false;
    BookDocument document;
    if (!loadBookDocument(*record, &document, error))
        return false;
    if (!expectedManifest.isEmpty() && document.fingerprint != expectedManifest)
        return fail(error, QStringLiteral("清单已变化，请重新预览。"));
    const QString candidate = QFileInfo(path).canonicalFilePath();
    if (document.mode == ImportMode::Reference && isManagedReferencePath(candidate))
        return fail(error, QStringLiteral("请选择书库管理目录之外可读取的 PDF。"));
    if (!verifyFile(candidate, document.sha256, io, error) || io.isCancelled())
        return false;
    BookDocument latest;
    if (!loadBookDocument(*record, &latest, error))
        return false;
    if (latest.fingerprint != document.fingerprint)
        return fail(error, QStringLiteral("校验后书籍清单已变化，请重新预览。"));
    if (!m_store->checkLibraryWrite(error))
        return false;
    if (document.mode == ImportMode::Reference && document.sourcePath.isEmpty()) {
        if (!m_store->clearSourceOverride(bookId, error))
            return false;
        document.sourcePath = candidate;
        if (!m_store->writeDocument(record->directory, document, error))
            return false;
    } else if (document.mode == ImportMode::Reference) {
        if (!m_store->setSourceOverride(bookId, candidate, error))
            return false;
    } else {
        const QString target = absoluteSourcePath(*record, document, error);
        if (target.isEmpty())
            return false;
        if (QFileInfo::exists(target) || QFileInfo(target).isSymLink())
            return fail(error, QStringLiteral("内部 PDF 已存在。恢复操作只能补回缺失的文件。"));
        if (!copyVerifiedSource(candidate, target, document.sha256, document.sizeBytes, error, io))
            return false;
        if (!loadBookDocument(*record, &latest, error) || latest.fingerprint != document.fingerprint) {
            const bool removed = QFile::remove(target);
            return fail(error, removed ? QStringLiteral("清单变化，已撤回刚恢复的内部 PDF。")
                : QStringLiteral("清单变化，无法清理本次创建的内部 PDF：%1").arg(target));
        }
    }
    m_verification.remove(bookId);
    emit bookChanged(bookId, BookChange::Source);
    // A source may have been bound after the reading data was written for a
    // different file.  Re-check page ranges and page bounds against the newly
    // bound PDF now; the open path also enforces the same unified rule.
    ExchangeSnapshot snapshot;
    snapshot.root = rootPath();
    snapshot.libraryId = libraryId();
    snapshot.books = {bookInfo(bookId, false)};
    const DataCheck checked = DataExchange::check(snapshot, true, false, false, ArchiveControl{});
    for (const DataIssue &issue : checked.issues) {
        if (issue.code.startsWith(QStringLiteral("reading."))
            || issue.code.startsWith(QStringLiteral("bookmarks.")))
            reportRecoveryIssue(tr("源文件重新绑定后阅读数据需要检查：%1").arg(issue.message));
    }
    return true;
}

bool LibraryManager::convertSource(const QString &bookId, ImportMode targetMode,
                                   const QString &externalPath, bool reuseCopy,
                                   bool removeCopy, QString *error, QString *notice,
                                   const LibraryIo &io, const QByteArray &expectedManifest)
{
    const BookRecord *record = m_data.book(bookId);
    if (notice)
        notice->clear();
    if (!record || !record->deletedAt.isEmpty())
        return fail(error, QStringLiteral("书籍不存在或已在回收站。"));
    if (!m_store->checkLibraryWrite(error))
        return false;
    BookDocument document;
    if (!loadBookDocument(*record, &document, error))
        return false;
    if (!expectedManifest.isEmpty() && document.fingerprint != expectedManifest)
        return fail(error, QStringLiteral("清单已变化，请重新预览。"));
    if (document.mode == targetMode)
        return fail(error, QStringLiteral("书籍已经采用目标存储模式。"));

    QString created;
    QString previousOverride;
    QString internal;
    FileStamp externalStamp(QString{});
    if (targetMode == ImportMode::Copy) {
        const QString external = absoluteSourcePath(*record, document, error);
        if (!verifyFile(external, document.sha256, io, error))
            return false;
        document.mode = targetMode;
        document.sourcePath = QStringLiteral("source.pdf");
        internal = absoluteSourcePath(*record, document, error);
        if (internal.isEmpty())
            return false;
        if (QFileInfo::exists(internal)) {
            if (!reuseCopy)
                return fail(error, QStringLiteral("内部 PDF 已存在。需明确同意后才可校验并复用。"));
            if (!verifyFile(internal, document.sha256, io, error))
                return false;
        } else {
            if (!copyVerifiedSource(external, internal, document.sha256, document.sizeBytes, error, io))
                return false;
            created = internal;
        }
    } else {
        const QString external = QFileInfo(externalPath).canonicalFilePath();
        if (isManagedReferencePath(external))
            return fail(error, QStringLiteral("请选择书库管理目录之外可读取的 PDF。"));
        if (!verifyFile(external, document.sha256, io, error))
            return false;
        externalStamp = FileStamp(external);
        internal = absoluteSourcePath(*record, document);
        document.mode = targetMode;
        document.sourcePath = external;
        previousOverride = m_store->sourceOverride(bookId);
        if (!previousOverride.isEmpty() && !m_store->clearSourceOverride(bookId, error))
            return false;
    }

    const bool externalUnchanged = targetMode != ImportMode::Reference
        || externalStamp == FileStamp(document.sourcePath);
    if (!externalUnchanged)
        fail(error, QStringLiteral("提交前目标 PDF 发生变化，请重新验证。"));
    const bool committed = externalUnchanged && !io.isCancelled()
        && m_store->writeDocument(record->directory, document, error);
    if (!committed) {
        if (!created.isEmpty() && !QFile::remove(created) && error)
            *error += QStringLiteral("。未能清理此次创建的内部 PDF：%1").arg(created);
        if (!previousOverride.isEmpty() && !m_store->setSourceOverride(bookId, previousOverride, nullptr) && error)
            *error += QStringLiteral("。未能恢复旧的本机覆盖，原拷贝模式仍有效。");
        return false;
    }

    if (targetMode == ImportMode::Reference && !internal.isEmpty() && QFileInfo::exists(internal)) {
        bool canRemove = removeCopy;
        if (canRemove) {
            for (const BookRecord &other : m_data.books) {
                if (other.id == bookId)
                    continue;
                BookDocument candidate;
                if (!loadBookDocument(other, &candidate, nullptr)
                    || (candidate.mode == ImportMode::Reference
                        && (FileStamp(candidate.sourcePath).canonicalPath == internal
                            || FileStamp(m_store->sourceOverride(other.id)).canonicalPath == internal))) {
                    canRemove = false;
                    break;
                }
            }
        }
        const BookInfo committedBinding = bookInfo(bookId, false);
        if (!canRemove || !committedBinding.sourceAvailable
            || !verifyFile(committedBinding.pdfPath, document.sha256, io, nullptr)
            || !verifyFile(internal, document.sha256, io, nullptr)
            || externalStamp != FileStamp(committedBinding.pdfPath) || !safeParent(internal)
            || QFileInfo(internal).isSymLink() || !QFile::remove(internal)) {
            if (notice)
                *notice = QStringLiteral("转换成功，内部副本已保留：%1").arg(internal);
        }
    } else if (targetMode == ImportMode::Copy && !m_store->sourceOverride(bookId).isEmpty()) {
        if (notice)
            *notice = QStringLiteral("转换成功，拷贝模式忽略原本机覆盖路径。");
    }
    m_verification.remove(bookId);
    emit bookChanged(bookId, BookChange::Source);
    return true;
}

QVector<SourceMatch> LibraryManager::matchSources(const QVector<BookInfo> &books, const QString &directory,
                                                  const QString &oldRoot, bool recursive,
                                                  const LibraryIo &io) const
{
    QVector<SourceMatch> matches;
    io.run([&] {
        const QFileInfo root(directory);
        const QString canonicalRoot = root.canonicalFilePath();
        QMultiHash<QString, QString> filenames;
        QMultiHash<qint64, QString> sizes;
        if (oldRoot.isEmpty() && root.isDir() && !root.isSymLink()) {
            QDirIterator files(canonicalRoot, QDir::Files | QDir::NoSymLinks,
                recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
            QSet<QString> names;
            QSet<qint64> expectedSizes;
            for (const BookInfo &book : books) {
                QString path = book.resolvedSourcePath;
                path.replace(QLatin1Char(92), QLatin1Char('/'));
                names.insert(path.section(QLatin1Char('/'), -1).toCaseFolded());
                expectedSizes.insert(book.sizeBytes);
            }
            while (!io.isCancelled() && files.hasNext()) {
                const QString path = files.next();
                const QFileInfo file(path);
                const QString name = file.fileName().toCaseFolded();
                if (names.contains(name))
                    filenames.insert(name, path);
                if (expectedSizes.contains(file.size()))
                    sizes.insert(file.size(), path);
            }
        }

        QHash<QString, QString> cachedHashes;
        for (const BookInfo &book : books) {
            SourceMatch match;
            match.bookId = book.id;
            if (io.isCancelled())
                break;
            if (!root.isDir() || root.isSymLink() || !book.documentValid) {
                match.status = SourceMatchStatus::ReadError;
                match.detail = QStringLiteral("扫描目录不安全或书籍清单无效。");
                matches.append(match);
                continue;
            }

            QStringList candidates;
            if (oldRoot.isEmpty()) {
                QString path = book.resolvedSourcePath;
                path.replace(QLatin1Char(92), QLatin1Char('/'));
                candidates = filenames.values(path.section(QLatin1Char('/'), -1).toCaseFolded());
                candidates += sizes.values(book.sizeBytes);
                candidates.removeDuplicates();
            } else {
                const QString relative = relativeToPortableRoot(book.resolvedSourcePath, oldRoot);
                if (!relative.isEmpty()) {
                    const QString path = QDir(canonicalRoot).filePath(relative);
                    if (QFileInfo(path).isFile() && !QFileInfo(path).isSymLink()
                        && isPathInside(path, canonicalRoot))
                        candidates.append(path);
                    else
                        match.detail = path;
                } else {
                    match.detail = QStringLiteral("原路径不属于指定旧根目录。");
                }
            }
            bool mismatch = false;
            bool readError = false;
            for (const QString &path : std::as_const(candidates)) {
                if (io.isCancelled())
                    break;
                auto hash = cachedHashes.constFind(path);
                if (hash == cachedHashes.cend()) {
                    const FileStamp before(path);
                    QString value;
                    if (!before.canonicalPath.isEmpty() && !QFileInfo(path).isSymLink()
                        && isPathInside(path, canonicalRoot)) {
                        value = hashFile(path, io, nullptr);
                    }
                    if (before != FileStamp(path))
                        value.clear();
                    hash = cachedHashes.insert(path, value);
                }
                if (*hash == book.sha256)
                    match.paths.append(path);
                else if (hash->isEmpty())
                    readError = true;
                else
                    mismatch = true;
            }
            std::sort(match.paths.begin(), match.paths.end());
            if (match.paths.size() > 1)
                match.status = SourceMatchStatus::Ambiguous;
            else if (match.paths.size() == 1)
                match.status = SourceMatchStatus::Unique;
            else if (readError)
                match.status = SourceMatchStatus::ReadError;
            else if (mismatch)
                match.status = SourceMatchStatus::Mismatch;
            matches.append(match);
        }
    });
    return matches;
}

} // namespace pano
