#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include "common/LibraryTypes.h"
#include "settings/ToolPresets.h"

namespace pano {

struct AppSettings {
    QString themeKey = QStringLiteral("modern-light");
    int uiFontSize = 11;
    int editorFontSize = 11;
    int readFontSize = 12;
    int iconSize = 20;
    int defaultEditorMode = 1;
    bool restoreLastLibrary = true;
    bool restoreOpenTabs = true;
    QString lastLibraryPath;
    QString lastBookId;
    QStringList lastOpenBooks;
    int autosaveSeconds = 2;
    ImportMode defaultImportMode = ImportMode::Copy;
    bool libraryCoverView = true;
    bool libraryNavVisible = true;
    bool libraryInfoVisible = true;
    int libraryNavWidth = 230;
    int libraryInfoWidth = 340;
    bool ribbonCollapsed = false;
    bool readerLeftVisible = true;
    bool readerRightVisible = true;
    int readerLeftWidth = 240;
    int readerRightWidth = 380;
    QString defaultLayoutMode = QStringLiteral("continuous_single");
    ZoomMode defaultZoomMode = ZoomMode::FitPage;
    bool firstPageAlone = true;
    int pageGap = 16;
    bool wheelTurnsPage = true;
};

class SettingsManager : public QObject
{
    Q_OBJECT

public:
    enum Change {
        Appearance = 0x01,
        NoteFonts = 0x02,
        ReadingDefaults = 0x04,
        ReadingInteraction = 0x08,
        Autosave = 0x10,
        Behavior = 0x20,
        LibraryViewMode = 0x40,
        ToolSettings = 0x80
    };
    Q_DECLARE_FLAGS(Changes, Change)
    Q_FLAG(Changes)

    explicit SettingsManager(QObject *parent = nullptr);

    const AppSettings &settings() const { return m_settings; }
    QString configDirectory() const;
    QString generalFilePath() const;
    QString workspaceFilePath() const;

    void load();
    bool exportPreferences(const QString &path, QString *error) const;
    static bool previewPreferences(const QString &path, QJsonObject *bundle, QStringList *categories, QString *error);
    bool importPreferences(const QJsonObject &bundle, const QStringList &categories, QString *error);
    bool save(QString *errorMessage = nullptr);
    bool saveToolPresets(const ToolPresets &presets, QString *error);

    void setThemeKey(const QString &key);
    void setUiFontSize(int points);
    void setEditorFontSize(int points);
    void setReadFontSize(int points);
    void setIconSize(int pixels);
    void setDefaultEditorMode(int mode);
    void setRestoreLastLibrary(bool restore);
    void setRestoreOpenTabs(bool restore);
    void setAutosaveSeconds(int seconds);
    void setLastLibraryPath(const QString &path);
    void setLastBookId(const QString &bookId);
    void setLastOpenBooks(const QStringList &bookIds);
    void setDefaultImportMode(ImportMode mode);
    void setLibraryCoverView(bool cover);
    void setLibraryPanelState(bool navVisible, bool infoVisible, int navWidth, int infoWidth);
    void setRibbonCollapsed(bool collapsed) { m_settings.ribbonCollapsed = collapsed; }
    void setReaderPanelState(bool leftVisible, bool rightVisible, int leftWidth, int rightWidth);
    void setDefaultReadingLayout(const QString &layoutMode, ZoomMode zoomMode, bool firstPageAlone);
    void setPageGap(int gap);
    void setWheelTurnsPage(bool enabled);

    ToolPresets *toolPresets() { return &m_toolPresets; }
    const ToolPresets *toolPresets() const { return &m_toolPresets; }

signals:
    void settingsChanged(Changes changes);

private:
    static Changes changesBetween(const AppSettings &before, const AppSettings &after);
    void notifyChanges(Changes changes);
    AppSettings m_settings;
    ToolPresets m_toolPresets;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(SettingsManager::Changes)

} // namespace pano
