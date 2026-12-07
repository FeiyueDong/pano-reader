#include "common/DataCompatibility.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QTimer>
#include <QEventLoop>
#include <QComboBox>
#include <QTabWidget>
#include <cstdio>
#include <QUndoStack>
#include <SARibbonBar.h>
#include <SARibbonCategory.h>
#include <SARibbonPanel.h>
#include <SARibbonToolButton.h>

#include "app/MainWindow.h"
#include "common/PerformanceTrace.h"
#include "common/JsonUtils.h"
#include "reader/PdfView.h"
#include "library/LibraryManager.h"
#include "settings/ThemeManager.h"
#include "settings/SettingsManager.h"
#include "settings/SettingsDialog.h"

using namespace pano;

static int failures = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++failures;
}
static void waitFor(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const bool captureScreenshots = !qEnvironmentVariableIsSet("PANO_PROBE_NO_SCREENSHOTS");
    QApplication::setApplicationName(QStringLiteral("PANO"));
    const QString root = QStringLiteral("build/probe/theme-runtime");
    QDir(root).removeRecursively();
    QDir().mkpath(root);
    qputenv("PANO_CONFIG_DIR", (root + QStringLiteral("/config")).toUtf8());
    const QString libraryPath = root + QStringLiteral("/library");

    LibraryManager manager;
    QString error;
    check(manager.createLibrary(libraryPath, &error), "create library");
    QStringList imported;
    QStringList duplicates;
    check(manager.importBooks({QFileInfo(QStringLiteral(PANO_SAMPLE_PDF)).absoluteFilePath()},
                              ImportMode::Copy, false, &imported, &duplicates, &error),
          "import sample");
    const QString bookId = imported.value(0);
    manager.closeLibrary();

    {
        SettingsManager initial;
        initial.setIconSize(32);
        check(initial.save(&error), "save startup appearance fixture");
    }

    MainWindow window;
    window.resize(1440, 900);
    window.show();
    waitFor(50);
    auto *activeSettings = window.findChild<SettingsManager *>();
    if (activeSettings) {
        auto *bar = window.ribbonBar();
        const auto *panel = bar->categoryByIndex(0)->panelByName(QStringLiteral("会话"));
        const auto buttons = panel ? panel->ribbonToolButtons() : QList<SARibbonToolButton *>{};
        QList<QRect> coldRows;
        bool fits = buttons.size() == 3;
        for (const auto *button : buttons) {
            fits &= button->height() >= button->iconSize().height() + 2 * button->spacing()
                && (coldRows.isEmpty() || !coldRows.last().intersects(button->geometry()));
            coldRows.append(button->geometry());
        }
        const int originalFont = activeSettings->settings().uiFontSize;
        const int coldFont = bar->font().pointSize();
        const int coldHeight = bar->height();
        activeSettings->setUiFontSize(originalFont + 3);
        waitFor(50);
        activeSettings->setUiFontSize(originalFont);
        waitFor(50);
        QList<QRect> restoredRows;
        for (const auto *button : buttons)
            restoredRows.append(button->geometry());
        check(fits && coldFont == originalFont && coldHeight == bar->height() && coldRows == restoredRows,
              "cold Ribbon uses the configured font and fits icons in the same rows as after a font change");
        activeSettings->setIconSize(AppSettings().iconSize);
    }
    check(window.openLibraryPath(libraryPath, false), "open library");
    waitFor(300);
    auto *themes = window.findChild<ThemeManager *>();
    check(themes && activeSettings, "theme and settings managers exist");
    if (activeSettings) {
        const auto before = activeSettings->settings();
        {
            PerformanceTrace trace;
            activeSettings->setAutosaveSeconds(before.autosaveSeconds + 1);
            activeSettings->setLibraryCoverView(!before.libraryCoverView);
            waitFor(50);
            const auto counts = trace.result().value(QStringLiteral("counts")).toObject();
            check(counts.value(QStringLiteral("application_appearance_updates")).toInt() == 0
                      && counts.value(QStringLiteral("ribbon_layout_updates")).toInt() == 0
                      && counts.value(QStringLiteral("library_data_refreshes")).toInt() == 0,
                  "ordinary settings do not refresh appearance, Ribbon geometry or library data");
        }
        activeSettings->setAutosaveSeconds(before.autosaveSeconds);
        activeSettings->setLibraryCoverView(before.libraryCoverView);
        activeSettings->setThemeKey(QStringLiteral("warm"));
        waitFor(200);
        check(qApp->styleSheet().contains(QStringLiteral("#eee6da")), "warm stylesheet applied");
        if (captureScreenshots)
            window.grab().save(QStringLiteral("build/probe/theme-warm-library.png"));
        activeSettings->setThemeKey(QStringLiteral("modern-dark"));
        waitFor(200);
        check(qApp->styleSheet().contains(QStringLiteral("#181c22")), "dark stylesheet applied");
        if (captureScreenshots)
            window.grab().save(QStringLiteral("build/probe/theme-dark-library.png"));
    }
    check(window.openBook(bookId), "open book");
    waitFor(900);
    if (captureScreenshots)
        window.grab().save(QStringLiteral("build/probe/theme-reader.png"));
    SettingsDialog dialog(activeSettings, themes, &window);
    dialog.show();
    waitFor(120);
    if (captureScreenshots)
        dialog.grab().save(QStringLiteral("build/probe/settings-dialog.png"));
    if (auto *tabs = dialog.findChild<QTabWidget *>()) {
        if (tabs->count() > 2) {
            tabs->setCurrentIndex(2);
            waitFor(80);
            if (captureScreenshots)
                dialog.grab().save(QStringLiteral("build/probe/settings-dialog-reading.png"));
            tabs->setCurrentIndex(4);
            waitFor(80);
            if (captureScreenshots)
                dialog.grab().save(QStringLiteral("build/probe/settings-dialog-note.png"));
        }
    }
    const QString originalTheme = activeSettings->settings().themeKey;
    for (QComboBox *combo : dialog.findChildren<QComboBox *>()) {
        const int warmIndex = combo->findData(QStringLiteral("warm"));
        if (warmIndex >= 0) {
            combo->setCurrentIndex(warmIndex);
            break;
        }
    }
    waitFor(80);
    check(qApp->styleSheet().contains(QStringLiteral("#eee6da")), "settings theme preview");
    dialog.reject();
    waitFor(80);
    check(activeSettings->settings().themeKey == originalTheme, "settings cancel restores theme key");
    check(qApp->styleSheet().contains(QStringLiteral("#181c22")), "settings cancel restores dark appearance");
    activeSettings->setThemeKey(QStringLiteral("modern-light"));
    auto *view = window.findChild<PdfView *>();
    SettingsManager exported;
    exported.setUiFontSize(24);
    exported.setThemeKey(QStringLiteral("warm"));
    exported.setAutosaveSeconds(15);
    const auto *currentEntry = activeSettings->libraryEntry(activeSettings->lastLibraryId());
    if (currentEntry)
        exported.rememberLibrary(libraryPath, currentEntry->libraryId, QStringLiteral("private-not-in-archive"));
    exported.setLibraryStartup(LibraryStartup::Choose);
    exported.toolPresets()->setQuickColor(QStringLiteral("text_box"), 1, QColor(QStringLiteral("#214375")));
    const QString exchange = QDir(root).absoluteFilePath(QStringLiteral("test.panoconfig"));
    QJsonObject bundle;
    QStringList available;
    check(exported.exportPreferences(exchange, &error)
              && SettingsManager::previewPreferences(exchange, &bundle, &available, &error)
              && available.size() == 3, "preference export and validated preview");
    if (bundle.isEmpty())
        std::printf("  details: %s\n", qPrintable(error));
    if (activeSettings && view && !bundle.isEmpty()) {
        const auto workspaceHash = sha256File(activeSettings->workspaceFilePath());
        const QString lastEntry = activeSettings->lastLibraryId();
        const auto priorSettings = activeSettings->settings();
        const int page = view->currentPage();
        const int originalUndo = view->undoStack()->count();
        check(activeSettings->importPreferences(bundle, {QStringLiteral("appearance")}, &error)
                  && activeSettings->settings().themeKey == QStringLiteral("warm")
                  && activeSettings->settings().uiFontSize == 24 && qApp->font().pointSize() == 24
                  && activeSettings->settings().autosaveSeconds == priorSettings.autosaveSeconds
                  && activeSettings->lastLibraryId() == lastEntry
                  && sha256File(activeSettings->workspaceFilePath()) == workspaceHash
                  && page == view->currentPage() && view->undoStack()->count() == originalUndo,
              "selective appearance import preserves session, workspace and unselected preferences");
        check(activeSettings->importPreferences(bundle, {QStringLiteral("behavior")}, &error)
                  && activeSettings->settings().libraryStartup == LibraryStartup::Choose
                  && activeSettings->lastLibraryId() == lastEntry
                  && sha256File(activeSettings->workspaceFilePath()) == workspaceHash,
              "startup preference selects the welcome page without exchanging library entries");
        check(activeSettings->importPreferences(bundle, {QStringLiteral("tools")}, &error)
                  && activeSettings->toolPresets()->quickColors(QStringLiteral("text_box")).at(1)
                      == QColor(QStringLiteral("#214375")).name(QColor::HexArgb),
              "tool exchange preserves all seven quick-color slots per tool");
        auto invalid = bundle;
        auto categories = invalid.value(QStringLiteral("categories")).toObject();
        auto behavior = categories.value(QStringLiteral("behavior")).toObject();
        behavior.insert(QStringLiteral("autosave_seconds"), 1000);
        categories.insert(QStringLiteral("behavior"), behavior);
        invalid.insert(QStringLiteral("categories"), categories);
        const auto before = sha256File(activeSettings->generalFilePath());
        check(!activeSettings->importPreferences(invalid, {QStringLiteral("behavior")}, &error)
                  && sha256File(activeSettings->generalFilePath()) == before
                  && !exported.exportPreferences(exchange, &error),
              "out-of-range preference and existing export target are left untouched");
        const QString toolsFile = ToolPresets::filePath();
        auto oldTools = activeSettings->toolPresets()->toJson();
        oldTools.remove(QStringLiteral("format_version"));
        oldTools.insert(QStringLiteral("schema_version"), 1);
        check(writeJsonObjectAtomic(toolsFile, oldTools, &error),
              "write a development tools fixture");
        const auto toolsBefore = sha256File(toolsFile);
        SettingsManager protectedSettings;
        protectedSettings.load();
        auto futureBundle = bundle;
        futureBundle.insert(QStringLiteral("format_version"), QStringLiteral("1.0.0"));
        check(!protectedSettings.diagnostics().isEmpty()
                  && !protectedSettings.saveToolPresets(*protectedSettings.toolPresets(), &error)
                  && !protectedSettings.importPreferences(bundle, {QStringLiteral("tools")}, &error)
                  && !activeSettings->importPreferences(futureBundle, {QStringLiteral("appearance")}, &error)
                  && sha256File(toolsFile) == toolsBefore
                  && sha256File(activeSettings->generalFilePath()) == before,
              "development tool settings and future preference bundles cannot overwrite local data");
    } else {
        check(false, "active session available for selective preference validation");
    }
    std::printf("theme probe %s (%d failures)\n", failures == 0 ? "passed" : "failed", failures);
    return failures == 0 ? 0 : 1;
}
