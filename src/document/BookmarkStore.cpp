#include "BookmarkStore.h"

#include "common/DataCompatibility.h"

#include "common/JsonUtils.h"
#include "storage/LibraryStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSizeF>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>

namespace pano {

BookmarkStore::BookmarkStore(QObject *parent)
    : QObject(parent)
{
}

bool BookmarkStore::load(const QString &bookDirectory, const QString &bookId, QString *errorMessage,
                         const QVector<QSizeF> *pageSizes)
{
    m_bookDirectory = QDir(bookDirectory).canonicalPath();
    m_bookId = bookId;
    m_filePath = QDir(m_bookDirectory).filePath(QStringLiteral("bookmarks.json"));
    m_loaded = false;
    m_bookmarks.clear();
    m_loadedFingerprint.clear();
    m_dirty = false;

    const QFileInfo file(m_filePath);
    if (m_bookDirectory.isEmpty() || file.isSymLink() || (file.exists() && !file.isFile())) {
        if (errorMessage)
            *errorMessage = tr("书签文件路径无效：%1").arg(m_filePath);
        return false;
    }
    if (!file.exists()) {
        m_loaded = true;
        emit bookmarksChanged();
        emit dirtyChanged(false);
        return true;
    }

    QJsonObject root;
    QByteArray digest;
    if (!readJsonObject(m_filePath, &root, errorMessage, &digest))
        return false;
    if (!checkHeader(root, QStringLiteral("pano-bookmarks"), errorMessage, m_filePath))
        return false;
    if (root.value(QStringLiteral("book_id")).toString() != bookId) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书签文件属于其他书籍，已停止加载。");
        return false;
    }

    const auto entries = root.value(QStringLiteral("bookmarks"));
    if (!LibraryStore::validateBookmarkEntries(entries, errorMessage))
        return false;
    const QJsonArray array = entries.toArray();
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        Bookmark bookmark;
        bookmark.id = object.value(QStringLiteral("id")).toString();
        bookmark.title = object.value(QStringLiteral("title")).toString();
        bookmark.pageIndex = object.value(QStringLiteral("page_index")).toInt(-1);
        const QJsonObject position = object.value(QStringLiteral("position")).toObject();
        bookmark.position = QPointF(position.value(QStringLiteral("x")).toDouble(),
                                    position.value(QStringLiteral("y")).toDouble());
        bookmark.createdAt = object.value(QStringLiteral("created_at")).toString();
        m_bookmarks.append(bookmark);
    }

    if (pageSizes) {
        for (const Bookmark &bookmark : m_bookmarks) {
            if (bookmark.pageIndex < 0 || bookmark.pageIndex >= pageSizes->size()
                || !std::isfinite(bookmark.position.x()) || !std::isfinite(bookmark.position.y())) {
                m_bookmarks.clear();
                if (errorMessage)
                    *errorMessage = tr("书签页码或位置无效，已暂停书签编辑并保留原文件。");
                return false;
            }
            const QSizeF &page = pageSizes->at(bookmark.pageIndex);
            constexpr qreal tolerance = 0.01;
            if (page.width() <= 0.0 || page.height() <= 0.0
                || bookmark.position.x() < -tolerance || bookmark.position.y() < -tolerance
                || bookmark.position.x() > page.width() + tolerance
                || bookmark.position.y() > page.height() + tolerance) {
                m_bookmarks.clear();
                if (errorMessage)
                    *errorMessage = tr("书签位置超出当前文档页面，已暂停书签编辑并保留原文件。");
                return false;
            }
        }
    }

    m_loadedFingerprint = digest;
    m_loaded = true;
    emit bookmarksChanged();
    emit dirtyChanged(false);
    return true;
}

bool BookmarkStore::save(QString *errorMessage)
{
    if (!m_loaded) {
        if (errorMessage)
            *errorMessage = tr("书签文件未能完整读取，已暂停保存。");
        return false;
    }
    if (!m_dirty)
        return true;
    const QFileInfo file(m_filePath);
    if (QDir(m_bookDirectory).canonicalPath() != m_bookDirectory || file.isSymLink()
        || (m_loadedFingerprint.isEmpty() ? file.exists()
            : !file.isFile() || sha256File(m_filePath) != m_loadedFingerprint)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书签文件已被外部修改，已停止保存以避免覆盖。");
        return false;
    }

    QJsonArray array;
    for (const Bookmark &bookmark : m_bookmarks) {
        QJsonObject object;
        object.insert(QStringLiteral("id"), bookmark.id);
        object.insert(QStringLiteral("title"), bookmark.title);
        object.insert(QStringLiteral("page_index"), bookmark.pageIndex);
        QJsonObject position;
        position.insert(QStringLiteral("x"), bookmark.position.x());
        position.insert(QStringLiteral("y"), bookmark.position.y());
        object.insert(QStringLiteral("position"), position);
        object.insert(QStringLiteral("created_at"), bookmark.createdAt);
        array.append(object);
    }
    QJsonObject root;
    writeHeader(root, QStringLiteral("pano-bookmarks"));
    root.insert(QStringLiteral("book_id"), m_bookId);
    root.insert(QStringLiteral("bookmarks"), array);

    QByteArray digest;
    if (m_loadedFingerprint.isEmpty()) {
        // Another writer can create the first file between our check and publication.
        QTemporaryDir stage(QDir(m_bookDirectory).filePath(QStringLiteral(".bookmarks-XXXXXX")));
        if (!stage.isValid()) {
            if (errorMessage)
                *errorMessage = stage.errorString();
            return false;
        }
        const QString staged = stage.filePath(QStringLiteral("bookmarks.json"));
        if (!writeJsonObjectAtomic(staged, root, errorMessage, &digest))
            return false;
        QFile created(staged);
        if (!created.rename(m_filePath)) {
            if (errorMessage)
                *errorMessage = tr("无法创建书签文件：%1").arg(created.errorString());
            return false;
        }
    } else if (!writeJsonObjectAtomic(m_filePath, root, errorMessage, &digest)) {
        return false;
    }
    m_loadedFingerprint = digest;
    setDirty(false);
    return true;
}

QString BookmarkStore::addBookmark(const QString &title, int pageIndex, const QPointF &position)
{
    if (!m_loaded || pageIndex < 0 || !std::isfinite(position.x()) || !std::isfinite(position.y()))
        return {};
    Bookmark bookmark;
    bookmark.id = newStableId();
    bookmark.title = title.trimmed().isEmpty()
        ? QStringLiteral("第 %1 页").arg(pageIndex + 1)
        : title.trimmed();
    bookmark.pageIndex = pageIndex;
    bookmark.position = position;
    bookmark.createdAt = utcNowIso();
    m_bookmarks.append(bookmark);
    setDirty(true);
    emit bookmarksChanged();
    return bookmark.id;
}

bool BookmarkStore::renameBookmark(const QString &id, const QString &title)
{
    for (Bookmark &bookmark : m_bookmarks) {
        if (bookmark.id != id)
            continue;
        const QString next = title.trimmed();
        if (next.isEmpty() || next == bookmark.title)
            return false;
        bookmark.title = next;
        setDirty(true);
        emit bookmarksChanged();
        return true;
    }
    return false;
}

bool BookmarkStore::removeBookmark(const QString &id)
{
    const auto it = std::find_if(m_bookmarks.begin(), m_bookmarks.end(),
                                 [&](const Bookmark &b) { return b.id == id; });
    if (it == m_bookmarks.end())
        return false;
    m_bookmarks.erase(it);
    setDirty(true);
    emit bookmarksChanged();
    return true;
}

bool BookmarkStore::sortByPage()
{
    QVector<Bookmark> sorted = m_bookmarks;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Bookmark &a, const Bookmark &b) {
        if (a.pageIndex != b.pageIndex)
            return a.pageIndex < b.pageIndex;
        if (a.position.y() != b.position.y())
            return a.position.y() < b.position.y();
        return a.position.x() < b.position.x();
    });
    if (sorted == m_bookmarks)
        return false;
    m_bookmarks = sorted;
    setDirty(true);
    emit bookmarksChanged();
    return true;
}

const Bookmark *BookmarkStore::find(const QString &id) const
{
    for (const Bookmark &bookmark : m_bookmarks) {
        if (bookmark.id == id)
            return &bookmark;
    }
    return nullptr;
}

void BookmarkStore::setDirty(bool dirty)
{
    if (m_dirty == dirty)
        return;
    m_dirty = dirty;
    emit dirtyChanged(dirty);
}

} // namespace pano
