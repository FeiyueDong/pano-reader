#include "common/DataCompatibility.h"

#include "common/Version.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QKeyEvent>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>
#include <QDoubleSpinBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QTimer>
#include <QTabWidget>
#include <QTemporaryDir>
#include <SARibbonBar.h>
#include <SARibbonTabBar.h>

#include <cstdio>

#include "annotation/AnnotationCommands.h"
#include "app/MainWindow.h"
#include "app/NoteEditDialog.h"
#include "app/ReaderWorkspace.h"
#include "common/JsonUtils.h"
#include "document/DocumentSession.h"
#include "library/LibraryManager.h"
#include "reader/PdfView.h"
#include "settings/SettingsManager.h"
#include "storage/LibraryStore.h"

namespace {

int failures = 0;

void check(bool condition, const char *what)
{
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", what);
    if (!condition)
        ++failures;
}

void waitFor(int milliseconds)
{
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

QString samplePdf()
{
    return QFileInfo(QStringLiteral(PANO_SAMPLE_PDF)).absoluteFilePath();
}

} // namespace

int main(int argc, char **argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication application(argc, argv);
    const bool captureScreenshots = !qEnvironmentVariableIsSet("PANO_PROBE_NO_SCREENSHOTS");
    QApplication::setApplicationName(QStringLiteral("PANO"));
    QApplication::setApplicationVersion(pano::Version::applicationVersion());

    const QString root = QStringLiteral("build/probe/phase1-runtime");
    QDir(root).removeRecursively();
    QDir().mkpath(root);
    const QString libraryPath = root + QStringLiteral("/library");
    qputenv("PANO_CONFIG_DIR", (root + QStringLiteral("/config")).toUtf8());

    pano::LibraryManager manager;
    QString error;
    check(manager.createLibrary(libraryPath, &error), "create library");
    if (!error.isEmpty())
        std::printf("  error: %s\n", qPrintable(error));
    check(QFileInfo::exists(libraryPath + QStringLiteral("/library.json")), "library.json exists");

    QStringList imported;
    QStringList duplicates;
    const bool importedOk = manager.importBooks({samplePdf()}, pano::ImportMode::Copy, false,
                                                &imported, &duplicates, &error);
    check(importedOk && imported.size() == 1, "import sample PDF");
    if (!error.isEmpty())
        std::printf("  error: %s\n", qPrintable(error));
    const QString bookId = imported.value(0);
    check(!bookId.isEmpty(), "imported book id");
    const pano::BookInfo book = manager.bookInfo(bookId);
    check(book.sourceAvailable, "source available");
    check(QFileInfo::exists(book.coverPath), "cover generated");
    check(QFileInfo::exists(book.pdfPath), "managed source exists");

    duplicates.clear();
    imported.clear();
    manager.importBooks({samplePdf()}, pano::ImportMode::Copy, false, &imported, &duplicates, &error);
    check(duplicates.size() == 1 && imported.isEmpty(), "duplicate detected");

    QString shelfError;
    QString shelfId;
    check(manager.createShelf(QStringLiteral("论文"), QString(), &shelfError, &shelfId),
          "create shelf");
    check(manager.addBookToShelf(shelfId, bookId, &shelfError), "book added to shelf");
    check(manager.setFavorite(bookId, true, &shelfError), "favorite set");
    manager.closeLibrary();

    auto *window = new pano::MainWindow;
    window->resize(1440, 900);
    window->show();
    check(window->openLibraryPath(libraryPath, false), "MainWindow open library");
    waitFor(500);
    if (captureScreenshots)
        window->grab().save(QStringLiteral("build/probe/phase1-library.png"));
    auto *books = window->findChild<QListWidget *>(QStringLiteral("libraryBooks"));
    auto *query = window->findChild<QLineEdit *>(QStringLiteral("librarySearch"));
    auto *filter = window->findChild<QToolButton *>(QStringLiteral("libraryFilterToggle"));
    auto *statusFilter = window->findChild<QComboBox *>(QStringLiteral("libraryStatusFilter"));
    if (books && query && filter && statusFilter) {
        books->setFocus();
        QKeyEvent find(QEvent::KeyPress, Qt::Key_F, Qt::ControlModifier);
        QApplication::sendEvent(books, &find);
        check(query->hasFocus(), "find shortcut focuses the library search");
        filter->click();
        statusFilter->setCurrentIndex(statusFilter->findData(int(pano::ReadingStatus::Finished)));
        filter->click();
        auto *clear = books->viewport()->findChild<QPushButton *>(QStringLiteral("clearEmptyLibraryFilters"));
        check(books->count() == 0 && !statusFilter->isVisible() && filter->text().contains('1')
                  && clear && clear->isVisible(), "collapsed filter retains criteria and offers empty-result reset");
        QApplication::processEvents();
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/library-no-matches.png"));
        if (clear)
            clear->click();
        check(books->count() == 1 && statusFilter->currentIndex() == 0, "reset restores the library results");
    } else {
        check(false, "library search and filters exist");
    }
    check(window->openBook(bookId), "MainWindow open book");
    auto *view = window->findChild<pano::PdfView *>();
    if (view)
        view->viewport()->repaint();
    for (int i = 0; i < 80 && view && view->renderer()->cacheBytes() == 0; ++i)
        waitFor(100);
    waitFor(150);
    check(view != nullptr && view->hasDocument(), "PDF view loaded");
    check(view && view->pageCount() == 3, "page count 3");

    if (view) {
        auto *session = window->findChild<pano::DocumentSession *>();
        pano::Annotation annotation;
        annotation.id = pano::newAnnotationId();
        annotation.pageIndex = 0;
        annotation.type = pano::AnnotationType::Rectangle;
        annotation.style.strokeColor = QColor(QStringLiteral("#d94f4f"));
        annotation.style.strokeWidthPt = 2.0;
        annotation.style.opacity = 0.8;
        annotation.rect = QRectF(80, 120, 300, 90);
        view->undoStack()->push(new pano::AddAnnotationCommand(view->annotations(), annotation));
        view->selectAnnotation(annotation.id);
        pano::Note note;
        note.id = pano::newNoteId();
        note.title = QStringLiteral("测试笔记");
        note.markdown = QStringLiteral("## 测试笔记\n\n这是 Phase 1 UI 探针写入的笔记。\n\n$x^2+y^2=1$");
        note.annotationId = annotation.id;
        QString noteError;
        QString noteId;
        check(session && session->createNote(note, QString(), &noteId, &noteError),
              "note created");
        view->goToPage(1);
        waitFor(300);
        check(view->currentPage() == 1, "precise page navigation");
        view->goToPage(0);
        check(view->annotations()->annotations().size() == 1, "annotation added");
        QMetaObject::invokeMethod(window, "saveCurrent", Qt::DirectConnection);
        waitFor(250);
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase1-ui.png"));
        // Exercise reading-state persistence: page, zoom and rotation are saved
        // separately from annotations and restored with the session.
        view->goToPage(1);
        view->setZoom(1.5);
        view->setRotation(90);
        QMetaObject::invokeMethod(window, "saveCurrent", Qt::DirectConnection);
        waitFor(300);

        // External modification protection: touch annotations.json after the
        // session loaded it, try to save, and verify the file is not overwritten.
        if (session) {
            const QString annotationsPath =
                QDir(libraryPath).filePath(book.directory + QStringLiteral("/annotations.json"));
            QFile file(annotationsPath);
            QByteArray original;
            if (file.open(QIODevice::ReadOnly)) {
                original = file.readAll();
                file.close();
            }
            if (!original.isEmpty() && file.open(QIODevice::Append)) {
                file.write("\n");
                file.close();
                pano::Note changed = note;
                changed.id = noteId;
                changed.markdown += QStringLiteral("\n\n外部修改测试");
                QString updateError;
                // Updates are now committed synchronously: an external change
                // rejects the edit itself instead of leaving a dirty model.
                check(!session->updateNote(changed, &updateError)
                          && updateError.contains(QStringLiteral("外部修改")),
                      "external annotation modification blocks the note update");
                // The application normally shows a modal warning for this
                // failure; the probe disconnects it to stay non-interactive.
                QObject::disconnect(session, &pano::DocumentSession::saveFailed,
                                    nullptr, nullptr);
                if (QFile restore(annotationsPath); restore.open(QIODevice::WriteOnly)) {
                    restore.write(original);
                    restore.close();
                }
                QString retryError;
                check(session->updateNote(changed, &retryError) && session->saveNow(&retryError),
                      "save resumes after restore");
            }
        }
    } else {
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase1-ui.png"));
    }

    if (captureScreenshots)
        std::printf("screenshot: build/probe/phase1-ui.png\n");
    delete window;
    waitFor(200);

    pano::LibraryManager verify;
    check(verify.openLibrary(libraryPath, &error), "reopen library");
    if (!error.isEmpty())
        std::printf("  error: %s\n", qPrintable(error));
    const pano::BookInfo verifiedBook = verify.bookInfo(bookId);
    check(verifiedBook.annotationCount == 1, "annotation persisted");
    check(verifiedBook.noteCount == 1, "note persisted");
    check(verifiedBook.favorite, "favorite persisted");

    check(verify.books(false).size() == 1, "verify one visible book");
    const pano::ReadingState state = verify.readingState(bookId);
    check(state.valid && state.pageIndex == 1, "reading page persisted");
    check(state.valid && std::abs(state.zoom - 1.5) < 0.001, "reading zoom persisted");
    check(state.valid && state.rotation == 90, "reading rotation persisted");

    QStringList secondBook;
    check(verify.importBooks({samplePdf()}, pano::ImportMode::Copy, true, &secondBook, nullptr, &error)
              && secondBook.size() == 1, "prepare second reading tab");
    const auto other = verify.bookInfo(secondBook.value(0), false);
    pano::BookMetadata readingBook = other;
    readingBook.title = QStringLiteral("Selection filter target");
    readingBook.tags = {QStringLiteral("复核")};
    readingBook.readingStatus = pano::ReadingStatus::Reading;
    check(verify.updateMetadata(other.id, readingBook, other.fingerprint, &error),
          "prepare metadata for library selection and filter");
    verify.closeLibrary();
    {
        pano::MainWindow tabs;
        auto *preferences = tabs.findChild<pano::SettingsManager *>();
        preferences->setPageGap(36);
        preferences->setDefaultReadingLayout(QStringLiteral("continuous_single"), pano::ZoomMode::Fixed, true);
        check(tabs.openLibraryPath(libraryPath) && tabs.openBook(bookId)
                  && tabs.openBook(secondBook.value(0)) && tabs.openBook(bookId),
              "open two tabs and activate the first");
        auto *tabBar = tabs.findChild<QTabWidget *>(QStringLiteral("documentTabs"));
        auto *reader = qobject_cast<pano::ReaderWorkspace *>(tabBar->currentWidget());
        const auto *fresh = qobject_cast<pano::ReaderWorkspace *>(tabBar->widget(2));
        check(reader->view()->pageGap() == 36 && fresh && fresh->view()->pageGap() == 36
                  && fresh->view()->zoomMode() == pano::ZoomMode::Fixed
                  && qAbs(fresh->view()->zoom() - 1.0) < 0.001,
              "saved books respect page gap and new books respect fixed default zoom");
        reader->view()->setTool(pano::PdfView::Tool::Rectangle);
        tabs.ribbonBar()->setCurrentIndex(3);
        const auto *colorsPanel = tabs.findChild<QWidget *>(QStringLiteral("ribbonQuickColorsPanel"));
        const auto *stylePanel = tabs.findChild<QWidget *>(QStringLiteral("ribbonToolStylePanel"));
        const auto presetsVisible = [&](bool visible) {
            return colorsPanel && stylePanel && colorsPanel->isHidden() != visible
                && stylePanel->isHidden() != visible;
        };
        check(presetsVisible(true), "drawing tool shows both property panels");
        auto *width = tabs.findChild<QDoubleSpinBox *>(QStringLiteral("ribbonToolWidth"));
        const qreal presetWidth = width ? width->value() + 0.75 : 0;
        if (width)
            width->setValue(presetWidth);
        check(tabs.openBook(secondBook.value(0))
                  && tabs.ribbonBar()->currentIndex() == 3
                  && qobject_cast<pano::ReaderWorkspace *>(tabBar->currentWidget())->view()->tool()
                      == pano::PdfView::Tool::Select && presetsVisible(false),
              "switching books keeps the Ribbon page and uses the new book's tool and panels");
        tabBar->setCurrentIndex(0);
        check(tabs.ribbonBar()->currentIndex() == 1 && !tabs.ribbonBar()->ribbonTabBar()->isTabEnabled(3)
                  && presetsVisible(false),
              "library disables reader Ribbon pages and hides the property panels");
        auto *list = tabs.findChild<QListWidget *>(QStringLiteral("libraryBooks"));
        auto *edit = tabs.findChild<QAction *>(QStringLiteral("libraryAction_edit"));
        auto *trash = tabs.findChild<QAction *>(QStringLiteral("libraryAction_trash"));
        auto *verifySource = tabs.findChild<QAction *>(QStringLiteral("libraryAction_verify"));
        auto *information = tabs.findChild<QAction *>(QStringLiteral("libraryAction_information"));
        auto *search = tabs.findChild<QLineEdit *>(QStringLiteral("librarySearch"));
        auto *status = tabs.findChild<QComboBox *>(QStringLiteral("libraryStatusFilter"));
        check(list && edit && trash && verifySource && information && search && status
                  && !edit->isEnabled() && !trash->isEnabled() && information->isEnabled(),
              "library Ribbon disables selection commands with no selected book");
        if (list && edit && trash && verifySource && search && status && list->count() == 2) {
            list->item(0)->setSelected(true);
            list->item(1)->setSelected(true);
            check(list->selectedItems().size() == 2 && trash->isEnabled() && !edit->isEnabled(),
                  "multi-selection enables batch operations and disables single-book editing");
            search->setText(QStringLiteral("复核"));
            status->setCurrentIndex(status->findData(int(pano::ReadingStatus::Reading)));
            check(list->count() == 1 && list->selectedItems().size() == 1
                      && list->selectedItems().first()->data(Qt::UserRole + 1).toString() == other.id
                      && edit->isEnabled() && verifySource->isEnabled(),
                  "combining filters keeps only the matching selected book ID");
            search->clear();
            status->setCurrentIndex(0);
            check(list->count() == 2 && list->selectedItems().size() == 1,
                  "clearing filters does not silently reselect a previously hidden book");
            verifySource->trigger();
        }
        check(tabs.openBook(bookId) && tabs.ribbonBar()->currentIndex() == 3
                  && reader->view()->tool() == pano::PdfView::Tool::Rectangle && presetsVisible(true),
              "returning to a book restores its tool, panels and the last reader Ribbon page");
        check(edit && !edit->isEnabled() && trash && !trash->isEnabled()
                  && information && information->isEnabled(),
              "reader tabs disable hidden library selection commands and retain library information");
        check(width && reader->view()->defaultStyle().strokeWidthPt == presetWidth,
              "a pending tool preset is applied before switching documents");
        reader->runNoteCommand(pano::ReaderWorkspace::NoteCommand::NewNote);
        auto *editor = reader->findChild<pano::NoteEditDialog *>();
        check(editor && tabs.openBook(secondBook.value(0)), "switch away from the source editor's book");
        if (editor) {
            editor->captureRequested();
            check(tabBar->currentWidget() == reader && reader->view()->isCapturingRegion(),
                  "editor capture activates its own book");
            tabs.openBook(secondBook.value(0));
            check(!reader->view()->isCapturingRegion(), "switching away cancels the source capture");
            editor->reject();
            tabs.openBook(bookId);
        }
        check(tabs.close(), "close the workspace normally");
    }
    {
        pano::MainWindow reopened;
        check(reopened.openLibraryPath(libraryPath), "open the library after closing normally");
        auto *loadedManager = reopened.findChild<pano::LibraryManager *>();
        auto *restoredTabs = reopened.findChild<QTabWidget *>(QStringLiteral("documentTabs"));
        auto *store = loadedManager->store();
        store->setSnapshotReadOnly(true);
        QStringList completed;
        QObject::connect(&reopened, &pano::MainWindow::bookOpenFinished, &reopened,
            [&](const QString &id, pano::MainWindow::OpenOutcome outcome, const QString &) {
                if (outcome == pano::MainWindow::OpenOutcome::Ready)
                    completed.append(id);
            });
        reopened.restoreLastSession();
        const int pendingTabs = restoredTabs->count();
        check(pendingTabs == 3 && reopened.requestOpenBook(bookId) && restoredTabs->count() == pendingTabs,
              "duplicate requests activate the existing loading tab");
        waitFor(100);
        check(completed.isEmpty() && reopened.findChildren<pano::DocumentSession *>().isEmpty(),
              "snapshot freeze prevents publication and formal reading sessions");
        store->setSnapshotReadOnly(false);
        for (int i = 0; i < 120 && completed.size() < 2; ++i)
            waitFor(20);
        const auto *settings = reopened.findChild<pano::SettingsManager *>();
        const auto *entry = settings->libraryEntry(settings->lastLibraryId());
        auto *active = qobject_cast<pano::ReaderWorkspace *>(restoredTabs->currentWidget());
        check(reopened.findChildren<pano::DocumentSession *>().size() == 2
                  && entry && entry->lastBookId == bookId
                  && completed.value(0) == bookId && active && active->session()->bookId() == bookId,
              "restore both reading tabs and the active tab");
        QMetaObject::invokeMethod(&reopened, "closeCurrentTab");
        bool cancelled = false;
        QObject::connect(&reopened, &pano::MainWindow::bookOpenFinished, &reopened,
            [&](const QString &id, pano::MainWindow::OpenOutcome outcome, const QString &) {
                cancelled |= id == bookId && outcome == pano::MainWindow::OpenOutcome::Cancelled;
            });
        check(reopened.requestOpenBook(bookId), "queue a formal reopen request");
        QMetaObject::invokeMethod(&reopened, "closeCurrentTab");
        waitFor(40);
        check(cancelled && reopened.findChildren<pano::DocumentSession *>().size() == 1,
              "closing a pending tab cancels it without creating a reading session");
        const auto source = loadedManager->bookInfo(bookId, false);
        const QString original = source.pdfPath + QStringLiteral(".original");
        const bool replaced = source.mode == pano::ImportMode::Copy && !source.pdfPath.isEmpty()
            && QFile::rename(source.pdfPath, original);
        QFile edited(source.pdfPath);
        const bool prepared = replaced && edited.open(QIODevice::WriteOnly)
            && edited.write("changed source") == 14;
        edited.close();
        check(prepared, "prepare a replaced file in the temporary copy library");
        if (prepared) {
            QString failure;
            QObject::connect(&reopened, &pano::MainWindow::bookOpenFinished, &reopened,
                [&](const QString &id, pano::MainWindow::OpenOutcome outcome, const QString &message) {
                    if (id == bookId && outcome == pano::MainWindow::OpenOutcome::Failed)
                        failure = message;
                });
            check(reopened.requestOpenBook(bookId), "queue the replaced source");
            for (int i = 0; i < 120 && failure.isEmpty(); ++i)
                waitFor(20);
            check(failure.contains(QStringLiteral("SHA-256"))
                      && reopened.findChildren<pano::DocumentSession *>().size() == 1,
                  "async hash mismatch refuses to attach a reading session");
            QMetaObject::invokeMethod(&reopened, "closeCurrentTab");
        }
        if (replaced) {
            QFile::remove(source.pdfPath);
            check(QFile::rename(original, source.pdfPath), "restore the temporary PDF copy");
        }
    }

    {
        const QDir library(libraryPath);
        const QString historyPath = library.filePath(QStringLiteral("state/history.json"));
        const QByteArray damaged("{ damaged");
        QFile history(historyPath);
        check(history.open(QIODevice::WriteOnly) && history.write(damaged) == damaged.size(),
              "prepare a protected history file");
        history.close();

        pano::MainWindow window;
        check(window.openLibraryPath(libraryPath) && window.openBook(bookId, &error),
              "history protection still allows reading the book");
        auto *session = window.findChild<pano::DocumentSession *>();
        const auto *status = window.findChild<QLabel *>(QStringLiteral("readerSessionStatus"));
        check(status && status->toolTip().contains(QStringLiteral("最近阅读记录保存失败"))
                  && history.open(QIODevice::ReadOnly) && history.readAll() == damaged,
              "the first status update shows the history failure and preserves the file");
        history.close();
        if (session && status) {
            QFile position(library.filePath(QStringLiteral("state/reading.json")));
            QByteArray original;
            if (position.open(QIODevice::ReadOnly)) {
                original = position.readAll();
                position.close();
            }
            check(!original.isEmpty() && position.open(QIODevice::Append) && position.write("\n") == 1,
                  "simulate an external reading position change");
            position.close();
            session->view()->setZoom(1.25);
            waitFor(1400);
            check(status->toolTip().contains(QStringLiteral("阅读位置保存失败"))
                      && status->toolTip().contains(QStringLiteral("最近阅读记录保存失败"))
                      && position.open(QIODevice::ReadOnly) && position.readAll() == original + '\n',
                  "autosave reports both files without overwriting the external change");
            position.close();
            bool closeWarned = false;
            QTimer cancelClose;
            cancelClose.setSingleShot(true);
            QObject::connect(&cancelClose, &QTimer::timeout, &window, [&] {
                if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    closeWarned = dialog->text().contains(QStringLiteral("阅读位置保存失败"));
                    dialog->reject();
                }
            });
            cancelClose.start(0);
            QMetaObject::invokeMethod(&window, "closeCurrentTab");
            cancelClose.stop();
            const bool stillOpen = window.findChild<pano::DocumentSession *>() == session;
            check(closeWarned && stillOpen,
                  "closing with an unsaved reading position allows returning to the document");
            check(position.open(QIODevice::WriteOnly) && position.write(original) == original.size(),
                  "restore the original reading position file");
            position.close();
            check(stillOpen && session->saveNow(&error)
                      && !status->toolTip().contains(QStringLiteral("阅读位置保存失败"))
                      && status->toolTip().contains(QStringLiteral("最近阅读记录保存失败")),
                  "retry clears the position failure and retains the independent history warning");
        }
    }

    {
        QTemporaryDir fixture(QDir(root).absoluteFilePath(QStringLiteral("workspaces-XXXXXX")));
        if (!fixture.isValid()) {
            check(false, "create isolated library workspace fixtures");
            return 1;
        }
        const QDir isolated(fixture.path());
        const QString a = isolated.filePath(QStringLiteral("a"));
        const QString b = isolated.filePath(QStringLiteral("b"));
        const QString config = isolated.filePath(QStringLiteral("config"));
        const QByteArray previousConfig = qgetenv("PANO_CONFIG_DIR");
        qputenv("PANO_CONFIG_DIR", config.toUtf8());
        const auto seed = [&](const QString &path) {
            pano::LibraryManager library;
            QStringList books, duplicates;
            if (!library.createLibrary(path, &error)
                || !library.importBooks({samplePdf()}, pano::ImportMode::Copy, false, &books, &duplicates, &error))
                return QString();
            return books.value(0);
        };
        const QString first = seed(a);
        const QString second = seed(b);
        check(!first.isEmpty() && !second.isEmpty() && first != second,
              "prepare independent library workspace fixtures");
        const QDir settingsDir(QDir(config).filePath(QStringLiteral("settings")));
        const QString workspace = settingsDir.filePath(QStringLiteral("workspace.json"));
        const QJsonObject legacy{{QStringLiteral("format"), QStringLiteral("pano-settings-workspace")},
            {QStringLiteral("schema_version"), 1}, {QStringLiteral("last_library"), a},
            {QStringLiteral("last_book_id"), first}, {QStringLiteral("open_books"), QJsonArray{first}},
            {QStringLiteral("reader_left_width"), 290}};
        check(QDir().mkpath(settingsDir.path()) && pano::writeJsonObjectAtomic(workspace, legacy, &error),
              "prepare legacy workspace with a saved active book");
        const QByteArray original = pano::sha256File(workspace);
        {
            pano::SettingsManager protectedSettings;
            protectedSettings.load();
            check(!protectedSettings.diagnostics().isEmpty() && protectedSettings.lastLibraryId().isEmpty()
                      && !protectedSettings.save(&error) && pano::sha256File(workspace) == original
                      && settingsDir.entryList({QStringLiteral("workspace.json.schema1-*.bak")}, QDir::Files).isEmpty(),
                  "development workspace is diagnosed and preserved");
        }
        QString entryA;
        QString entryB;
        {
            pano::LibraryData identity;
            pano::SettingsManager seedSettings;
            check(QFile::remove(workspace)
                      && pano::LibraryStore::loadLibraryFile(QDir(a).filePath(QStringLiteral("library.json")), &identity, &error),
                  "prepare a clean workspace for the first public format");
            // The protected-save step above created a default general.json;
            // a real settings manager always loads before its first save.
            seedSettings.load();
            entryA = seedSettings.rememberLibrary(a, identity.id, QStringLiteral("a"));
            seedSettings.setReaderPanelState(true, true, 290, 340);
            seedSettings.setLibraryTabs(entryA, {first}, first);
            check(seedSettings.save(&error), "persist a current workspace with an active book");
        }
        auto waitForBook = [](pano::MainWindow &window, const QString &id) {
            auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("documentTabs"));
            for (int i = 0; i < 120; ++i) {
                if (auto *reader = qobject_cast<pano::ReaderWorkspace *>(tabs->currentWidget());
                    reader && reader->session()->bookId() == id)
                    return true;
                waitFor(20);
            }
            return false;
        };
        {
            pano::MainWindow window;
            auto *settings = window.findChild<pano::SettingsManager *>();
            window.restoreStartup();
            check(entryA == settings->lastLibraryId()
                      && waitForBook(window, first) && settings->settings().readerLeftWidth == 290,
                  "last-library startup restores active book and saved pane width");
            settings->setDefaultLibrary(entryA);
            settings->setLibraryStartup(pano::LibraryStartup::Default);
            check(settings->save(&error) && window.openLibraryPath(b) && window.openBook(second, &error),
                  "open a second library without changing the default");
            entryB = settings->lastLibraryId();
            check(entryA != entryB && settings->defaultLibraryId() == entryA
                      && settings->libraryEntry(entryA)->openBooks == QStringList{first}
                      && settings->libraryEntry(entryB)->openBooks == QStringList{second},
                  "tabs and active books are recorded for separate library entries");
            check(window.close(), "close the second library normally");
        }
        {
            pano::MainWindow window;
            window.restoreStartup();
            auto *settings = window.findChild<pano::SettingsManager *>();
            auto *manager = window.findChild<pano::LibraryManager *>();
            check(waitForBook(window, first) && settings->defaultLibraryId() == entryA,
                  "default startup restores the default even when the second library was last used");
            pano::LibraryStore other;
            pano::LibraryData locked;
            const bool held = other.open(b, &locked, &error);
            bool diagnosed = false;
            QTimer dismiss;
            dismiss.setSingleShot(true);
            QObject::connect(&dismiss, &QTimer::timeout, &window, [&] {
                if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    diagnosed = dialog->text().contains(QStringLiteral("锁"));
                    dialog->reject();
                }
            });
            dismiss.start(0);
            const bool allowed = held && window.openLibraryPath(b);
            dismiss.stop();
            check(held && !allowed && diagnosed && manager->rootPath() == pano::SettingsManager::libraryPath(a)
                      && waitForBook(window, first) && settings->lastLibraryId() == entryA,
                  "a target lock leaves the current library, tab and successful entry intact");
            other.close();
            check(window.openLibraryPath(b) && waitForBook(window, second),
                  "switching back restores only the second library's active book");
            settings->setLibraryStartup(pano::LibraryStartup::Choose);
            settings->setRestoreOpenTabs(false);
            check(settings->save(&error) && window.close(), "persist selection-page and independent tab settings");
        }
        {
            pano::MainWindow window;
            auto *manager = window.findChild<pano::LibraryManager *>();
            auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("documentTabs"));
            window.restoreStartup();
            check(!manager->isOpen(), "selection-page startup leaves the library closed");
            window.restoreStartup(a);
            check(manager->rootPath() == pano::SettingsManager::libraryPath(a) && tabs->count() == 1,
                  "explicit startup path opens the requested library without restoring disabled tabs");
            check(window.close(), "close the explicitly opened library");
        }
        {
            pano::SettingsManager settings;
            settings.load();
            const auto *libraryB = settings.libraryEntry(entryB);
            const QString identityB = libraryB ? libraryB->libraryId : QString();
            const QString moved = isolated.filePath(QStringLiteral("moved-b"));
            check(!settings.relocateLibrary(entryA, b, identityB)
                      && QDir().rename(b, moved) && settings.relocateLibrary(entryB, moved, identityB)
                      && settings.libraryForPath(moved + QStringLiteral("/."))
                      && settings.libraryForPath(moved + QStringLiteral("/."))->id == entryB
                      && settings.removeLibrary(entryB, &error)
                      && QFileInfo::exists(QDir(moved).filePath(QStringLiteral("library.json"))),
                  "relocation verifies identity and removal leaves formal data on disk");
            const QDir mirror(isolated.filePath(QStringLiteral("mirror-a")));
            const QString mirrorManifest = mirror.filePath(QStringLiteral("library.json"));
            pano::LibraryData mirrorIdentity;
            check(QDir().mkpath(mirror.path())
                      && QFile::copy(QDir(a).filePath(QStringLiteral("library.json")), mirrorManifest)
                      && pano::LibraryStore::loadLibraryFile(mirrorManifest, &mirrorIdentity, &error)
                      && settings.rememberLibrary(mirror.path(), mirrorIdentity.id, QStringLiteral("mirror")) != entryA
                      && settings.libraryEntry(entryA)->libraryId == mirrorIdentity.id,
                  "the same formal identity in a second directory keeps a separate local entry");
            const QJsonObject future{{QStringLiteral("format"), QStringLiteral("pano-settings-workspace")},
                                     {QStringLiteral("format_version"), QStringLiteral("1.0.0")}};
            check(pano::writeJsonObjectAtomic(workspace, future, &error), "prepare an unsupported workspace");
            const QByteArray protectedHash = pano::sha256File(workspace);
            check(!settings.saveWorkspace(&error) && pano::sha256File(workspace) == protectedHash,
                  "external workspace changes are detected before a write");
            settings.load();
            check(!settings.diagnostics().isEmpty() && !settings.saveWorkspace(&error)
                      && pano::sha256File(workspace) == protectedHash,
                  "unknown workspace format is diagnosed and protected from overwrite");
        }
        qputenv("PANO_CONFIG_DIR", previousConfig);
    }

    std::printf("phase1 probe %s (%d failures)\n", failures == 0 ? "passed" : "failed", failures);
    return failures == 0 ? 0 : 1;
}
