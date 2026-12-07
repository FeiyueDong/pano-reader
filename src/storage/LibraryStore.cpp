#include "storage/LibraryStore.h"

#include "common/PerformanceTrace.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSet>

#include "common/JsonUtils.h"

namespace pano {

namespace {

bool readNonEmptyString(const QJsonObject &object, const char *key, QString *value)
{
    const QJsonValue jsonValue = object.value(QLatin1String(key));
    if (!jsonValue.isString())
        return false;
    const QString text = jsonValue.toString().trimmed();
    if (text.isEmpty())
        return false;
    *value = text;
    return true;
}

bool validateBookDirectory(const QString &directory)
{
    return isSafeLibraryRelativePath(directory) && directory.startsWith(QLatin1String("books/"));
}

bool decodeDocument(const QJsonObject &root, BookDocument *document)
{
    BookDocument result;
    result.schemaVersion = root.value(QStringLiteral("schema_version")).toInt(-1);
    if (root.value(QStringLiteral("format")) != QLatin1String("pano-document")
        || (result.schemaVersion < 1 || result.schemaVersion > 3)
        || !readNonEmptyString(root, "id", &result.id))
        return false;

    const auto warn = [&](const QString &field) {
        result.issues.append({QStringLiteral("document.metadata_invalid"), DataSeverity::Warning,
            {}, result.id, QStringLiteral("document.json#") + field,
            QStringLiteral("书籍清单字段 %1 无效，显示默认值或可解析内容。").arg(field), {}});
    };
    const auto readText = [&](const QString &field) {
        const QJsonValue value = root.value(field);
        if (!value.isUndefined() && (!value.isString() || value.toString().contains(QChar::Null)))
            warn(field);
        return value.toString().contains(QChar::Null) ? QString() : value.toString();
    };
    result.title = readText(QStringLiteral("title")).trimmed();
    if (result.title.isEmpty() && root.value(QStringLiteral("title")).isString())
        warn(QStringLiteral("title"));
    result.author = readText(QStringLiteral("author")).trimmed();
    result.importedAt = readText(QStringLiteral("imported_at"));
    if (!result.importedAt.isEmpty()
        && !QDateTime::fromString(result.importedAt, Qt::ISODate).isValid()) {
        warn(QStringLiteral("imported_at"));
        result.importedAt.clear();
    }
    if (result.schemaVersion >= 2) {
        const QJsonValue year = root.value(QStringLiteral("publication_year"));
        if (!year.isNull() && !year.isUndefined()) {
            const int value = year.toInt(-1);
            if (value >= 1000 && value <= 9999)
                result.publicationYear = value;
            else
                warn(QStringLiteral("publication_year"));
        }
        result.remark = readText(QStringLiteral("remark"));
        const QJsonValue tags = root.value(QStringLiteral("tags"));
        bool invalidTags = !tags.isUndefined() && !tags.isArray();
        for (const QJsonValue &tag : tags.toArray()) {
            if (tag.isString() && !tag.toString().contains(QChar::Null))
                result.tags.append(tag.toString());
            else
                invalidTags = true;
        }
        if (invalidTags)
            warn(QStringLiteral("tags"));
        result.tags = normalizedBookTags(result.tags);
        const QJsonValue status = root.value(QStringLiteral("reading_status"));
        if (status == QLatin1String("reading"))
            result.readingStatus = ReadingStatus::Reading;
        else if (status == QLatin1String("finished"))
            result.readingStatus = ReadingStatus::Finished;
        else if (!status.isUndefined() && status != QLatin1String("unread"))
            warn(QStringLiteral("reading_status"));
    }

    const QJsonObject source = root.value(QStringLiteral("source")).toObject();
    if (!importModeFromString(source.value(QStringLiteral("mode")).toString(), &result.mode))
        return false;
    result.sourcePath = source.value(QStringLiteral("path")).toString();
    result.sha256 = source.value(QStringLiteral("sha256")).toString().toLower();
    result.sizeBytes = source.value(QStringLiteral("size_bytes")).toInteger(-1);
    static const QRegularExpression hash(QStringLiteral("^[0-9a-f]{64}$"));
    if (result.sizeBytes < 0 || !hash.match(result.sha256).hasMatch())
        return false;
    if (result.mode == ImportMode::Copy) {
        if (!isSafeLibraryRelativePath(result.sourcePath)
            || QDir::cleanPath(result.sourcePath) != result.sourcePath
            || result.sourcePath.contains(QLatin1Char(92))
            || result.sourcePath.contains(QLatin1Char(':'))
            || result.sourcePath.contains(QChar::Null))
            return false;
    } else {
        if (!isPortableAbsolutePath(result.sourcePath)
            && !(result.schemaVersion >= 3 && source.value(QStringLiteral("path")).isNull()))
            return false;
    }
    const QJsonValue hint = source.value(QStringLiteral("path_hint"));
    if (!hint.isUndefined()) {
        if (!hint.isString() || !isPortableAbsolutePath(hint.toString()))
            warn(QStringLiteral("source.path_hint"));
        else if (result.mode == ImportMode::Reference)
            result.sourcePathHint = hint.toString();
    }
    *document = result;
    return true;
}

bool readManifest(const QString &path, QJsonObject *root, BookDocument *document,
                  QString *errorMessage)
{
    const QFileInfo info(path);
    QFile file(path);
    constexpr qint64 maximumSize = 4 * 1024 * 1024;
    if (info.isFile() && !info.isSymLink() && info.size() <= maximumSize
        && file.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = file.read(maximumSize + 1);
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        if (file.error() == QFileDevice::NoError && bytes.size() <= maximumSize
            && json.isObject() && decodeDocument(json.object(), document)) {
            *root = json.object();
            if (document->title.isEmpty())
                document->title = info.dir().dirName().trimmed();
            if (document->title.isEmpty())
                document->title = QStringLiteral("未命名书籍");
            for (auto &issue : document->issues)
                issue.path = info.absoluteFilePath() + issue.path.mid(QStringLiteral("document.json").size());
            document->fingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
            return true;
        }
    }
    if (errorMessage)
        *errorMessage = QStringLiteral("书籍清单无法读取、格式错误或版本不受支持：%1").arg(path);
    return false;
}

} // namespace

LibraryStore::LibraryStore(QObject *parent)
    : QObject(parent)
{
}

LibraryStore::~LibraryStore()
{
    close();
}

QString LibraryStore::lockPath() const
{
    return m_rootPath.isEmpty() ? QString() : QDir(m_rootPath).filePath(QStringLiteral(".pano.lock"));
}

bool LibraryStore::create(const QString &rootPath, LibraryData *data, QString *errorMessage)
{
    close();
    if (!data)
        return false;
    const QString requestedRoot = QFileInfo(rootPath).absoluteFilePath();
    if (!ensureDirectory(requestedRoot, errorMessage))
        return false;
    const QString absoluteRoot = QFileInfo(requestedRoot).canonicalFilePath();
    if (absoluteRoot.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("无法解析书库目录：%1").arg(rootPath);
        return false;
    }

    if (!acquireLock(absoluteRoot, errorMessage))
        return false;

    const QDir root(absoluteRoot);
    if (root.exists(QStringLiteral("library.json"))) {
        if (errorMessage)
            *errorMessage = QStringLiteral("该目录已经是一个 PANO 书库，请直接打开。");
        releaseLock();
        return false;
    }
    const QStringList existing = root.entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    for (const QString &name : existing) {
        if (name == QLatin1String(".pano.lock"))
            continue;
        if (errorMessage) {
            *errorMessage = QStringLiteral("目标目录不是空目录，无法初始化为新书库：%1")
                                .arg(absoluteRoot);
        }
        releaseLock();
        return false;
    }

    if (!ensureDirectory(root.filePath(QStringLiteral("books")), errorMessage)
        || !ensureDirectory(root.filePath(QStringLiteral("shelves")), errorMessage)
        || !ensureDirectory(root.filePath(QStringLiteral("state")), errorMessage)) {
        releaseLock();
        return false;
    }

    LibraryData created;
    created.id = newStableId();
    created.rootPath = absoluteRoot;

    QJsonObject libraryJson;
    libraryJson.insert(QStringLiteral("format"), QStringLiteral("pano-library"));
    libraryJson.insert(QStringLiteral("schema_version"), 1);
    libraryJson.insert(QStringLiteral("id"), created.id);
    libraryJson.insert(QStringLiteral("books"), QJsonArray());

    QJsonObject shelvesJson;
    shelvesJson.insert(QStringLiteral("format"), QStringLiteral("pano-bookshelves"));
    shelvesJson.insert(QStringLiteral("schema_version"), 1);
    shelvesJson.insert(QStringLiteral("shelves"), QJsonArray());

    QJsonObject readingJson;
    readingJson.insert(QStringLiteral("format"), QStringLiteral("pano-reading-state"));
    readingJson.insert(QStringLiteral("schema_version"), 1);
    readingJson.insert(QStringLiteral("books"), QJsonObject());

    QJsonObject historyJson;
    historyJson.insert(QStringLiteral("format"), QStringLiteral("pano-reading-history"));
    historyJson.insert(QStringLiteral("schema_version"), 1);
    historyJson.insert(QStringLiteral("books"), QJsonObject());

    if (!writeJsonObjectAtomic(root.filePath(QStringLiteral("library.json")), libraryJson, errorMessage)
        || !writeJsonObjectAtomic(root.filePath(QStringLiteral("shelves/shelves.json")), shelvesJson, errorMessage)
        || !writeJsonObjectAtomic(root.filePath(QStringLiteral("state/reading.json")), readingJson, errorMessage)
        || !writeJsonObjectAtomic(root.filePath(QStringLiteral("state/history.json")), historyJson, errorMessage)) {
        releaseLock();
        return false;
    }

    m_open = true;
    m_rootPath = absoluteRoot;
    m_libraryId = created.id;
    m_diagnostics.clear();
    m_issues.clear();
    m_protectedFiles.clear();
    m_fileHashes.clear();
    for (const QString &relative : {QStringLiteral("library.json"), QStringLiteral("shelves/shelves.json"),
                                    QStringLiteral("state/reading.json"), QStringLiteral("state/history.json")}) {
        rememberHash(root.filePath(relative));
    }
    m_sourcesLoaded = false;
    m_sourceOverrides.clear();
    m_sourcesRoot = QJsonObject();
    *data = created;
    return true;
}

bool LibraryStore::open(const QString &rootPath, LibraryData *data, QString *errorMessage,
                        const QString &expectedId)
{
    close();
    if (!data)
        return false;
    QString absoluteRoot = QFileInfo(rootPath).absoluteFilePath();
    if (!QFileInfo(absoluteRoot).isDir()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库目录不存在：%1").arg(absoluteRoot);
        return false;
    }
    absoluteRoot = QFileInfo(absoluteRoot).canonicalFilePath();
    if (absoluteRoot.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("无法解析书库目录：%1").arg(rootPath);
        return false;
    }

    if (!acquireLock(absoluteRoot, errorMessage))
        return false;

    const QDir root(absoluteRoot);
    const QString libraryPath = root.filePath(QStringLiteral("library.json"));
    if (!QFileInfo(libraryPath).isFile() || QFileInfo(libraryPath).isSymLink()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("该目录不是 PANO 书库（缺少 library.json）：%1")
                                .arg(absoluteRoot);
        releaseLock();
        return false;
    }

    LibraryData loaded;
    loaded.rootPath = absoluteRoot;
    PerformanceTimer index("library_index_read_parse");
    if (!loadLibraryFile(libraryPath, &loaded, errorMessage)) {
        releaseLock();
        return false;
    }
    if (!expectedId.isEmpty() && loaded.id != expectedId) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库身份已变化：%1").arg(absoluteRoot);
        releaseLock();
        return false;
    }
    index.finish();
    const QString shelvesPath = root.filePath(QStringLiteral("shelves/shelves.json"));
    const QString readingPath = root.filePath(QStringLiteral("state/reading.json"));
    const QString historyPath = root.filePath(QStringLiteral("state/history.json"));
    auto loadAuxiliary = [&](const QString &path, DataOperation operation, bool required, auto loader,
                             auto member) {
        if (!required && !QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
            return;
        LibraryData candidate;
        QString error;
        if (QFileInfo(path).isSymLink() || !isPathInside(path, absoluteRoot)
            || !loader(path, &candidate, &error)) {
            if (error.isEmpty())
                error = QStringLiteral("辅助文件缺失或路径不安全：%1").arg(path);
            m_protectedFiles.insert(path, error);
            m_issues.append({QStringLiteral("library.auxiliary_protected"), DataSeverity::Error,
                loaded.id, {}, path, error, {operation}});
            m_diagnostics.append(error);
            return;
        }
        loaded.*member = std::move(candidate.*member);
    };
    loadAuxiliary(shelvesPath, DataOperation::EditShelves, true, &LibraryStore::loadShelvesFile,
                  &LibraryData::shelves);
    loadAuxiliary(readingPath, DataOperation::SaveReadingPosition, false, &LibraryStore::loadReadingFile,
                  &LibraryData::reading);
    loadAuxiliary(historyPath, DataOperation::RecordHistory, false, &LibraryStore::loadHistoryFile,
                  &LibraryData::history);

    // Missing book directories are reported but do not destroy metadata.
    for (const BookRecord &book : loaded.books) {
        const QString directory = QDir(absoluteRoot).filePath(book.directory);
        if (!QFileInfo(directory).isDir())
            m_diagnostics.append(QStringLiteral("书籍目录缺失：%1（书籍 %2）").arg(book.directory, book.id));
    }

    m_open = true;
    m_rootPath = absoluteRoot;
    m_libraryId = loaded.id;
    m_fileHashes.clear();
    for (const QString &path : {libraryPath, root.filePath(QStringLiteral("shelves/shelves.json")),
                                readingPath, historyPath}) {
        if (QFileInfo::exists(path))
            rememberHash(path);
    }
    m_sourcesLoaded = false;
    m_sourceOverrides.clear();
    m_sourcesRoot = QJsonObject();
    QString sourceError;
    if (!loadSources(&sourceError)) {
        m_sourcesRoot = {};
        m_sourceOverrides.clear();
        m_protectedFiles.insert(m_sourcesPath, sourceError);
        m_issues.append({QStringLiteral("library.overrides_protected"), DataSeverity::Error,
            loaded.id, {}, m_sourcesPath, sourceError, {DataOperation::Relocate}});
        m_diagnostics.append(sourceError);
    }

    *data = loaded;
    return true;
}

void LibraryStore::close()
{
    releaseLock();
    m_open = false;
    m_snapshotReadOnly = false;
    m_rootPath.clear();
    m_libraryId.clear();
    m_fileHashes.clear();
    m_diagnostics.clear();
    m_issues.clear();
    m_protectedFiles.clear();
    m_sourcesLoaded = false;
    m_sourceOverrides.clear();
    m_sourcesRoot = QJsonObject();
}

bool LibraryStore::acquireLock(const QString &rootPath, QString *errorMessage)
{
    releaseLock();
    auto *lock = new QLockFile(QDir(rootPath).filePath(QStringLiteral(".pano.lock")));
    lock->setStaleLockTime(30000);
    if (!lock->tryLock(0)) {
        qint64 pid = 0;
        QString host;
        QString appName;
        lock->getLockInfo(&pid, &host, &appName);
        if (errorMessage) {
            *errorMessage = QStringLiteral("书库正在被另一个 PANO 实例使用（%1，PID %2）。"
                                           "请关闭那个实例或确认进程已退出后重试。")
                                .arg(host.isEmpty() ? QStringLiteral("本机") : host)
                                .arg(pid);
        }
        delete lock;
        return false;
    }
    m_lock = lock;
    return true;
}

void LibraryStore::releaseLock()
{
    if (m_lock) {
        m_lock->unlock();
        delete m_lock;
        m_lock = nullptr;
    }
}

bool LibraryStore::loadLibraryFile(const QString &path, LibraryData *data, QString *errorMessage)
{
    QJsonObject root;
    if (!readJsonObject(path, &root, errorMessage))
        return false;
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("pano-library")) {
        if (errorMessage)
            *errorMessage = QStringLiteral("library.json 格式标识无效，拒绝加载。");
        return false;
    }
    if (root.value(QStringLiteral("schema_version")).toInt(-1) != 1) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("不支持的 library.json 版本：%1。请升级 PANO，程序不会覆盖该文件。")
                                .arg(root.value(QStringLiteral("schema_version")).toInt());
        }
        return false;
    }
    if (!readNonEmptyString(root, "id", &data->id)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("library.json 缺少书库 ID。");
        return false;
    }

    const QJsonValue booksValue = root.value(QStringLiteral("books"));
    if (!booksValue.isArray()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("library.json 的 books 字段无效。");
        return false;
    }
    QSet<QString> ids;
    QSet<QString> directories;
    for (const QJsonValue &value : booksValue.toArray()) {
        if (!value.isObject()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("library.json 包含无效书籍记录。");
            return false;
        }
        const QJsonObject object = value.toObject();
        BookRecord book;
        if (!readNonEmptyString(object, "id", &book.id)
            || !readNonEmptyString(object, "directory", &book.directory)
            || !validateBookDirectory(book.directory)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("library.json 包含非法书籍 ID 或目录。");
            return false;
        }
        if (ids.contains(book.id) || directories.contains(book.directory)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("library.json 包含重复书籍 ID/目录。");
            return false;
        }
        ids.insert(book.id);
        directories.insert(book.directory);
        book.favorite = object.value(QStringLiteral("favorite")).toBool(false);
        const QJsonValue deleted = object.value(QStringLiteral("deleted_at"));
        if (!deleted.isNull() && !deleted.isUndefined()) {
            if (!deleted.isString()) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("library.json 的 deleted_at 类型无效。");
                return false;
            }
            book.deletedAt = deleted.toString();
        }
        data->books.append(book);
    }
    return true;
}

bool LibraryStore::loadShelvesFile(const QString &path, LibraryData *data, QString *errorMessage)
{
    if (!QFileInfo::exists(path)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库缺少 shelves/shelves.json，拒绝加载以避免覆盖书架数据。");
        return false;
    }
    QJsonObject root;
    if (!readJsonObject(path, &root, errorMessage))
        return false;
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("pano-bookshelves")) {
        if (errorMessage)
            *errorMessage = QStringLiteral("shelves.json 格式标识无效。");
        return false;
    }
    if (root.value(QStringLiteral("schema_version")).toInt(-1) != 1) {
        if (errorMessage)
            *errorMessage = QStringLiteral("不支持的 shelves.json 版本。");
        return false;
    }
    const QJsonValue shelvesValue = root.value(QStringLiteral("shelves"));
    if (!shelvesValue.isArray()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("shelves.json 的 shelves 字段无效。");
        return false;
    }
    QSet<QString> ids;
    for (const QJsonValue &value : shelvesValue.toArray()) {
        if (!value.isObject()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("shelves.json 包含无效书架记录。");
            return false;
        }
        const QJsonObject object = value.toObject();
        ShelfRecord shelf;
        if (!readNonEmptyString(object, "id", &shelf.id)
            || !readNonEmptyString(object, "name", &shelf.name)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("shelves.json 包含缺少 ID 或名称的书架。");
            return false;
        }
        if (ids.contains(shelf.id)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("shelves.json 包含重复书架 ID。");
            return false;
        }
        ids.insert(shelf.id);
        const QJsonValue parent = object.value(QStringLiteral("parent_id"));
        if (!parent.isNull() && !parent.isUndefined()) {
            if (!parent.isString()) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("书架 parent_id 类型无效。");
                return false;
            }
            shelf.parentId = parent.toString();
        }
        const QJsonValue members = object.value(QStringLiteral("book_ids"));
        if (!members.isArray()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("书架 book_ids 字段无效。");
            return false;
        }
        QSet<QString> memberIds;
        for (const QJsonValue &member : members.toArray()) {
            if (!member.isString() || member.toString().isEmpty()
                || memberIds.contains(member.toString())) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("书架成员列表包含非法或重复 ID。");
                return false;
            }
            memberIds.insert(member.toString());
            shelf.bookIds.append(member.toString());
        }
        data->shelves.append(shelf);
    }

    // Validate parent references and cycles after all shelves are known.
    for (const ShelfRecord &shelf : data->shelves) {
        if (shelf.parentId.isEmpty())
            continue;
        if (!ids.contains(shelf.parentId) || shelf.parentId == shelf.id) {
            if (errorMessage)
                *errorMessage = QStringLiteral("书架父级关系无效：%1").arg(shelf.name);
            return false;
        }
        QSet<QString> seen;
        QString cursor = shelf.id;
        while (!cursor.isEmpty()) {
            if (seen.contains(cursor)) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("书架父级关系存在循环：%1").arg(shelf.name);
                return false;
            }
            seen.insert(cursor);
            const int index = data->shelfIndex(cursor);
            cursor = index >= 0 ? data->shelves.at(index).parentId : QString();
        }
    }
    return true;
}

bool LibraryStore::loadReadingFile(const QString &path, LibraryData *data, QString *errorMessage)
{
    QJsonObject root;
    return readJsonObject(path, &root, errorMessage) && decodeReading(root, data, errorMessage);
}

bool LibraryStore::decodeReading(const QJsonObject &root, LibraryData *data, QString *errorMessage)
{
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("pano-reading-state")
        || root.value(QStringLiteral("schema_version")).toInt(-1) != 1) {
        if (errorMessage)
            *errorMessage = QStringLiteral("state/reading.json 格式或版本无效。");
        return false;
    }
    const QJsonValue records = root.value(QStringLiteral("books"));
    const auto fail = [&] {
        if (errorMessage)
            *errorMessage = QStringLiteral("state/reading.json 含无效阅读状态，暂停写入。");
        return false;
    };
    if (!records.isObject())
        return fail();
    const QJsonObject books = records.toObject();
    for (auto it = books.constBegin(); it != books.constEnd(); ++it) {
        if (it.key().isEmpty() || !it.value().isObject())
            return fail();
        const QJsonObject object = it.value().toObject();
        ReadingState state;
        state.pageIndex = object.value(QStringLiteral("page_index")).toInt(-1);
        state.zoom = object.value(QStringLiteral("zoom")).toDouble(-1.0);
        state.rotation = object.value(QStringLiteral("rotation")).toInt(-1);
        state.updatedAt = object.value(QStringLiteral("updated_at")).toString();
        if (state.pageIndex < 0 || !qIsFinite(state.zoom) || state.zoom < 0.05
            || state.zoom > 12.0 || state.rotation % 90 != 0
            || state.rotation < 0 || state.rotation >= 360)
            return fail();
        const QJsonValue pointValue = object.value(QStringLiteral("page_point"));
        if (!pointValue.isUndefined()) {
            const QJsonArray point = pointValue.toArray();
            if (point.size() != 2 || !point.at(0).isDouble() || !point.at(1).isDouble()
                || !qIsFinite(point.at(0).toDouble()) || !qIsFinite(point.at(1).toDouble()))
                return fail();
            state.pagePoint = QPointF(point.at(0).toDouble(), point.at(1).toDouble());
        }
        if (!zoomModeFromString(object.value(QStringLiteral("zoom_mode")).toString(), &state.zoomMode))
            return fail();
        const QJsonValue layout = object.value(QStringLiteral("layout_mode"));
        if (!layout.isUndefined())
            state.layoutMode = layout.toString();
        if (state.layoutMode != QLatin1String("single")
            && state.layoutMode != QLatin1String("continuous")
            && state.layoutMode != QLatin1String("facing")
            && state.layoutMode != QLatin1String("continuous_facing"))
            return fail();
        const QJsonValue alone = object.value(QStringLiteral("first_page_alone"));
        if (!alone.isUndefined() && !alone.isBool())
            return fail();
        state.firstPageAlone = alone.toBool(true);
        state.valid = true;
        data->reading.insert(it.key(), state);
    }
    return true;
}

bool LibraryStore::loadHistoryFile(const QString &path, LibraryData *data, QString *errorMessage)
{
    QJsonObject root;
    return readJsonObject(path, &root, errorMessage) && decodeHistory(root, data, errorMessage);
}

bool LibraryStore::decodeHistory(const QJsonObject &root, LibraryData *data, QString *errorMessage)
{
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("pano-reading-history")
        || root.value(QStringLiteral("schema_version")).toInt(-1) != 1) {
        if (errorMessage)
            *errorMessage = QStringLiteral("state/history.json 格式或版本无效。");
        return false;
    }
    const QJsonValue records = root.value(QStringLiteral("books"));
    const auto fail = [&] {
        if (errorMessage)
            *errorMessage = QStringLiteral("state/history.json 含无效阅读历史，暂停写入。");
        return false;
    };
    if (!records.isObject())
        return fail();
    const QJsonObject books = records.toObject();
    for (auto it = books.constBegin(); it != books.constEnd(); ++it) {
        const QDateTime time = QDateTime::fromString(it.value().toString(), Qt::ISODateWithMs);
        if (it.key().isEmpty() || !time.isValid())
            return fail();
        data->history.insert(it.key(), time.toUTC());
    }
    return true;
}

bool LibraryStore::saveLibrary(const LibraryData &data, QString *errorMessage)
{
    if (!m_open)
        return false;
    QJsonArray books;
    for (const BookRecord &book : data.books) {
        QJsonObject object;
        object.insert(QStringLiteral("id"), book.id);
        object.insert(QStringLiteral("directory"), book.directory);
        object.insert(QStringLiteral("favorite"), book.favorite);
        if (book.deletedAt.isEmpty())
            object.insert(QStringLiteral("deleted_at"), QJsonValue::Null);
        else
            object.insert(QStringLiteral("deleted_at"), book.deletedAt);
        books.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-library"));
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("id"), data.id);
    root.insert(QStringLiteral("books"), books);
    return writeChecked(QDir(m_rootPath).filePath(QStringLiteral("library.json")), root, errorMessage);
}

bool LibraryStore::saveShelves(const LibraryData &data, QString *errorMessage)
{
    if (!m_open)
        return false;
    QJsonArray shelves;
    for (const ShelfRecord &shelf : data.shelves) {
        QJsonObject object;
        object.insert(QStringLiteral("id"), shelf.id);
        object.insert(QStringLiteral("name"), shelf.name);
        if (shelf.parentId.isEmpty())
            object.insert(QStringLiteral("parent_id"), QJsonValue::Null);
        else
            object.insert(QStringLiteral("parent_id"), shelf.parentId);
        QJsonArray members;
        for (const QString &bookId : shelf.bookIds)
            members.append(bookId);
        object.insert(QStringLiteral("book_ids"), members);
        shelves.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-bookshelves"));
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("shelves"), shelves);
    return writeChecked(QDir(m_rootPath).filePath(QStringLiteral("shelves/shelves.json")), root, errorMessage);
}

bool LibraryStore::saveReadingState(const LibraryData &data, QString *errorMessage)
{
    if (!m_open)
        return false;
    QJsonObject books;
    for (auto it = data.reading.constBegin(); it != data.reading.constEnd(); ++it) {
        const ReadingState &state = it.value();
        if (!state.valid)
            continue;
        QJsonObject object;
        object.insert(QStringLiteral("page_index"), state.pageIndex);
        QJsonArray point;
        point.append(state.pagePoint.x());
        point.append(state.pagePoint.y());
        object.insert(QStringLiteral("page_point"), point);
        object.insert(QStringLiteral("zoom"), state.zoom);
        object.insert(QStringLiteral("zoom_mode"), zoomModeToString(state.zoomMode));
        object.insert(QStringLiteral("rotation"), state.rotation);
        object.insert(QStringLiteral("layout_mode"), state.layoutMode);
        object.insert(QStringLiteral("first_page_alone"), state.firstPageAlone);
        object.insert(QStringLiteral("updated_at"), state.updatedAt);
        books.insert(it.key(), object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-reading-state"));
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("books"), books);
    return writeChecked(QDir(m_rootPath).filePath(QStringLiteral("state/reading.json")), root, errorMessage);
}

bool LibraryStore::saveHistory(const LibraryData &data, QString *errorMessage)
{
    if (!m_open)
        return false;
    QJsonObject books;
    for (auto it = data.history.constBegin(); it != data.history.constEnd(); ++it) {
        if (it.value().isValid())
            books.insert(it.key(), utcIso(it.value()));
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-reading-history"));
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("books"), books);
    return writeChecked(QDir(m_rootPath).filePath(QStringLiteral("state/history.json")), root, errorMessage);
}

bool LibraryStore::validateBookmarkEntries(const QJsonValue &entries, QString *errorMessage)
{
    if (!entries.isArray()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书签列表格式无效。");
        return false;
    }
    QSet<QString> ids;
    const auto rows = entries.toArray();
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto row = rows.at(i).toObject();
        const auto id = row.value(QStringLiteral("id")).toString();
        const auto position = row.value(QStringLiteral("position")).toObject();
        if (id.isEmpty() || ids.contains(id) || row.value(QStringLiteral("page_index")).toInt(-1) < 0
            || !position.value(QStringLiteral("x")).isDouble() || !position.value(QStringLiteral("y")).isDouble()
            || !row.value(QStringLiteral("title")).isString() || !row.value(QStringLiteral("created_at")).isString()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("第 %1 条书签格式无效。").arg(i + 1);
            return false;
        }
        ids.insert(id);
    }
    return true;
}

bool LibraryStore::inspectDocument(const QString &filePath, QJsonObject *raw, BookDocument *document,
                                   QString *error)
{
    return readManifest(filePath, raw, document, error);
}

bool LibraryStore::readDocument(const QString &bookDirectory, BookDocument *document,
                                QString *errorMessage) const
{
    const QString directory = absoluteBookDirectory(bookDirectory);
    const QFileInfo info(directory);
    if (directory.isEmpty() || !info.isDir() || info.isSymLink()
        || !isPathInside(directory, m_rootPath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍目录缺失或不安全：%1").arg(bookDirectory);
        return false;
    }
    QJsonObject root;
    PerformanceTrace::count("library_document_reads");
    return readManifest(QDir(directory).filePath(QStringLiteral("document.json")),
                        &root, document, errorMessage);
}

bool LibraryStore::checkLibraryWrite(QString *errorMessage) const
{
    if (m_snapshotReadOnly) {
        if (errorMessage)
            *errorMessage = QStringLiteral("正在创建数据快照，正式数据暂只读。");
        return false;
    }
    qint64 pid = 0;
    if (!m_open || !m_lock || !m_lock->isLocked()
        || !m_lock->getLockInfo(&pid, nullptr, nullptr) || pid != QCoreApplication::applicationPid()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库未打开或写入锁已丢失。");
        return false;
    }
    return checkExternalChange(QDir(m_rootPath).filePath(QStringLiteral("library.json")),
                               errorMessage);
}

bool LibraryStore::writeDocument(const QString &bookDirectory, const BookDocument &document,
                                 QString *errorMessage, bool allowUpgrade)
{
    if (!checkLibraryWrite(errorMessage))
        return false;
    const QString directory = absoluteBookDirectory(bookDirectory);
    const QFileInfo dirInfo(directory);
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseSensitive;
#endif
    if (directory.isEmpty() || !validateBookDirectory(bookDirectory)
        || !dirInfo.isDir() || dirInfo.isSymLink()
        || dirInfo.canonicalFilePath().compare(dirInfo.absoluteFilePath(), pathCase) != 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("拒绝向不安全的书籍目录写入清单。");
        return false;
    }
    const QString path = QDir(directory).filePath(QStringLiteral("document.json"));
    const QFileInfo info(path);
    QJsonObject root;
    BookDocument current;
    const bool replacing = !document.fingerprint.isEmpty();
    if (replacing) {
        if (!readManifest(path, &root, &current, errorMessage))
            return false;
        if (current.id != document.id || current.fingerprint != document.fingerprint) {
            if (errorMessage)
                *errorMessage = QStringLiteral("书籍 ID 或清单已变化，请重新读取后再操作。");
            return false;
        }
        if (current.schemaVersion == 1 && !allowUpgrade) {
            if (errorMessage)
                *errorMessage = QStringLiteral("这本书需要明确确认升级清单至 schema 2。");
            return false;
        }
    } else if (info.exists() || info.isSymLink()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("新书的清单路径已存在。");
        return false;
    }

    QJsonObject source = root.value(QStringLiteral("source")).toObject();
    source.insert(QStringLiteral("mode"), importModeToString(document.mode));
    source.insert(QStringLiteral("path"), document.sourcePath.isEmpty()
        ? QJsonValue(QJsonValue::Null) : QJsonValue(document.sourcePath));
    if (!replacing || document.mode != current.mode || document.sourcePath != current.sourcePath
        || document.sourcePathHint != current.sourcePathHint) {
        if (document.mode == ImportMode::Reference && isPortableAbsolutePath(document.sourcePathHint))
            source.insert(QStringLiteral("path_hint"), document.sourcePathHint);
        else
            source.remove(QStringLiteral("path_hint"));
    }
    source.insert(QStringLiteral("sha256"), document.sha256);
    source.insert(QStringLiteral("size_bytes"), document.sizeBytes);
    root.insert(QStringLiteral("format"), QStringLiteral("pano-document"));
    root.insert(QStringLiteral("schema_version"), qMax(2, document.schemaVersion));
    root.insert(QStringLiteral("id"), document.id);
    const bool upgrade = replacing && current.schemaVersion == 1;
    if (!replacing || document.title != current.title)
        root.insert(QStringLiteral("title"), document.title);
    if (!replacing || document.author != current.author)
        root.insert(QStringLiteral("author"), document.author);
    if (!replacing)
        root.insert(QStringLiteral("imported_at"), document.importedAt);
    if (!replacing || upgrade || document.publicationYear != current.publicationYear)
        root.insert(QStringLiteral("publication_year"), document.publicationYear
                    ? QJsonValue(*document.publicationYear) : QJsonValue(QJsonValue::Null));
    if (!replacing || upgrade || document.remark != current.remark)
        root.insert(QStringLiteral("remark"), document.remark);
    if (!replacing || upgrade || document.tags != current.tags)
        root.insert(QStringLiteral("tags"), QJsonArray::fromStringList(normalizedBookTags(document.tags)));
    if (!replacing || upgrade || document.readingStatus != current.readingStatus)
        root.insert(QStringLiteral("reading_status"), readingStatusKey(document.readingStatus));
    root.insert(QStringLiteral("source"), source);
    BookDocument validated;
    if (!decodeDocument(root, &validated)
        || QJsonDocument(root).toJson().size() > 4 * 1024 * 1024) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍信息不符合清单格式或大小限制。");
        return false;
    }

    if (replacing && current.schemaVersion == 1) {
        const QString backup = path + QStringLiteral(".schema1-%1.bak").arg(newStableId());
        if (!QFile::copy(path, backup) || currentHash(backup) != document.fingerprint) {
            if (errorMessage)
                *errorMessage = QStringLiteral("无法保留旧清单的原始副本：%1").arg(backup);
            return false;
        }
    }
    if (!checkLibraryWrite(errorMessage))
        return false;
    const QFileInfo latest(path);
    if (latest.isSymLink() || (replacing ? currentHash(path) != document.fingerprint : latest.exists())) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍清单已在写入前变化，请重新读取。");
        return false;
    }
    return writeJsonObjectAtomic(path, root, errorMessage);
}

bool LibraryStore::readReadingData(const QString &bookDirectory, const QString &bookId,
                                   QJsonArray *annotations, QJsonArray *notes,
                                   QJsonArray *noteTree, QString *errorMessage, int *schemaVersion) const
{
    if (!annotations || !notes || !noteTree)
        return false;
    *annotations = QJsonArray();
    *notes = QJsonArray();
    *noteTree = QJsonArray();
    const QString path = QDir(absoluteBookDirectory(bookDirectory)).filePath(QStringLiteral("annotations.json"));
    if (schemaVersion)
        *schemaVersion = 0;
    if (QFileInfo(path).isSymLink()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("annotations.json 不能是符号链接。");
        return false;
    }
    if (!QFileInfo::exists(path))
        return true;
    PerformanceTimer parse("reading_json_read_parse");
    if (PerformanceTrace::current())
        PerformanceTrace::observe("reading_json_bytes", QFileInfo(path).size());
    QJsonObject root;
    if (!readJsonObject(path, &root, errorMessage))
        return false;
    parse.finish();
    const int version = root.value(QStringLiteral("schema_version")).toInt(-1);
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("pano-annotations")
        || (version != 3 && version != 4)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("annotations.json 格式或版本无效（仅支持 schema_version 3 或 4）：%1").arg(path);
        return false;
    }
    if (root.value(QStringLiteral("book_id")).toString() != bookId) {
        if (errorMessage)
            *errorMessage = QStringLiteral("annotations.json 的 book_id 与书籍不一致：%1").arg(path);
        return false;
    }
    const QJsonValue annotationValue = root.value(QStringLiteral("annotations"));
    const QJsonValue noteValue = root.value(QStringLiteral("notes"));
    const QJsonValue treeValue = root.value(QStringLiteral("note_tree"));
    if (!annotationValue.isArray() || !noteValue.isArray() || !treeValue.isArray()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("annotations.json 的 annotations/notes/note_tree 字段无效：%1").arg(path);
        return false;
    }
    if (version == 3) {
        for (const auto &item : annotationValue.toArray()) {
            const auto annotation = item.toObject();
            const auto type = annotation.value(QStringLiteral("type")).toString();
            const auto style = annotation.value(QStringLiteral("style")).toObject();
            if (annotation.contains(QStringLiteral("content")) || type == QLatin1String("image")
                || type == QLatin1String("text_box") || type == QLatin1String("link")
                || style.contains(QStringLiteral("font_family")) || style.contains(QStringLiteral("font_size_pt"))
                || style.contains(QStringLiteral("text_color")) || style.contains(QStringLiteral("text_alignment"))) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("schema 3 标注包含仅 schema 4 支持的内容字段或类型。");
                return false;
            }
        }
    }
    if (schemaVersion)
        *schemaVersion = version;
    *annotations = annotationValue.toArray();
    *notes = noteValue.toArray();
    *noteTree = treeValue.toArray();
    return true;
}

bool LibraryStore::writeReadingData(const QString &bookDirectory, const QString &bookId,
                                    const QJsonArray &annotations, const QJsonArray &notes,
                                    const QJsonArray &noteTree,
                                    QString *errorMessage)
{
    const QString directory = absoluteBookDirectory(bookDirectory);
    if (!checkLibraryWrite(errorMessage))
        return false;
    if (!isManagedBookDirectory(directory) || QFileInfo(directory).isSymLink()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("阅读数据目录缺失或不安全。");
        return false;
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-annotations"));
    root.insert(QStringLiteral("schema_version"), 4);
    root.insert(QStringLiteral("book_id"), bookId);
    root.insert(QStringLiteral("annotations"), annotations);
    root.insert(QStringLiteral("notes"), notes);
    root.insert(QStringLiteral("note_tree"), noteTree);
    const QString path = QDir(absoluteBookDirectory(bookDirectory)).filePath(QStringLiteral("annotations.json"));
    if (QFileInfo(path).isSymLink()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("annotations.json 不能是符号链接。");
        return false;
    }
    PerformanceTimer write("reading_json_serialize_commit");
    const bool saved = writeJsonObjectAtomic(path, root, errorMessage);
    if (saved) {
        PerformanceTrace::count("reading_json_writes");
        if (PerformanceTrace::current())
            PerformanceTrace::observe("reading_json_written_bytes", QFileInfo(path).size());
    }
    return saved;
}

QString LibraryStore::absoluteBookDirectory(const QString &bookDirectory) const
{
    if (m_rootPath.isEmpty() || !isSafeLibraryRelativePath(bookDirectory))
        return QString();
    return QDir(m_rootPath).filePath(bookDirectory);
}

bool LibraryStore::isManagedBookDirectory(const QString &absolutePath) const
{
    if (m_rootPath.isEmpty())
        return false;
    const QString booksRoot = QDir(m_rootPath).filePath(QStringLiteral("books"));
    return isPathInside(absolutePath, booksRoot);
}

QString LibraryStore::sourceOverride(const QString &bookId) const
{
    return m_sourceOverrides.value(bookId);
}

bool LibraryStore::setSourceOverride(const QString &bookId, const QString &absolutePath,
                                     QString *errorMessage)
{
    if (!QDir::isAbsolutePath(absolutePath)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("本机覆盖路径必须是绝对路径。");
        return false;
    }
    return updateSourceOverride(bookId, QFileInfo(absolutePath).absoluteFilePath(), errorMessage);
}

bool LibraryStore::clearSourceOverride(const QString &bookId, QString *errorMessage)
{
    return updateSourceOverride(bookId, {}, errorMessage);
}

bool LibraryStore::loadSources(QString *errorMessage)
{
    m_sourcesPath = QDir(appConfigDirectory()).filePath(QStringLiteral("sources.json"));
    m_sourceOverrides.clear();
    m_sourcesRoot = QJsonObject();
    m_sourcesFingerprint.clear();
    const QFileInfo sourceFile(m_sourcesPath);
    if (sourceFile.exists() || sourceFile.isSymLink()) {
        const QByteArray before = currentHash(m_sourcesPath);
        if (sourceFile.isSymLink() || before.isEmpty()
            || !readJsonObject(m_sourcesPath, &m_sourcesRoot, errorMessage)
            || before != currentHash(m_sourcesPath)) {
            if (errorMessage && errorMessage->isEmpty())
                *errorMessage = QStringLiteral("本机 sources.json 不可读取或已在读取期间变化。");
            return false;
        }
        if (m_sourcesRoot.value(QStringLiteral("format")) != QLatin1String("pano-local-sources")
            || m_sourcesRoot.value(QStringLiteral("schema_version")).toInt(-1) != 1
            || !m_sourcesRoot.value(QStringLiteral("libraries")).isObject()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("本机 sources.json 版本不受支持，拒绝覆盖。");
            return false;
        }
        m_sourcesFingerprint = before;
    } else {
        m_sourcesRoot.insert(QStringLiteral("format"), QStringLiteral("pano-local-sources"));
        m_sourcesRoot.insert(QStringLiteral("schema_version"), 1);
        m_sourcesRoot.insert(QStringLiteral("libraries"), QJsonObject());
    }
    const QJsonObject libraries = m_sourcesRoot.value(QStringLiteral("libraries")).toObject();
    for (auto library = libraries.constBegin(); library != libraries.constEnd(); ++library) {
        const auto value = library.value().toObject().value(QStringLiteral("source_overrides"));
        bool valid = !library.key().isEmpty() && library.value().isObject() && value.isObject();
        const QJsonObject overrides = value.toObject();
        for (auto entry = overrides.constBegin(); entry != overrides.constEnd(); ++entry) {
            if (entry.key().isEmpty() || !isPortableAbsolutePath(entry.value().toString())) {
                valid = false;
                break;
            }
        }
        if (!valid) {
            if (errorMessage)
                *errorMessage = QStringLiteral("本机 sources.json 包含无效路径覆盖，已暂停写入。");
            return false;
        }
        if (library.key() == m_libraryId) {
            for (auto entry = overrides.constBegin(); entry != overrides.constEnd(); ++entry)
                m_sourceOverrides.insert(entry.key(), entry.value().toString());
        }
    }
    m_sourcesLoaded = true;
    return true;
}

bool LibraryStore::updateSourceOverride(const QString &bookId, const QString &path,
                                        QString *errorMessage)
{
    if (!checkLibraryWrite(errorMessage) || m_protectedFiles.contains(m_sourcesPath)) {
        if (errorMessage && m_protectedFiles.contains(m_sourcesPath))
            *errorMessage = m_protectedFiles.value(m_sourcesPath);
        return false;
    }
    if (!m_sourcesLoaded && !loadSources(errorMessage))
        return false;
    if (!ensureDirectory(QFileInfo(m_sourcesPath).absolutePath(), errorMessage))
        return false;
    QLockFile lock(m_sourcesPath + QStringLiteral(".lock"));
    const QFileInfo info(m_sourcesPath);
    if (!lock.tryLock(0) || info.isSymLink() || currentHash(m_sourcesPath) != m_sourcesFingerprint
        || (info.exists() && m_sourcesFingerprint.isEmpty())) {
        if (errorMessage)
            *errorMessage = QStringLiteral("本机 sources.json 被锁定或已在外部修改，请重新打开书库。");
        return false;
    }

    QJsonObject candidate = m_sourcesRoot;
    QJsonObject libraries = candidate.value(QStringLiteral("libraries")).toObject();
    QJsonObject library = libraries.value(m_libraryId).toObject();
    QJsonObject overrides = library.value(QStringLiteral("source_overrides")).toObject();
    if (path.isEmpty())
        overrides.remove(bookId);
    else
        overrides.insert(bookId, path);
    library.insert(QStringLiteral("source_overrides"), overrides);
    libraries.insert(m_libraryId, library);
    candidate.insert(QStringLiteral("libraries"), libraries);
    if (!writeJsonObjectAtomic(m_sourcesPath, candidate, errorMessage))
        return false;
    m_sourcesFingerprint = currentHash(m_sourcesPath);
    m_sourcesRoot = candidate;
    if (path.isEmpty())
        m_sourceOverrides.remove(bookId);
    else
        m_sourceOverrides.insert(bookId, path);
    return true;
}

bool LibraryStore::checkFileWrite(const QString &relativePath, QString *errorMessage) const
{
    return checkLibraryWrite(errorMessage)
        && checkExternalChange(QDir(m_rootPath).filePath(relativePath), errorMessage);
}

bool LibraryStore::writeChecked(const QString &path, const QJsonObject &object, QString *errorMessage)
{
    if (!m_open) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库未打开。");
        return false;
    }
    if (!checkLibraryWrite(errorMessage))
        return false;
    if (!checkExternalChange(path, errorMessage))
        return false;
    if (!writeJsonObjectAtomic(path, object, errorMessage))
        return false;
    rememberHash(path);
    return true;
}

void LibraryStore::rememberHash(const QString &path)
{
    const QByteArray digest = currentHash(path);
    if (digest.isEmpty())
        m_fileHashes.remove(path);
    else
        m_fileHashes.insert(path, digest);
}

QByteArray LibraryStore::currentHash(const QString &path) const
{
    if (!QFileInfo::exists(path))
        return {};
    return sha256File(path);
}

bool LibraryStore::checkExternalChange(const QString &path, QString *errorMessage) const
{
    // A missing optional sidecar can be created under a safe ancestor, but
    // neither an existing parent nor the final file may redirect the write.
    QDir parent(QFileInfo(path).absolutePath());
    while (!parent.exists() && parent.absolutePath() != m_rootPath && parent.cdUp()) {
    }
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    if (parent.canonicalPath().compare(parent.absolutePath(), pathCase) != 0) {
        if (errorMessage)
            *errorMessage = QStringLiteral("辅助文件的目录不安全，已停止写入：%1").arg(path);
        return false;
    }
    const auto protectedFile = m_protectedFiles.constFind(path);
    if (protectedFile != m_protectedFiles.cend() || QFileInfo(path).isSymLink()) {
        if (errorMessage)
            *errorMessage = protectedFile != m_protectedFiles.cend() ? *protectedFile
                : QStringLiteral("文件路径是符号链接，已停止写入：%1").arg(path);
        return false;
    }
    const QByteArray remembered = m_fileHashes.value(path);
    if (remembered.isEmpty()) {
        if (!QFileInfo::exists(path))
            return true;
        if (errorMessage)
            *errorMessage = QStringLiteral("文件在打开书库后已由外部创建，已停止写入：%1").arg(path);
        return false;
    }
    if (!QFileInfo::exists(path)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("文件在打开书库后被外部删除，已停止写入：%1").arg(path);
        return false;
    }
    const QByteArray current = currentHash(path);
    if (current != remembered) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("文件在外部被修改，已停止写入以保护数据：%1。"
                                           "请关闭书库并重新打开后再操作。")
                                .arg(path);
        }
        return false;
    }
    return true;
}

} // namespace pano
