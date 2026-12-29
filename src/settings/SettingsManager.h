#pragma once

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "common/LibraryTypes.h"
#include "settings/ToolPresets.h"

namespace pano {

enum class LibraryStartup { Last, Default, Choose };
QString libraryStartupName(LibraryStartup mode);

struct LibraryWorkspace {
    QString id;
    QString libraryId;
    QString path;
    QString name;
    QString lastBookId;
    QStringList openBooks;
    QString lastUsed;
};

struct AppSettings {
    QString themeKey = QStringLiteral("modern-light");
    int uiFontSize = 11;
    int editorFontSize = 11;
    int readFontSize = 12;
    int iconSize = 20;
    int defaultEditorMode = 1;
    LibraryStartup libraryStartup = LibraryStartup::Last;
    bool restoreOpenTabs = true;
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
    bool saveWorkspace(QString *error = nullptr);
    bool saveToolPresets(const ToolPresets &presets, QString *error);
    // Applies a complete settings snapshot, normalises its ranges and emits a
    // single combined change notification (used by the settings dialog so one
    // edit does not rebuild the theme once per field).
    void applySettings(const AppSettings &candidate);
    QStringList diagnostics() const;
    const QVector<LibraryWorkspace> &libraries() const { return m_libraries; }
    const LibraryWorkspace *libraryEntry(const QString &id) const;
    const LibraryWorkspace *libraryForPath(const QString &path) const;
    QString lastLibraryId() const { return m_lastLibraryId; }
    QString defaultLibraryId() const { return m_defaultLibraryId; }
    QString startupLibraryId() const;
    static QString libraryPath(const QString &path);
    QString rememberLibrary(const QString &path, const QString &verifiedId, const QString &name);
    void setDefaultLibrary(const QString &id);
    void renameLibrary(const QString &id, const QString &name);
    bool relocateLibrary(const QString &id, const QString &path, const QString &verifiedId);
    bool removeLibrary(const QString &id, QString *error);
    void setLibraryTabs(const QString &id, const QStringList &books, const QString &active);

    void setThemeKey(const QString &key);
    void setUiFontSize(int points);
    void setEditorFontSize(int points);
    void setReadFontSize(int points);
    void setIconSize(int pixels);
    void setDefaultEditorMode(int mode);
    void setLibraryStartup(LibraryStartup mode);
    void setRestoreOpenTabs(bool restore);
    void setAutosaveSeconds(int seconds);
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
    void libraryEntriesChanged();

private:
    static Changes changesBetween(const AppSettings &before, const AppSettings &after);
    void notifyChanges(Changes changes);
    void loadWorkspace();
    LibraryWorkspace *editableLibrary(const QString &id);
    bool generalFileUnchanged(QString *error) const;
    bool toolsFileUnchanged(QString *error) const;

    QString m_generalLoadError;
    QStringList m_generalWarnings;
    QJsonObject m_generalRoot;
    QByteArray m_generalDigest;
    QString m_workspaceLoadError;
    QStringList m_workspaceWarnings;
    QJsonObject m_workspaceRoot;
    QJsonArray m_invalidLibraryEntries;
    QByteArray m_workspaceDigest;
    QVector<LibraryWorkspace> m_libraries;
    QString m_lastLibraryId;
    QString m_defaultLibraryId;
    AppSettings m_settings;
    QString m_toolsLoadError;
    QByteArray m_toolsDigest;
    ToolPresets m_toolPresets;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(SettingsManager::Changes)

} // namespace pano
