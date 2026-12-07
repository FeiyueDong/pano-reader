#include "settings/SettingsManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <utility>

#include "common/JsonUtils.h"

namespace pano {
namespace {

const auto WorkspaceFormat = QStringLiteral("pano-settings-workspace");

QStringList bookIds(const QJsonValue &value)
{
    QStringList ids;
    for (const auto &item : value.toArray()) {
        const QString id = item.toString();
        if (!id.isEmpty() && !ids.contains(id))
            ids.append(id);
    }
    return ids;
}

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

} // namespace

QString SettingsManager::libraryPath(const QString &path)
{
    if (path.trimmed().isEmpty())
        return {};
    const QFileInfo info(QDir::fromNativeSeparators(path));
    const QString canonical = info.isDir() ? info.canonicalFilePath() : QString();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}

const LibraryWorkspace *SettingsManager::libraryEntry(const QString &id) const
{
    for (const auto &entry : m_libraries) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

LibraryWorkspace *SettingsManager::editableLibrary(const QString &id)
{
    for (auto &entry : m_libraries) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

const LibraryWorkspace *SettingsManager::libraryForPath(const QString &path) const
{
#ifdef Q_OS_WIN
    constexpr auto comparison = Qt::CaseInsensitive;
#else
    constexpr auto comparison = Qt::CaseSensitive;
#endif
    const QString key = libraryPath(path);
    for (const auto &entry : m_libraries) {
        if (key.compare(entry.path, comparison) == 0 || key.compare(libraryPath(entry.path), comparison) == 0)
            return &entry;
    }
    return nullptr;
}

QString SettingsManager::startupLibraryId() const
{
    switch (m_settings.libraryStartup) {
    case LibraryStartup::Last: return m_lastLibraryId;
    case LibraryStartup::Default: return m_defaultLibraryId;
    case LibraryStartup::Choose: return {};
    }
    return {};
}

QString SettingsManager::rememberLibrary(const QString &path, const QString &verifiedId, const QString &name)
{
    if (const auto *known = libraryForPath(path)) {
        if (!known->libraryId.isEmpty() && known->libraryId != verifiedId)
            return {};
        m_lastLibraryId = known->id;
        auto *entry = editableLibrary(m_lastLibraryId);
        entry->libraryId = verifiedId;
        entry->path = libraryPath(path);
        entry->lastUsed = utcNowIso();
    } else {
        m_lastLibraryId = newStableId();
        m_libraries.append({m_lastLibraryId, verifiedId, libraryPath(path), name, {}, {}, utcNowIso()});
    }
    emit libraryEntriesChanged();
    return m_lastLibraryId;
}

void SettingsManager::setDefaultLibrary(const QString &id)
{
    if (m_defaultLibraryId != id && (id.isEmpty() || libraryEntry(id))) {
        m_defaultLibraryId = id;
        emit libraryEntriesChanged();
    }
}

void SettingsManager::renameLibrary(const QString &id, const QString &name)
{
    if (auto *entry = editableLibrary(id); entry && !name.trimmed().isEmpty()) {
        entry->name = name.trimmed();
        emit libraryEntriesChanged();
    }
}

bool SettingsManager::relocateLibrary(const QString &id, const QString &path, const QString &verifiedId)
{
    auto *entry = editableLibrary(id);
    const auto *known = libraryForPath(path);
    if (!entry || entry->libraryId.isEmpty() || entry->libraryId != verifiedId || (known && known != entry))
        return false;
    entry->path = libraryPath(path);
    emit libraryEntriesChanged();
    return true;
}

bool SettingsManager::removeLibrary(const QString &id, QString *error)
{
    const auto entries = m_libraries;
    const QString previousLast = m_lastLibraryId;
    const QString previousDefault = m_defaultLibraryId;
    if (!m_libraries.removeIf([&](const LibraryWorkspace &entry) { return entry.id == id; }))
        return true;
    if (m_lastLibraryId == id) {
        m_lastLibraryId.clear();
        QString lastUsed;
        for (const auto &entry : m_libraries) {
            if (entry.lastUsed > lastUsed) {
                lastUsed = entry.lastUsed;
                m_lastLibraryId = entry.id;
            }
        }
    }
    if (m_defaultLibraryId == id)
        m_defaultLibraryId.clear();
    if (!saveWorkspace(error)) {
        m_libraries = entries;
        m_lastLibraryId = previousLast;
        m_defaultLibraryId = previousDefault;
        return false;
    }
    emit libraryEntriesChanged();
    return true;
}

void SettingsManager::setLibraryTabs(const QString &id, const QStringList &books, const QString &active)
{
    if (auto *entry = editableLibrary(id)) {
        entry->openBooks = books;
        entry->lastBookId = books.contains(active) ? active : (books.isEmpty() ? QString() : books.last());
    }
}

QStringList SettingsManager::diagnostics() const
{
    QStringList messages = m_workspaceWarnings;
    if (!m_workspaceLoadError.isEmpty())
        messages.prepend(m_workspaceLoadError);
    if (!m_generalLoadError.isEmpty())
        messages.prepend(m_generalLoadError);
    return messages;
}

void SettingsManager::loadWorkspace()
{
    m_workspaceRoot = {};
    m_workspaceDigest.clear();
    m_workspaceLoadError.clear();
    m_workspaceWarnings.clear();
    m_invalidLibraryEntries = {};
    m_schema1Backup.clear();
    m_libraries.clear();
    m_lastLibraryId.clear();
    m_defaultLibraryId.clear();

    const QString path = workspaceFilePath();
    const QFileInfo file(path);
    if (!file.exists() && !file.isSymLink())
        return;
    QString error;
    if (file.isSymLink() || !readJsonObject(path, &m_workspaceRoot, &error, &m_workspaceDigest)
        || m_workspaceRoot.value(QStringLiteral("format")) != WorkspaceFormat) {
        m_workspaceLoadError = tr("无法读取工作区配置，已保护原件：%1。%2").arg(path, error);
        return;
    }
    const QJsonObject &root = m_workspaceRoot;
    const auto schema = root.value(QStringLiteral("schema_version"));
    if (schema == 1) {
        const auto oldPathValue = root.value(QStringLiteral("last_library"));
        const auto activeValue = root.value(QStringLiteral("last_book_id"));
        const auto booksValue = root.value(QStringLiteral("open_books"));
        const QString oldPath = oldPathValue.toString();
        QStringList books = bookIds(booksValue);
        if ((!oldPathValue.isUndefined() && !oldPathValue.isString())
            || (!activeValue.isUndefined() && !activeValue.isString())
            || (!booksValue.isUndefined() && (!booksValue.isArray() || books.size() != booksValue.toArray().size()))
            || (!oldPath.isEmpty() && !QDir::isAbsolutePath(oldPath))) {
            m_workspaceLoadError = tr("旧工作区的书库或标签格式无效，已保护原件：%1").arg(path);
            return;
        }
        if (!oldPath.isEmpty()) {
            const QString normalized = libraryPath(oldPath);
            m_lastLibraryId = newStableId();
            const QString active = activeValue.toString();
            if (books.isEmpty() && !active.isEmpty())
                books.append(active);
            const QString name = QDir(normalized).dirName();
            m_libraries.append({m_lastLibraryId, {}, normalized, name.isEmpty() ? normalized : name, active, books, {}});
        }
    } else if (schema == 2 && root.value(QStringLiteral("libraries")).isArray()) {
        for (const auto &value : root.value(QStringLiteral("libraries")).toArray()) {
            const QJsonObject item = value.toObject();
            const auto id = item.value(QStringLiteral("entry_id"));
            const auto library = item.value(QStringLiteral("library_id"));
            const auto dir = item.value(QStringLiteral("path"));
            const auto name = item.value(QStringLiteral("display_name"));
            const auto active = item.value(QStringLiteral("last_book_id"));
            const auto books = item.value(QStringLiteral("open_books"));
            const auto last = item.value(QStringLiteral("last_used"));
            const auto ids = bookIds(books);
            if (id.toString().isEmpty() || !library.isString() || !QDir::isAbsolutePath(dir.toString())
                || dir.toString().isEmpty() || name.toString().trimmed().isEmpty() || !active.isString()
                || !books.isArray() || ids.size() != books.toArray().size()
                || (!last.isUndefined() && !last.isString())
                || libraryEntry(id.toString()) || libraryForPath(dir.toString())) {
                m_invalidLibraryEntries.append(value);
                continue;
            }
            m_libraries.append({id.toString(), library.toString(), libraryPath(dir.toString()), name.toString(),
                                active.toString(), ids, last.toString()});
        }
        if (!m_invalidLibraryEntries.isEmpty())
            m_workspaceWarnings.append(tr("%1 条书库入口无效，原记录已保留：%2")
                                           .arg(m_invalidLibraryEntries.size()).arg(path));
        const auto reference = [&](const QString &key) {
            const auto value = root.value(key);
            if (value.isString() && (value.toString().isEmpty() || libraryEntry(value.toString())))
                return value.toString();
            m_workspaceWarnings.append(tr("工作区的 %1 引用无效：%2").arg(key, path));
            return QString();
        };
        m_lastLibraryId = reference(QStringLiteral("last_library"));
        m_defaultLibraryId = reference(QStringLiteral("default_library"));
    } else {
        m_workspaceLoadError = tr("工作区格式不受支持，已保护原件：%1").arg(path);
        return;
    }

    m_settings.libraryNavVisible = root.value(QStringLiteral("library_nav_visible")).toBool(true);
    m_settings.libraryInfoVisible = root.value(QStringLiteral("library_info_visible")).toBool(true);
    m_settings.libraryNavWidth = qBound(160, root.value(QStringLiteral("library_nav_width")).toInt(230), 420);
    m_settings.libraryInfoWidth = qBound(240, root.value(QStringLiteral("library_info_width")).toInt(340), 560);
    m_settings.ribbonCollapsed = root.value(QStringLiteral("ribbon_collapsed")).toBool(false);
    m_settings.readerLeftVisible = root.value(QStringLiteral("reader_left_visible")).toBool(true);
    m_settings.readerRightVisible = root.value(QStringLiteral("reader_right_visible")).toBool(true);
    m_settings.readerLeftWidth = qBound(160, root.value(QStringLiteral("reader_left_width")).toInt(240), 420);
    m_settings.readerRightWidth = qBound(260, root.value(QStringLiteral("reader_right_width")).toInt(340), 560);
}

bool SettingsManager::saveWorkspace(QString *error)
{
    if (!m_workspaceLoadError.isEmpty())
        return fail(error, m_workspaceLoadError);
    if (!ensureDirectory(configDirectory(), error))
        return false;
    const QString path = workspaceFilePath();
    const QFileInfo file(path);
    if (file.isSymLink() || (m_workspaceDigest.isEmpty() ? file.exists() : sha256File(path) != m_workspaceDigest))
        return fail(error, tr("工作区文件已在外部更改，无法保存：%1").arg(path));

    QJsonObject workspace = m_workspaceRoot;
    if (workspace.value(QStringLiteral("schema_version")) == 1) {
        if (m_schema1Backup.isEmpty()) {
            const QString backup = path + QStringLiteral(".schema1-") + newStableId() + QStringLiteral(".bak");
            if (!QFile::copy(path, backup) || sha256File(backup) != m_workspaceDigest)
                return fail(error, tr("无法创建或校验旧工作区备份：%1").arg(backup));
            m_schema1Backup = backup;
        }
        if (sha256File(m_schema1Backup) != m_workspaceDigest || sha256File(path) != m_workspaceDigest)
            return fail(error, tr("旧工作区或备份已变化：%1").arg(path));
        workspace.remove(QStringLiteral("last_book_id"));
        workspace.remove(QStringLiteral("open_books"));
    }
    QJsonArray entries;
    for (const auto &entry : std::as_const(m_libraries)) {
        entries.append(QJsonObject{{QStringLiteral("entry_id"), entry.id},
            {QStringLiteral("library_id"), entry.libraryId}, {QStringLiteral("path"), entry.path},
            {QStringLiteral("display_name"), entry.name}, {QStringLiteral("last_book_id"), entry.lastBookId},
            {QStringLiteral("open_books"), QJsonArray::fromStringList(entry.openBooks)},
            {QStringLiteral("last_used"), entry.lastUsed}});
    }
    for (const auto &invalid : m_invalidLibraryEntries)
        entries.append(invalid);
    workspace.insert(QStringLiteral("format"), WorkspaceFormat);
    workspace.insert(QStringLiteral("schema_version"), 2);
    workspace.insert(QStringLiteral("last_library"), m_lastLibraryId);
    workspace.insert(QStringLiteral("default_library"), m_defaultLibraryId);
    workspace.insert(QStringLiteral("libraries"), entries);
    workspace.insert(QStringLiteral("library_nav_visible"), m_settings.libraryNavVisible);
    workspace.insert(QStringLiteral("library_info_visible"), m_settings.libraryInfoVisible);
    workspace.insert(QStringLiteral("library_nav_width"), m_settings.libraryNavWidth);
    workspace.insert(QStringLiteral("library_info_width"), m_settings.libraryInfoWidth);
    workspace.insert(QStringLiteral("ribbon_collapsed"), m_settings.ribbonCollapsed);
    workspace.insert(QStringLiteral("reader_left_visible"), m_settings.readerLeftVisible);
    workspace.insert(QStringLiteral("reader_right_visible"), m_settings.readerRightVisible);
    workspace.insert(QStringLiteral("reader_left_width"), m_settings.readerLeftWidth);
    workspace.insert(QStringLiteral("reader_right_width"), m_settings.readerRightWidth);
    if (workspace == m_workspaceRoot)
        return true;
    if (!writeJsonObjectAtomic(path, workspace, error, &m_workspaceDigest))
        return false;
    m_workspaceRoot = std::move(workspace);
    return true;
}

} // namespace pano
