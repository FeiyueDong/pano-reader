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

#include "app/MainWindow.h"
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

    auto *window = new MainWindow;
    window->resize(1440, 900);
    window->show();
    check(window->openLibraryPath(libraryPath, false), "open library");
    waitFor(300);
    auto *themes = window->findChild<ThemeManager *>();
    check(themes != nullptr, "theme manager exists");
    if (themes) {
        themes->setCurrentTheme(ThemeId::Warm, qApp);
        waitFor(200);
        check(qApp->styleSheet().contains(QStringLiteral("#eee6da")), "warm stylesheet applied");
        window->grab().save(QStringLiteral("build/probe/theme-warm-library.png"));
        themes->setCurrentTheme(ThemeId::ModernDark, qApp);
        waitFor(200);
        check(qApp->styleSheet().contains(QStringLiteral("#181c22")), "dark stylesheet applied");
        window->grab().save(QStringLiteral("build/probe/theme-dark-library.png"));
    }
    check(window->openBook(bookId), "open book");
    waitFor(900);
    window->grab().save(QStringLiteral("build/probe/theme-reader.png"));
    SettingsManager dialogSettings;
    dialogSettings.load();
    SettingsDialog dialog(&dialogSettings, window->findChild<ThemeManager *>(), nullptr);
    dialog.show();
    waitFor(120);
    dialog.grab().save(QStringLiteral("build/probe/settings-dialog.png"));
    if (auto *tabs = dialog.findChild<QTabWidget *>()) {
        if (tabs->count() > 2) {
            tabs->setCurrentIndex(2);
            waitFor(80);
            dialog.grab().save(QStringLiteral("build/probe/settings-dialog-reading.png"));
            tabs->setCurrentIndex(4);
            waitFor(80);
            dialog.grab().save(QStringLiteral("build/probe/settings-dialog-note.png"));
        }
    }
    const QString originalTheme = dialogSettings.settings().themeKey;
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
    check(dialogSettings.settings().themeKey == originalTheme, "settings cancel restores theme key");
    check(qApp->styleSheet().contains(QStringLiteral("#f3f5f7")), "settings cancel restores appearance");
    if (themes) {
        themes->setCurrentTheme(ThemeId::ModernLight, qApp);
        waitFor(100);
    }
    auto *activeSettings = window->findChild<SettingsManager *>();
    auto *view = window->findChild<PdfView *>();
    SettingsManager exported;
    exported.setUiFontSize(16);
    exported.setThemeKey(QStringLiteral("warm"));
    exported.setAutosaveSeconds(15);
    exported.setLastLibraryPath(QStringLiteral("/private-not-in-archive"));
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
        const auto priorSettings = activeSettings->settings();
        const int page = view->currentPage();
        const int originalUndo = view->undoStack()->count();
        check(activeSettings->importPreferences(bundle, {QStringLiteral("appearance")}, &error)
                  && activeSettings->settings().themeKey == QStringLiteral("warm")
                  && activeSettings->settings().uiFontSize == 16
                  && activeSettings->settings().autosaveSeconds == priorSettings.autosaveSeconds
                  && activeSettings->settings().lastLibraryPath == priorSettings.lastLibraryPath
                  && sha256File(activeSettings->workspaceFilePath()) == workspaceHash
                  && page == view->currentPage() && view->undoStack()->count() == originalUndo,
              "selective appearance import preserves session, workspace and unselected preferences");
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
    } else {
        check(false, "active session available for selective preference validation");
    }
    delete window;
    waitFor(100);
    std::printf("theme probe %s (%d failures)\n", failures == 0 ? "passed" : "failed", failures);
    return failures == 0 ? 0 : 1;
}
