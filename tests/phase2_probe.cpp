#include "common/Version.h"

#include <QAction>
#include <QApplication>
#include <QStatusBar>
#include <QToolBar>
#include <SARibbonBar.h>
#include <SARibbonCategory.h>
#include <SARibbonCategoryLayout.h>
#include <SARibbonSeparatorWidget.h>
#include <SARibbonTabBar.h>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPdfWriter>
#include <QScrollBar>
#include <QListWidget>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QWheelEvent>
#include <QTimer>
#include <QTemporaryDir>

#include <cstdio>

#include "annotation/AnnotationCommands.h"
#include "app/MainWindow.h"
#include "app/PdfSearchController.h"
#include "app/ReaderWorkspace.h"
#include "common/JsonUtils.h"
#include "document/DocumentSession.h"
#include "library/LibraryManager.h"
#include "reader/PageLayout.h"
#include "reader/PdfView.h"
#include "settings/SettingsManager.h"
#include "settings/ToolPresets.h"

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

void sendMouse(QWidget *widget, QEvent::Type type, const QPointF &pos,
               Qt::MouseButton button, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QMouseEvent event(type, pos, widget->mapToGlobal(pos), button, buttons, mods);
    QApplication::sendEvent(widget, &event);
}

QPoint viewPosition(pano::PdfView *view, int page, const QPointF &pagePoint)
{
    const QPointF content = view->layout().pageToContent(page).map(pagePoint);
    return QPoint(qRound(content.x() - view->horizontalScrollBar()->value()),
                  qRound(content.y() - view->verticalScrollBar()->value()));
}

} // namespace

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    const bool captureScreenshots = !qEnvironmentVariableIsSet("PANO_PROBE_NO_SCREENSHOTS");
    QApplication::setApplicationName(QStringLiteral("PANO"));
    QApplication::setApplicationVersion(pano::Version::applicationVersion());

    const QString root = QStringLiteral("build/probe/phase2-runtime");
    QDir(root).removeRecursively();
    QDir().mkpath(root);
    const QString libraryPath = root + QStringLiteral("/library");
    qputenv("PANO_CONFIG_DIR", (root + QStringLiteral("/config")).toUtf8());

    pano::LibraryManager manager;
    QString error;
    check(manager.createLibrary(libraryPath, &error), "create library");
    QStringList imported;
    QStringList duplicates;
    check(manager.importBooks({samplePdf()}, pano::ImportMode::Copy, false, &imported,
                              &duplicates, &error),
          "import sample PDF");
    const QString bookId = imported.value(0);
    manager.closeLibrary();

    {
        QTemporaryDir directory;
        pano::BookmarkStore first;
        pano::BookmarkStore second;
        check(directory.isValid() && first.load(directory.path(), bookId) && second.load(directory.path(), bookId),
              "two bookmark views start with the same absent file");
        first.addBookmark(QStringLiteral("已保存"), 0, {});
        second.addBookmark(QStringLiteral("待保存"), 1, {});
        check(first.save(), "publish initial bookmark file");
        const QByteArray written = pano::sha256File(first.filePath());
        check(!second.save(&error) && !error.isEmpty() && second.isDirty()
                  && !written.isEmpty() && pano::sha256File(first.filePath()) == written,
              "a bookmark file created since load is preserved byte for byte");
        QJsonObject data;
        check(pano::readJsonObject(first.filePath(), &data, &error), "read bookmark fixture");
        auto entries = data.value(QStringLiteral("bookmarks")).toArray();
        entries.append(QJsonObject{});
        data.insert(QStringLiteral("bookmarks"), entries);
        check(pano::writeJsonObjectAtomic(first.filePath(), data, &error), "prepare partial bookmark fixture");
        const QByteArray malformed = pano::sha256File(first.filePath());
        check(!first.load(directory.path(), bookId, &error) && !first.isLoaded()
                  && first.bookmarks().isEmpty() && first.addBookmark({}, 0, {}).isEmpty()
                  && !first.save(&error) && pano::sha256File(first.filePath()) == malformed,
              "a malformed row prevents edits and partial bookmark rewrites");
        error.clear();
    }

    auto *window = new pano::MainWindow;
    window->resize(1440, 900);
    window->show();
    check(window->openLibraryPath(libraryPath, false), "open library");
    check(window->openBook(bookId), "open book");
    auto *view = window->findChild<pano::PdfView *>();
    auto *session = window->findChild<pano::DocumentSession *>();
    if (view)
        view->viewport()->repaint();
    for (int i = 0; i < 80 && view && view->renderer()->cacheBytes() == 0; ++i)
        waitFor(100);
    check(view != nullptr && view->hasDocument(), "PDF view loaded");

    if (view && session) {
        auto *ribbon = window->ribbonBar();
        check(ribbon->currentIndex() == 2 && ribbon->ribbonTabBar()->count() == 5,
              "reader opens on the reading Ribbon page");
        check(QFile::exists(QStringLiteral(":/SARibbonTheme/resource/theme-base.qss")),
              "formal application registers the static Ribbon resources");
        check(session->workspace()->findChildren<QToolBar *>().isEmpty(),
              "reader has no legacy per-document toolbar");
        if (auto *navigation = ribbon->categoryByIndex(2)->panelByName(QStringLiteral("页面导航"))) {
            const auto statusButtons = window->statusBar()->findChildren<QToolButton *>();
            const QStringList iconIds{QStringLiteral("chevrons-left"), QStringLiteral("chevrons-right"),
                                      QStringLiteral("chevron-left"), QStringLiteral("chevron-right"),
                                      QStringLiteral("arrow-left"), QStringLiteral("arrow-right")};
            bool iconsMatch = true;
            for (qsizetype i = 0; i < iconIds.size(); ++i) {
                QAction *command = nullptr;
                for (auto *action : navigation->actions()) {
                    if (action->property("panoRibbonIcon").toString() == iconIds.at(i)) {
                        command = action;
                        break;
                    }
                }
                iconsMatch &= command && !command->icon().pixmap(16, 16).isNull();
                if (command && i < 4) {
                    bool shared = false;
                    for (auto *button : statusButtons) {
                        if (button->defaultAction() == command)
                            shared = button->icon().cacheKey() == command->icon().cacheKey();
                    }
                    iconsMatch &= shared;
                }
            }
            check(iconsMatch, "navigation has distinct icons and shares page actions with the status bar");
        } else {
            check(false, "reading Ribbon has a navigation panel");
        }

        ribbon->setCurrentIndex(3);
        waitFor(40);
        auto *colorsPanel = window->findChild<SARibbonPanel *>(QStringLiteral("ribbonQuickColorsPanel"));
        auto *stylePanel = window->findChild<SARibbonPanel *>(QStringLiteral("ribbonToolStylePanel"));
        using Tool = pano::PdfView::Tool;
        for (Tool tool : {Tool::Select, Tool::Hand, Tool::RegionSelect, Tool::TextSelect,
                          Tool::Highlight, Tool::Rectangle, Tool::Eraser, Tool::Note}) {
            view->setTool(tool);
            const bool colors = tool == Tool::Highlight || tool == Tool::Rectangle || tool == Tool::Note;
            const bool style = colors || tool == Tool::Eraser;
            check(colorsPanel && stylePanel && colorsPanel->isVisible() == colors
                      && stylePanel->isVisible() == style,
                  qPrintable(QStringLiteral("property panels for %1").arg(pano::PdfView::toolDisplayName(tool))));
        }
        view->setTool(Tool::Rectangle);
        waitFor(40);
        QWidget *contextWidget = window->findChild<QWidget *>(QStringLiteral("ribbonToolStyle"));
        const int contextHeight = contextWidget ? contextWidget->height() : -1;
        const int viewportHeight = view->viewport()->height();
        view->setTool(pano::PdfView::Tool::Pencil);
        waitFor(120);
        check(contextWidget && contextWidget->height() == contextHeight,
              "Ribbon tool styles keep a stable height across tools");
        check(view->viewport()->height() == viewportHeight,
              "Ribbon tool changes keep reader viewport height");
        for (const auto *name : {"text_highlight", "underline", "strikeout", "squiggly"}) {
            auto *action = window->findChild<QAction *>(QStringLiteral("tool_") + QString::fromLatin1(name));
            check(action && action->isEnabled(), "direct text annotation command is available");
        }
        for (const auto &[name, tool] : {std::pair{"tool_arrow_single", Tool::ArrowSingle},
                                         std::pair{"tool_arrow_double", Tool::ArrowDouble}}) {
            auto *action = window->findChild<QAction *>(QString::fromLatin1(name));
            check(action && action->isEnabled() && !action->menu(), "arrow has a direct ribbon action");
            if (action) {
                action->trigger();
                check(view->tool() == tool && action->isChecked(), "arrow action selects its tool");
            }
        }
        view->setTool(pano::PdfView::Tool::Select);
        ribbon->setCurrentIndex(2);

        view->goToPage(0);
        view->setZoom(1.0);
        view->setTool(pano::PdfView::Tool::Pencil);
        waitFor(80);
        const int beforeShiftPath = view->annotations()->count();
        const QPoint shiftStart = viewPosition(view, 0, QPointF(300, 300));
        const QPoint shiftEnd = viewPosition(view, 0, QPointF(450, 380));
        sendMouse(view->viewport(), QEvent::MouseButtonPress, shiftStart,
                  Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        sendMouse(view->viewport(), QEvent::MouseMove, shiftEnd,
                  Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, shiftEnd,
                  Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        waitFor(80);
        const QVector<pano::Annotation> annotations = view->annotations()->annotations();
        const pano::Annotation *shiftPath = nullptr;
        for (const pano::Annotation &annotation : annotations) {
            if (annotation.type == pano::AnnotationType::Pencil
                && annotation.pageIndex == 0)
                shiftPath = &annotation;
        }
        check(view->annotations()->count() == beforeShiftPath + 1 && shiftPath,
              "shift pencil creates one annotation");
        check(shiftPath && shiftPath->path.size() == 2,
              "shift pencil saves two effective points");
        if (shiftPath)
            check(shiftPath->path.first() == QPointF(300, 300)
                      || shiftPath->path.first() != shiftPath->path.last(),
                  "shift pencil preserves start/end vertices");
        view->undoStack()->undo();

        // Phase 4 drawing tools: polyline vertices and two-ended arrows.
        const int beforePolyline = view->annotations()->count();
        view->setTool(pano::PdfView::Tool::Polyline);
        const QPoint pl1 = viewPosition(view, 0, QPointF(300, 500));
        const QPoint pl2 = viewPosition(view, 0, QPointF(380, 540));
        const QPoint pl3 = viewPosition(view, 0, QPointF(460, 500));
        sendMouse(view->viewport(), QEvent::MouseButtonPress, pl1, Qt::LeftButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, pl1, Qt::LeftButton, Qt::NoButton);
        sendMouse(view->viewport(), QEvent::MouseMove, pl2, Qt::NoButton, Qt::NoButton);
        waitFor(30);
        check(view->annotations()->count() == beforePolyline,
              "polyline release and hover keep the draft uncommitted");
        sendMouse(view->viewport(), QEvent::MouseButtonPress, pl2, Qt::LeftButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, pl2, Qt::LeftButton, Qt::NoButton);
        waitFor(80);
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase4.0.1.1-polyline-preview.png"));
        sendMouse(view->viewport(), QEvent::MouseButtonPress, pl3, Qt::LeftButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, pl3, Qt::LeftButton, Qt::NoButton);
        check(view->annotations()->count() == beforePolyline,
              "polyline click sequence does not commit early");
        sendMouse(view->viewport(), QEvent::MouseButtonDblClick, pl3, Qt::LeftButton, Qt::LeftButton);
        waitFor(100);
        const pano::Annotation *polyline = nullptr;
        for (const pano::Annotation &annotation : view->annotations()->annotations()) {
            if (annotation.type == pano::AnnotationType::Polyline)
                polyline = &annotation;
        }
        check(view->annotations()->count() == beforePolyline + 1 && polyline,
              "polyline creates one annotation");
        check(polyline && polyline->path.size() == 3, "polyline keeps three vertices");
        view->undoStack()->undo();

        const int beforePolygon = view->annotations()->count();
        view->setTool(pano::PdfView::Tool::Polygon);
        const QPoint pg1 = viewPosition(view, 0, QPointF(300, 650));
        const QPoint pg2 = viewPosition(view, 0, QPointF(420, 650));
        const QPoint pg3 = viewPosition(view, 0, QPointF(360, 740));
        for (const QPoint &point : {pg1, pg2, pg3}) {
            sendMouse(view->viewport(), QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton);
            sendMouse(view->viewport(), QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton);
        }
        QKeyEvent polygonEnter(QEvent::KeyPress, Qt::Key_Enter, Qt::NoModifier);
        QApplication::sendEvent(view, &polygonEnter);
        waitFor(60);
        const pano::Annotation *polygon = nullptr;
        for (const pano::Annotation &annotation : view->annotations()->annotations()) {
            if (annotation.type == pano::AnnotationType::Polygon)
                polygon = &annotation;
        }
        check(view->annotations()->count() == beforePolygon + 1 && polygon,
              "polygon numeric Enter creates one annotation");
        check(polygon && polygon->path.size() == 3, "polygon keeps three vertices");
        view->undoStack()->undo();

        const int beforeCancel = view->annotations()->count();
        sendMouse(view->viewport(), QEvent::MouseButtonPress, pg1, Qt::LeftButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, pg1, Qt::LeftButton, Qt::NoButton);
        QKeyEvent backspace(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
        QApplication::sendEvent(view, &backspace);
        QKeyEvent cancelEscape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(view, &cancelEscape);
        check(view->annotations()->count() == beforeCancel,
              "Backspace/Esc cancel a multipoint draft without committing");
        view->setTool(pano::PdfView::Tool::ArrowDouble);
        const int beforeArrow = view->annotations()->count();
        const QPoint arrowStart = viewPosition(view, 0, QPointF(300, 600));
        const QPoint arrowEnd = viewPosition(view, 0, QPointF(460, 620));
        sendMouse(view->viewport(), QEvent::MouseButtonPress, arrowStart,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseMove, arrowEnd,
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(view->viewport(), QEvent::MouseButtonRelease, arrowEnd,
                  Qt::LeftButton, Qt::NoButton);
        waitFor(80);
        const pano::Annotation *arrow = nullptr;
        for (const pano::Annotation &annotation : view->annotations()->annotations()) {
            if (annotation.type == pano::AnnotationType::Line
                && annotation.style.startEnding != pano::LineEnding::None)
                arrow = &annotation;
        }
        check(view->annotations()->count() == beforeArrow + 1 && arrow,
              "double arrow creates one line");
        check(arrow && arrow->style.startEnding == pano::LineEnding::OpenArrow
                  && arrow->style.endEnding == pano::LineEnding::OpenArrow,
              "double arrow saves both endings");
        if (arrow) {
            const QString arrowId = arrow->id;
            const pano::AnnotationStyle arrowBase = arrow->style;
            pano::AnnotationStyle changed = arrowBase;
            changed.startEnding = pano::LineEnding::ClosedArrow;
            const int undoBefore = view->undoStack()->count();
            view->applyStyleToAnnotation(arrowId, changed);
            const pano::Annotation *updated = view->annotations()->find(arrowId);
            check(updated && updated->style.startEnding == pano::LineEnding::ClosedArrow,
                  "single arrow endpoint change applies immediately");
            check(view->undoStack()->count() == undoBefore + 1,
                  "single arrow endpoint change creates one undo step");
            view->undoStack()->undo();
            updated = view->annotations()->find(arrowId);
            check(updated && updated->style.startEnding == pano::LineEnding::OpenArrow,
                  "arrow endpoint undo restores the previous ending");
            const int mergedBefore = view->undoStack()->index();
            pano::AnnotationStyle first = arrowBase;
            first.strokeWidthPt += 0.5;
            view->applyStyleToAnnotation(arrowId, first);
            pano::AnnotationStyle second = first;
            second.opacity = qBound(0.05, first.opacity - 0.1, 1.0);
            view->applyStyleToAnnotation(arrowId, second);
            check(view->undoStack()->index() == mergedBefore + 1,
                  "consecutive style edits merge into one undo step");
            view->undoStack()->undo();
            updated = view->annotations()->find(arrowId);
            check(updated && std::abs(updated->style.strokeWidthPt - arrowBase.strokeWidthPt) < 0.001,
                  "merged style undo restores original width");
        }
        if (arrow) {
            view->setTool(pano::PdfView::Tool::Select);
            view->selectAnnotation(arrow->id);
            if (auto *rightTabs = window->findChild<QTabWidget *>(QStringLiteral("readerRightTabs")))
                rightTabs->setCurrentIndex(2);
            waitFor(120);
            if (captureScreenshots)
                window->grab().save(QStringLiteral("build/probe/phase4-format.png"));
        }
        view->undoStack()->undo();
        view->undoStack()->undo();
        view->setTool(pano::PdfView::Tool::Select);

        {
            QJsonObject invalid;
            invalid.insert(QStringLiteral("id"), QStringLiteral("bad-polygon"));
            invalid.insert(QStringLiteral("page_index"), 0);
            invalid.insert(QStringLiteral("type"), QStringLiteral("polygon"));
            invalid.insert(QStringLiteral("geometry"), QJsonObject{
                {QStringLiteral("points"), QJsonArray{
                    QJsonArray{10, 10}, QJsonArray{20, 20}, QJsonArray{30, 30}}}});
            pano::Annotation parsed;
            QString parseError;
            check(!pano::Annotation::fromJson(invalid, &parsed, &parseError),
                  "collinear polygon JSON is rejected");
        }

        {
            pano::ToolPresets presets;
            check(!pano::ToolPresets::hasColor(QString())
                      && !pano::ToolPresets::hasColor(QStringLiteral("unknown_tool"))
                      && pano::ToolPresets::hasColor(QStringLiteral("region_highlight"))
                      && pano::ToolPresets::hasColor(QStringLiteral("line")),
                  "color capability accepts only supported preset IDs");
            presets.setQuickColor(QStringLiteral("line"), 0, QColor(QStringLiteral("#112233")));
            presets.setQuickColor(QStringLiteral("line"), 1, QColor(QStringLiteral("#112233")));
            presets.setQuickColor(QStringLiteral("line"), 1, QColor(QStringLiteral("#445566")));
            const QStringList colorSlots = presets.quickColors(QStringLiteral("line"));
            check(colorSlots.size() == 7
                      && colorSlots.at(0) == QColor(QStringLiteral("#112233")).name(QColor::HexArgb)
                      && colorSlots.at(1) == QColor(QStringLiteral("#445566")).name(QColor::HexArgb),
                  "quick color slot edits use the chosen index");
        }

        check(view->layoutMode() == pano::PageLayoutMode::ContinuousSingle,
              "default continuous single layout");
        check(view->layoutMode() == pano::PageLayoutMode::ContinuousSingle,
              "layout enum available");

        view->setLayoutMode(pano::PageLayoutMode::SinglePage);
        view->goToPage(1);
        check(view->layout().visiblePages().size() == 1, "single page shows one page");

        view->setFirstPageAlone(true);
        view->setLayoutMode(pano::PageLayoutMode::FacingPages);
        view->goToPage(0);
        check(view->layout().spreadPages(0) == QVector<int>{0}, "facing first page alone");
        view->goToPage(1);
        check(view->layout().spreadPages(1).size() == 2, "facing groups pages 2-3");
        const QVector<int> spread = view->layout().spreadPages(1);
        if (spread.size() == 2) {
            const QRectF left = view->layout().pageRect(spread.at(0));
            const QRectF right = view->layout().pageRect(spread.at(1));
            check(qAbs(left.top() - right.top()) < 0.5, "facing pages top aligned");
            check(left.right() < right.left(), "facing pages ordered and separated");
        }

        view->setLayoutMode(pano::PageLayoutMode::ContinuousFacing);
        view->setFirstPageAlone(false);
        view->setLayoutMode(pano::PageLayoutMode::FacingPages);
        view->goToPage(1);
        view->fitWidth();
        check(view->zoomMode() == pano::ZoomMode::FitWidth, "fit width mode retained");
        view->setZoom(1.25);
        check(view->zoomMode() == pano::ZoomMode::Fixed, "manual zoom switches to fixed");
        view->fitPage();
        check(view->zoomMode() == pano::ZoomMode::FitPage, "fit page mode retained");

        view->setLayoutMode(pano::PageLayoutMode::SinglePage);
        view->goToPage(0);
        view->fitPage();
        waitFor(80);
        auto sendWheel = [&view](int delta) {
            const QPointF pos(view->viewport()->rect().center());
            QWheelEvent event(pos, view->viewport()->mapToGlobal(pos.toPoint()), QPoint(0, 0),
                              QPoint(0, delta), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(view->viewport(), &event);
        };
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
        sendWheel(-120);
        waitFor(60);
        check(view->currentPage() == 1, "wheel threshold turns one page");
        sendWheel(-120);
        waitFor(30);
        check(view->currentPage() == 1, "wheel cooldown prevents immediate second turn");
        waitFor(280);
        sendWheel(-120);
        waitFor(30);
        check(view->currentPage() == 2, "wheel turns after cooldown");
        sendWheel(120);
        waitFor(30);
        check(view->currentPage() == 1, "reverse wheel turns previous page");

        view->setLayoutMode(pano::PageLayoutMode::FacingPages);
        view->setFirstPageAlone(false);
        view->goToPage(0);
        view->fitPage();
        waitFor(80);
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
        sendWheel(-120);
        waitFor(60);
        check(view->currentPage() != 0, "facing wheel turns one spread");
        check(view->layout().spreadPages(view->currentPage()).first() == 2,
              "facing wheel lands on last page group");
        waitFor(280);
        sendWheel(120);
        waitFor(60);
        const QVector<int> previousSpread = view->layout().spreadPages(view->currentPage());
        check(!previousSpread.isEmpty() && previousSpread.first() == 0,
              "facing reverse wheel returns previous spread");
        view->setLayoutMode(pano::PageLayoutMode::ContinuousSingle);
        view->goToPage(0);

        pano::Annotation annotation;
        annotation.id = pano::newAnnotationId();
        annotation.pageIndex = 0;
        annotation.type = pano::AnnotationType::Rectangle;
        annotation.rect = QRectF(80, 120, 260, 80);
        view->undoStack()->push(new pano::AddAnnotationCommand(view->annotations(), annotation));
        view->selectAnnotation(annotation.id);
        const int beforeCopy = view->annotations()->annotations().size();
        check(view->copySelectionOrAnnotation(), "copy selected geometry");
        check(view->pasteAnnotation(view->viewport()->rect().center()), "paste geometry");
        check(view->annotations()->annotations().size() == beforeCopy + 1,
              "paste adds one annotation");
        check(view->duplicateSelected(), "duplicate selected geometry");
        check(view->annotations()->annotations().size() == beforeCopy + 2,
              "duplicate adds one annotation");

        check(session->bookmarks()->addBookmark(QStringLiteral("导航测试"), 1, QPointF(20, 40))
                  .size() > 0,
              "add bookmark");
        check(session->saveBookmarks(&error), "save bookmark file");
        check(QFileInfo::exists(session->bookDirectory() + QStringLiteral("/bookmarks.json")),
              "bookmarks.json exists");
        view->navigateTo(2, QPointF(320, 400), pano::PdfView::NavigationAlignment::Center,
                         pano::PdfView::NavigationReason::Bookmark);
        check(view->currentPage() == 2, "bookmark navigate page");

        auto *search = session->workspace()->findChild<pano::PdfSearchController *>();
        check(search != nullptr, "search controller present");
        session->workspace()->toggleSearchBar();
        auto *searchEdit = session->workspace()->findChild<QLineEdit *>(
            QStringLiteral("readerSearchEdit"));
        auto *searchResults = session->workspace()->findChild<QListWidget *>(
            QStringLiteral("readerSearchResults"));
        check(searchEdit != nullptr && searchResults != nullptr, "search bar visible");
        if (search && searchEdit && searchResults) {
            searchEdit->setText(QStringLiteral("PANO"));
            for (int i = 0; i < 50 && searchResults->count() == 0; ++i)
                waitFor(100);
            check(searchResults->count() > 0, "search bar lists results");
            for (int i = 0; i < 50 && search->state() != pano::PdfSearchController::State::Complete; ++i)
                waitFor(20);
            check(search->state() == pano::PdfSearchController::State::Complete
                      && search->processedPages() == view->pageCount()
                      && search->matchCount() > 0,
                  "search covers the complete document");
            if (searchResults->count() > 0) {
                QListWidgetItem *first = searchResults->item(0);
                QMetaObject::invokeMethod(searchResults, "itemClicked",
                                          Q_ARG(QListWidgetItem *, first));
                waitFor(300);
                if (captureScreenshots)
                    window->grab().save(QStringLiteral("build/probe/phase2-search.png"));
                check(view->currentPage() >= 0, "search result navigates");
            }
        }
        if (search && searchEdit && searchResults) {
            using SearchState = pano::PdfSearchController::State;
            auto *stop = session->workspace()->findChild<QToolButton *>(QStringLiteral("readerSearchStop"));
            check(stop != nullptr, "search panel has a stop command");
            searchEdit->setText(QStringLiteral("missing query"));
            if (stop)
                stop->click();
            waitFor(300);
            check(searchResults->count() == 0 && search->state() != SearchState::Searching,
                  "cancellation clears the previous query and prevents delayed work");
        }
        auto *bookmarkList = session->workspace()->findChild<QListWidget *>(
            QStringLiteral("readerBookmarkList"));
        if (bookmarkList) {
            auto *page = bookmarkList->parentWidget();
            for (auto *tabs : session->workspace()->findChildren<QTabWidget *>()) {
                if (tabs->indexOf(page) >= 0)
                    tabs->setCurrentWidget(page);
            }
        }
        check(bookmarkList != nullptr && bookmarkList->count() == 1,
              "bookmark tab shows saved bookmark");

        view->navigateTo(qMin(2, view->pageCount() - 1), QPointF(),
                         pano::PdfView::NavigationAlignment::PageTop,
                         pano::PdfView::NavigationReason::PageInput);
        const int erasePage = view->currentPage();
        pano::Annotation firstErase;
        firstErase.id = pano::newAnnotationId();
        firstErase.pageIndex = erasePage;
        firstErase.type = pano::AnnotationType::Rectangle;
        firstErase.rect = QRectF(80, 200, 40, 40);
        view->undoStack()->push(new pano::AddAnnotationCommand(view->annotations(), firstErase));
        pano::Annotation secondErase = firstErase;
        secondErase.id = pano::newAnnotationId();
        secondErase.rect = QRectF(130, 200, 40, 40);
        view->undoStack()->push(new pano::AddAnnotationCommand(view->annotations(), secondErase));
        const int beforeErase = view->annotations()->annotations().size();
        view->setTool(pano::PdfView::Tool::Eraser);
        auto *viewport = view->viewport();
        const QPoint p1 = viewPosition(view, erasePage, QPointF(100, 220));
        const QPoint p2 = viewPosition(view, erasePage, QPointF(150, 220));
        sendMouse(viewport, QEvent::MouseButtonPress, p1, Qt::LeftButton, Qt::LeftButton);
        sendMouse(viewport, QEvent::MouseMove, p2, Qt::NoButton, Qt::LeftButton);
        sendMouse(viewport, QEvent::MouseButtonRelease, p2, Qt::LeftButton, Qt::NoButton);
        check(view->annotations()->annotations().size() == beforeErase - 2,
              "continuous eraser removes both objects");
        view->undoStack()->undo();
        check(view->annotations()->annotations().size() == beforeErase,
              "one eraser gesture is one undo step");
        view->setTool(pano::PdfView::Tool::Select);

        if (auto *pageEdit = window->findChild<QLineEdit *>(QStringLiteral("readerPageEdit"))) {
            pageEdit->setText(QStringLiteral("1"));
            QMetaObject::invokeMethod(pageEdit, "returnPressed");
            QCoreApplication::processEvents();
            auto *ribbonEdit = window->findChild<QLineEdit *>(QStringLiteral("ribbonPageEdit"));
            check(view->currentPage() == 0 && ribbonEdit && ribbonEdit->text() == QStringLiteral("1"),
                  "shared page input navigates and updates the Ribbon");
            pageEdit->setText(QStringLiteral("invalid"));
            QMetaObject::invokeMethod(pageEdit, "returnPressed");
            check(view->currentPage() == 0 && pageEdit->text() == QStringLiteral("1"),
                  "invalid page input restores the active page");
        }

        auto *fold = window->findChild<QAction *>(QStringLiteral("ribbonFoldAction"));
        if (fold) {
            fold->trigger();
            check(ribbon->isMinimumMode() && session->settings()->settings().ribbonCollapsed,
                  "folding stores the local Ribbon preference");
            view->setFocus();
            const int oldRotation = view->rotation();
            QKeyEvent rotateShortcut(QEvent::KeyPress, Qt::Key_R, Qt::ControlModifier);
            QApplication::sendEvent(view, &rotateShortcut);
            check(view->rotation() == (oldRotation + 90) % 360,
                  "rotation shortcut triggers once with the Ribbon folded");
            view->setRotation(oldRotation);
            fold->trigger();
            check(!ribbon->isMinimumMode(), "shared fold action restores Ribbon");
        } else {
            check(false, "shared fold action exists");
        }

        view->setLayoutMode(pano::PageLayoutMode::ContinuousSingle);
        session->workspace()->clearNavigationHistory();
        view->navigateTo(1, QPointF(), pano::PdfView::NavigationAlignment::PageTop,
                         pano::PdfView::NavigationReason::PageInput);
        view->navigateTo(2, QPointF(), pano::PdfView::NavigationAlignment::PageTop,
                         pano::PdfView::NavigationReason::PageInput);
        session->workspace()->navigateBack();
        check(view->currentPage() == 1, "history back navigates");
        session->workspace()->navigateForward();
        check(view->currentPage() == 2, "history forward restores page");

        for (QTabWidget *tabs : window->findChildren<QTabWidget *>()) {
            for (int i = 0; i < tabs->count(); ++i) {
                if (tabs->tabText(i) == QStringLiteral("书签")) {
                    tabs->setCurrentIndex(i);
                    break;
                }
            }
        }
        waitFor(120);
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase2-bookmarks.png"));

        for (QTabWidget *tabs : window->findChildren<QTabWidget *>()) {
            for (int i = 0; i < tabs->count(); ++i) {
                if (tabs->tabText(i) == QStringLiteral("页面")) {
                    tabs->setCurrentIndex(i);
                    break;
                }
            }
        }
        waitFor(3000);
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase2-thumbnails.png"));

        view->setLayoutMode(pano::PageLayoutMode::FacingPages);
        view->setFirstPageAlone(false);
        check(session->saveNow(&error), "session save");
        QFile readingFile(libraryPath + QStringLiteral("/state/reading.json"));
        if (readingFile.open(QIODevice::ReadOnly)) {
            const QJsonObject rootObject = QJsonDocument::fromJson(readingFile.readAll()).object();
            const QJsonObject stateObject = rootObject.value(QStringLiteral("books"))
                                                .toObject()
                                                .value(bookId)
                                                .toObject();
            check(stateObject.value(QStringLiteral("layout_mode")).toString()
                      == QStringLiteral("facing"),
                  "reading layout persisted");
            check(stateObject.value(QStringLiteral("first_page_alone")).toBool() == false,
                  "first-page-alone persisted");
        } else {
            check(false, "reading state readable");
        }

        if (!view->annotations()->annotations().isEmpty())
            view->selectAnnotation(view->annotations()->annotations().first().id);
        waitFor(120);
        view->setTool(pano::PdfView::Tool::Rectangle);
        QKeyEvent normalEscape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(window, &normalEscape);
        waitFor(60);
        check(view->tool() == pano::PdfView::Tool::Select, "Esc returns to select in normal mode");
        window->ribbonBar()->setCurrentIndex(3);
        window->resize(780, 800);
        view->setTool(Tool::Pencil);
        waitFor(180);
        auto *markup = window->ribbonBar()->categoryByIndex(3);
        auto *categoryLayout = qobject_cast<SARibbonCategoryLayout *>(markup->layout());
        bool visibleScroll = false;
        for (auto *button : markup->findChildren<SARibbonCategoryScrollButton *>())
            visibleScroll |= button->isVisible();
        check(visibleScroll, "Ribbon exposes group scrolling on a narrow window");
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase4.0.2-narrow.png"));
        const int widthWithPresets = categoryLayout ? categoryLayout->categoryTotalWidth() : 0;
        if (categoryLayout)
            categoryLayout->setScrollPosition(-widthWithPresets);
        view->setTool(Tool::Select);
        waitFor(40);
        int visibleSeparators = 0;
        for (auto *separator : markup->findChildren<SARibbonSeparatorWidget *>(QString(), Qt::FindDirectChildrenOnly))
            visibleSeparators += separator->isVisible() ? 1 : 0;
        check(categoryLayout && categoryLayout->categoryTotalWidth() < widthWithPresets
                  && categoryLayout->scrollPosition() >= qMin(0, markup->width() - categoryLayout->categoryTotalWidth())
                  && visibleSeparators == 4,
              "hiding property panels removes their space and separators and clamps scrolling");
        window->resize(1440, 900);
        waitFor(120);
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase2-layout.png"));
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase2-context.png"));
        QMetaObject::invokeMethod(window, "toggleFullscreen");
        waitFor(100);
        check(window->isFullScreen() && !window->findChild<QTabWidget *>()->tabBar()->isVisible()
                  && !window->ribbonBar()->isVisible() && !window->statusBar()->isVisible(),
              "fullscreen hides document tabs, Ribbon and shared status controls");
        if (captureScreenshots)
            window->grab().save(QStringLiteral("build/probe/phase2-fullscreen.png"));
        auto *exitButton = window->findChild<QToolButton *>(QStringLiteral("readerExitFullscreen"));
        check(exitButton && exitButton->isVisible(), "fullscreen exit button visible");
        if (exitButton)
            exitButton->click();
        waitFor(150);
        check(!window->isFullScreen(), "fullscreen exit button restores window");

        QMetaObject::invokeMethod(window, "toggleFullscreen");
        waitFor(100);
        view->setTool(pano::PdfView::Tool::Select);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(window, &escape);
        waitFor(120);
        check(!window->isFullScreen(), "Esc exits idle fullscreen");

        QMetaObject::invokeMethod(window, "toggleFullscreen");
        waitFor(100);
        view->setTool(pano::PdfView::Tool::Rectangle);
        QApplication::sendEvent(window, &escape);
        waitFor(60);
        check(view->tool() == pano::PdfView::Tool::Select, "Esc returns to select tool");
        check(window->isFullScreen(), "first Esc keeps fullscreen after tool reset");
        QApplication::sendEvent(window, &escape);
        waitFor(120);
        check(!window->isFullScreen(), "second Esc exits fullscreen");
    }

    {
        QTemporaryDir fixture;
        const QString pdf = fixture.filePath(QStringLiteral("thumbnail-scroll.pdf"));
        constexpr int pages = 36;
        {
            QPdfWriter writer(pdf);
            QPainter painter(&writer);
            for (int page = 0; page < pages && painter.isActive(); ++page) {
                if (page > 0 && !writer.newPage())
                    break;
                painter.drawText(QPoint(400, 400), QString::number(page + 1));
            }
        }

        auto *library = window->findChild<pano::LibraryManager *>();
        QStringList ids;
        const bool opened = fixture.isValid() && library
            && library->importBooks({pdf}, pano::ImportMode::Copy, false, &ids, nullptr, &error)
            && ids.size() == 1 && window->openBook(ids.first(), &error);
        check(opened, "open a multipage document for thumbnail scrolling");
        if (opened) {
            auto *documentTabs = window->findChild<QTabWidget *>(QStringLiteral("documentTabs"));
            auto *reader = qobject_cast<pano::ReaderWorkspace *>(documentTabs->currentWidget());
            auto *splitter = qobject_cast<QSplitter *>(reader->view()->parentWidget());
            QListWidget *thumbnails = nullptr;
            for (auto *tabs : reader->findChildren<QTabWidget *>()) {
                const int tab = tabs->indexOf(tabs->findChild<QListWidget *>(
                    QStringLiteral("readerThumbnails")));
                if (tab >= 0) {
                    thumbnails = qobject_cast<QListWidget *>(tabs->widget(tab));
                    tabs->setCurrentIndex(tab);
                    break;
                }
            }
            waitFor(100);
            splitter->widget(0)->setMinimumWidth(420);
            splitter->setSizes({430, 620, 300});
            waitFor(350);
            auto *last = thumbnails ? thumbnails->item(pages - 1) : nullptr;
            if (last) {
                const auto placeholder = last->icon().cacheKey();
                const auto left = thumbnails->visualItemRect(thumbnails->item(0));
                const auto right = thumbnails->visualItemRect(thumbnails->item(1));
                if (left.top() != right.top()) {
                    std::printf("  thumbnail viewport=%d, cell=%d, first item tops=%d,%d\n",
                                thumbnails->viewport()->width(), thumbnails->gridSize().width(),
                                left.top(), right.top());
                }
                check(left.top() == right.top() && left.left() < right.left(),
                      "the thumbnail fixture uses multiple columns");
                auto *scrollbar = thumbnails->verticalScrollBar();
                scrollbar->setValue(scrollbar->maximum());
                for (int i = 0; i < 80 && last->icon().cacheKey() == placeholder; ++i)
                    waitFor(25);
                check(last->icon().cacheKey() != placeholder && reader->view()->currentPage() == 0,
                      "scrolling the thumbnail grid renders the last page without navigating the PDF");
            } else {
                check(false, "the thumbnail list contains all fixture pages");
            }
        }
    }

    std::printf("%s (%d failures)\n", failures == 0 ? "phase2 probe passed" : "phase2 probe failed",
                failures);
    return failures == 0 ? 0 : 1;
}
