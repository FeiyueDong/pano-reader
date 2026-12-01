#include "exchange/DataExchange.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>

#include "annotation/Annotation.h"
#include "common/JsonUtils.h"
#include "note/NoteDocumentExporter.h"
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

bool readBoundedJson(const QString &path, QJsonObject *root, QString *error)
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
    return true;
}

bool recognizedBackup(const QString &name)
{
    static const QRegularExpression backup(
        QStringLiteral("^(document\\.json\\.schema1|annotations\\.json\\.schema3)-[0-9a-f-]{36}\\.bak$"));
    return backup.match(name).hasMatch() && stableId(name.mid(name.lastIndexOf(QLatin1Char('.')) - 36, 36));
}

bool checkReading(const QString &directory, const QString &id, QSet<QString> *references,
                  bool *protectedReading, QStringList *warnings, QString *error, int pageCount = -1)
{
    const QString path = QDir(directory).filePath(AnnotationsFile);
    if (!hasEntry(path))
        return true;
    QJsonObject root;
    if (!readBoundedJson(path, &root, error))
        return false;
    if (root.value(QStringLiteral("format")) != QLatin1String("pano-annotations")
        || root.value(QStringLiteral("book_id")) != id)
        return fail(error, QStringLiteral("无法确认阅读数据的书籍归属：%1").arg(path));

    const int schema = root.value(QStringLiteral("schema_version")).toInt(-1);
    const auto entries = root.value(QStringLiteral("annotations"));
    const auto notes = root.value(QStringLiteral("notes"));
    const auto tree = root.value(QStringLiteral("note_tree"));
    bool valid = (schema == 3 || schema == 4) && entries.isArray() && notes.isArray() && tree.isArray();
    QSet<QString> annotationIds;
    for (const auto &entry : entries.toArray()) {
        const auto raw = entry.toObject();
        Annotation annotation;
        if (!Annotation::fromJson(raw, &annotation, nullptr) || annotationIds.contains(annotation.id)
            || (schema == 3 && (annotation.isContentType() || raw.contains(QStringLiteral("content"))))
            || (pageCount >= 0 && annotation.pageIndex >= pageCount)) {
            valid = false;
            continue;
        }
        annotationIds.insert(annotation.id);
        if (annotation.type == AnnotationType::Image)
            references->insert(annotation.content.asset);
        if (annotation.type == AnnotationType::Link
            && annotation.content.targetType == QLatin1String("file")
            && !QFileInfo(annotation.content.target).isFile())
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
        const auto assets = NoteDocumentExporter::referencedAssets(note.markdown);
        for (const QString &asset : assets)
            references->insert(asset);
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

bool checkBookmarks(const QString &directory, const QString &id, bool *protectedReading,
                    QStringList *warnings, QString *error)
{
    const QString path = QDir(directory).filePath(BookmarksFile);
    if (!hasEntry(path))
        return true;
    QJsonObject root;
    if (!readBoundedJson(path, &root, error))
        return false;
    if (root.value(QStringLiteral("format")) != QLatin1String("pano-bookmarks")
        || root.value(QStringLiteral("book_id")) != id)
        return fail(error, QStringLiteral("无法确认书签的书籍归属：%1").arg(path));
    if (root.value(QStringLiteral("schema_version")).toInt(-1) != 1
        || !root.value(QStringLiteral("bookmarks")).isArray()) {
        warnings->append(QStringLiteral("%1：保留受保护的原始书签文件。").arg(id));
        *protectedReading = true;
    }
    return true;
}

bool collectState(const QDir &root, const QString &relative, const QString &id,
                  QVector<ArchiveInput> *files, QString *error)
{
    const QString path = root.filePath(relative);
    if (!hasEntry(path))
        return true;
    QJsonObject raw;
    if (!readBoundedJson(path, &raw, error))
        return false;
    LibraryData data;
    const bool reading = relative == ReadingFile;
    if (!(reading ? LibraryStore::loadReadingFile(path, &data, error)
                  : LibraryStore::loadHistoryFile(path, &data, error)))
        return false;
    const QJsonValue entry = raw.value(QStringLiteral("books")).toObject().value(id);
    if (!entry.isUndefined()) {
        raw.insert(QStringLiteral("books"), QJsonObject{{id, entry}});
        files->append({relative, {}, QJsonDocument(raw).toJson(), {}});
    }
    return true;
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
    if (!canonicalPath(directory) || !isPathInside(directory, snapshot.root)
        || !PackageArchive::safeMember(book.directory))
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
    if (!checkReading(directory, book.id, &references, &protectedReading, warnings, error)
        || !checkBookmarks(directory, book.id, &protectedReading, warnings, error))
        return false;
    const auto drafts = snapshot.draftAssets.value(book.id);
    if (protectedReading && !drafts.isEmpty())
        return fail(error, QStringLiteral("受保护数据无法确认草稿资源归属，请先明确处理此书的编辑草稿。"));

    const auto append = [&](const QString &relative) {
        const QString path = bookDir.filePath(relative);
        if (!safeFile(path))
            return fail(error, QStringLiteral("正式书籍文件不可安全读取：%1").arg(path));
        files->append({memberDirectory + QLatin1Char('/') + relative, path, {}, {}});
        return true;
    };
    for (const auto &name : {DocumentFile, AnnotationsFile, BookmarksFile, CoverFile}) {
        if (hasEntry(bookDir.filePath(name)) && !append(name))
            return false;
    }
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
                         BookPackage *book, QString *error)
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
    if (!checkReading(book->directory, id, &references, &book->protectedReading, &book->warnings, error)
        || !checkBookmarks(book->directory, id, &book->protectedReading, &book->warnings, error))
        return false;

    QJsonObject binding = raw.value(QStringLiteral("source")).toObject();
    if (full) {
        binding.insert(QStringLiteral("mode"), QStringLiteral("copy"));
        binding.insert(QStringLiteral("path"), SourceFile);
        binding.remove(QStringLiteral("path_hint"));
    } else if (book->document.mode == ImportMode::Reference) {
        binding.insert(QStringLiteral("path"), QJsonValue(QJsonValue::Null));
        const QString hint = book->document.sourcePathHint.isEmpty()
            ? book->document.sourcePath : book->document.sourcePathHint;
        if (!hint.isEmpty())
            binding.insert(QStringLiteral("path_hint"), hint);
        raw.insert(QStringLiteral("schema_version"), 3);
    }
    if (binding != raw.value(QStringLiteral("source")).toObject() || raw.value(QStringLiteral("schema_version")).toInt() != book->document.schemaVersion) {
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
    return {{QStringLiteral("format"), format},
            {QStringLiteral("schema_version"), 1},
            {QStringLiteral("application_version"), QCoreApplication::applicationVersion()},
            {QStringLiteral("created_at"), utcNowIso()},
            {QStringLiteral("mode"), mode == ExchangeMode::Full ? QStringLiteral("full") : QStringLiteral("light")}};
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
    QVector<ArchiveInput> files;
    QJsonObject description;
    if (!collectBook(snapshot, *found, QStringLiteral("book"), mode, includeHistory, &files, &description, warnings, error)
        || !collectState(QDir(snapshot.root), ReadingFile, bookId, &files, error)
        || !collectState(QDir(snapshot.root), HistoryFile, bookId, &files, error))
        return false;
    if (!allowWarnings && !warnings->isEmpty())
        return fail(error, QStringLiteral("书籍包包含数据警告，需要确认后导出。"));
    QJsonObject manifest = newManifest(QStringLiteral("pano-book-package"), mode);
    manifest.insert(QStringLiteral("book_id"), bookId);
    manifest.insert(QStringLiteral("books"), QJsonArray{description});
    manifest.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(*warnings));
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
    if (!validatePackageBook(root, description, full, &candidate, error))
        return false;
    LibraryData data;
    if (hasEntry(root.filePath(ReadingFile))) {
        if (!LibraryStore::loadReadingFile(root.filePath(ReadingFile), &data, error)
            || data.reading.size() != 1 || !data.reading.contains(id))
            return fail(error, QStringLiteral("归档阅读位置不属于该书。"));
        candidate.reading = data.reading.value(id);
    }
    if (hasEntry(root.filePath(HistoryFile))) {
        if (!LibraryStore::loadHistoryFile(root.filePath(HistoryFile), &data, error)
            || data.history.size() != 1 || !data.history.contains(id))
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
    if (!readBoundedJson(QDir(incoming.directory).filePath(DocumentFile), &target, nullptr)
        || !readBoundedJson(QDir(activeBookDirectory).filePath(DocumentFile), &existing, nullptr))
        return false;
    const auto removeBinding = [](QJsonObject &root) {
        auto source = root.value(QStringLiteral("source")).toObject();
        source.remove(QStringLiteral("mode"));
        source.remove(QStringLiteral("path"));
        source.remove(QStringLiteral("path_hint"));
        root.insert(QStringLiteral("source"), source);
        root.remove(QStringLiteral("imported_at"));
        root.remove(QStringLiteral("schema_version"));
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
    if (package->protectedReading || !stableId(newId))
        return fail(error, QStringLiteral("受保护的阅读数据无法安全改为新书籍 ID。"));
    const QDir directory(package->directory);
    for (const QString &file : {DocumentFile, AnnotationsFile, BookmarksFile}) {
        const QString path = directory.filePath(file);
        if (!hasEntry(path))
            continue;
        QJsonObject raw;
        if (!readBoundedJson(path, &raw, error))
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

} // namespace pano
