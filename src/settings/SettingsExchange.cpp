#include "settings/SettingsManager.h"

#include "common/DataCompatibility.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QCryptographicHash>

#include "common/JsonUtils.h"
#include "reader/PageLayout.h"
#include "settings/ThemeManager.h"

namespace pano {

namespace {

const QString AppearanceCategory = QStringLiteral("appearance");
const QString BehaviorCategory = QStringLiteral("behavior");
const QString Tools = QStringLiteral("tools");
const QString Format = QStringLiteral("pano-settings-export");
constexpr qint64 Limit = 1024 * 1024;

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

QJsonObject appearance(const AppSettings &app)
{
    return {{QStringLiteral("theme"), app.themeKey}, {QStringLiteral("ui_font_size"), app.uiFontSize},
            {QStringLiteral("editor_font_size"), app.editorFontSize}, {QStringLiteral("read_font_size"), app.readFontSize},
            {QStringLiteral("icon_size"), app.iconSize}};
}

QJsonObject behavior(const AppSettings &app)
{
    return {{QStringLiteral("default_editor_mode"), app.defaultEditorMode},
            {QStringLiteral("restore_last_library"), app.libraryStartup != LibraryStartup::Choose},
            {QStringLiteral("restore_open_tabs"), app.restoreOpenTabs},
            {QStringLiteral("autosave_seconds"), app.autosaveSeconds},
            {QStringLiteral("default_import_mode"), importModeToString(app.defaultImportMode)},
            {QStringLiteral("library_cover_view"), app.libraryCoverView},
            {QStringLiteral("default_layout_mode"), app.defaultLayoutMode},
            {QStringLiteral("default_zoom_mode"), zoomModeToString(app.defaultZoomMode)},
            {QStringLiteral("first_page_alone"), app.firstPageAlone},
            {QStringLiteral("page_gap"), app.pageGap},
            {QStringLiteral("wheel_turns_page"), app.wheelTurnsPage}};
}

bool inRange(const QJsonObject &object, const QString &key, int low, int high)
{
    const int value = object.value(key).toInt(-1);
    return value >= low && value <= high;
}

bool applyAppearance(const QJsonObject &values, AppSettings *app)
{
    if (values.keys() != appearance(*app).keys()
        || !inRange(values, QStringLiteral("ui_font_size"), ThemeManager::MinUiFontSize, ThemeManager::MaxUiFontSize)
        || !inRange(values, QStringLiteral("editor_font_size"), 8, 24)
        || !inRange(values, QStringLiteral("read_font_size"), 8, 28)
        || !inRange(values, QStringLiteral("icon_size"), 14, 32))
        return false;
    ThemeId theme;
    const QString key = values.value(QStringLiteral("theme")).toString();
    if (!ThemeManager::fromKey(key, &theme))
        return false;
    app->themeKey = key;
    app->uiFontSize = values.value(QStringLiteral("ui_font_size")).toInt();
    app->editorFontSize = values.value(QStringLiteral("editor_font_size")).toInt();
    app->readFontSize = values.value(QStringLiteral("read_font_size")).toInt();
    app->iconSize = values.value(QStringLiteral("icon_size")).toInt();
    return true;
}

bool applyBehavior(const QJsonObject &values, AppSettings *app)
{
    if (values.keys() != behavior(*app).keys()
        || !inRange(values, QStringLiteral("default_editor_mode"), 0, 2)
        || !inRange(values, QStringLiteral("autosave_seconds"), 1, 30)
        || !inRange(values, QStringLiteral("page_gap"), 8, 64))
        return false;
    for (const auto &key : {QStringLiteral("restore_last_library"), QStringLiteral("restore_open_tabs"),
             QStringLiteral("library_cover_view"), QStringLiteral("first_page_alone"), QStringLiteral("wheel_turns_page")}) {
        if (!values.value(key).isBool())
            return false;
    }
    PageLayoutMode layout;
    if (!importModeFromString(values.value(QStringLiteral("default_import_mode")).toString(), &app->defaultImportMode)
        || !zoomModeFromString(values.value(QStringLiteral("default_zoom_mode")).toString(), &app->defaultZoomMode)
        || !pageLayoutModeFromString(values.value(QStringLiteral("default_layout_mode")).toString(), &layout))
        return false;
    app->defaultLayoutMode = pageLayoutModeToString(layout);
    app->defaultEditorMode = values.value(QStringLiteral("default_editor_mode")).toInt();
    app->autosaveSeconds = values.value(QStringLiteral("autosave_seconds")).toInt();
    app->pageGap = values.value(QStringLiteral("page_gap")).toInt();
    if (!values.value(QStringLiteral("restore_last_library")).toBool())
        app->libraryStartup = LibraryStartup::Choose;
    else if (app->libraryStartup != LibraryStartup::Default)
        app->libraryStartup = LibraryStartup::Last;
    app->restoreOpenTabs = values.value(QStringLiteral("restore_open_tabs")).toBool();
    app->libraryCoverView = values.value(QStringLiteral("library_cover_view")).toBool();
    app->firstPageAlone = values.value(QStringLiteral("first_page_alone")).toBool();
    app->wheelTurnsPage = values.value(QStringLiteral("wheel_turns_page")).toBool();
    return true;
}

bool readLimited(const QString &path, QByteArray *bytes, QString *error)
{
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() > Limit || !file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("无法安全读取偏好文件：%1").arg(path));
    *bytes = file.read(Limit + 1);
    if (file.error() != QFileDevice::NoError || bytes->size() > Limit)
        return fail(error, QStringLiteral("偏好文件读取失败或大小超限：%1").arg(path));
    return true;
}

bool validateBundle(const QJsonObject &root, QStringList *found, QString *error)
{
    if (!checkHeader(root, Format, error))
        return false;
    if (!root.value(QStringLiteral("categories")).isObject())
        return fail(error, QStringLiteral("偏好文件的 categories 字段无效。"));
    const auto groups = root.value(QStringLiteral("categories")).toObject();
    AppSettings settings;
    ToolPresets tools;
    QStringList categories;
    for (auto entry = groups.begin(); entry != groups.end(); ++entry) {
        if (!entry.value().isObject())
            return fail(error, QStringLiteral("偏好类别格式无效：%1").arg(entry.key()));
        const auto object = entry.value().toObject();
        bool valid = false;
        if (entry.key() == AppearanceCategory)
            valid = applyAppearance(object, &settings);
        else if (entry.key() == BehaviorCategory)
            valid = applyBehavior(object, &settings);
        else if (entry.key() == Tools) {
            if (!tools.loadExchangeJson(object, error))
                return false;
            valid = true;
        }
        if (!valid)
            return fail(error, QStringLiteral("偏好类别不受支持或含无效字段：%1").arg(entry.key()));
        categories.append(entry.key());
    }
    if (categories.isEmpty())
        return fail(error, QStringLiteral("偏好文件没有可导入的类别。"));
    if (found)
        *found = categories;
    return true;
}

void overlay(QJsonObject &target, const QJsonObject &fields)
{
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        target.insert(it.key(), it.value());
}

struct PendingConfig {
    QString path;
    QByteArray original;
    QByteArray replacement;
    bool existed = false;
};

bool readLocal(PendingConfig *file, const QString &format, QJsonObject *object, QString *error)
{
    const QFileInfo info(file->path);
    if (!info.exists() && !info.isSymLink()) {
        *object = makeHeader(format);
        return true;
    }
    if (!readLimited(file->path, &file->original, error))
        return false;
    const auto document = QJsonDocument::fromJson(file->original);
    if (!document.isObject())
        return fail(error, QStringLiteral("本机偏好文件内容无效，已保留原件：%1").arg(file->path));
    *object = document.object();
    if (!checkHeader(*object, format, error, file->path))
        return false;
    file->existed = true;
    return true;
}

bool stillCurrent(const PendingConfig &file)
{
    const QFileInfo info(file.path);
    if (!file.existed)
        return !info.exists() && !info.isSymLink();
    QByteArray current;
    return readLimited(file.path, &current, nullptr) && current == file.original;
}

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool commitPreferences(const QString &directory, const QVector<PendingConfig> &files, QString *error)
{
    if (!ensureDirectory(directory, error))
        return false;
    QLockFile lock(QDir(directory).filePath(QStringLiteral(".pano-preferences.lock")));
    if (!lock.tryLock(0))
        return fail(error, QStringLiteral("本机偏好正被另一个任务使用。"));
    QTemporaryDir originals(QDir(directory).filePath(QStringLiteral(".pano-preferences-XXXXXX")));
    if (!originals.isValid())
        return fail(error, QStringLiteral("无法暂存原始偏好。"));
    for (const auto &file : files) {
        if (!stillCurrent(file) || (file.existed && !writeBytes(QDir(originals.path()).filePath(
                    QFileInfo(file.path).fileName()), file.original)))
            return fail(error, QStringLiteral("本机偏好已变化或无法验证原始备份：%1").arg(file.path));
    }
    for (qsizetype i = 0; i < files.size(); ++i) {
        const auto &file = files.at(i);
        if (stillCurrent(file) && writeBytes(file.path, file.replacement))
            continue;
        bool rolledBack = true;
        while (i > 0) {
            const auto &written = files.at(--i);
            QByteArray current;
            if (!readLimited(written.path, &current, nullptr) || current != written.replacement
                || !(written.existed ? writeBytes(written.path, written.original) : QFile::remove(written.path)))
                rolledBack = false;
        }
        if (!rolledBack)
            originals.setAutoRemove(false);
        return fail(error, rolledBack ? QStringLiteral("偏好发布失败，已恢复之前写入的文件。")
            : QStringLiteral("部分原始偏好需人工恢复，备份保留在 %1。").arg(originals.path()));
    }
    return true;
}

} // namespace

bool SettingsManager::exportPreferences(const QString &path, QString *error) const
{
    const QFileInfo target(path);
    const QString parent = target.absolutePath();
    if (target.exists() || target.isSymLink() || QFileInfo(parent).canonicalFilePath() != parent)
        return fail(error, QStringLiteral("偏好导出目标已存在或路径不安全。"));
    const QJsonObject categories{{AppearanceCategory, appearance(m_settings)}, {BehaviorCategory, behavior(m_settings)},
                                 {Tools, m_toolPresets.toJson()}};
    QJsonObject root = makeHeader(Format);
    root.insert(QStringLiteral("categories"), categories);
    QTemporaryFile file(QDir(parent).filePath(QStringLiteral(".pano-preferences-XXXXXX")));
    const QByteArray data = QJsonDocument(root).toJson();
    if (data.size() > Limit)
        return fail(error, QStringLiteral("偏好内容超过 1 MiB 上限，无法导出为可重新导入的偏好文件。"));
    if (!file.open() || file.write(data) != data.size() || !file.flush())
        return fail(error, QStringLiteral("无法写入待发布的偏好文件。"));
    if (QFileInfo(path).exists() || QFileInfo(path).isSymLink() || !file.rename(target.absoluteFilePath()))
        return fail(error, QStringLiteral("无法无覆盖发布偏好文件。"));
    file.setAutoRemove(false);
    return true;
}

bool SettingsManager::previewPreferences(const QString &path, QJsonObject *bundle, QStringList *categories, QString *error)
{
    QByteArray bytes;
    if (!readLimited(path, &bytes, error))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject())
        return fail(error, QStringLiteral("无法读取有效的软件偏好导出。"));
    if (!validateBundle(doc.object(), categories, error))
        return false;
    *bundle = doc.object();
    return true;
}

bool SettingsManager::importPreferences(const QJsonObject &bundle, const QStringList &selected, QString *error)
{
    QStringList available;
    if (!validateBundle(bundle, &available, error))
        return false;
    for (const QString &category : selected) {
        if (!available.contains(category))
            return fail(error, QStringLiteral("选择的偏好类别不在导入文件中。"));
    }
    if (selected.isEmpty())
        return true;
    const auto categories = bundle.value(QStringLiteral("categories")).toObject();
    QVector<PendingConfig> changes;
    AppSettings next = m_settings;
    ToolPresets nextTools = m_toolPresets;
    if (selected.contains(AppearanceCategory) || selected.contains(BehaviorCategory)) {
        if (!generalFileUnchanged(error))
            return false;
        PendingConfig file{generalFilePath(), {}, {}, false};
        QJsonObject current;
        if (!readLocal(&file, QStringLiteral("pano-settings-general"), &current, error))
            return false;
        const auto digest = file.existed ? QCryptographicHash::hash(file.original, QCryptographicHash::Sha256) : QByteArray();
        if (digest != m_generalDigest)
            return fail(error, tr("通用配置已在外部更改，无法导入：%1").arg(file.path));
        QJsonObject existingAppearance = appearance(m_settings);
        QJsonObject existingBehavior = behavior(m_settings);
        auto copyKnown = [&](QJsonObject &group) {
            for (const QString &key : group.keys()) {
                if (current.contains(key))
                    group.insert(key, current.value(key));
            }
        };
        copyKnown(existingAppearance);
        copyKnown(existingBehavior);
        AppSettings validated;
        if (!applyAppearance(existingAppearance, &validated) || !applyBehavior(existingBehavior, &validated))
            return fail(error, QStringLiteral("本机通用偏好含异常字段，已保留原件。"));
        if (!file.existed) {
            overlay(current, existingAppearance);
            existingBehavior.remove(QStringLiteral("restore_last_library"));
            overlay(current, existingBehavior);
            current.insert(QStringLiteral("startup_mode"), libraryStartupName(m_settings.libraryStartup));
        }
        if (selected.contains(AppearanceCategory)) {
            const auto group = categories.value(AppearanceCategory).toObject();
            if (!applyAppearance(group, &next))
                return false;
            overlay(current, group);
        }
        if (selected.contains(BehaviorCategory)) {
            auto group = categories.value(BehaviorCategory).toObject();
            if (!applyBehavior(group, &next))
                return false;
            if (next.libraryStartup == LibraryStartup::Default && m_defaultLibraryId.isEmpty())
                next.libraryStartup = LibraryStartup::Last;
            group.remove(QStringLiteral("restore_last_library"));
            overlay(current, group);
            current.insert(QStringLiteral("startup_mode"), libraryStartupName(next.libraryStartup));
        }
        file.replacement = QJsonDocument(current).toJson();
        changes.append(std::move(file));
    }
    if (selected.contains(Tools)) {
        if (!toolsFileUnchanged(error))
            return false;
        PendingConfig file{ToolPresets::filePath(), {}, {}, false};
        QJsonObject current;
        if (!readLocal(&file, QStringLiteral("pano-tool-presets"), &current, error))
            return false;
        const auto digest = file.existed ? QCryptographicHash::hash(file.original, QCryptographicHash::Sha256) : QByteArray();
        if (digest != m_toolsDigest)
            return fail(error, tr("工具预设已在外部更改，无法导入：%1").arg(file.path));
        ToolPresets existing;
        if (file.existed && !existing.loadExchangeJson(current, error))
            return fail(error, QStringLiteral("本机工具偏好含异常字段，已保留原件。"));
        if (!nextTools.loadExchangeJson(categories.value(Tools).toObject(), error))
            return false;
        overlay(current, nextTools.toJson());
        file.replacement = QJsonDocument(current).toJson();
        changes.append(std::move(file));
    }
    if (!commitPreferences(configDirectory(), changes, error))
        return false;
    if (selected.contains(AppearanceCategory) || selected.contains(BehaviorCategory)) {
        const auto &contents = changes.constFirst().replacement;
        m_generalRoot = QJsonDocument::fromJson(contents).object();
        m_generalDigest = QCryptographicHash::hash(contents, QCryptographicHash::Sha256);
    }
    if (selected.contains(Tools))
        m_toolsDigest = QCryptographicHash::hash(changes.constLast().replacement, QCryptographicHash::Sha256);
    Changes notifications = changesBetween(m_settings, next);
    if (selected.contains(Tools) && nextTools.toJson() != m_toolPresets.toJson())
        notifications |= ToolSettings;
    m_settings = std::move(next);
    m_toolPresets = std::move(nextTools);
    notifyChanges(notifications);
    return true;
}

} // namespace pano
