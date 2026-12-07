#include "common/Version.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPdfDocument>
#include <QPdfSearchModel>
#include <QPixmapCache>
#include <QScrollBar>
#include <QSettings>
#include <QTextDocument>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include "annotation/Annotation.h"
#include "app/LibraryView.h"
#include "app/MainWindow.h"
#include "app/PdfSearchController.h"
#include "app/ReaderWorkspace.h"
#include "common/JsonUtils.h"
#include "common/PerformanceTrace.h"
#include "document/DocumentSession.h"
#include "exchange/DataExchange.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"
#include "note/MarkdownPreview.h"
#include "note/NoteTree.h"
#include "reader/PdfView.h"
#include "storage/LibraryStore.h"

using namespace pano;

namespace {

struct Options {
    QString scenario;
    QString search;
    QString pdf;
    QString output;
    int books = 1;
    int annotations = 0;
    int notes = 0;
    int steps = 40;
    int runs = 3;
    int timeoutMs = 10000;
    int target = 0;
    bool dense = false;
    bool keep = false;
    bool compareNativeSearch = false;
};

QJsonObject memory()
{
    QJsonObject stats{{"rss_bytes", QJsonValue::Null}, {"peak_rss_bytes", QJsonValue::Null},
                      {"method", "unknown"}};
#ifdef Q_OS_LINUX
    QFile status(QStringLiteral("/proc/self/status"));
    if (status.open(QIODevice::ReadOnly)) {
        stats.insert("method", "/proc/self/status VmRSS/VmHWM");
        for (const auto &line : status.readAll().split('\n')) {
            const bool peak = line.startsWith("VmHWM:");
            if (!peak && !line.startsWith("VmRSS:"))
                continue;
            bool ok = false;
            const qint64 kib = line.simplified().split(' ').value(1).toLongLong(&ok);
            if (ok)
                stats.insert(peak ? "peak_rss_bytes" : "rss_bytes", kib * 1024);
        }
    }
#endif
    return stats;
}

QJsonObject environment(const QDir &work)
{
#if defined(__clang__)
    const QString compiler = QStringLiteral("Clang ") + QString::fromLatin1(__clang_version__);
#elif defined(_MSC_VER)
    const QString compiler = QStringLiteral("MSVC %1").arg(_MSC_FULL_VER);
#elif defined(__GNUC__)
    const QString compiler = QStringLiteral("GCC ") + QString::fromLatin1(__VERSION__);
#else
    const QString compiler = QStringLiteral("unknown");
#endif
    return {{"qt_version", QString::fromLatin1(qVersion())}, {"compiler", compiler},
        {"build_mode", Version::buildMode()},
        {"application_version", Version::applicationVersion()},
        {"data_format_version", Version::dataFormatVersion()},
        {"os", QSysInfo::prettyProductName()}, {"kernel", QSysInfo::kernelVersion()},
        {"arch", QSysInfo::currentCpuArchitecture()}, {"platform", QApplication::platformName()},
        {"file_system", QString::fromLatin1(QStorageInfo(work.path()).fileSystemType())},
        {"storage_medium", "unknown"},
        {"xmake_version", qEnvironmentVariable("PANO_PERF_XMAKE", "unknown")},
        {"git_commit", qEnvironmentVariable("PANO_PERF_COMMIT", "unknown")},
        {"tracked_tree_dirty", qEnvironmentVariable("PANO_PERF_DIRTY", "unknown")},
        {"cpu", qEnvironmentVariable("PANO_PERF_CPU", "unknown")},
        {"system_memory_bytes", qEnvironmentVariable("PANO_PERF_MEMORY", "unknown")}};
}

QString complexNote(int paragraphs)
{
    QString text = QStringLiteral("# Synthetic technical note\n\n");
    for (int i = 0; i < paragraphs; ++i) {
        text += QStringLiteral("Paragraph %1 compares baseline data against fixed criteria.\n\n"
            "| Measurement | Unit |\n| --- | --- |\n| Time | ms |\n\n"
            "$$\\frac{\\alpha_i}{\\sqrt{1+x^2}}$$\n\n![Fixture](assets/performance.png)\n\n").arg(i);
    }
    return text;
}

bool seedReading(LibraryManager &manager, const QString &id, int pageCount,
                 const QSizeF &pageSize, const Options &options, QString *error)
{
    const auto book = manager.bookInfo(id, false);
    const QDir directory(QDir(manager.rootPath()).filePath(book.directory));
    const bool image = options.notes > 0 || options.scenario == QLatin1String("exchange");
    if (options.annotations == 0 && !image)
        return true;
    QJsonArray annotations;
    QJsonArray notes;
    NoteTree tree;
    const int page = options.target;
    for (int i = 0; i < options.annotations; ++i) {
        Annotation mark;
        mark.id = newStableId();
        mark.pageIndex = options.dense ? page : (page + i) % pageCount;
        mark.rect = QRectF(pageSize.width() * (0.09 + (i % 20) * 0.009),
            pageSize.height() * (0.09 + ((i / 20) % 20) * 0.012),
            pageSize.width() * 0.025, pageSize.height() * 0.02);
        mark.createdAt = mark.modifiedAt = utcNowIso();
        annotations.append(mark.toJson());
    }
    if (image) {
        QImage picture(2600, 1600, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        if (!directory.mkpath(QStringLiteral("assets"))
            || !picture.save(directory.filePath(QStringLiteral("assets/performance.png")))) {
            *error = QStringLiteral("cannot write synthetic image");
            return false;
        }
        Annotation mark;
        mark.id = newStableId();
        mark.type = AnnotationType::Image;
        mark.pageIndex = page;
        mark.rect = QRectF(pageSize.width() * 0.4, pageSize.height() * 0.4,
                         pageSize.width() * 0.15, pageSize.height() * 0.1);
        mark.content.asset = QStringLiteral("assets/performance.png");
        mark.createdAt = mark.modifiedAt = utcNowIso();
        annotations.append(mark.toJson());
    }
    const int noteCount = qMax(options.notes, options.scenario == QLatin1String("exchange") ? 1 : 0);
    for (int i = 0; i < noteCount; ++i) {
        Note note;
        note.id = newNoteId();
        note.title = QStringLiteral("Note %1").arg(i);
        note.markdown = i == 0 ? complexNote(12) : QStringLiteral("A short synthetic note.");
        note.createdAt = note.modifiedAt = utcNowIso();
        if (!tree.addNote({}, note.id, error))
            return false;
        notes.append(note.toJson());
    }
    return manager.store()->writeReadingData(book.directory, id, annotations, notes, tree.toJson(), error);
}

bool seedBooks(LibraryManager &manager, const Options &options, QStringList *ids, QString *error)
{
    const auto first = manager.bookInfo(ids->first(), false);
    BookDocument document;
    if (!manager.store()->readDocument(first.directory, &document, error))
        return false;
    document.fingerprint.clear();
    LibraryData data = manager.data();
    const QDir root(manager.rootPath());
    for (int i = 1; i < options.books; ++i) {
        BookRecord book;
        book.id = newStableId();
        book.directory = QStringLiteral("books/book-%1").arg(i, 5, 10, QLatin1Char('0'));
        document.id = book.id;
        document.title = QStringLiteral("Book %1").arg(i, 5, 10, QLatin1Char('0'));
        document.tags = {i % 2 == 0 ? QStringLiteral("even") : QStringLiteral("odd")};
        if (!root.mkdir(book.directory)
            || !manager.store()->writeDocument(book.directory, document, error))
            return false;
        if (!first.coverPath.isEmpty()
            && !QFile::copy(first.coverPath, root.filePath(book.directory + QStringLiteral("/cover.png")))) {
            *error = QStringLiteral("cannot seed book cover");
            return false;
        }
        data.books.append(book);
        ids->append(book.id);
    }
    ShelfRecord shelf{newStableId(), QStringLiteral("Synthetic shelf"), {}, {}};
    for (int i = 0; i < ids->size(); i += 2)
        shelf.bookIds.append(ids->at(i));
    data.shelves.append(shelf);
    return manager.store()->saveShelves(data, error) && manager.store()->saveLibrary(data, error);
}

void waitMs(int milliseconds)
{
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

bool awaitCondition(const std::function<bool()> &condition, int timeoutMs)
{
    if (condition())
        return true;
    QEventLoop loop;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    check.start(2);
    loop.exec();
    return condition();
}

bool sameSearchResults(QPdfDocument *document, const QString &query,
                       const PdfSearchController &search, int timeoutMs)
{
    QPdfSearchModel native(nullptr);
    native.setDocument(document);
    native.setSearchString(query);
    if (!awaitCondition([&] { return native.status() == QPdfSearchModel::Status::Finished; }, timeoutMs)
        || native.count() != search.matchCount())
        return false;
    int row = 0;
    for (const auto &page : search.matches()) {
        for (const auto &hit : page) {
            const auto reference = native.resultAtIndex(row++);
            if (hit.page() != reference.page() || hit.location() != reference.location()
                || hit.rectangles() != reference.rectangles() || hit.contextBefore() != reference.contextBefore()
                || hit.contextAfter() != reference.contextAfter())
                return false;
        }
    }
    return row == native.count();
}

bool awaitTarget(PdfView *view, const QElapsedTimer &origin, int timeoutMs,
                 QJsonObject *result, QString *error)
{
    const int page = view->currentPage();
    qint64 raster = -1;
    qint64 paint = -1;
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    const auto complete = [&] {
        if (raster >= 0 && paint >= 0)
            loop.quit();
    };
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(view->renderer(), &PageRenderer::pageReady, &loop,
        [&](int index, const QSize &, const QImage &image, quint64) {
            if (index == page && !image.isNull() && raster < 0) {
                raster = origin.nsecsElapsed();
                complete();
            }
        });
    QObject::connect(view, &PdfView::diagnosticPagePainted, &loop, [&](int index) {
        if (index == page && paint < 0) {
            paint = origin.nsecsElapsed();
            complete();
        }
    });
    const int remaining = timeoutMs - origin.elapsed();
    if (remaining > 0) {
        deadline.start(remaining);
        view->viewport()->update();
        loop.exec();
    }
    *result = {{"target_page", page}, {"first_raster_ms", raster < 0 ? QJsonValue::Null : QJsonValue(raster / 1e6)},
        {"first_paint_ms", paint < 0 ? QJsonValue::Null : QJsonValue(paint / 1e6)}};
    if (raster < 0 || paint < 0 || raster / 1e6 > timeoutMs || paint / 1e6 > timeoutMs) {
        *error = QStringLiteral("target page raster or viewport paint exceeded deadline");
        return false;
    }
    return true;
}

void mouse(PdfView *view, QEvent::Type type, const QPointF &position)
{
    const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const auto buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent event(type, position, view->viewport()->mapToGlobal(position.toPoint()),
                      button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(view->viewport(), &event);
}

bool exerciseReader(DocumentSession *session, const Options &options, QString *error)
{
    auto *view = session->view();
    view->setLayoutMode(PageLayoutMode::ContinuousSingle);
    const int target = options.target;
    for (int i = 0; i < options.steps; ++i) {
        {
            PerformanceTimer command("interaction_command");
            switch (i % 4) {
            case 0: view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + 31); break;
            case 1: view->goToPage((target + i / 4) % view->pageCount()); break;
            case 2: view->setZoom(i % 8 == 2 ? 0.8 : 1.12); break;
            case 3: view->goToPage(target); break;
            }
        }
        waitMs(12);
    }
    if (!options.search.isEmpty()) {
        auto *workspace = session->workspace();
        auto *field = workspace->findChild<QLineEdit *>(QStringLiteral("readerSearchEdit"));
        auto *searchModel = workspace->findChild<PdfSearchController *>();
        auto *results = workspace->findChild<QListWidget *>(QStringLiteral("readerSearchResults"));
        if (!field || !searchModel || !results)
            return false;
        QElapsedTimer started;
        QElapsedTimer interval;
        QTimer sampler;
        sampler.setTimerType(Qt::PreciseTimer);
        QObject::connect(&sampler, &QTimer::timeout, [&] {
            PerformanceTrace::observe("pdf_search_event_interval_ms", interval.restart());
        });
        qint64 searchBegan = -1;
        qint64 firstHit = -1;
        const auto hitConnection = QObject::connect(searchModel, &PdfSearchController::updated, results,
            [&] {
                if (searchBegan < 0 && searchModel->state() == PdfSearchController::State::Searching)
                    searchBegan = started.nsecsElapsed();
                if (firstHit < 0 && results->count() > 0)
                    firstHit = started.nsecsElapsed();
            });
        PerformanceTimer search("pdf_search_to_results");
        workspace->openSearchPanel();
        started.start();
        interval.start();
        sampler.start(16);
        field->setText(options.search);
        const bool complete = awaitCondition([&] {
            return searchModel->state() == PdfSearchController::State::Complete
                || searchModel->state() == PdfSearchController::State::Failed;
        }, options.timeoutMs);
        sampler.stop();
        QObject::disconnect(hitConnection);
        search.finish();
        PerformanceTrace::observe("pdf_search_matches", searchModel->matchCount());
        PerformanceTrace::observe("pdf_search_pages_processed", searchModel->processedPages());
        if (firstHit >= 0)
            PerformanceTrace::current()->duration("pdf_search_to_first_result", firstHit);
        if (searchBegan >= 0 && firstHit >= searchBegan)
            PerformanceTrace::current()->duration("pdf_search_active_to_first_result", firstHit - searchBegan);
        if (!complete || searchModel->state() != PdfSearchController::State::Complete
            || searchModel->processedPages() != view->pageCount()) {
            *error = QStringLiteral("PDF search failed or exceeded deadline");
            return false;
        }
        if (options.compareNativeSearch) {
            if (!sameSearchResults(view->document()->pdf(), options.search, *searchModel, options.timeoutMs)) {
                *error = QStringLiteral("PDF search results differ from the native model");
                return false;
            }
            PerformanceTrace::count("pdf_search_native_comparisons");
        }
        workspace->toggleSearchBar();
    }
    view->setLayoutMode(PageLayoutMode::SinglePage);
    view->goToPage(target);
    view->fitPage();
    waitMs(30);
    view->setTool(PdfView::Tool::Select);
    const QPointF center(view->viewport()->rect().center());
    for (int i = 0; i < 32; ++i) {
        const QPointF point = center + QPointF(i % 4, i / 4);
        mouse(view, QEvent::MouseButtonPress, point);
        mouse(view, QEvent::MouseButtonRelease, point);
    }
    const auto previous = view->annotations()->annotations().size();
    view->setTool(PdfView::Tool::Rectangle);
    mouse(view, QEvent::MouseButtonPress, center);
    mouse(view, QEvent::MouseMove, center + QPointF(25, 28));
    mouse(view, QEvent::MouseButtonRelease, center + QPointF(25, 28));
    if (view->annotations()->annotations().size() != previous + 1) {
        *error = QStringLiteral("synthetic annotation interaction did not commit");
        return false;
    }
    view->setTool(PdfView::Tool::Select);
    const QPointF corner = center + QPointF(10, 0);
    {
        PerformanceTimer drag("interaction_annotation_drag");
        mouse(view, QEvent::MouseButtonPress, corner);
        mouse(view, QEvent::MouseMove, corner + QPointF(12, 8));
        mouse(view, QEvent::MouseButtonRelease, corner + QPointF(12, 8));
    }
    if (!session->isDirty()) {
        *error = QStringLiteral("synthetic annotation edit did not mark reading data dirty");
        return false;
    }
    const QString dataFile = QDir(session->bookDirectory()).filePath(QStringLiteral("annotations.json"));
    const QByteArray beforeSave = sha256File(dataFile);
    {
        PerformanceTimer save("explicit_annotations_save");
        if (!session->saveNow(error) || session->isDirty())
            return false;
    }
    const QByteArray afterSave = sha256File(dataFile);
    if (afterSave.isEmpty() || afterSave == beforeSave) {
        *error = QStringLiteral("formal annotation file did not change after save");
        return false;
    }
    if (options.annotations > 0) {
        session->setAutosaveSeconds(1);
        view->selectAnnotation(view->annotations()->annotations().last().id);
        auto style = view->annotations()->annotations().last().style;
        style.strokeColor = Qt::blue;
        QElapsedTimer origin;
        origin.start();
        view->applyStyleToSelected(style);
        if (!session->isDirty()) {
            *error = QStringLiteral("autosave edit did not mark data dirty");
            return false;
        }
        QEventLoop loop;
        QTimer deadline;
        deadline.setSingleShot(true);
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(session, &DocumentSession::dirtyChanged, &loop, [&](bool dirty) {
            if (!dirty)
                loop.quit();
        });
        deadline.start(options.timeoutMs);
        loop.exec();
        if (session->isDirty() || sha256File(dataFile) == afterSave) {
            *error = QStringLiteral("autosave exceeded deadline or formal file did not change");
            return false;
        }
        PerformanceTrace::current()->duration("autosave_edit_to_commit", origin.nsecsElapsed());
        PerformanceTrace::observe("autosave_configured_delay_ms", 1000);
    }
    if (options.notes > 0) {
        MarkdownPreview preview;
        preview.resize(780, 420);
        const QString directory = session->bookDirectory();
        for (const auto &markdown : {QStringLiteral("A short synthetic note."), complexNote(12)}) {
            PerformanceTrace::observe("markdown_input_bytes", markdown.toUtf8().size());
            PerformanceTimer note("markdown_preview_command");
            preview.setNoteMarkdown(markdown, directory);
            preview.document()->size();
        }
        Note note;
        note.title = QStringLiteral("Explicitly saved note");
        note.markdown = QStringLiteral("A synthetic edit.");
        PerformanceTimer save("explicit_note_save");
        if (!session->createNote(note, {}, nullptr, error))
            return false;
    }
    return true;
}

bool reader(MainWindow &window, const QStringList &ids, const Options &options,
            QJsonObject *result, QString *error)
{
    QJsonArray opens;
    QJsonArray caches;
    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("documentTabs"));
    if (!tabs)
        return false;
    result->insert("before_tabs", memory());
    for (const auto &id : ids) {
        QElapsedTimer origin;
        origin.start();
        QElapsedTimer interval;
        QTimer sampler;
        sampler.setTimerType(Qt::PreciseTimer);
        QObject::connect(&sampler, &QTimer::timeout, [&] {
            PerformanceTrace::observe("book_open_event_interval_ms", interval.restart());
        });
        interval.start();
        sampler.start(16);

        QEventLoop loop;
        QTimer deadline;
        deadline.setSingleShot(true);
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        std::optional<MainWindow::OpenOutcome> outcome;
        const auto connection = QObject::connect(&window, &MainWindow::bookOpenFinished, &loop,
            [&](const QString &completed, MainWindow::OpenOutcome status, const QString &message) {
                if (completed == id) {
                    outcome = status;
                    *error = message;
                    loop.quit();
                }
            });
        qint64 feedback = -1;
        if (!window.requestOpenBook(id))
            return false;
        QTimer::singleShot(0, &loop, [&] {
            if (tabs->currentWidget()->property("panoLoadingBookId").toString() == id)
                feedback = origin.nsecsElapsed();
        });
        if (!outcome) {
            deadline.start(options.timeoutMs);
            loop.exec();
        }
        QObject::disconnect(connection);
        if (outcome != MainWindow::OpenOutcome::Ready) {
            if (error->isEmpty())
                *error = QStringLiteral("asynchronous session open exceeded deadline");
            return false;
        }
        const double sessionMs = origin.nsecsElapsed() / 1e6;
        auto *view = tabs->currentWidget()->findChild<PdfView *>();
        if (!view || view->currentPage() != options.target)
            return false;
        QJsonObject opened;
        const bool ready = awaitTarget(view, origin, options.timeoutMs, &opened, error);
        sampler.stop();
        opened.insert("session_open_ms", sessionMs);
        opened.insert("loading_tab_event_ms", feedback < 0 ? QJsonValue() : QJsonValue(feedback / 1e6));
        opened.insert("viewport_width_px", view->viewport()->width());
        opened.insert("viewport_height_px", view->viewport()->height());
        opened.insert("dpr", view->devicePixelRatioF());
        opened.insert("zoom", view->zoom());
        opened.insert("layout", pageLayoutModeToString(view->layoutMode()));
        opens.append(opened);
        result->insert("opens", opens);
        if (!ready)
            return false;
    }
    result->insert("all_tabs_open", memory());
    const auto sessions = window.findChildren<DocumentSession *>();
    for (auto *session : sessions) {
        const auto *renderer = session->view()->renderer();
        caches.append(QJsonObject{{"bytes", renderer->cacheBytes()}, {"entries", renderer->cacheEntryCount()},
            {"capacity_bytes", renderer->cacheLimit()}, {"pending", renderer->pendingCount()},
            {"annotation_image_kib", session->annotationImageCacheKiB()},
            {"annotation_image_entries", session->annotationImageCacheEntries()},
            {"annotation_image_capacity_kib", session->annotationImageCacheLimitKiB()}});
    }
    result->insert("opened_page_caches", caches);
    result->insert("page_cache_total_bytes", [&] {
        qint64 bytes = 0;
        for (auto *session : sessions)
            bytes += session->view()->renderer()->cacheBytes();
        return bytes;
    }());
    if (ids.size() > 1) {
        for (int i = 0; i < 16; ++i) {
            const int targetTab = 1 + i % ids.size();
            auto *view = tabs->widget(targetTab)->findChild<PdfView *>();
            if (!view || targetTab == tabs->currentIndex())
                return false;
            QEventLoop loop;
            QTimer deadline;
            deadline.setSingleShot(true);
            bool painted = false;
            QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
            QObject::connect(view, &PdfView::diagnosticPagePainted, &loop, [&](int page) {
                if (page == view->currentPage()) {
                    painted = true;
                    loop.quit();
                }
            });
            PerformanceTimer visible("tab_switch_to_paint");
            {
                PerformanceTimer tab("tab_switch_command");
                tabs->setCurrentIndex(targetTab);
            }
            if (!painted) {
                deadline.start(options.timeoutMs);
                loop.exec();
            }
            visible.finish();
            if (!painted) {
                *error = QStringLiteral("tab switch exceeded deadline");
                return false;
            }
            waitMs(12);
        }
    }
    if (options.steps > 0) {
        tabs->setCurrentIndex(1);
        if (!exerciseReader(sessions.first(), options, error))
            return false;
    }
    tabs->setCurrentIndex(tabs->count() - 1);
    while (tabs->count() > 1) {
        const int before = tabs->count();
        {
            PerformanceTimer close("tab_close");
            QMetaObject::invokeMethod(&window, "closeCurrentTab", Qt::DirectConnection);
        }
        if (tabs->count() != before - 1) {
            *error = QStringLiteral("close did not remove the document tab");
            return false;
        }
        tabs->setCurrentIndex(tabs->count() - 1);
    }
    waitMs(200);
    result->insert("after_tab_close_200_ms", memory());
    return true;
}

bool library(MainWindow &window, const Options &options, QJsonObject *result, QString *error)
{
    auto *view = window.findChild<LibraryView *>();
    auto *manager = window.findChild<LibraryManager *>();
    auto *search = window.findChild<QLineEdit *>(QStringLiteral("librarySearch"));
    auto *navigation = window.findChild<QTreeWidget *>(QStringLiteral("libraryNavigation"));
    auto *list = window.findChild<QListWidget *>(QStringLiteral("libraryBooks"));
    if (!view || !manager || !search || !navigation || !list)
        return false;
    QElapsedTimer eventInterval;
    QTimer eventSampler;
    eventSampler.setTimerType(Qt::PreciseTimer);
    eventSampler.start(16);
    eventInterval.start();
    QObject::connect(&eventSampler, &QTimer::timeout, [&] {
        PerformanceTrace::observe("library_main_event_interval_ms", eventInterval.restart());
    });
    const auto waitForCovers = [&] {
        if (awaitCondition([&] { return view->visibleCoversReady(); }, options.timeoutMs))
            return true;
        *error = QStringLiteral("visible covers exceeded deadline");
        return false;
    };
    {
        PerformanceTimer timer("library_initial_visible_cover_wait");
        if (!waitForCovers())
            return false;
    }
    result->insert("library_visible_covers_ready_memory", memory());
    const QString query = QStringLiteral("Book 0002");
    int matches = 0;
    for (int row = 0; row < list->count(); ++row) {
        if (list->item(row)->text().startsWith(query))
            ++matches;
    }
    if (matches == 0)
        return false;
    for (int i = 0; i < 4; ++i) {
        {
            PerformanceTimer refresh("library_explicit_refresh");
            view->refresh();
        }
        {
            PerformanceTimer find("library_search_command");
            search->setText(query);
        }
        {
            PerformanceTimer available("library_search_available");
            if (!awaitCondition([&] {
                    if (list->count() != matches)
                        return false;
                    for (int row = 0; row < matches; ++row) {
                        if (!list->item(row)->text().startsWith(query))
                            return false;
                    }
                    return true;
                }, options.timeoutMs)) {
                *error = QStringLiteral("title search results exceeded deadline");
                return false;
            }
        }
        search->clear();
    }
    const auto shelves = navigation->findItems(QStringLiteral("Synthetic shelf"), Qt::MatchExactly | Qt::MatchRecursive);
    if (shelves.size() != 1)
        return false;
    auto *previous = navigation->currentItem();
    {
        PerformanceTimer shelf("library_shelf_switch");
        navigation->setCurrentItem(shelves.first());
    }
    if (previous)
        navigation->setCurrentItem(previous);
    QJsonObject operations;
    {
        PerformanceTimer full("library_view_switch_to_covers");
        PerformanceTimer layout("library_view_switch");
        PerformanceTrace operation;
        view->runCommand(view->coverView() ? LibraryView::Command::List : LibraryView::Command::Covers);
        layout.finish();
        if (!waitForCovers())
            return false;
        operations.insert(QStringLiteral("view_switch"), operation.result());
    }
    const auto item = manager->books(false, false).first();
    BookMetadata metadata = item;
    metadata.remark = QStringLiteral("One edited book");
    {
        PerformanceTimer edit("library_metadata_change");
        PerformanceTrace operation;
        if (!manager->updateMetadata(item.id, metadata, item.fingerprint, error))
            return false;
        operations.insert(QStringLiteral("metadata_change"), operation.result());
    }
    {
        PerformanceTimer imported("library_batch_import_with_refresh");
        QStringList ids;
        if (!manager->importBooks({options.pdf, options.pdf}, ImportMode::Reference, true, &ids, nullptr, error) || ids.size() != 2)
            return false;
    }
    {
        PerformanceTimer timer("library_scroll_to_covers");
        list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum());
        list->verticalScrollBar()->setValue(0);
        list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum());
        if (!waitForCovers())
            return false;
    }
    auto *settings = window.findChild<SettingsManager *>();
    if (settings) {
        const QString theme = settings->settings().themeKey;
        {
            PerformanceTrace operation;
            settings->setThemeKey(theme == QStringLiteral("warm")
                ? QStringLiteral("modern-light") : QStringLiteral("warm"));
            QCoreApplication::processEvents();
            operations.insert(QStringLiteral("theme_change"), operation.result());
        }
        settings->setThemeKey(theme);
    }
    {
        PerformanceTrace operation;
        view->selectBook(item.id);
        auto *detail = view->findChild<QLabel *>(QStringLiteral("libraryDetailCover"));
        QTemporaryDir replacement;
        const QString path = replacement.filePath(QStringLiteral("replacement.png"));
        QImage image(40, 50, QImage::Format_RGB32);
        const QColor color(QStringLiteral("#174fa3"));
        image.fill(color);
        if (!detail || !replacement.isValid() || !image.save(path)
            || !manager->changeCover(item.id, path, error))
            return false;
        if (!awaitCondition([&] {
                const auto loaded = detail->pixmap().toImage();
                return !loaded.isNull() && loaded.pixelColor(loaded.rect().center()) == color;
            }, options.timeoutMs)) {
            *error = QStringLiteral("replacement detail cover exceeded deadline");
            return false;
        }
        const QString selected = list->currentItem()
            ? list->currentItem()->data(Qt::UserRole + 1).toString() : QString();
        view->runCommand(view->coverView() ? LibraryView::Command::List : LibraryView::Command::Covers);
        if (!list->currentItem() || selected != item.id
            || list->currentItem()->data(Qt::UserRole + 1).toString() != selected) {
            *error = QStringLiteral("view switch did not retain the selected book");
            return false;
        }
        operations.insert(QStringLiteral("cover_replace_and_selection"), operation.result());
    }
    {
        PerformanceTrace operation;
        QTemporaryDir alternate;
        LibraryStore alternateStore;
        LibraryData sameIdentity;
        const auto *record = manager->data().book(item.id);
        BookDocument document;
        if (!alternate.isValid() || !record
            || !manager->store()->readDocument(record->directory, &document, error)
            || !alternateStore.create(alternate.path(), &sameIdentity, error))
            return false;
        const QString directory = record->directory;
        document.fingerprint.clear();
        sameIdentity.id = manager->libraryId();
        sameIdentity.books.append(*record);
        const QDir root(alternate.path());
        QImage image(40, 50, QImage::Format_RGB32);
        const QColor color(QStringLiteral("#cd4418"));
        image.fill(color);
        if (!root.mkpath(directory)
            || !alternateStore.writeDocument(directory, document, error)
            || !image.save(root.filePath(directory + QStringLiteral("/cover.png")))
            || !alternateStore.saveLibrary(sameIdentity, error))
            return false;
        alternateStore.close();
        if (!window.openLibraryPath(alternate.path(), false) || manager->libraryId() != sameIdentity.id)
            return false;
        view->selectBook(item.id);
        auto *detail = view->findChild<QLabel *>(QStringLiteral("libraryDetailCover"));
        if (!detail || !awaitCondition([&] {
                const auto displayed = detail->pixmap().toImage();
                return !displayed.isNull() && displayed.pixelColor(displayed.rect().center()) == color;
            }, options.timeoutMs)) {
            *error = QStringLiteral("same-ID library cover exceeded deadline");
            return false;
        }
        operations.insert(QStringLiteral("same_id_library_switch"), operation.result());
        manager->closeLibrary();
    }
    result->insert(QStringLiteral("library_operations"), operations);
    result->insert("library_after_operations_memory", memory());
    return true;
}

bool exchange(LibraryManager &manager, const QDir &directory, const QString &id,
              const Options &options, QJsonObject *result, QString *error)
{
    ExchangeSnapshot snapshot;
    {
        PerformanceTimer prepare("exchange_snapshot_prepare");
        snapshot = {manager.rootPath(), manager.libraryId(),
            sha256File(QDir(manager.rootPath()).filePath(QStringLiteral("library.json"))),
            manager.books(true, false), {}};
    }
    QElapsedTimer started;
    started.start();
    const ArchiveControl control{[&] { return started.elapsed() >= options.timeoutMs; }, {}, {}};
    manager.store()->setSnapshotReadOnly(true);
    QJsonObject archives;
    for (const auto mode : {ExchangeMode::Full, ExchangeMode::Light}) {
        const bool full = mode == ExchangeMode::Full;
        const QString tag = full ? QStringLiteral("full") : QStringLiteral("light");
        const QString single = directory.filePath(tag + QStringLiteral(".panobook"));
        const QString backup = directory.filePath(tag + QStringLiteral(".panolib"));
        const QString restored = directory.filePath(tag + QStringLiteral("-restored"));
        QStringList warnings;
        QElapsedTimer operation;
        operation.start();
        if (!DataExchange::exportBook(snapshot, id, mode, single, false, false, &warnings, control, error))
            return false;
        const double singleMs = operation.nsecsElapsed() / 1e6;
        BookPackage package;
        const QString target = directory.filePath(tag + QStringLiteral("-imported"));
        LibraryManager imported;
        if (!imported.createLibrary(target, error))
            return false;
        operation.restart();
        if (!DataExchange::prepareBook(single, target, &package, control, error)
            || !imported.publishBookPackage(package, nullptr, error))
            return false;
        const double importMs = operation.nsecsElapsed() / 1e6;
        operation.restart();
        if (!DataExchange::backupLibrary(snapshot, mode, backup, false, &warnings, control, error))
            return false;
        const double backupMs = operation.nsecsElapsed() / 1e6;
        operation.restart();
        if (!DataExchange::restoreLibrary(backup, restored, true, false, &warnings, control, error))
            return false;
        const double restoreMs = operation.nsecsElapsed() / 1e6;
        LibraryManager restoredManager;
        if (!restoredManager.openLibrary(restored, error)
            || restoredManager.data().books.size() != snapshot.books.size())
            return false;
        const qint64 backupBytes = QFileInfo(backup).size();
        archives.insert(tag, QJsonObject{{"book_export_ms", singleMs}, {"book_import_ms", importMs},
            {"book_bytes", QFileInfo(single).size()}, {"library_backup_ms", backupMs}, {"library_restore_ms", restoreMs},
            {"library_bytes", backupBytes}, {"archive_output_mib_per_second", backupMs > 0 ? QJsonValue(backupBytes / (backupMs * 1048.576)) : QJsonValue(QJsonValue::Null)}});
        result->insert("archives", archives);
    }
    QElapsedTimer cancelled;
    const QString unpublished = directory.filePath(QStringLiteral("cancelled.panobook"));
    const ArchiveControl cancelAfterProgress{
        [&] { return cancelled.isValid(); },
        [&](const QString &, qint64 completed, qint64) {
            if (completed > 0 && !cancelled.isValid())
                cancelled.start();
        }, {}};
    QStringList warnings;
    QString cancellationMessage;
    PerformanceTrace cancellationTrace;
    const bool published = DataExchange::exportBook(snapshot, id, ExchangeMode::Full, unpublished, false,
                                                    false, &warnings, cancelAfterProgress, &cancellationMessage);
    if (published || !cancelled.isValid() || QFileInfo::exists(unpublished)) {
        *error = QStringLiteral("cooperative cancellation failed to suppress archive publication");
        return false;
    }
    result->insert("cancel_to_return_ms", cancelled.nsecsElapsed() / 1e6);
    return true;
}

QJsonObject run(const Options &options, const QDir &directory, int pages, const QSizeF &pageSize)
{
    const QString configuration = directory.filePath(QStringLiteral("config"));
    qputenv("PANO_CONFIG_DIR", configuration.toUtf8());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configuration);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, configuration);
    QPixmapCache::clear();
    const QString root = directory.filePath(QStringLiteral("library"));
    QJsonObject result{{"status", "failed"}};
    QString error;
    QStringList ids;
    LibraryManager manager;
    if (!manager.createLibrary(root, &error)) {
        result.insert("error", error);
        return result;
    }
    QElapsedTimer importTimer;
    importTimer.start();
    const bool imported = manager.importBooks({options.pdf}, ImportMode::Reference, true, &ids, nullptr, &error);
    const double importMs = importTimer.nsecsElapsed() / 1e6;
    if (!imported || ids.size() != 1 || !seedReading(manager, ids.first(), pages, pageSize, options, &error)) {
        result.insert("error", error);
        return result;
    }
    result.insert("import_reference_ms", importMs);
    if (options.scenario == QLatin1String("exchange")) {
        if (!manager.importBooks({options.pdf}, ImportMode::Copy, true, nullptr, nullptr, &error)) {
            result.insert("error", error);
            return result;
        }
        PerformanceTrace trace;
        const bool success = exchange(manager, directory, ids.first(), options, &result, &error);
        result.insert("status", success ? "ok" : "failed");
        result.insert("metrics", trace.result());
        if (!success)
            result.insert("error", error);
        return result;
    }
    if (options.scenario == QLatin1String("library") || options.books > 1) {
        if (!seedBooks(manager, options, &ids, &error)) {
            result.insert("error", error);
            return result;
        }
        manager.closeLibrary();
        if (!manager.openLibrary(root, &error)) {
            result.insert("error", error);
            return result;
        }
    }
    if (options.scenario == QLatin1String("reader")) {
        ReadingState state;
        state.pageIndex = options.target;
        state.layoutMode = QStringLiteral("single");
        for (const auto &id : ids) {
            if (!manager.updateReadingState(id, state, &error)) {
                result.insert("error", error);
                return result;
            }
        }
    }
    manager.closeLibrary();
    PerformanceTrace trace;
    PerformanceTimer windowConstruction("window_construct");
    MainWindow window;
    windowConstruction.finish();
    window.resize(1280, 900);
    PerformanceTimer showWindow("window_show_command");
    window.show();
    showWindow.finish();
    QElapsedTimer libraryTimer;
    libraryTimer.start();
    if (!window.openLibraryPath(root, false)) {
        result.insert("error", "cannot open the temporary library");
        return result;
    }
    result.insert("library_open_ms", libraryTimer.nsecsElapsed() / 1e6);
    const bool success = options.scenario == QLatin1String("reader")
        ? reader(window, ids, options, &result, &error)
        : library(window, options, &result, &error);
    window.close();
    result.insert("status", success ? "ok" : error.contains(QStringLiteral("exceeded deadline")) ? "timeout" : "failed");
    result.insert("metrics", trace.result());
    if (!success)
        result.insert("error", error.isEmpty() ? QStringLiteral("scenario prerequisites failed") : error);
    return result;
}

} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setApplicationVersion(pano::Version::applicationVersion());
    app.setOrganizationName(QStringLiteral("PANO Diagnostics"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Run isolated, offscreen PANO performance diagnostics."));
    parser.addHelpOption();
    parser.addPositionalArgument("pdf", "Read-only source file.");
    parser.addOptions({{{"s", "scenario"}, "reader, library or exchange.", "name", "reader"},
        {{"o", "output"}, "New JSON result file. Use stdout if absent.", "file"},
        {"books", "Mapped books or document tabs.", "n", "1"},
        {"annotations", "Synthetic rectangle annotations.", "n", "0"},
        {"notes", "Synthetic notes, including one rich note and a PNG.", "n", "0"},
        {"steps", "Interaction commands at 12 ms intervals. 0 skips interaction.", "n", "40"},
        {"search", "Optional reader search query after navigation.", "text"},
        {"compare-native-search", "Compare completed search geometry and context to Qt's default schedule."},
        {"target", "Restored target page, zero-based.", "n", "0"},
        {"runs", "Independent temporary library repetitions.", "n", "3"},
        {"timeout-ms", "Target page deadline and cooperative exchange deadline.", "ms", "10000"},
        {"dense", "Place all synthetic rectangles on the target page."},
        {"keep-temp", "Retain the private workspace and print its path to stderr."},
        {"large-input", "Allow source PDF exceeding 256 MiB."}});
    parser.process(app);
    Options options;
    bool valid = true;
    const auto number = [&](const char *name, int low, int high) {
        bool ok = false;
        const int n = parser.value(name).toInt(&ok);
        valid = valid && ok && n >= low && n <= high;
        return n;
    };
    options.scenario = parser.value("scenario");
    options.search = parser.value("search").trimmed();
    options.compareNativeSearch = parser.isSet("compare-native-search");
    options.books = number("books", 1, options.scenario == QLatin1String("reader") ? 20 : 5000);
    options.annotations = number("annotations", 0, 10000);
    options.notes = number("notes", 0, 300);
    options.steps = number("steps", 0, 240);
    options.target = number("target", 0, 10000);
    options.runs = number("runs", 1, 10);
    options.timeoutMs = number("timeout-ms", 1, 120000);
    options.output = parser.value("output");
    options.dense = parser.isSet("dense");
    options.keep = parser.isSet("keep-temp");
    const QFileInfo source(parser.positionalArguments().value(0));
    options.pdf = source.canonicalFilePath();
    const QFileInfo output(options.output);
    if (!valid || parser.positionalArguments().size() != 1 || !source.isFile() || !source.isReadable()
        || (!parser.isSet("large-input") && source.size() > 256LL * 1024 * 1024)
        || (!options.output.isEmpty() && (output.exists() || output.isSymLink()
            || !QFileInfo(output.absolutePath()).isDir()))
        || (options.scenario != QLatin1String("reader") && options.scenario != QLatin1String("library")
            && options.scenario != QLatin1String("exchange")))
        parser.showHelp(2);
    QTemporaryDir sandbox(QDir::temp().filePath(QStringLiteral("pano-open-timing-XXXXXX")));
    if (!sandbox.isValid())
        return 3;
    if (options.keep) {
        sandbox.setAutoRemove(false);
        qInfo() << "workspace:" << sandbox.path();
    }
    const QStorageInfo storage(sandbox.path());
    const auto needed = (source.size() * (options.scenario == QLatin1String("exchange") ? 12 : 1)
                          + qint64(options.books) * 512 * 1024 + 64 * 1024 * 1024)
        * (options.keep ? options.runs : 1);
    if (!storage.isValid() || !storage.isReady() || storage.bytesAvailable() < needed) {
        qWarning("insufficient or unconfirmed temporary workspace capacity");
        return 3;
    }
    QPdfDocument pdf;
    if (pdf.load(options.pdf) != QPdfDocument::Error::None || options.target >= pdf.pageCount()) {
        qWarning("PDF or target page is invalid");
        return 3;
    }
    const int pages = pdf.pageCount();
    const QSizeF pageSize = pdf.pagePointSize(options.target);
    pdf.close();
    QJsonArray results;
    int successes = 0;
    const QDir root(sandbox.path());
    for (int i = 0; i < options.runs; ++i) {
        QTemporaryDir trial(root.filePath(QStringLiteral("iteration-XXXXXX")));
        trial.setAutoRemove(!options.keep);
        if (!trial.isValid())
            return 3;
        auto entry = run(options, QDir(trial.path()), pages, pageSize);
        entry.insert("iteration", i + 1);
        successes += entry.value("status") == QLatin1String("ok");
        results.append(entry);
    }
    const QJsonObject report{{"format", "pano-performance-result"}, {"schema_version", 1},
        {"environment", environment(root)}, {"scenario", options.scenario},
        {"status", successes == options.runs ? "ok" : successes == 0 ? "failed" : "partial"},
        {"successful_runs", successes},
        {"input", QJsonObject{{"pdf_size_bytes", source.size()}, {"pdf_pages", pages},
            {"source_label", qEnvironmentVariable("PANO_PERF_INPUT", "unspecified")},
            {"books", options.scenario == QLatin1String("exchange") ? 2 : options.books},
            {"annotations", options.annotations}, {"notes", options.notes}, {"dense", options.dense},
            {"interaction_steps", options.steps}, {"interaction_interval_ms", 12},
            {"window_width_px", 1280}, {"window_height_px", 900}, {"target_page", options.target},
            {"search_query_set", !options.search.isEmpty()},
            {"note_formulas_and_images_each", options.notes > 0 ? 12 : 0},
            {"image_input_width_px", options.notes > 0 ? QJsonValue(2600) : QJsonValue(QJsonValue::Null)},
            {"image_input_height_px", options.notes > 0 ? QJsonValue(1600) : QJsonValue(QJsonValue::Null)},
            {"timeout_ms", options.timeoutMs}, {"cache_condition", "fresh sandbox and renderer, OS cache uncontrolled"}}},
        {"runs", results}};
    const auto json = QJsonDocument(report).toJson();
    QFile file;
    if (options.output.isEmpty()) {
        if (!file.open(stdout, QIODevice::WriteOnly))
            return 4;
    } else {
        file.setFileName(options.output);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return 4;
    }
    if (file.write(json) != json.size() || !file.flush())
        return 4;
    return successes == options.runs ? 0 : 5;
}
