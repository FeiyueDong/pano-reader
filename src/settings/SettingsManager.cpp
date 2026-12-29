#include "settings/SettingsManager.h"

#include "common/DataCompatibility.h"
#include "settings/ThemeManager.h"

#include "reader/PageLayout.h"
#include "common/PerformanceTrace.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>

#include "common/JsonUtils.h"

namespace pano {

QString libraryStartupName(LibraryStartup mode)
{
    switch (mode) {
    case LibraryStartup::Default: return QStringLiteral("default_library");
    case LibraryStartup::Choose: return QStringLiteral("choose_library");
    case LibraryStartup::Last: return QStringLiteral("last_library");
    }
    return {};
}

SettingsManager::SettingsManager(QObject *parent)
    : QObject(parent)
{
    m_toolPresets.load(&m_toolsLoadError, &m_toolsDigest);
}

SettingsManager::Changes SettingsManager::changesBetween(const AppSettings &before,
                                                         const AppSettings &after)
{
    Changes changes;
    if (before.themeKey != after.themeKey || before.uiFontSize != after.uiFontSize
        || before.iconSize != after.iconSize)
        changes |= Appearance;
    if (before.editorFontSize != after.editorFontSize || before.readFontSize != after.readFontSize)
        changes |= NoteFonts;
    if (before.defaultLayoutMode != after.defaultLayoutMode
        || before.defaultZoomMode != after.defaultZoomMode
        || before.firstPageAlone != after.firstPageAlone || before.pageGap != after.pageGap)
        changes |= ReadingDefaults;
    if (before.wheelTurnsPage != after.wheelTurnsPage)
        changes |= ReadingInteraction;
    if (before.autosaveSeconds != after.autosaveSeconds)
        changes |= Autosave;
    if (before.defaultEditorMode != after.defaultEditorMode || before.restoreOpenTabs != after.restoreOpenTabs
        || before.libraryStartup != after.libraryStartup || before.defaultImportMode != after.defaultImportMode)
        changes |= Behavior;
    if (before.libraryCoverView != after.libraryCoverView)
        changes |= LibraryViewMode;
    return changes;
}

void SettingsManager::notifyChanges(Changes changes)
{
    if (!changes)
        return;
    PerformanceTrace::count("settings_notifications");
    emit settingsChanged(changes);
}

bool SettingsManager::saveToolPresets(const ToolPresets &presets, QString *error)
{
    if (!toolsFileUnchanged(error) || !presets.save(error, &m_toolsDigest))
        return false;
    if (presets.toJson() != m_toolPresets.toJson()) {
        m_toolPresets = presets;
        notifyChanges(ToolSettings);
    }
    return true;
}

bool SettingsManager::toolsFileUnchanged(QString *error) const
{
    if (!m_toolsLoadError.isEmpty()) {
        if (error)
            *error = m_toolsLoadError;
        return false;
    }
    const QFileInfo file(ToolPresets::filePath());
    if (file.isSymLink() || (m_toolsDigest.isEmpty() ? file.exists()
            : sha256File(file.absoluteFilePath()) != m_toolsDigest)) {
        if (error)
            *error = tr("工具预设已在外部更改，无法保存：%1").arg(file.absoluteFilePath());
        return false;
    }
    return true;
}

QString SettingsManager::configDirectory() const
{
    return QDir(appConfigDirectory()).filePath(QStringLiteral("settings"));
}

QString SettingsManager::generalFilePath() const
{
    return QDir(configDirectory()).filePath(QStringLiteral("general.json"));
}

QString SettingsManager::workspaceFilePath() const
{
    return QDir(configDirectory()).filePath(QStringLiteral("workspace.json"));
}

void SettingsManager::load()
{
    const AppSettings previous = m_settings;
    m_settings = AppSettings();
    m_generalLoadError.clear();
    m_generalWarnings.clear();
    m_generalRoot = {};
    m_generalDigest.clear();
    QString error;
    QFileInfo general(generalFilePath());
    if (general.exists() || general.isSymLink()) {
        const auto &root = m_generalRoot;
        if (!general.isSymLink() && readJsonObject(general.absoluteFilePath(), &m_generalRoot, &error, &m_generalDigest)
            && checkHeader(root, QStringLiteral("pano-settings-general"), &error)) {
            const QString theme = root.value(QStringLiteral("theme")).toString();
            if (!theme.isEmpty()) {
                ThemeId parsedTheme = ThemeId::ModernLight;
                if (ThemeManager::fromKey(theme, &parsedTheme))
                    m_settings.themeKey = theme;
                else
                    m_generalWarnings.append(tr("无法识别主题，已改用默认主题：%1").arg(generalFilePath()));
            }
            m_settings.uiFontSize = qBound(ThemeManager::MinUiFontSize,
                root.value(QStringLiteral("ui_font_size")).toInt(11), ThemeManager::MaxUiFontSize);
            m_settings.editorFontSize = qBound(8, root.value(QStringLiteral("editor_font_size")).toInt(11), 24);
            m_settings.readFontSize = qBound(8, root.value(QStringLiteral("read_font_size")).toInt(12), 28);
            m_settings.iconSize = qBound(14, root.value(QStringLiteral("icon_size")).toInt(20), 32);
            m_settings.defaultEditorMode = qBound(0, root.value(QStringLiteral("default_editor_mode")).toInt(1), 2);
            const auto startup = root.value(QStringLiteral("startup_mode"));
            if (startup == libraryStartupName(LibraryStartup::Default)) {
                m_settings.libraryStartup = LibraryStartup::Default;
            } else if (startup == libraryStartupName(LibraryStartup::Choose)) {
                m_settings.libraryStartup = LibraryStartup::Choose;
            } else if (startup != libraryStartupName(LibraryStartup::Last)) {
                m_settings.libraryStartup = LibraryStartup::Choose;
                m_generalWarnings.append(tr("无法识别启动模式，已改用书库选择页：%1").arg(generalFilePath()));
            }
            m_settings.restoreOpenTabs = root.value(QStringLiteral("restore_open_tabs")).toBool(true);
            m_settings.autosaveSeconds =
                qBound(1, root.value(QStringLiteral("autosave_seconds")).toInt(2), 30);
            ImportMode mode = ImportMode::Copy;
            importModeFromString(root.value(QStringLiteral("default_import_mode")).toString(), &mode);
            m_settings.defaultImportMode = mode;
            m_settings.libraryCoverView =
                root.value(QStringLiteral("library_cover_view")).toBool(true);
            const QString layout = root.value(QStringLiteral("default_layout_mode"))
                                       .toString(QStringLiteral("continuous_single"));
            PageLayoutMode layoutMode = PageLayoutMode::ContinuousSingle;
            if (pageLayoutModeFromString(layout, &layoutMode))
                m_settings.defaultLayoutMode = pageLayoutModeToString(layoutMode);
            ZoomMode defaultZoom = ZoomMode::FitPage;
            zoomModeFromString(root.value(QStringLiteral("default_zoom_mode"))
                                   .toString(QStringLiteral("fit_page")), &defaultZoom);
            m_settings.defaultZoomMode = defaultZoom;
            m_settings.firstPageAlone =
                root.value(QStringLiteral("first_page_alone")).toBool(true);
            m_settings.pageGap = qBound(8, root.value(QStringLiteral("page_gap")).toInt(16), 64);
            m_settings.wheelTurnsPage =
                root.value(QStringLiteral("wheel_turns_page")).toBool(true);
        } else {
            m_settings.libraryStartup = LibraryStartup::Choose;
            m_generalLoadError = tr("无法读取通用配置，已保护原件：%1。%2").arg(generalFilePath(), error);
        }
    }

    loadWorkspace();
    notifyChanges(changesBetween(previous, m_settings));
}

bool SettingsManager::generalFileUnchanged(QString *error) const
{
    if (!m_generalLoadError.isEmpty()) {
        if (error)
            *error = m_generalLoadError;
        return false;
    }
    const QFileInfo file(generalFilePath());
    if (file.isSymLink() || (m_generalDigest.isEmpty() ? file.exists() : sha256File(generalFilePath()) != m_generalDigest)) {
        if (error)
            *error = tr("通用配置已在外部更改，无法保存：%1").arg(generalFilePath());
        return false;
    }
    return true;
}

bool SettingsManager::save(QString *errorMessage)
{
    if (!ensureDirectory(configDirectory(), errorMessage))
        return false;

    // general.json and workspace.json are independent files.  A protected or
    // externally changed file must not prevent the other file (or unrelated
    // settings) from being saved; the failure is still reported to the caller.
    QStringList failures;
    QString generalError;
    if (!generalFileUnchanged(&generalError)) {
        failures.append(generalError);
    } else {
        QJsonObject general = m_generalRoot;
        writeHeader(general, QStringLiteral("pano-settings-general"));
        general.insert(QStringLiteral("theme"), m_settings.themeKey);
        general.insert(QStringLiteral("ui_font_size"), m_settings.uiFontSize);
        general.insert(QStringLiteral("editor_font_size"), m_settings.editorFontSize);
        general.insert(QStringLiteral("read_font_size"), m_settings.readFontSize);
        general.insert(QStringLiteral("icon_size"), m_settings.iconSize);
        general.insert(QStringLiteral("default_editor_mode"), m_settings.defaultEditorMode);
        general.insert(QStringLiteral("startup_mode"), libraryStartupName(m_settings.libraryStartup));
        general.insert(QStringLiteral("restore_open_tabs"), m_settings.restoreOpenTabs);
        general.insert(QStringLiteral("autosave_seconds"), m_settings.autosaveSeconds);
        general.insert(QStringLiteral("default_import_mode"), importModeToString(m_settings.defaultImportMode));
        general.insert(QStringLiteral("library_cover_view"), m_settings.libraryCoverView);
        general.insert(QStringLiteral("default_layout_mode"), m_settings.defaultLayoutMode);
        general.insert(QStringLiteral("default_zoom_mode"), zoomModeToString(m_settings.defaultZoomMode));
        general.insert(QStringLiteral("first_page_alone"), m_settings.firstPageAlone);
        general.insert(QStringLiteral("page_gap"), m_settings.pageGap);
        general.insert(QStringLiteral("wheel_turns_page"), m_settings.wheelTurnsPage);
        QString writeError;
        if (!writeJsonObjectAtomic(generalFilePath(), general, &writeError, &m_generalDigest))
            failures.append(writeError);
        else
            m_generalRoot = std::move(general);
    }
    QString workspaceError;
    if (!saveWorkspace(&workspaceError))
        failures.append(workspaceError);
    if (!failures.isEmpty()) {
        if (errorMessage)
            *errorMessage = failures.join(QLatin1Char('\n'));
        return false;
    }
    return true;
}

void SettingsManager::applySettings(const AppSettings &candidate)
{
    AppSettings next = candidate;
    next.uiFontSize = qBound(ThemeManager::MinUiFontSize, next.uiFontSize, ThemeManager::MaxUiFontSize);
    next.editorFontSize = qBound(8, next.editorFontSize, 24);
    next.readFontSize = qBound(8, next.readFontSize, 28);
    next.iconSize = qBound(14, next.iconSize, 32);
    next.defaultEditorMode = qBound(0, next.defaultEditorMode, 2);
    next.autosaveSeconds = qBound(1, next.autosaveSeconds, 30);
    next.pageGap = qBound(8, next.pageGap, 64);
    next.libraryNavWidth = qBound(160, next.libraryNavWidth, 420);
    next.libraryInfoWidth = qBound(240, next.libraryInfoWidth, 560);
    next.readerLeftWidth = qBound(160, next.readerLeftWidth, 420);
    next.readerRightWidth = qBound(260, next.readerRightWidth, 560);
    ThemeId theme = ThemeId::ModernLight;
    if (!ThemeManager::fromKey(next.themeKey, &theme))
        next.themeKey = QStringLiteral("modern-light");
    const Changes changes = changesBetween(m_settings, next);
    if (!changes)
        return;
    m_settings = next;
    notifyChanges(changes);
}

void SettingsManager::setThemeKey(const QString &key)
{
    if (m_settings.themeKey == key)
        return;
    m_settings.themeKey = key;
    notifyChanges(Appearance);
}

void SettingsManager::setUiFontSize(int points)
{
    const int bounded = qBound(ThemeManager::MinUiFontSize, points, ThemeManager::MaxUiFontSize);
    if (m_settings.uiFontSize == bounded)
        return;
    m_settings.uiFontSize = bounded;
    notifyChanges(Appearance);
}

void SettingsManager::setEditorFontSize(int points)
{
    const int bounded = qBound(8, points, 24);
    if (m_settings.editorFontSize == bounded)
        return;
    m_settings.editorFontSize = bounded;
    notifyChanges(NoteFonts);
}

void SettingsManager::setReadFontSize(int points)
{
    const int bounded = qBound(8, points, 28);
    if (m_settings.readFontSize == bounded)
        return;
    m_settings.readFontSize = bounded;
    notifyChanges(NoteFonts);
}

void SettingsManager::setIconSize(int pixels)
{
    const int bounded = qBound(14, pixels, 32);
    if (m_settings.iconSize == bounded)
        return;
    m_settings.iconSize = bounded;
    notifyChanges(Appearance);
}

void SettingsManager::setDefaultEditorMode(int mode)
{
    const int bounded = qBound(0, mode, 2);
    if (m_settings.defaultEditorMode == bounded)
        return;
    m_settings.defaultEditorMode = bounded;
    notifyChanges(Behavior);
}

void SettingsManager::setLibraryStartup(LibraryStartup mode)
{
    if (m_settings.libraryStartup == mode)
        return;
    m_settings.libraryStartup = mode;
    notifyChanges(Behavior);
}

void SettingsManager::setRestoreOpenTabs(bool restore)
{
    if (m_settings.restoreOpenTabs == restore)
        return;
    m_settings.restoreOpenTabs = restore;
    notifyChanges(Behavior);
}

void SettingsManager::setAutosaveSeconds(int seconds)
{
    const int bounded = qBound(1, seconds, 30);
    if (m_settings.autosaveSeconds == bounded)
        return;
    m_settings.autosaveSeconds = bounded;
    notifyChanges(Autosave);
}

void SettingsManager::setDefaultImportMode(ImportMode mode)
{
    if (m_settings.defaultImportMode == mode)
        return;
    m_settings.defaultImportMode = mode;
    notifyChanges(Behavior);
}

void SettingsManager::setLibraryCoverView(bool cover)
{
    if (m_settings.libraryCoverView == cover)
        return;
    m_settings.libraryCoverView = cover;
    notifyChanges(LibraryViewMode);
}

void SettingsManager::setLibraryPanelState(bool navVisible, bool infoVisible,
                                           int navWidth, int infoWidth)
{
    m_settings.libraryNavVisible = navVisible;
    m_settings.libraryInfoVisible = infoVisible;
    m_settings.libraryNavWidth = qBound(160, navWidth, 420);
    m_settings.libraryInfoWidth = qBound(240, infoWidth, 560);
}

void SettingsManager::setDefaultReadingLayout(const QString &layoutMode, ZoomMode zoomMode,
                                              bool firstPageAlone)
{
    PageLayoutMode parsed = PageLayoutMode::ContinuousSingle;
    const QString nextLayout = pageLayoutModeFromString(layoutMode, &parsed)
        ? pageLayoutModeToString(parsed) : m_settings.defaultLayoutMode;
    if (nextLayout == m_settings.defaultLayoutMode && zoomMode == m_settings.defaultZoomMode
        && firstPageAlone == m_settings.firstPageAlone)
        return;
    m_settings.defaultLayoutMode = nextLayout;
    m_settings.defaultZoomMode = zoomMode;
    m_settings.firstPageAlone = firstPageAlone;
    notifyChanges(ReadingDefaults);
}

void SettingsManager::setPageGap(int gap)
{
    const int bounded = qBound(8, gap, 64);
    if (m_settings.pageGap == bounded)
        return;
    m_settings.pageGap = bounded;
    notifyChanges(ReadingDefaults);
}

void SettingsManager::setWheelTurnsPage(bool enabled)
{
    if (m_settings.wheelTurnsPage == enabled)
        return;
    m_settings.wheelTurnsPage = enabled;
    notifyChanges(ReadingInteraction);
}

void SettingsManager::setReaderPanelState(bool leftVisible, bool rightVisible,
                                          int leftWidth, int rightWidth)
{
    m_settings.readerLeftVisible = leftVisible;
    m_settings.readerRightVisible = rightVisible;
    m_settings.readerLeftWidth = qBound(160, leftWidth, 420);
    m_settings.readerRightWidth = qBound(260, rightWidth, 560);
}

} // namespace pano
