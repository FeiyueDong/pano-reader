#include "common/LibraryTypes.h"

#include <QRegularExpression>
#include <QSet>

namespace pano {

QString importModeToString(ImportMode mode)
{
    return mode == ImportMode::Reference ? QStringLiteral("reference") : QStringLiteral("copy");
}

bool importModeFromString(const QString &value, ImportMode *mode)
{
    if (value == QLatin1String("copy")) {
        if (mode)
            *mode = ImportMode::Copy;
        return true;
    }
    if (value == QLatin1String("reference")) {
        if (mode)
            *mode = ImportMode::Reference;
        return true;
    }
    return false;
}

QString importModeDisplayName(ImportMode mode)
{
    return mode == ImportMode::Reference ? QStringLiteral("映射") : QStringLiteral("拷贝");
}

QString readingStatusKey(ReadingStatus status)
{
    switch (status) {
    case ReadingStatus::Unread: return QStringLiteral("unread");
    case ReadingStatus::Reading: return QStringLiteral("reading");
    case ReadingStatus::Finished: return QStringLiteral("finished");
    }
    return {};
}

QString readingStatusLabel(ReadingStatus status)
{
    switch (status) {
    case ReadingStatus::Unread: return QStringLiteral("未读");
    case ReadingStatus::Reading: return QStringLiteral("阅读中");
    case ReadingStatus::Finished: return QStringLiteral("已读完");
    }
    return {};
}

QString sourceStatusLabel(SourceStatus status)
{
    switch (status) {
    case SourceStatus::Unverified: return QStringLiteral("可用（未验证）");
    case SourceStatus::Verified: return QStringLiteral("已验证");
    case SourceStatus::Missing: return QStringLiteral("缺失／待定位");
    case SourceStatus::Mismatch: return QStringLiteral("内容不一致");
    case SourceStatus::Error: return QStringLiteral("读取或数据异常");
    }
    return {};
}

QStringList normalizedBookTags(const QStringList &tags)
{
    QStringList normalized;
    QSet<QString> seen;
    for (const QString &tag : tags) {
        const QString name = tag.trimmed();
        const QString key = name.toCaseFolded();
        if (name.isEmpty() || seen.contains(key))
            continue;
        seen.insert(key);
        normalized.append(name);
    }
    return normalized;
}

bool isPortableAbsolutePath(const QString &path)
{
    QString normalized = path;
    normalized.replace(QLatin1Char(92), QLatin1Char('/'));
    static const QRegularExpression drive(QStringLiteral("^[A-Za-z]:/"));
    return !path.contains(QChar::Null)
        && (path.startsWith(QLatin1Char('/')) || drive.match(normalized).hasMatch()
            || normalized.startsWith(QStringLiteral("//")));
}

QString zoomModeToString(ZoomMode mode)
{
    switch (mode) {
    case ZoomMode::FitWidth:
        return QStringLiteral("fit_width");
    case ZoomMode::FitPage:
        return QStringLiteral("fit_page");
    case ZoomMode::Fixed:
        break;
    }
    return QStringLiteral("fixed");
}

bool zoomModeFromString(const QString &value, ZoomMode *mode)
{
    if (value == QLatin1String("fixed")) {
        if (mode)
            *mode = ZoomMode::Fixed;
        return true;
    }
    if (value == QLatin1String("fit_width")) {
        if (mode)
            *mode = ZoomMode::FitWidth;
        return true;
    }
    if (value == QLatin1String("fit_page")) {
        if (mode)
            *mode = ZoomMode::FitPage;
        return true;
    }
    return false;
}

QString zoomModeDisplayName(ZoomMode mode)
{
    switch (mode) {
    case ZoomMode::FitWidth:
        return QStringLiteral("适应宽度");
    case ZoomMode::FitPage:
        return QStringLiteral("适应页面");
    case ZoomMode::Fixed:
        break;
    }
    return QStringLiteral("固定比例");
}

int LibraryData::bookIndex(const QString &bookId) const
{
    for (int i = 0; i < books.size(); ++i) {
        if (books.at(i).id == bookId)
            return i;
    }
    return -1;
}

int LibraryData::shelfIndex(const QString &shelfId) const
{
    for (int i = 0; i < shelves.size(); ++i) {
        if (shelves.at(i).id == shelfId)
            return i;
    }
    return -1;
}

BookRecord *LibraryData::book(const QString &bookId)
{
    const int index = bookIndex(bookId);
    return index >= 0 ? &books[index] : nullptr;
}

const BookRecord *LibraryData::book(const QString &bookId) const
{
    const int index = bookIndex(bookId);
    return index >= 0 ? &books.at(index) : nullptr;
}

ShelfRecord *LibraryData::shelf(const QString &shelfId)
{
    const int index = shelfIndex(shelfId);
    return index >= 0 ? &shelves[index] : nullptr;
}

const ShelfRecord *LibraryData::shelf(const QString &shelfId) const
{
    const int index = shelfIndex(shelfId);
    return index >= 0 ? &shelves.at(index) : nullptr;
}

} // namespace pano
