#include "exchange/DataExchange.h"

#include "common/DataCompatibility.h"

#include "common/PerformanceTrace.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImageReader>
#include <QPdfDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>
#include <cmath>

#include "annotation/Annotation.h"
#include "annotation/AnnotationImage.h"
#include "pdf/PdfDocument.h"
#include "common/JsonUtils.h"
#include "common/Version.h"
#include "note/MarkdownRenderer.h"
#include "note/NoteModel.h"
#include "note/NoteTree.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

const QString DocumentFile = QStringLiteral("document.json");
const QString AnnotationsFile = QStringLiteral("annotations.json");
const QString BookmarksFile = QStringLiteral("bookmarks.json");
const QString CoverFile = QStringLiteral("cover.png");
const QString SourceFile = QStringLiteral("source.pdf");
const QString IndexFile = QStringLiteral("library.json");
const QString ReadingFile = QStringLiteral("state/reading.json");
const QString HistoryFile = QStringLiteral("state/history.json");
const QString ShelvesFile = QStringLiteral("shelves/shelves.json");

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

bool hasEntry(const QString &path)
{
    const QFileInfo file(path);
    return file.exists() || file.isSymLink();
}

bool canonicalPath(const QString &path)
{
#ifdef Q_OS_WIN
    constexpr auto compare = Qt::CaseInsensitive;
#else
    constexpr auto compare = Qt::CaseSensitive;
#endif
    const QFileInfo file(path);
    return !file.isSymLink() && file.canonicalFilePath().compare(file.absoluteFilePath(), compare) == 0;
}

bool safeFile(const QString &path)
{
    return QFileInfo(path).isFile() && canonicalPath(path);
}

bool stableId(const QString &id)
{
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

bool readBoundedJson(const QString &path, QJsonObject *root, QString *error, QByteArray *digest = nullptr)
{
    QFile file(path);
    constexpr qint64 limit = 64 * 1024 * 1024;
    if (!safeFile(path) || file.size() > limit || !file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("JSON 文件不可安全读取或超限：%1").arg(path));
    const QByteArray bytes = file.read(limit + 1);
    const QJsonDocument json = QJsonDocument::fromJson(bytes);
    if (file.error() != QFileDevice::NoError || bytes.size() > limit || !json.isObject())
        return fail(error, QStringLiteral("无法确认 JSON 结构和归属：%1").arg(path));
    *root = json.object();
    if (digest)
        *digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return true;
}

bool recognizedBackup(const QString &name)
{
    static const QRegularExpression backup(
        QStringLiteral("^(document\\.json\\.schema1|annotations\\.json\\.schema3)-[0-9a-f-]{36}\\.bak$"));
    return backup.match(name).hasMatch() && stableId(name.mid(name.lastIndexOf(QLatin1Char('.')) - 36, 36));
}

bool checkReading(const QString &directory, const QString &id, QSet<QString> *references,
                  bool *protectedReading, QStringList *warnings, QString *error,
                  const QSizeF *pageSizes = nullptr, int pageCount = -1, QByteArray *digest = nullptr)
{
    const QString path = QDir(directory).filePath(AnnotationsFile);
    if (!hasEntry(path))
        return true;
    QJsonObject root;
    if (!readBoundedJson(path, &root, error, digest)
        || !checkHeader(root, QStringLiteral("pano-annotations"), error, path))
        return false;
    if (root.value(QStringLiteral("book_id")) != id)
        return fail(error, QStringLiteral("无法确认阅读数据的书籍归属：%1").arg(path));

    const auto entries = root.value(QStringLiteral("annotations"));
    const auto notes = root.value(QStringLiteral("notes"));
    const auto tree = root.value(QStringLiteral("note_tree"));
    bool valid = entries.isArray() && notes.isArray() && tree.isArray();
    QSet<QString> annotationIds;
    for (const auto &entry : entries.toArray()) {
        const auto raw = entry.toObject();
        Annotation annotation;
        if (!Annotation::fromJson(raw, &annotation, nullptr) || annotationIds.contains(annotation.id)
            || (pageCount >= 0 && annotation.pageIndex >= pageCount)
            || (pageSizes && !annotationFitsPage(annotation, pageSizes[annotation.pageIndex]))) {
            valid = false;
            continue;
        }
        annotationIds.insert(annotation.id);
        if (annotation.type == AnnotationType::Image)
            references->insert(annotation.content.asset);
        if (annotation.type == AnnotationType::Link
            && annotation.content.targetType == QLatin1String("file")
            && !localAnnotationTargetError(annotation.content.target).isEmpty())
            warnings->append(QStringLiteral("%1：本地链接不可用（%2）").arg(id, annotation.id));
    }
    NoteModel model;
    QSet<QString> noteIds;
    for (const auto &entry : notes.toArray()) {
        Note note;
        if (!Note::fromJson(entry.toObject(), &note, nullptr) || !model.insert(note, nullptr)
            || (!note.annotationId.isEmpty() && !annotationIds.contains(note.annotationId))) {
            valid = false;
            continue;
        }
        noteIds.insert(note.id);
        QStringList assets;
        if (!MarkdownRenderer::imageSources(note.markdown, &assets)) {
            warnings->append(QStringLiteral("%1：无法检查笔记 %2 的 Markdown 图片引用。").arg(id, note.id));
            continue;
        }
        for (const QString &asset : assets) {
            const QString relative = MarkdownRenderer::assetRelativePath(asset);
            if (relative.isEmpty()) {
                warnings->append(QStringLiteral("%1：笔记引用了书籍资源目录之外的图片。").arg(id));
                continue;
            }
            references->insert(relative);
        }
    }
    NoteTree parsed;
    valid = valid && NoteTree::fromJson(tree.toArray(), &parsed, nullptr) && parsed.validate(noteIds, nullptr);
    if (!valid) {
        *protectedReading = true;
        warnings->append(QStringLiteral("%1：保留受保护的原始标注与笔记文件。").arg(id));
    }
    for (const QString &resource : std::as_const(*references)) {
        if (!PackageArchive::safeMember(resource) || !resource.startsWith(QStringLiteral("assets/")))
            return fail(error, QStringLiteral("阅读数据包含非法资源引用：%1").arg(resource));
        if (!safeFile(QDir(directory).filePath(resource)))
            warnings->append(QStringLiteral("%1：正式阅读资源缺失或不可读取（%2）。").arg(id, resource));
    }
    return true;
}

bool checkBookmarks(const QString &directory, const QString &id, bool *protectedBookmarks,
                    QStringList *warnings, QString *error, QByteArray *digest = nullptr,
                    int pageCount = -1, const QSizeF *pageSizes = nullptr)
{
    const QString path = QDir(directory).filePath(BookmarksFile);
    if (!hasEntry(path))
        return true;
    QJsonObject root;
    if (!readBoundedJson(path, &root, error, digest)
        || !checkHeader(root, QStringLiteral("pano-bookmarks"), error, path))
        return false;
    if (root.value(QStringLiteral("book_id")) != id)
        return fail(error, QStringLiteral("无法确认书签的书籍归属：%1").arg(path));
    if (!LibraryStore::validateBookmarkEntries(root.value(QStringLiteral("bookmarks")), nullptr)) {
        warnings->append(QStringLiteral("%1：保留受保护的原始书签文件。").arg(id));
        *protectedBookmarks = true;
    } else if (pageCount >= 0) {
        for (const auto &entry : root.value(QStringLiteral("bookmarks")).toArray()) {
            const QJsonObject bookmark = entry.toObject();
            const int pageIndex = bookmark.value(QStringLiteral("page_index")).toInt(-1);
            bool invalid = pageIndex < 0 || pageIndex >= pageCount;
            if (!invalid && pageSizes) {
                const QJsonObject position = bookmark.value(QStringLiteral("position")).toObject();
                const qreal x = position.value(QStringLiteral("x")).toDouble();
                const qreal y = position.value(QStringLiteral("y")).toDouble();
                const QSizeF page = pageSizes[pageIndex];
                constexpr qreal tolerance = 0.01;
                invalid = !std::isfinite(x) || !std::isfinite(y) || page.width() <= 0.0 || page.height() <= 0.0
                    || x < -tolerance || y < -tolerance
                    || x > page.width() + tolerance || y > page.height() + tolerance;
            }
            if (invalid) {
                warnings->append(QStringLiteral("%1：书签页码或位置超出现有 PDF，已暂停书签编辑并保留原始书签文件。").arg(id));
                *protectedBookmarks = true;
                break;
            }
        }
    }
    return true;
}

void collectState(const QDir &root, const QString &relative, const QString &id,
                  QVector<ArchiveInput> *files, QStringList *warnings)
{
    const QString path = root.filePath(relative);
    const QString parent = QFileInfo(path).absolutePath();
    if (!hasEntry(path) && (!hasEntry(parent) || canonicalPath(parent)))
        return;

    QJsonObject raw;
    LibraryData data;
    QString reason;
    const auto decode = relative == ReadingFile ? LibraryStore::decodeReading : LibraryStore::decodeHistory;
    if (!readBoundedJson(path, &raw, &reason) || !decode(raw, &data, &reason)) {
        warnings->append(QStringLiteral("已省略 %1 中的辅助状态。%2").arg(relative, reason));
        return;
    }
    const QJsonValue entry = raw.value(QStringLiteral("books")).toObject().value(id);
    if (!entry.isUndefined()) {
        raw.insert(QStringLiteral("books"), QJsonObject{{id, entry}});
        files->append({relative, {}, QJsonDocument(raw).toJson(), {}});
    }
}

QJsonObject bookDescription(const BookDocument &document, const QString &directory, ExchangeMode mode)
{
    const bool full = mode == ExchangeMode::Full;
    QJsonObject source{
        {QStringLiteral("mode"), importModeToString(document.mode)},
        {QStringLiteral("sha256"), document.sha256},
        {QStringLiteral("size_bytes"), document.sizeBytes},
        {QStringLiteral("included"), full},
        {QStringLiteral("archive_path"), full ? QJsonValue(directory + QLatin1Char('/') + SourceFile)
                                              : QJsonValue(QJsonValue::Null)}
    };
    if (!document.sourcePathHint.isEmpty() || !document.sourcePath.isEmpty())
        source.insert(QStringLiteral("original_path"), document.sourcePathHint.isEmpty()
            ? document.sourcePath : document.sourcePathHint);
    return {{QStringLiteral("book_id"), document.id}, {QStringLiteral("directory"), directory},
            {QStringLiteral("source"), source}};
}

bool collectBook(const ExchangeSnapshot &snapshot, const BookInfo &book, const QString &memberDirectory,
                 ExchangeMode mode, bool includeHistory, QVector<ArchiveInput> *files,
                 QJsonObject *description, QStringList *warnings, QString *error)
{
    const QString directory = QDir(snapshot.root).filePath(book.directory);
    if (!isSafeLibraryRelativePath(book.directory) || !book.directory.startsWith(QStringLiteral("books/"))
        || QDir::cleanPath(book.directory) != book.directory
        || !canonicalPath(directory) || !isPathInside(directory, snapshot.root)
        || !PackageArchive::safeMember(memberDirectory))
        return fail(error, QStringLiteral("书籍目录缺失或不安全：%1").arg(book.directory));
    const QDir bookDir(directory);
    QJsonObject raw;
    BookDocument document;
    if (!LibraryStore::inspectDocument(bookDir.filePath(DocumentFile), &raw, &document, error))
        return false;
    if (!stableId(book.id) || document.id != book.id || document.fingerprint != book.fingerprint)
        return fail(error, QStringLiteral("书籍清单身份或指纹变化：%1").arg(book.directory));
    QSet<QString> references;
    bool protectedReading = false;
    bool protectedBookmarks = false;
    QByteArray annotationHash;
    QByteArray bookmarkHash;
    if (!checkReading(directory, book.id, &references, &protectedReading, warnings, error, nullptr, -1, &annotationHash)
        || !checkBookmarks(directory, book.id, &protectedBookmarks, warnings, error, &bookmarkHash))
        return false;
    const auto drafts = snapshot.draftAssets.value(book.id);
    if ((protectedReading || protectedBookmarks) && !drafts.isEmpty())
        return fail(error, QStringLiteral("受保护数据无法确认草稿资源归属，请先明确处理此书的编辑草稿。"));

    const auto append = [&](const QString &relative, const QByteArray &digest = QByteArray()) {
        const QString path = bookDir.filePath(relative);
        if (!safeFile(path))
            return fail(error, QStringLiteral("正式书籍文件不可安全读取：%1").arg(path));
        files->append({memberDirectory + QLatin1Char('/') + relative, path, {}, QString::fromLatin1(digest.toHex())});
        return true;
    };
    if (!append(DocumentFile, document.fingerprint)
        || (!annotationHash.isEmpty() && !append(AnnotationsFile, annotationHash))
        || (!bookmarkHash.isEmpty() && !append(BookmarksFile, bookmarkHash))
        || (hasEntry(bookDir.filePath(CoverFile)) && !append(CoverFile)))
        return false;
    const QString assets = bookDir.filePath(QStringLiteral("assets"));
    if (hasEntry(assets)) {
        if (!QFileInfo(assets).isDir() || !canonicalPath(assets))
            return fail(error, QStringLiteral("正式资源目录不安全：%1").arg(assets));
        QDirIterator iterator(assets, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                              QDirIterator::Subdirectories);
        while (iterator.hasNext()) {
            const QFileInfo entry(iterator.next());
            const QString relative = bookDir.relativeFilePath(entry.absoluteFilePath());
            if (entry.isSymLink() || !PackageArchive::safeMember(relative))
                return fail(error, QStringLiteral("正式资源目录存在非法条目：%1").arg(relative));
            if (document.mode == ImportMode::Copy && document.sourcePath == relative)
                continue;
            if (!entry.isDir() && (!drafts.contains(relative) || references.contains(relative)) && !append(relative))
                return false;
        }
    }
    if (includeHistory) {
        const auto backups = bookDir.entryList({QStringLiteral("*.bak")}, QDir::Files | QDir::System);
        for (const QString &backup : backups) {
            if (recognizedBackup(backup) && !append(backup))
                return false;
        }
    }
    if (mode == ExchangeMode::Full) {
        const QString source = QFileInfo(book.pdfPath).canonicalFilePath();
        if (!book.sourceAvailable || source.isEmpty() || !safeFile(source)
            || QFileInfo(source).size() != document.sizeBytes)
            return fail(error, QStringLiteral("完整归档需要内容一致的源 PDF，请重新定位或使用轻量方式：%1").arg(book.title));
        files->append({memberDirectory + QLatin1Char('/') + SourceFile, source, {}, document.sha256});
    }
    *description = bookDescription(document, memberDirectory, mode);
    return true;
}

bool expectedBookMember(const QString &relative, bool full)
{
    return relative == DocumentFile || relative == AnnotationsFile || relative == BookmarksFile
        || relative == CoverFile || (full && relative == SourceFile)
        || relative.startsWith(QStringLiteral("assets/")) || recognizedBackup(relative);
}

bool validatePackageBook(const QDir &stage, const QJsonObject &description, bool full,
                         BookPackage *book, QString *error, bool importContext = false)
{
    const QString directory = description.value(QStringLiteral("directory")).toString();
    const QString id = description.value(QStringLiteral("book_id")).toString();
    if (!PackageArchive::safeMember(directory) || !stableId(id))
        return fail(error, QStringLiteral("归档书籍目录或 ID 无效。"));
    book->directory = stage.filePath(directory);
    QJsonObject raw;
    if (!LibraryStore::inspectDocument(QDir(book->directory).filePath(DocumentFile), &raw, &book->document, error))
        return false;
    const QJsonObject source = description.value(QStringLiteral("source")).toObject();
    const auto included = source.value(QStringLiteral("included"));
    if (book->document.id != id || source.value(QStringLiteral("sha256")) != book->document.sha256
        || source.value(QStringLiteral("size_bytes")).toInteger(-1) != book->document.sizeBytes
        || source.value(QStringLiteral("mode")) != importModeToString(book->document.mode)
        || !included.isBool() || included.toBool() != full)
        return fail(error, QStringLiteral("归档源绑定与书籍清单不一致：%1").arg(directory));
    const auto pdfPath = source.value(QStringLiteral("archive_path"));
    if (full) {
        const QString relative = directory + QLatin1Char('/') + SourceFile;
        const QString absolute = stage.filePath(relative);
        if (pdfPath != relative || QFileInfo(absolute).size() != book->document.sizeBytes
            || QString::fromLatin1(sha256File(absolute).toHex()) != book->document.sha256)
            return fail(error, QStringLiteral("归档源 PDF 内容与书籍不一致：%1").arg(directory));
    } else if (!pdfPath.isNull() || (book->document.mode == ImportMode::Copy
        && hasEntry(QDir(book->directory).filePath(book->document.sourcePath)))) {
        return fail(error, QStringLiteral("轻量模式不得包含源 PDF。"));
    }

    QSet<QString> references;
    QVector<QSizeF> pageSizes;
    bool pdfGeometryChecked = false;
    if (full) {
        QPdfDocument pdf;
        pdf.load(stage.filePath(pdfPath.toString()));
        if (pdf.error() != QPdfDocument::Error::None || pdf.pageCount() <= 0) {
            // The archive integrity was verified above.  A PDF that this Qt
            // build cannot parse must not make the package unimportable; its
            // reading data is imported protected until the PDF can be read.
            if (importContext)
                book->warnings.append(QStringLiteral("%1：完整包中的 PDF 无法读取以核对阅读数据，阅读数据将保持受保护状态。").arg(directory));
        } else {
            pageSizes.reserve(pdf.pageCount());
            for (int page = 0; page < pdf.pageCount(); ++page)
                pageSizes.append(pdf.pagePointSize(page));
            pdfGeometryChecked = true;
        }
    } else if (importContext && (hasEntry(QDir(book->directory).filePath(AnnotationsFile))
               || hasEntry(QDir(book->directory).filePath(BookmarksFile)))) {
        book->warnings.append(QStringLiteral("%1：轻量包未包含源 PDF，标注与书签的页面范围将在重新绑定源文件后核对。").arg(directory));
    }
    const QSizeF *pages = pageSizes.isEmpty() ? nullptr : pageSizes.constData();
    const int pageCount = pages ? int(pageSizes.size()) : -1;
    if (!checkReading(book->directory, id, &references, &book->protectedReading, &book->warnings, error,
                      pages, pageCount)
        || !checkBookmarks(book->directory, id, &book->protectedBookmarks, &book->warnings, error,
                           nullptr, pageCount, pages))
        return false;
    if (full && !pdfGeometryChecked)
        book->protectedReading = true;

    QJsonObject binding = raw.value(QStringLiteral("source")).toObject();
    if (full) {
        binding.insert(QStringLiteral("mode"), QStringLiteral("copy"));
        binding.insert(QStringLiteral("path"), SourceFile);
        if (book->document.mode != ImportMode::Copy || book->document.sourcePath != SourceFile)
            binding.remove(QStringLiteral("path_hint"));
    } else if (book->document.mode == ImportMode::Reference) {
        binding.insert(QStringLiteral("path"), QJsonValue(QJsonValue::Null));
        const QString hint = book->document.sourcePathHint.isEmpty()
            ? book->document.sourcePath : book->document.sourcePathHint;
        if (!hint.isEmpty())
            binding.insert(QStringLiteral("path_hint"), hint);
    }
    if (binding != raw.value(QStringLiteral("source")).toObject()) {
        raw.insert(QStringLiteral("source"), binding);
        if (!writeJsonObjectAtomic(QDir(book->directory).filePath(DocumentFile), raw, error))
            return false;
    }
    return LibraryStore::inspectDocument(QDir(book->directory).filePath(DocumentFile), &raw, &book->document, error);
}

QStringList formalMembers(const QString &directory)
{
    const QDir base(directory);
    QStringList names;
    for (const auto &relative : {AnnotationsFile, BookmarksFile, CoverFile}) {
        if (hasEntry(base.filePath(relative)))
            names.append(relative);
    }
    QDirIterator files(base.filePath(QStringLiteral("assets")), QDir::Files | QDir::Hidden | QDir::System,
                       QDirIterator::Subdirectories);
    while (files.hasNext())
        names.append(base.relativeFilePath(files.next()));
    names.sort(Qt::CaseSensitive);
    return names;
}

bool validateTarget(const QString &target, const ExchangeSnapshot &snapshot, QString *error)
{
    const QFileInfo file(target);
    const QString parent = file.absolutePath();
    if (isPathInside(parent, snapshot.root))
        return fail(error, QStringLiteral("请选择活动书库目录外的归档目标。"));
    for (QDir dir(parent);;) {
        if (dir.exists(IndexFile) && dir.exists(QStringLiteral("books")))
            return fail(error, QStringLiteral("归档目标不能位于受管理的书库。"));
        if (!dir.cdUp())
            return true;
    }
}

QJsonObject newManifest(const QString &format, ExchangeMode mode)
{
    QJsonObject root = makeHeader(format);
    root.insert(QStringLiteral("application_version"), Version::applicationVersion());
    root.insert(QStringLiteral("created_at"), utcNowIso());
    root.insert(QStringLiteral("mode"), mode == ExchangeMode::Full ? QStringLiteral("full") : QStringLiteral("light"));
    return root;
}

} // namespace

bool DataExchange::exportBook(const ExchangeSnapshot &snapshot, const QString &bookId, ExchangeMode mode,
                               const QString &target, bool includeHistory, bool allowWarnings,
                               QStringList *warnings, const ArchiveControl &control, QString *error)
{
    warnings->clear();
    if (!validateTarget(target, snapshot, error) || control.isCancelled())
        return false;
    const auto found = std::find_if(snapshot.books.cbegin(), snapshot.books.cend(),
        [&](const BookInfo &book) { return book.id == bookId; });
    if (found == snapshot.books.cend())
        return fail(error, QStringLiteral("快照中没有该书籍。"));
    PerformanceTimer collect("archive_collect_book");
    QVector<ArchiveInput> files;
    QJsonObject description;
    if (!collectBook(snapshot, *found, QStringLiteral("book"), mode, includeHistory, &files, &description, warnings, error))
        return false;
    collectState(QDir(snapshot.root), ReadingFile, bookId, &files, warnings);
    collectState(QDir(snapshot.root), HistoryFile, bookId, &files, warnings);
    if (!allowWarnings && !warnings->isEmpty())
        return fail(error, QStringLiteral("书籍包包含数据警告，需要确认后导出。"));
    QJsonObject manifest = newManifest(QStringLiteral("pano-book-package"), mode);
    manifest.insert(QStringLiteral("book_id"), bookId);
    manifest.insert(QStringLiteral("books"), QJsonArray{description});
    manifest.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(*warnings));
    collect.finish();
    ArchiveControl guarded = control;
    const QString index = QDir(snapshot.root).filePath(IndexFile);
    guarded.beforePublish = [&](QString *reason) {
        if (!safeFile(index) || sha256File(index) != snapshot.indexFingerprint)
            return fail(reason, QStringLiteral("归档期间书库索引发生变化，未发布书籍包。"));
        return !control.beforePublish || control.beforePublish(reason);
    };
    return PackageArchive::write(target, manifest, files, guarded, error);
}

bool DataExchange::prepareBook(const QString &archive, const QString &targetRoot, BookPackage *book,
                                const ArchiveControl &control, QString *error)
{
    auto staging = std::make_shared<QTemporaryDir>(QDir(targetRoot).filePath(QStringLiteral(".pano-import-XXXXXX")));
    if (!staging->isValid())
        return fail(error, QStringLiteral("无法创建同一文件系统中的导入暂存目录。"));
    QJsonObject manifest;
    if (!PackageArchive::unpack(archive, staging->path(), &manifest, control, error))
        return false;
    const bool full = manifest.value(QStringLiteral("mode")) == QLatin1String("full");
    const auto books = manifest.value(QStringLiteral("books")).toArray();
    const auto description = books.isEmpty() ? QJsonObject() : books.first().toObject();
    const QString id = description.value(QStringLiteral("book_id")).toString();
    if (manifest.value(QStringLiteral("format")) != QLatin1String("pano-book-package")
        || books.size() != 1 || manifest.value(QStringLiteral("book_id")) != id
        || description.value(QStringLiteral("directory")) != QLatin1String("book"))
        return fail(error, QStringLiteral("请选择有效的单书数据包。"));
    for (const auto &entry : manifest.value(QStringLiteral("files")).toArray()) {
        const QString path = entry.toObject().value(QStringLiteral("path")).toString();
        if (path != ReadingFile && path != HistoryFile
            && (!path.startsWith(QStringLiteral("book/")) || !expectedBookMember(path.mid(5), full)))
            return fail(error, QStringLiteral("书籍包包含不支持的文件：%1").arg(path));
    }

    BookPackage candidate;
    const QDir root(staging->path());
    if (!validatePackageBook(root, description, full, &candidate, error, true))
        return false;
    LibraryData data;
    if (hasEntry(root.filePath(ReadingFile))) {
        if (!LibraryStore::loadReadingFile(root.filePath(ReadingFile), &data, error))
            return false;
        if (data.reading.size() != 1 || !data.reading.contains(id))
            return fail(error, QStringLiteral("归档阅读位置不属于该书。"));
        candidate.reading = data.reading.value(id);
    }
    if (hasEntry(root.filePath(HistoryFile))) {
        if (!LibraryStore::loadHistoryFile(root.filePath(HistoryFile), &data, error))
            return false;
        if (data.history.size() != 1 || !data.history.contains(id))
            return fail(error, QStringLiteral("归档阅读历史不属于该书。"));
        candidate.history = data.history.value(id);
    }
    candidate.staging = std::move(staging);
    *book = std::move(candidate);
    return !control.isCancelled();
}

bool DataExchange::sameBook(const BookPackage &incoming, const QString &activeBookDirectory)
{
    QJsonObject target;
    QJsonObject existing;
    BookDocument incomingDocument;
    BookDocument activeDocument;
    if (!LibraryStore::inspectDocument(QDir(incoming.directory).filePath(DocumentFile), &target, &incomingDocument, nullptr)
        || !LibraryStore::inspectDocument(QDir(activeBookDirectory).filePath(DocumentFile), &existing, &activeDocument, nullptr)
        || incomingDocument.id != incoming.document.id || activeDocument.id != incoming.document.id)
        return false;
    const auto removeBinding = [](QJsonObject &root) {
        auto source = root.value(QStringLiteral("source")).toObject();
        source.remove(QStringLiteral("mode"));
        source.remove(QStringLiteral("path"));
        source.remove(QStringLiteral("path_hint"));
        root.insert(QStringLiteral("source"), source);
        root.remove(QStringLiteral("imported_at"));
    };
    removeBinding(target);
    removeBinding(existing);
    if (target != existing)
        return false;
    const QStringList files = formalMembers(incoming.directory);
    if (files != formalMembers(activeBookDirectory))
        return false;
    for (const QString &member : files) {
        const QString a = QDir(incoming.directory).filePath(member);
        const QString b = QDir(activeBookDirectory).filePath(member);
        if (!safeFile(a) || !safeFile(b))
            return false;
        const QByteArray left = sha256File(a);
        if (left.isEmpty() || left != sha256File(b))
            return false;
    }
    return true;
}

bool DataExchange::remapBook(BookPackage *package, const QString &newId, QString *error)
{
    if (package->protectedReading || package->protectedBookmarks || !stableId(newId))
        return fail(error, QStringLiteral("受保护的阅读数据无法安全改为新书籍 ID。"));
    const QDir directory(package->directory);
    const QList<std::pair<QString, QString>> headers{
        {DocumentFile, QStringLiteral("pano-document")},
        {AnnotationsFile, QStringLiteral("pano-annotations")},
        {BookmarksFile, QStringLiteral("pano-bookmarks")}
    };
    for (const auto &[file, format] : headers) {
        const QString path = directory.filePath(file);
        if (!hasEntry(path))
            continue;
        QJsonObject raw;
        if (!readBoundedJson(path, &raw, error) || !checkHeader(raw, format, error, path))
            return false;
        const QString field = file == DocumentFile ? QStringLiteral("id") : QStringLiteral("book_id");
        if (raw.value(field) != package->document.id)
            return fail(error, QStringLiteral("重映射前发现不一致的书籍归属：%1").arg(file));
        raw.insert(field, newId);
        if (!writeJsonObjectAtomic(path, raw, error))
            return false;
    }
    package->document.id = newId;
    return true;
}

namespace {

bool auxiliaryBookReferences(const LibraryData &index, const LibraryData &auxiliary)
{
    for (const auto &shelf : auxiliary.shelves) {
        for (const QString &id : shelf.bookIds) {
            if (!index.book(id))
                return false;
        }
    }
    for (auto it = auxiliary.reading.constBegin(); it != auxiliary.reading.constEnd(); ++it) {
        if (!index.book(it.key()))
            return false;
    }
    for (auto it = auxiliary.history.constBegin(); it != auxiliary.history.constEnd(); ++it) {
        if (!index.book(it.key()))
            return false;
    }
    return true;
}

bool inspectAuxiliary(const QDir &root, const LibraryData &index, QStringList *warnings,
                      QVector<ArchiveInput> *inputs, QString *error, bool diagnosticOnly = false)
{
    using Decoder = bool (*)(const QJsonObject &, LibraryData *, QString *);
    const struct {
        QString relative;
        QString format;
        Decoder decode;
    } sidecars[] = {
        {ShelvesFile, QStringLiteral("pano-bookshelves"), LibraryStore::decodeShelves},
        {ReadingFile, QStringLiteral("pano-reading-state"), LibraryStore::decodeReading},
        {HistoryFile, QStringLiteral("pano-reading-history"), LibraryStore::decodeHistory}
    };
    for (const auto &[relative, format, decode] : sidecars) {
        const QString path = root.filePath(relative);
        const QString parent = QFileInfo(path).absolutePath();
        if (hasEntry(parent) && (!QFileInfo(parent).isDir() || !QFileInfo(parent).isReadable() || !canonicalPath(parent)))
            return fail(error, QStringLiteral("正式书库文件的上级路径不安全：%1").arg(relative));
        if (!hasEntry(path)) {
            if (relative == ShelvesFile)
                warnings->append(QStringLiteral("书架文件缺失，归档保留缺失状态：%1").arg(relative));
            continue;
        }
        QJsonObject object;
        QByteArray digest;
        if (!readBoundedJson(path, &object, error, inputs ? &digest : nullptr)
            || !checkHeader(object, format, error, path)) {
            if (inputs || !diagnosticOnly)
                return false;
            if (error)
                warnings->append(*error);
            continue;
        }
        LibraryData auxiliary;
        QString reason;
        if (!decode(object, &auxiliary, &reason) || !auxiliaryBookReferences(index, auxiliary))
            warnings->append(QStringLiteral("原样保留有异常的 %1。%2").arg(relative, reason));
        if (inputs)
            inputs->append({relative, path, {}, QString::fromLatin1(digest.toHex())});
    }
    return true;
}

bool loadPackageIndex(const QDir &root, const QString &id, LibraryData *index, QString *error,
                      bool requirePortablePaths = true)
{
    const QString path = root.filePath(IndexFile);
    if (!safeFile(path) || QFileInfo(path).size() > 64 * 1024 * 1024 || !stableId(id))
        return fail(error, QStringLiteral("归档书库索引的路径或身份无效。"));
    if (!LibraryStore::loadLibraryFile(path, index, error))
        return false;
    if (index->id != id)
        return fail(error, QStringLiteral("归档书库索引的书库 ID 不匹配。"));
    for (const auto &book : index->books) {
        if (!stableId(book.id) || !book.directory.startsWith(QStringLiteral("books/"))
            || (requirePortablePaths && !PackageArchive::safeMember(book.directory)))
            return fail(error, QStringLiteral("书库索引含无效书籍 ID 或目录：%1").arg(book.directory));
    }
    return true;
}

bool stageLibraryContents(const QDir &root, const QJsonObject &manifest,
                          QStringList *warnings, const ArchiveControl &control, QString *error)
{
    const QString id = manifest.value(QStringLiteral("library_id")).toString();
    const bool full = manifest.value(QStringLiteral("mode")) == QLatin1String("full");
    LibraryData index;
    if (!loadPackageIndex(root, id, &index, error)
        || !inspectAuxiliary(root, index, warnings, nullptr, error))
        return false;

    QHash<QString, QString> directories;
    for (const auto &record : index.books)
        directories.insert(record.directory, record.id);
    const auto descriptions = manifest.value(QStringLiteral("books"));
    if (!descriptions.isArray() || descriptions.toArray().size() != index.books.size())
        return fail(error, QStringLiteral("书籍清单与书库索引数量不一致。"));
    QSet<QString> seen;
    for (const auto &value : descriptions.toArray()) {
        if (control.isCancelled())
            return fail(error, QStringLiteral("已取消书库恢复。"));
        const auto entry = value.toObject();
        const QString directory = entry.value(QStringLiteral("directory")).toString();
        if (!directories.contains(directory) || seen.contains(directory)
            || entry.value(QStringLiteral("book_id")) != directories.value(directory))
            return fail(error, QStringLiteral("书库备份清单中有重复或不匹配的目录及书籍身份。"));
        seen.insert(directory);
        BookPackage book;
        if (!validatePackageBook(root, entry, full, &book, error))
            return false;
        *warnings += book.warnings;
    }
    for (const auto &entry : manifest.value(QStringLiteral("files")).toArray()) {
        const QString path = entry.toObject().value(QStringLiteral("path")).toString();
        if (path == IndexFile || path == QStringLiteral("shelves/shelves.json")
            || path == ReadingFile || path == HistoryFile)
            continue;
        bool recognized = false;
        for (qsizetype slash = path.lastIndexOf(QLatin1Char('/')); slash > 0;
             slash = path.lastIndexOf(QLatin1Char('/'), slash - 1)) {
            if (directories.contains(path.left(slash))) {
                recognized = expectedBookMember(path.mid(slash + 1), full);
                break;
            }
        }
        if (!recognized)
            return fail(error, QStringLiteral("书库包含不属于任何书籍的成员：%1").arg(path));
    }
    return true;
}

bool transactionsClear(const QDir &root)
{
    for (const auto &name : {QStringLiteral(".pending-delete"), QStringLiteral(".pending-import")}) {
        const QFileInfo dir(root.filePath(name));
        if (dir.isSymLink() || (dir.exists() && (!dir.isDir() || !QDir(dir.absoluteFilePath())
            .entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty())))
            return false;
    }
    return true;
}

} // namespace

bool DataExchange::backupLibrary(const ExchangeSnapshot &snapshot, ExchangeMode mode, const QString &target,
                                  bool allowWarnings, QStringList *warnings,
                                  const ArchiveControl &control, QString *error)
{
    warnings->clear();
    if (!validateTarget(target, snapshot, error))
        return false;
    const QDir source(snapshot.root);
    if (!transactionsClear(source))
        return fail(error, QStringLiteral("书库尚有未解决的事务。"));
    LibraryData index;
    if (!loadPackageIndex(source, snapshot.libraryId, &index, error))
        return false;
    if (index.books.size() != snapshot.books.size())
        return fail(error, QStringLiteral("书库索引与快照的书籍范围不一致。"));

    PerformanceTimer collect("archive_collect_library");
    QVector<ArchiveInput> inputs{{IndexFile, source.filePath(IndexFile), {},
        QString::fromLatin1(snapshot.indexFingerprint.toHex())}};
    if (!inspectAuxiliary(source, index, warnings, &inputs, error))
        return false;
    QJsonArray descriptions;
    for (const BookInfo &book : snapshot.books) {
        if (control.isCancelled())
            return fail(error, QStringLiteral("已取消书库备份。"));
        const auto *record = index.book(book.id);
        if (!record || record->directory != book.directory)
            return fail(error, QStringLiteral("书籍索引与快照身份不符：%1").arg(book.id));
        QJsonObject description;
        if (!collectBook(snapshot, book, book.directory, mode, true, &inputs, &description, warnings, error))
            return false;
        descriptions.append(description);
    }
    if (!allowWarnings && !warnings->isEmpty())
        return fail(error, QStringLiteral("书库备份包含数据警告，需要确认后导出。"));
    QJsonObject manifest = newManifest(QStringLiteral("pano-library-backup"), mode);
    manifest.insert(QStringLiteral("library_id"), snapshot.libraryId);
    manifest.insert(QStringLiteral("books"), descriptions);
    manifest.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(*warnings));

    collect.finish();
    ArchiveControl guarded = control;
    guarded.beforePublish = [&](QString *reason) {
        if (!transactionsClear(source))
            return fail(reason, QStringLiteral("书库事务状态已变化，未发布备份。"));
        QVector<ArchiveInput> current;
        QStringList ignored;
        if (!inspectAuxiliary(source, index, &ignored, &current, reason))
            return false;
        for (const BookInfo &book : snapshot.books) {
            if (control.isCancelled())
                return fail(reason, QStringLiteral("已取消书库备份。"));
            QJsonObject description;
            if (!collectBook(snapshot, book, book.directory, mode, true, &current, &description, &ignored, reason))
                return false;
        }
        if (current.size() + 1 != inputs.size())
            return fail(reason, QStringLiteral("备份期间正式文件集合已变化。"));
        QHash<QString, QString> byName;
        for (const ArchiveInput &entry : std::as_const(current))
            byName.insert(entry.member, entry.filePath);
        for (qsizetype i = 1; i < inputs.size(); ++i) {
            if (byName.value(inputs.at(i).member) != inputs.at(i).filePath)
                return fail(reason, QStringLiteral("备份期间正式文件集合已变化。"));
        }
        return !control.beforePublish || control.beforePublish(reason);
    };
    return PackageArchive::write(target, manifest, inputs, guarded, error);
}

bool DataExchange::restoreLibrary(const QString &archive, const QString &destination, bool independent,
                                   bool allowWarnings, QStringList *warnings,
                                   const ArchiveControl &control, QString *error, const QJsonObject &expectedManifest)
{
    warnings->clear();
    const QFileInfo target(destination);
    const QString parent = target.absolutePath();
    if (target.exists() || target.isSymLink() || !canonicalPath(parent)
        || !PackageArchive::safeMember(target.fileName()))
        return fail(error, QStringLiteral("还原目标必须是安全且尚不存在的新目录。"));
    for (QDir dir(parent);;) {
        if (dir.exists(IndexFile) && dir.exists(QStringLiteral("books")))
            return fail(error, QStringLiteral("不能将书库恢复到另一书库的管理目录中。"));
        if (!dir.cdUp())
            break;
    }
    QTemporaryDir staged(QDir(parent).filePath(QStringLiteral(".pano-restore-XXXXXX")));
    if (!staged.isValid())
        return fail(error, QStringLiteral("无法创建还原暂存目录。"));
    QJsonObject manifest;
    const QDir newRoot(staged.path());
    if (!PackageArchive::unpack(archive, staged.path(), &manifest, control, error))
        return false;
    if (manifest.value(QStringLiteral("format")) != QLatin1String("pano-library-backup"))
        return fail(error, QStringLiteral("归档不是书库备份。"));
    if (!expectedManifest.isEmpty() && manifest != expectedManifest)
        return fail(error, QStringLiteral("备份在预览确认后发生变化，请重新选择。"));
    for (const auto &warning : manifest.value(QStringLiteral("warnings")).toArray()) {
        if (warning.isString())
            warnings->append(warning.toString());
    }
    PerformanceTimer relationships("archive_restore_validate_models");
    if (!stageLibraryContents(newRoot, manifest, warnings, control, error))
        return false;
    warnings->removeDuplicates();
    if (!allowWarnings && !warnings->isEmpty())
        return fail(error, QStringLiteral("书库备份含诊断警告，请确认后恢复。"));
    if (!newRoot.mkpath(QStringLiteral("books")) || !newRoot.mkpath(QStringLiteral("state")))
        return fail(error, QStringLiteral("无法完成恢复目录结构。"));
    if (independent) {
        const QString index = newRoot.filePath(IndexFile);
        QJsonObject raw;
        if (!readBoundedJson(index, &raw, error)
            || !checkHeader(raw, QStringLiteral("pano-library"), error, index))
            return false;
        raw.insert(QStringLiteral("id"), newStableId());
        if (!writeJsonObjectAtomic(index, raw, error))
            return false;
    }
    relationships.finish();
    PerformanceTimer publish("archive_restore_publish");
    QFileInfo latest(destination);
    if (control.isCancelled() || latest.exists() || latest.isSymLink()
        || !canonicalPath(parent) || !QDir().rename(staged.path(), latest.absoluteFilePath()))
        return fail(error, QStringLiteral("恢复取消或无法发布，目标必须仍不存在。"));
    staged.setAutoRemove(false);
    return true;
}

namespace {

void addIssue(DataCheck &result, const ExchangeSnapshot &snapshot, const QString &book,
              const QString &code, DataSeverity severity, const QString &path, const QString &reason,
              QVector<DataOperation> affects = {})
{
    result.issues.append({code, severity, snapshot.libraryId, book, path, reason, std::move(affects)});
}

void countStoredBook(const ExchangeSnapshot &snapshot, const BookInfo &book, const QDir &directory,
                     DataCheck &result, const ArchiveControl &control)
{
    QDirIterator files(directory.absolutePath(), QDir::AllEntries | QDir::Hidden | QDir::System
                       | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (!control.isCancelled() && files.hasNext()) {
        const QFileInfo file(files.next());
        if (!file.isReadable() || file.isSymLink() || (!file.isFile() && !file.isDir())) {
            result.storage.incomplete = true;
            addIssue(result, snapshot, book.id, QStringLiteral("storage.unreadable"), DataSeverity::Warning,
                file.absoluteFilePath(), QStringLiteral("未统计链接、不可读取的目录或特殊文件。"));
            continue;
        }
        if (file.isDir())
            continue;
        const QString relative = directory.relativeFilePath(file.absoluteFilePath());
        const qint64 size = file.size();
        if (relative == DocumentFile || relative == AnnotationsFile || relative == BookmarksFile)
            result.storage.reading += size;
        else if (relative == CoverFile)
            result.storage.covers += size;
        else if (recognizedBackup(relative))
            result.storage.protocolBackups += size;
        else if (relative.startsWith(QStringLiteral("assets/")))
            result.storage.assets += size;
        else if (relative.startsWith(QStringLiteral("export/")))
            result.storage.reports += size;
        else if (relative.startsWith(QStringLiteral(".pano-")))
            result.storage.temporary += size;
        else if (file.suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0
                 || (book.mode == ImportMode::Copy && relative == book.sourcePath))
            result.storage.pdf += size;
        else
            result.storage.other += size;
    }
}

void checkOrphanDirectories(const ExchangeSnapshot &snapshot, const LibraryData &index, DataCheck &result,
                            bool countStorage, const ArchiveControl &control)
{
    const QDir root(snapshot.root);
    for (const QString &name : {QStringLiteral(".pending-delete"), QStringLiteral(".pending-import")}) {
        const QString absolute = root.filePath(name);
        if (!hasEntry(absolute))
            continue;
        const QDir directory(absolute);
        if (!canonicalPath(absolute) || !QFileInfo(absolute).isDir()
            || !directory.entryList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty()) {
            addIssue(result, snapshot, {}, QStringLiteral("library.pending_transaction"), DataSeverity::Warning,
                absolute, QStringLiteral("含待检查的事务或目录。请保留原件并查看诊断。"),
                {DataOperation::ExportFull, DataOperation::ExportLight});
        }
    }
    QSet<QString> used;
    for (const auto &book : index.books)
        used.insert(book.directory.section(QLatin1Char('/'), 1, 1));
    const QDir books(root.filePath(QStringLiteral("books")));
    for (const QFileInfo &dir : books.entryInfoList(QDir::Dirs | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot)) {
        if (!used.contains(dir.fileName())) {
            addIssue(result, snapshot, {}, QStringLiteral("library.orphan_book_directory"), DataSeverity::Warning,
                dir.absoluteFilePath(), QStringLiteral("书籍目录没有索引记录。请保留并检查归属。"));
        }
    }
    if (!countStorage)
        return;
    for (const QString &relative : {IndexFile, ReadingFile, HistoryFile, QStringLiteral("shelves/shelves.json")}) {
        const QString path = root.filePath(relative);
        if (safeFile(path))
            result.storage.reading += QFileInfo(path).size();
        else if (hasEntry(path))
            result.storage.incomplete = true;
    }
    const QFileInfoList temporary = root.entryInfoList(
        {QStringLiteral(".pending-*"), QStringLiteral(".pano-import-*"), QStringLiteral(".pano-restore-*")},
        QDir::Dirs | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QFileInfo &path : temporary) {
        if (control.isCancelled())
            return;
        if (!path.isDir() || !canonicalPath(path.absoluteFilePath())) {
            result.storage.incomplete = true;
            continue;
        }
        QDirIterator entries(path.absoluteFilePath(), QDir::Files | QDir::System | QDir::Hidden,
                             QDirIterator::Subdirectories);
        while (!control.isCancelled() && entries.hasNext()) {
            const QFileInfo file(entries.next());
            if (file.isFile() && file.isReadable() && !file.isSymLink())
                result.storage.temporary += file.size();
            else
                result.storage.incomplete = true;
        }
    }
}

} // namespace

DataCheck DataExchange::check(const ExchangeSnapshot &snapshot, bool full, bool storage,
                               bool wholeLibrary, const ArchiveControl &control)
{
    DataCheck result;
    const QDir root(snapshot.root);
    LibraryData index;
    QString error;
    if (!loadPackageIndex(root, snapshot.libraryId, &index, &error, false)) {
        addIssue(result, snapshot, {}, QStringLiteral("library.index_invalid"), DataSeverity::Blocking,
            root.filePath(IndexFile), error, {DataOperation::ExportFull, DataOperation::ExportLight});
        result.storage.incomplete = true;
        return result;
    }
    QStringList auxiliaries;
    if (!inspectAuxiliary(root, index, &auxiliaries, nullptr, &error, true))
        auxiliaries.append(error);
    for (const auto &message : std::as_const(auxiliaries)) {
        addIssue(result, snapshot, {}, QStringLiteral("library.auxiliary"), DataSeverity::Error,
                 root.path(), message);
    }

    result.storage.books = snapshot.books.size();
    for (const auto &book : snapshot.books) {
        if (control.isCancelled()) {
            result.cancelled = true;
            break;
        }
        if (control.progress)
            control.progress(book.title, 0, 0);
        ++result.checked;
        result.storage.trashed += book.deleted ? 1 : 0;
        if (book.mode == ImportMode::Reference && book.documentValid && book.sourceAvailable)
            result.storage.mappedLogical += book.sourceActualSize;
        result.issues += book.issues;
        if (!PackageArchive::safeMember(book.directory))
            addIssue(result, snapshot, book.id, QStringLiteral("document.directory_not_portable"), DataSeverity::Warning,
                     book.directory, QStringLiteral("既有目录名称不能用于整库归档。可单独导出书籍包。"));
        const QString absolute = root.filePath(book.directory);
        const QDir directory(absolute);
        if (!canonicalPath(absolute) || !QFileInfo(absolute).isReadable()) {
            result.storage.incomplete = true;
            continue;
        }
        if (storage)
            countStoredBook(snapshot, book, directory, result, control);
        if (!full || !book.documentValid)
            continue;

        QVector<QSizeF> sizes;
        if (book.sourceAvailable) {
            PdfDocument pdf;
            QString reason;
            if (pdf.load(book.pdfPath, &reason, book.sha256)) {
                for (int page = 0; page < pdf.pageCount(); ++page)
                    sizes.append(pdf.pagePointSize(page));
            } else {
                const auto code = reason.contains(QStringLiteral("SHA-256"))
                    ? QStringLiteral("source.hash_mismatch") : QStringLiteral("source.read_failed");
                addIssue(result, snapshot, book.id, code, DataSeverity::Error, book.pdfPath, reason,
                         {DataOperation::ReadSource, DataOperation::ExportFull});
            }
        }
        if (control.isCancelled()) {
            result.cancelled = true;
            break;
        }
        if (sizes.isEmpty() && hasEntry(directory.filePath(AnnotationsFile))) {
            addIssue(result, snapshot, book.id, QStringLiteral("reading.geometry_unchecked"), DataSeverity::Information,
                directory.filePath(AnnotationsFile), QStringLiteral("原文不可用，未核对标注所在页与内容边界。"));
        }
        QSet<QString> references;
        bool protectedReading = false;
        QStringList readingWarnings;
        QString reason;
        if (!checkReading(absolute, book.id, &references, &protectedReading, &readingWarnings, &reason,
                          sizes.isEmpty() ? nullptr : sizes.constData(), sizes.isEmpty() ? -1 : int(sizes.size()))) {
            addIssue(result, snapshot, book.id, QStringLiteral("reading.identity_invalid"), DataSeverity::Error,
                directory.filePath(AnnotationsFile), reason, {DataOperation::EditReading, DataOperation::ExportFull,
                                                              DataOperation::ExportLight});
        } else {
            if (protectedReading) {
                addIssue(result, snapshot, book.id, QStringLiteral("reading.protected"), DataSeverity::Error,
                    directory.filePath(AnnotationsFile), QStringLiteral("格式、对象、几何或笔记关系异常，原件将保持受保护。"),
                    {DataOperation::EditReading});
            }
            for (const auto &message : std::as_const(readingWarnings)) {
                addIssue(result, snapshot, book.id, QStringLiteral("reading.validation"), DataSeverity::Warning,
                    directory.filePath(AnnotationsFile), message);
            }
        }
        QStringList bookmarkWarnings;
        bool protectedBookmarks = false;
        if (!checkBookmarks(absolute, book.id, &protectedBookmarks, &bookmarkWarnings, &reason, nullptr,
                            sizes.isEmpty() ? -1 : int(sizes.size()),
                            sizes.isEmpty() ? nullptr : sizes.constData()))
            bookmarkWarnings.append(reason);
        for (const auto &message : std::as_const(bookmarkWarnings)) {
            addIssue(result, snapshot, book.id, QStringLiteral("bookmarks.validation"), DataSeverity::Warning,
                directory.filePath(BookmarksFile), message);
        }
        for (const QString &relative : std::as_const(references)) {
            const QString path = directory.filePath(relative);
            if (!safeFile(path))
                continue;
            const QFileInfo file(path);
            QImageReader reader(path);
            if (file.size() > AnnotationImage::MaxBytes || !AnnotationImage::validSize(reader.size())
                || reader.read().isNull()) {
                addIssue(result, snapshot, book.id, QStringLiteral("reading.image_invalid"), DataSeverity::Warning,
                    path, QStringLiteral("被引用的图片无法安全解码。查看原文件或恢复可信备份。"));
            }
        }
        const QString cover = directory.filePath(CoverFile);
        if (hasEntry(cover) && (!safeFile(cover) || !AnnotationImage::validSize(QImageReader(cover).size()))) {
            addIssue(result, snapshot, book.id, QStringLiteral("cover.unusable"), DataSeverity::Warning, cover,
                QStringLiteral("封面无法读取，可从合法 PDF 恢复首页封面。"));
        }
    }
    if (wholeLibrary && (full || storage) && !control.isCancelled())
        checkOrphanDirectories(snapshot, index, result, storage, control);
    result.cancelled |= control.isCancelled();
    result.storage.incomplete |= result.cancelled;
    return result;
}

} // namespace pano
