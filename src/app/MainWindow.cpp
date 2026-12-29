#include "app/MainWindow.h"

#include "common/Version.h"

#include <QScreen>
#include <QWindow>

#include "common/PerformanceTrace.h"
#include "app/NoteEditDialog.h"
#include "app/IconManager.h"
#include "note/MarkdownPreview.h"

#include <QAction>
#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QSettings>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSysInfo>
#include <QFileInfo>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTimer>
#include <SARibbonBar.h>
#include <SARibbonStackedWidget.h>
#include <SARibbonUtil.h>
#include <QPlainTextEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>

#include "app/LibraryView.h"
#include "app/ReaderWorkspace.h"
#include "document/DocumentSession.h"
#include "library/LibraryManager.h"
#include "pdf/PageRenderer.h"
#include "reader/PdfView.h"
#include "settings/SettingsDialog.h"
#include "settings/SettingsManager.h"
#include "settings/ThemeManager.h"
#include "storage/LibraryStore.h"

static SARibbonMainWindowStyles initializeRibbon()
{
    static const bool initialized = [] {
        Q_INIT_RESOURCE(SARibbonResource);
        SA::setEnableSystemDarkModeAutoSwitch(false);
        return true;
    }();
    Q_UNUSED(initialized);
    return SARibbonMainWindowStyleFlag::UseNativeFrame
        | SARibbonMainWindowStyleFlag::UseRibbonMenuBar;
}

namespace pano {

namespace {

constexpr auto projectHomepage = "https://github.com/FeiyueDong/pano-reader";

QString libraryDisplayName(const QString &path)
{
    if (path.isEmpty())
        return QStringLiteral("书库");
    return QFileInfo(path).fileName();
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : SARibbonMainWindow(parent, initializeRibbon())
{
    m_manager = new LibraryManager(this);
    m_settings = new SettingsManager(this);
    m_themes = new ThemeManager(this);
    m_settings->load();
    applyBaseAppearance();
    m_openDispatch = new QTimer(this);
    m_openDispatch->setSingleShot(true);
    connect(m_openDispatch, &QTimer::timeout, this, &MainWindow::advanceOpenQueue);
    connect(this, &MainWindow::bookOpenFinished, this, [this](const QString &id, OpenOutcome outcome, const QString &) {
        for (auto it = m_openBatches.begin(); it != m_openBatches.end();) {
            if (!it->pending.remove(id)) {
                ++it;
                continue;
            }
            it->succeeded += outcome == OpenOutcome::Ready;
            it->failed += outcome == OpenOutcome::Failed;
            it->cancelled += outcome == OpenOutcome::Cancelled;
            if (it->pending.isEmpty()) {
                setStatus(tr("阅读所选书籍 · 成功 %1 · 失败 %2 · 取消 %3")
                              .arg(it->succeeded).arg(it->failed).arg(it->cancelled));
                it = m_openBatches.erase(it);
            } else {
                ++it;
            }
        }
    });

    buildUi();
    buildActions();
    buildRibbon();
    buildStatusBar();
    applyRibbonAppearance();
    const auto applySettings = [this](SettingsManager::Changes changes) {
        const auto &settings = m_settings->settings();
        if (changes.testFlag(SettingsManager::Behavior))
            qApp->setProperty("panoDefaultEditorMode", settings.defaultEditorMode);
        if (changes.testFlag(SettingsManager::NoteFonts)) {
            qApp->setProperty("panoEditorFontPt", settings.editorFontSize);
            qApp->setProperty("panoReadFontPt", settings.readFontSize);
        }
        if (changes.testFlag(SettingsManager::Appearance))
            applyThemeFromSettings();
        if (changes & (SettingsManager::Appearance | SettingsManager::NoteFonts)) {
            for (QWidget *widget : qApp->allWidgets()) {
                if (auto *dialog = qobject_cast<NoteEditDialog *>(widget))
                    dialog->applyFontRoles();
                else if (auto *preview = qobject_cast<MarkdownPreview *>(widget)) {
                    QFont font = preview->font();
                    font.setPointSize(settings.readFontSize);
                    preview->setFont(font);
                }
            }
        }
        const auto sessionChanges = SettingsManager::Autosave | SettingsManager::ReadingInteraction
            | SettingsManager::ToolSettings;
        if (changes & sessionChanges) {
            for (DocumentSession *session : std::as_const(m_sessions)) {
                if (changes.testFlag(SettingsManager::Autosave))
                    session->setAutosaveSeconds(settings.autosaveSeconds);
                if (changes.testFlag(SettingsManager::ReadingInteraction))
                    session->view()->setWheelTurnsPage(settings.wheelTurnsPage);
                if (changes.testFlag(SettingsManager::ToolSettings))
                    session->workspace()->reloadToolPreset();
            }
            if (changes.testFlag(SettingsManager::ToolSettings))
                updateActions();
        }
    };
    applySettings(SettingsManager::NoteFonts | SettingsManager::Behavior);
    connect(m_libraryView, &LibraryView::commandStateChanged, this, &MainWindow::updateActions);

    connect(m_manager, &LibraryManager::libraryChanged, this, &MainWindow::updateLibraryTab);
    connect(m_manager, &LibraryManager::libraryChanged, this, &MainWindow::updateWindowTitle);
    connect(m_manager, &LibraryManager::errorOccurred, this, &MainWindow::setStatus);
    connect(m_settings, &SettingsManager::settingsChanged, this, applySettings);

    setAcceptDrops(true);
    qApp->installEventFilter(this);
    setWindowTitle(QStringLiteral("PANO"));
    resize(1440, 900);
    {
        QSettings settings;
        const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
        if (!geometry.isEmpty())
            restoreGeometry(geometry);
        const QByteArray state = settings.value(QStringLiteral("window/state")).toByteArray();
        if (!state.isEmpty())
            restoreState(state);
    }
    m_tabs->setCurrentIndex(0);
    updateLibraryTab();
    updateActions();
}

MainWindow::~MainWindow()
{
    qApp->removeEventFilter(this);
    stopOpenWorker();
    const QSignalBlocker blocker(m_tabs);
    bindWorkspace(nullptr);
    while (!m_sessions.isEmpty())
        detachSession(m_sessions.first());
}

void MainWindow::buildUi()
{
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("documentTabs"));
    m_tabs->setDocumentMode(true);
    m_tabs->setMovable(false);
    m_tabs->setTabsClosable(true);
    m_tabs->setElideMode(Qt::ElideRight);
    setCentralWidget(m_tabs);

    m_libraryPage = new QStackedWidget(m_tabs);
    m_welcome = buildWelcomePage();
    m_libraryView = new LibraryView(m_manager, m_settings, m_libraryPage);
    m_libraryPage->addWidget(m_welcome);
    m_libraryPage->addWidget(m_libraryView);
    m_tabs->addTab(m_libraryPage, tr("书库"));
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);

    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::onTabCloseRequested);
    connect(m_libraryView, &LibraryView::bookOpenRequested, this, &MainWindow::openBookFromLibrary);
    connect(m_libraryView, &LibraryView::booksOpenRequested, this, &MainWindow::requestOpenBooks);
    connect(m_libraryView, &LibraryView::statusMessage, this, [this](const QString &message) {
        if (!currentWorkspace())
            setStatus(message);
    });
    connect(m_libraryView, &LibraryView::refreshBookAssetsRequested, this, [this](const QStringList &ids) {
        for (DocumentSession *session : std::as_const(m_sessions)) {
            if (ids.contains(session->bookId()))
                session->invalidateAnnotationImage();
        }
        setStatus(tr("所选书籍的阅读标签已刷新图片资源。"));
    });
    connect(m_libraryView, &LibraryView::restoredLibraryOpenRequested, this, [this](const QString &path) {
        if (!openLibraryPath(path, false))
            setStatus(tr("恢复书库已保留在 %1。").arg(path));
    });
    m_libraryView->setSnapshotHandler([this](const QStringList &ids,
                                             QHash<QString, QSet<QString>> *drafts, QString *error) {
        for (DocumentSession *session : std::as_const(m_sessions)) {
            if (!ids.isEmpty() && !ids.contains(session->bookId()))
                continue;
            if (!session->saveNow(error))
                return false;
            const QSet<QString> assets = session->workspace()->draftAssets();
            if (!assets.isEmpty())
                drafts->insert(session->bookId(), assets);
        }
        return true;
    });
    m_libraryView->setBeforeBookChangeHandler([this](const QString &bookId) {
        return closeSessionForBook(bookId);
    });
}

QWidget *MainWindow::buildWelcomePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setAlignment(Qt::AlignCenter);
    auto *icon = new QLabel(page);
    icon->setPixmap(QIcon(QStringLiteral(":/branding/pano-icon.svg"))
                        .pixmap(QSize(72, 72), devicePixelRatioF()));
    layout->addWidget(icon, 0, Qt::AlignHCenter);

    auto *title = new QLabel(tr("PANO"), page);
    QFont titleFont = title->font();
    titleFont.setPointSizeF(28);
    titleFont.setBold(true);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);

    auto *subtitle = new QLabel(tr("本地优先的 PDF 阅读与标注工作台"), page);
    subtitle->setAlignment(Qt::AlignCenter);
    layout->addWidget(subtitle);

    layout->addSpacing(24);
    auto *newButton = new QPushButton(tr("新建书库…"), page);
    newButton->setMinimumWidth(220);
    connect(newButton, &QPushButton::clicked, this, &MainWindow::newLibrary);
    layout->addWidget(newButton, 0, Qt::AlignCenter);

    auto *openButton = new QPushButton(tr("打开已有书库…"), page);
    openButton->setMinimumWidth(220);
    connect(openButton, &QPushButton::clicked, this, &MainWindow::openLibrary);
    layout->addWidget(openButton, 0, Qt::AlignCenter);

    auto *entries = buildLibraryEntries(page);
    entries->setMinimumWidth(400);
    entries->setMaximumWidth(760);
    entries->setMaximumHeight(250);
    layout->addWidget(entries, 0, Qt::AlignHCenter);
    m_workspaceDiagnostic = new QLabel(page);
    m_workspaceDiagnostic->setTextFormat(Qt::PlainText);
    m_workspaceDiagnostic->setWordWrap(true);
    m_workspaceDiagnostic->hide();
    layout->addWidget(m_workspaceDiagnostic);

    layout->addSpacing(16);
    auto *hint = new QLabel(tr("书库数据保存在你选择的目录中；PANO 不依赖账号或网络。"), page);
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint);
    return page;
}

void MainWindow::buildActions()
{
    m_newLibraryAction = new QAction(tr("新建书库…"), this);
    connect(m_newLibraryAction, &QAction::triggered, this, &MainWindow::newLibrary);
    m_openLibraryAction = new QAction(tr("打开书库…"), this);
    m_openLibraryMenu = new QMenu(this);
    m_openLibraryMenu->setToolTipsVisible(true);
    m_openLibraryAction->setMenu(m_openLibraryMenu);
    connect(m_openLibraryMenu, &QMenu::aboutToShow, this, &MainWindow::populateLibraryMenu);
    connect(m_openLibraryAction, &QAction::triggered, this, &MainWindow::openLibrary);

    m_importAction = new QAction(tr("导入 PDF…"), this);
    m_importAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+O")));
    connect(m_importAction, &QAction::triggered, this, &MainWindow::importIntoLibrary);

    m_saveAction = new QAction(tr("保存标注"), this);
    m_saveAction->setShortcut(QKeySequence::Save);
    connect(m_saveAction, &QAction::triggered, this, &MainWindow::saveCurrent);

    m_closeTabAction = new QAction(tr("关闭当前标签"), this);
    m_closeTabAction->setShortcut(QKeySequence::Close);
    connect(m_closeTabAction, &QAction::triggered, this, &MainWindow::closeCurrentTab);

    m_quitAction = new QAction(tr("退出"), this);
    m_quitAction->setShortcut(QKeySequence::Quit);
    connect(m_quitAction, &QAction::triggered, this, &QWidget::close);

    m_undoAction = new QAction(tr("撤销"), this);
    m_undoAction->setShortcut(QKeySequence::Undo);
    m_undoAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_undoAction, &QAction::triggered, this, [this]() {
        DocumentSession *session = currentSession();
        if (!session)
            return;
        QString error;
        if (!session->undoReadingEdit(&error) && !error.isEmpty())
            setStatus(error);
    });

    m_redoAction = new QAction(tr("重做"), this);
    m_redoAction->setShortcut(QKeySequence::Redo);
    m_redoAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_redoAction, &QAction::triggered, this, [this]() {
        DocumentSession *session = currentSession();
        if (!session)
            return;
        QString error;
        if (!session->redoReadingEdit(&error) && !error.isEmpty())
            setStatus(error);
    });

    m_deleteAction = new QAction(tr("删除标注"), this);
    m_deleteAction->setShortcut(QKeySequence::Delete);
    m_deleteAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_deleteAction, &QAction::triggered, this, [this]() {
        if (currentSession())
            currentSession()->view()->deleteSelected();
    });

    m_editNoteAction = new QAction(tr("编辑笔记"), this);
    m_editNoteAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+E")));
    m_editNoteAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_editNoteAction, &QAction::triggered, this, [this]() {
        if (currentWorkspace())
            currentWorkspace()->beginNoteEdit();
    });

    m_zoomInAction = new QAction(tr("放大"), this);
    m_zoomInAction->setShortcut(QKeySequence::ZoomIn);
    connect(m_zoomInAction, &QAction::triggered, this, &MainWindow::zoomIn);
    m_zoomOutAction = new QAction(tr("缩小"), this);
    m_zoomOutAction->setShortcut(QKeySequence::ZoomOut);
    connect(m_zoomOutAction, &QAction::triggered, this, &MainWindow::zoomOut);
    m_fitWidthAction = new QAction(tr("适合宽度"), this);
    m_fitWidthAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    connect(m_fitWidthAction, &QAction::triggered, this, &MainWindow::fitWidth);
    m_fitPageAction = new QAction(tr("适合页面"), this);
    m_fitPageAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    connect(m_fitPageAction, &QAction::triggered, this, &MainWindow::fitPage);
    m_rotateAction = new QAction(tr("顺时针旋转"), this);
    m_rotateAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    connect(m_rotateAction, &QAction::triggered, this, &MainWindow::rotateClockwise);

    m_settingsAction = new QAction(tr("首选项…"), this);
    m_settingsAction->setShortcut(QKeySequence::Preferences);
    connect(m_settingsAction, &QAction::triggered, this, &MainWindow::showPreferences);

    m_shortcutsAction = new QAction(tr("快捷键"), this);
    connect(m_shortcutsAction, &QAction::triggered, this, &MainWindow::showShortcuts);
    m_aboutAction = new QAction(tr("关于 PANO"), this);
    connect(m_aboutAction, &QAction::triggered, this, &MainWindow::showAbout);
    m_diagnosticsAction = new QAction(tr("诊断信息"), this);
    connect(m_diagnosticsAction, &QAction::triggered, this, &MainWindow::showDiagnostics);
    m_fullscreenAction = new QAction(tr("全屏"), this);
    m_fullscreenAction->setCheckable(true);
    m_fullscreenAction->setToolTip(tr("全屏 (F11)"));
    connect(m_fullscreenAction, &QAction::triggered, this, &MainWindow::toggleFullscreen);

    // F11 must keep working after the menu bar is hidden in fullscreen. A
    // window-level QShortcut is independent of QAction/menu visibility.
    auto *fullscreenShortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    fullscreenShortcut->setContext(Qt::WindowShortcut);
    connect(fullscreenShortcut, &QShortcut::activated, this, &MainWindow::toggleFullscreen);

    m_toolGroup = new QActionGroup(this);
    m_toolGroup->setExclusive(true);
    const struct {
        PdfView::Tool tool;
        const char *text;
        const char *shortcut;
    } tools[] = {
        {PdfView::Tool::Select, "选择", "V"},
        {PdfView::Tool::Hand, "抓手", "G"},
        {PdfView::Tool::RegionSelect, "框选", "B"},
        {PdfView::Tool::TextSelect, "选择文字", "T"},
        {PdfView::Tool::Highlight, "文本高亮", "H"},
        {PdfView::Tool::RegionHighlight, "区域高亮", ""},
        {PdfView::Tool::Underline, "下划线", "U"},
        {PdfView::Tool::StrikeOut, "删除线", "S"},
        {PdfView::Tool::Squiggly, "波浪线", ""},
        {PdfView::Tool::Line, "直线", "L"},
        {PdfView::Tool::ArrowSingle, "单向箭头", ""},
        {PdfView::Tool::ArrowDouble, "双向箭头", ""},
        {PdfView::Tool::Polyline, "折线", ""},
        {PdfView::Tool::Polygon, "多边形", ""},
        {PdfView::Tool::Rectangle, "矩形", "R"},
        {PdfView::Tool::Ellipse, "椭圆", "O"},
        {PdfView::Tool::Pencil, "铅笔", "P"},
        {PdfView::Tool::Highlighter, "荧光笔", "M"},
        {PdfView::Tool::Eraser, "橡皮", "E"},
        {PdfView::Tool::Note, "便签", "N"},
        {PdfView::Tool::TextBox, "文本框", ""},
        {PdfView::Tool::Image, "图片", ""},
        {PdfView::Tool::Link, "链接", ""},
    };
    for (const auto &entry : tools) {
        auto *action = new QAction(QString::fromUtf8(entry.text), this);
        action->setCheckable(true);
        action->setData(static_cast<int>(entry.tool));
        action->setShortcut(QKeySequence(QString::fromLatin1(entry.shortcut)));
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setToolTip(QStringLiteral("%1 (%2)").arg(QString::fromUtf8(entry.text),
                                                          QString::fromLatin1(entry.shortcut)));
        m_toolGroup->addAction(action);
        m_toolActions.append(action);
        connect(action, &QAction::triggered, this, &MainWindow::setToolFromAction);
    }
    m_toolActions.first()->setChecked(true);
    for (QAction *action : {m_importAction, m_saveAction, m_closeTabAction, m_quitAction,
                            m_zoomInAction, m_zoomOutAction, m_fitWidthAction, m_fitPageAction,
                            m_rotateAction, m_settingsAction}) {
        addAction(action);
    }
}

void MainWindow::applyThemeFromSettings()
{
    PerformanceTimer appearance("application_appearance");
    PerformanceTrace::count("application_appearance_updates");
    struct Anchor {
        DocumentSession *session;
        int page;
        QPointF point;
    };
    QVector<Anchor> anchors;
    anchors.reserve(m_sessions.size());
    for (DocumentSession *session : std::as_const(m_sessions)) {
        if (!session->view()->hasDocument())
            continue;
        int page = 0;
        const QPointF point = session->view()->viewportAnchor(&page);
        anchors.append({session, page, point});
    }

    applyBaseAppearance();
    applyRibbonAppearance();
    const QList<QWidget *> widgets = qApp->allWidgets();
    const QSize iconSize(m_settings->settings().iconSize, m_settings->settings().iconSize);
    for (QWidget *widget : widgets) {
        if (auto *toolbar = qobject_cast<QToolBar *>(widget))
            toolbar->setIconSize(iconSize);
    }

    for (const Anchor &anchor : std::as_const(anchors)) {
        if (anchor.session->view()->hasDocument())
            anchor.session->view()->restoreViewportAnchor(anchor.page, anchor.point);
    }
}

void MainWindow::applyBaseAppearance()
{
    const auto &settings = m_settings->settings();
    ThemeId id = ThemeId::ModernLight;
    ThemeManager::fromKey(settings.themeKey, &id);
    qApp->setProperty("panoIconSize", settings.iconSize);
    m_themes->applyAppearance(id, settings.uiFontSize, qApp);
    IconManager::instance()->setForeground(qApp->palette().color(QPalette::WindowText));
    // The Ribbon's QMenuBar is constructed with the Windows menu font before PANO loads its settings.
    ribbonBar()->setFont(qApp->font());
}

void MainWindow::showEvent(QShowEvent *event)
{
    SARibbonMainWindow::showEvent(event);
    if (m_ribbonShown)
        return;
    m_ribbonShown = true;
    ensurePolished();
    scheduleRibbonLayout();
    if (auto *window = windowHandle()) {
        const auto trackScreen = [this](QScreen *screen) {
            disconnect(m_screenDpiChanged);
            if (screen) {
                m_screenDpiChanged = connect(screen, &QScreen::logicalDotsPerInchChanged,
                                             this, &MainWindow::scheduleRibbonLayout);
            }
            scheduleRibbonLayout();
        };
        connect(window, &QWindow::screenChanged, this, trackScreen);
        trackScreen(window->screen());
    }
}

bool MainWindow::event(QEvent *event)
{
    const bool handled = SARibbonMainWindow::event(event);
    if (m_ribbonShown && event->type() == QEvent::DevicePixelRatioChange)
        scheduleRibbonLayout();
    return handled;
}

void MainWindow::importIntoLibrary()
{
    if (m_libraryView->isBusy())
        return;
    if (!m_manager->isOpen()) {
        setStatus(tr("请先新建或打开书库。"));
        return;
    }
    m_tabs->setCurrentIndex(0);
    m_libraryView->importBooks();
}

void MainWindow::updateLibraryTab()
{
    if (!m_libraryPage)
        return;
    if (m_manager->isOpen()) {
        m_libraryPage->setCurrentWidget(m_libraryView);
        m_tabs->setTabText(0, tr("书库 · %1").arg(libraryDisplayName(m_manager->rootPath())));
    } else {
        m_libraryPage->setCurrentWidget(m_welcome);
        m_tabs->setTabText(0, tr("书库"));
    }
    updateActions();
}

void MainWindow::openBookFromLibrary(const QString &bookId)
{
    requestOpenBook(bookId);
}

void MainWindow::attachSession(DocumentSession *session, QWidget *loadingTab)
{
    m_sessions.append(session);
    connectSession(session);
    if (loadingTab) {
        QWidget *selected = m_tabs->currentWidget();
        const int index = m_tabs->indexOf(loadingTab);
        {
            const QSignalBlocker blocker(m_tabs);
            m_tabs->removeTab(index);
            m_tabs->insertTab(index, session->workspace(), session->title());
            m_tabs->setCurrentWidget(selected == loadingTab ? session->workspace() : selected);
        }
        if (selected == loadingTab)
            onTabChanged(m_tabs->currentIndex());
    } else {
        addReaderTab(session);
    }
    updateTabTitle(session);
    updateOpenTabs();
    updateActions();
}

void MainWindow::addReaderTab(DocumentSession *session)
{
    const int index = m_tabs->addTab(session->workspace(), session->title());
    m_tabs->setCurrentIndex(index);
}

void MainWindow::connectSession(DocumentSession *session)
{
    connect(session, &DocumentSession::dirtyChanged, this, [this, session](bool dirty) {
        Q_UNUSED(dirty)
        updateTabTitle(session);
        if (session == currentSession()) {
            updateWindowTitle();
            updateActions();
        }
    });
    connect(session, &DocumentSession::statusMessage, this, [this, session](const QString &message) {
        if (session == currentSession())
            setStatus(message);
    });
    connect(session, &DocumentSession::saveFailed, this, [this, session](const QString &message) {
        if (session == currentSession())
            setStatus(message);
    });
    connect(session, &DocumentSession::readingSaveWarningsChanged, this, [this, session] {
        updateTabTitle(session);
        if (session == currentSession())
            updateSessionStatus();
    });
    connect(session->workspace(), &ReaderWorkspace::statusMessage, this,
            [this, session](const QString &message) {
                if (session == currentSession())
                    setStatus(message);
            });
    connect(session->workspace(), &ReaderWorkspace::fullscreenRequested, this,
            [this, session]() {
                if (session == currentSession())
                    toggleFullscreen();
            });

    connect(session->workspace(), &ReaderWorkspace::activationRequested, this, [this, session] {
        if (m_tabs->indexOf(session->workspace()) >= 0)
            m_tabs->setCurrentWidget(session->workspace());
    });

    PdfView *view = session->view();
    const auto refresh = [this, session] {
        if (session == currentSession())
            updateActions();
    };
    connect(session->workspace(), &ReaderWorkspace::commandStateChanged, this, refresh);
    connect(view, &PdfView::pageChanged, this, refresh);
    connect(view, &PdfView::zoomChanged, this, refresh);
    connect(view, &PdfView::zoomModeChanged, this, refresh);
    connect(view, &PdfView::rotationChanged, this, refresh);
    connect(view, &PdfView::layoutModeChanged, this, refresh);
    connect(view, &PdfView::firstPageAloneChanged, this, refresh);
    connect(view, &PdfView::annotationSelectionChanged, this, refresh);
    connect(view->undoStack(), &QUndoStack::canUndoChanged, this, refresh);
    connect(view->undoStack(), &QUndoStack::canRedoChanged, this, refresh);
    connect(view, &PdfView::openFileRequested, this, [this](const QString &path) {
        importDroppedFiles({path});
    });
}

void MainWindow::detachSession(DocumentSession *session)
{
    if (!session)
        return;
    if (m_activeWorkspace == session->workspace())
        bindWorkspace(nullptr);
    const int index = m_tabs->indexOf(session->workspace());
    if (index > 0)
        m_tabs->removeTab(index);
    m_sessions.removeAll(session);
    delete session;
}

bool MainWindow::updateOpenTabs()
{
    const auto *entry = m_settings->libraryEntry(m_activeLibraryEntry);
    if (!entry)
        return true;
    if (restoringBooks())
        return persistWorkspace();
    QStringList books;
    for (int index = 1; index < m_tabs->count(); ++index) {
        const auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->widget(index));
        if (workspace)
            books.append(workspace->session()->bookId());
    }
    const auto *session = currentSession();
    const QString active = session ? session->bookId() : entry->lastBookId;
    m_settings->setLibraryTabs(m_activeLibraryEntry, books, active);
    return persistWorkspace();
}

DocumentSession *MainWindow::currentSession() const
{
    if (!m_tabs || m_tabs->currentIndex() <= 0)
        return nullptr;
    auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->currentWidget());
    return workspace ? workspace->session() : nullptr;
}

ReaderWorkspace *MainWindow::currentWorkspace() const
{
    DocumentSession *session = currentSession();
    return session ? session->workspace() : nullptr;
}

void MainWindow::onTabChanged(int index)
{
    Q_UNUSED(index);
    ReaderWorkspace *previous = m_activeWorkspace;
    bindWorkspace(currentWorkspace());
    if (previous && previous != m_activeWorkspace)
        previous->session()->flush();
    if (!m_activeWorkspace) {
        QWidget *current = m_tabs->currentWidget();
        if (current) {
            const QString loading = current->property("panoLoadingBookId").toString();
            if (!loading.isEmpty() && m_openQueue.removeOne(loading))
                m_openQueue.prepend(loading);
        }
    }
    setStatus({});
    if (m_activeWorkspace)
        updateOpenTabs();
    updateActions();
    updateWindowTitle();
}

void MainWindow::onTabCloseRequested(int index)
{
    if (index <= 0)
        return;
    auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->widget(index));
    DocumentSession *session = workspace ? workspace->session() : nullptr;
    if (!session) {
        cancelPendingOpen(m_tabs->widget(index)->property("panoLoadingBookId").toString());
        return;
    }
    if (!session->workspace()->prepareToClose())
        return;
    if (!saveSession(session, true))
        return;
    detachSession(session);
    updateOpenTabs();
    updateActions();
    updateWindowTitle();
}


void MainWindow::closeCurrentTab()
{
    onTabCloseRequested(m_tabs->currentIndex());
}

bool MainWindow::saveSession(DocumentSession *session, bool promptOnFailure, bool requireSaved)
{
    if (!session)
        return true;
    // Save commands only persist formal data. A note draft is owned by the
    // editor and is handled by prepareToClose() on destructive lifecycle paths.
    if (!session->isDirty() && m_manager->store()->snapshotReadOnly())
        return true;
    QString error;
    const bool saved = session->saveNow(&error);
    if (saved) {
        if (session->readingPositionSaveError().isEmpty())
            return true;
        error = tr("阅读位置保存失败：%1").arg(session->readingPositionSaveError());
    }
    if (!promptOnFailure)
        return false;
    if (requireSaved) {
        showError(tr("保存失败"), tr("无法安全关闭《%1》：%2").arg(session->title(), error));
        return false;
    }
    const auto answer = QMessageBox::warning(
        this, tr("保存失败"),
        tr("无法保存《%1》：\n\n%2\n\n如果继续关闭，本次未写入的修改会丢失。")
            .arg(session->title(), error),
        QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
    return answer == QMessageBox::Discard;
}

void MainWindow::saveCurrent()
{
    DocumentSession *session = currentSession();
    if (!session) {
        setStatus(tr("当前没有打开的书籍。"));
        return;
    }
    QString error;
    if (!session->saveNow(&error))
        showError(tr("保存失败"), error);
}

bool MainWindow::closeSessionForBook(const QString &bookId)
{
    cancelPendingOpen(bookId);
    for (DocumentSession *session : std::as_const(m_sessions)) {
        if (session->bookId() != bookId)
            continue;
        if (!session->workspace()->prepareToClose())
            return false;
        if (!saveSession(session, true))
            return false;
        detachSession(session);
        updateOpenTabs();
        updateActions();
        updateWindowTitle();
        return true;
    }
    return true;
}

bool MainWindow::closeAllSessions(bool prompt, bool requireSaved)
{
    const QVector<DocumentSession *> sessions = m_sessions;
    for (DocumentSession *session : sessions) {
        if (!session->workspace()->prepareToClose())
            return false;
        if (!saveSession(session, prompt, requireSaved))
            return false;
    }
    if (!sessions.isEmpty() && !updateOpenTabs()) {
        if (requireSaved) {
            showError(tr("无法切换书库"), m_workspaceSaveError);
            return false;
        }
        if (QMessageBox::warning(this, tr("无法保存本机工作区"),
                tr("%1\n\n是否关闭窗口并保留磁盘上的原配置？").arg(m_workspaceSaveError),
                QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
            return false;
    }
    cancelPendingOpens();
    if (sessions.isEmpty())
        return true;
    {
        const QSignalBlocker blocker(m_tabs);
        while (!m_sessions.isEmpty())
            detachSession(m_sessions.first());
    }
    onTabChanged(m_tabs->currentIndex());
    return true;
}

void MainWindow::setToolFromAction()
{
    auto *action = qobject_cast<QAction *>(sender());
    if (!action || !currentSession())
        return;
    const auto tool = static_cast<PdfView::Tool>(action->data().toInt());
    currentSession()->view()->setTool(tool);
    setStatus(tr("工具：%1").arg(action->text()));
}

void MainWindow::zoomIn()
{
    if (!currentSession())
        return;
    currentSession()->setZoomMode(ZoomMode::Fixed);
    currentSession()->view()->zoomIn();
}

void MainWindow::zoomOut()
{
    if (!currentSession())
        return;
    currentSession()->setZoomMode(ZoomMode::Fixed);
    currentSession()->view()->zoomOut();
}

void MainWindow::fitWidth()
{
    if (!currentSession())
        return;
    currentSession()->setZoomMode(ZoomMode::FitWidth);
    currentSession()->view()->fitWidth();
}

void MainWindow::fitPage()
{
    if (!currentSession())
        return;
    currentSession()->setZoomMode(ZoomMode::FitPage);
    currentSession()->view()->fitPage();
}

void MainWindow::rotateClockwise()
{
    if (currentSession())
        currentSession()->view()->rotateBy(90);
}

void MainWindow::updateActions()
{
    if (!m_statusLabel)
        return;
    DocumentSession *session = currentSession();
    const bool reader = session != nullptr;
    m_saveAction->setEnabled(reader);
    m_closeTabAction->setEnabled(m_tabs->currentIndex() > 0);
    m_undoAction->setEnabled(reader && session->view()->undoStack()->canUndo());
    m_redoAction->setEnabled(reader && session->view()->undoStack()->canRedo());
    m_deleteAction->setEnabled(reader && !session->view()->selectedAnnotationId().isEmpty());
    m_editNoteAction->setEnabled(reader && !session->view()->selectedAnnotationId().isEmpty());
    m_zoomInAction->setEnabled(reader);
    m_zoomOutAction->setEnabled(reader);
    m_fitWidthAction->setEnabled(reader);
    m_fitPageAction->setEnabled(reader);
    m_rotateAction->setEnabled(reader);
    if (m_fullscreenAction)
        m_fullscreenAction->setEnabled(reader);
    for (auto *action : m_toolActions)
        action->setEnabled(reader && (session->canEditReadingData()
            || !PdfView::isEditingTool(PdfView::Tool(action->data().toInt()))));
    m_importAction->setEnabled(m_manager->isOpen() && !m_libraryView->isBusy());
    updateRibbonState();
    updateSessionStatus();
}

void MainWindow::updateTabTitle(DocumentSession *session)
{
    if (!session)
        return;
    const int index = m_tabs->indexOf(session->workspace());
    if (index <= 0)
        return;
    m_tabs->setTabText(index, session->isDirty()
                                 ? tr("%1 *").arg(session->title())
                                 : session->title());
    QStringList details{session->book().pdfPath};
    details.append(session->readingSaveWarnings());
    m_tabs->setTabToolTip(index, details.join(QLatin1Char('\n')));
}

void MainWindow::updateWindowTitle()
{
    QString title = tr("PANO");
    if (m_manager && m_manager->isOpen()) {
        const auto *entry = m_settings->libraryEntry(m_activeLibraryEntry);
        title += QStringLiteral(" — %1").arg(entry ? entry->name : libraryDisplayName(m_manager->rootPath()));
    }
    DocumentSession *session = currentSession();
    if (session)
        title += QStringLiteral(" — %1[*]").arg(session->title());
    setWindowTitle(title);
    setWindowModified(session ? session->isDirty() : false);
}

void MainWindow::setStatus(const QString &message)
{
    if (!m_feedbackLabel)
        return;
    m_feedbackLabel->setText(message);
    m_feedbackLabel->setToolTip(message);
    if (message.isEmpty())
        m_feedbackTimer->stop();
    else
        m_feedbackTimer->start();
}

void MainWindow::showError(const QString &title, const QString &message)
{
    QMessageBox::warning(this, title, message);
}

void MainWindow::showPreferences()
{
    if (auto *workspace = currentWorkspace())
        workspace->flushPendingStyle();
    SettingsDialog dialog(m_settings, m_themes, this);
    connect(&dialog, &SettingsDialog::manageLibrariesRequested, this, &MainWindow::manageLibraries);
    if (dialog.exec() != QDialog::Accepted)
        return;
    setStatus(tr("设置已保存。"));
}

void MainWindow::showShortcuts()
{
    QMessageBox::information(
        this, tr("快捷键"),
        tr("<b>阅读画布</b><br>V 选择 · G 抓手 · B 框选 · T 选择文字 · H 文本高亮 · U 下划线 · S 删除线<br>"
           "L 直线 · R 矩形 · O 椭圆 · P 铅笔 · M 荧光笔 · E 橡皮 · N 便签<br><br>"
           "<b>编辑</b><br>%1 撤销 · %2 重做 · Delete 删除所选标注<br>"
           "Ctrl+C 复制选区或标注 · Ctrl+V 粘贴标注 · Ctrl+E 编辑笔记<br><br>"
           "<b>视图</b><br>Ctrl++ 放大 · Ctrl+- 缩小 · Ctrl+1 适合宽度 · Ctrl+2 适合页面 · "
           "Ctrl+R 顺时针旋转 · F11 全屏<br>Ctrl+F 在书库搜索书籍，在阅读时查找文档，"
           "在笔记编辑器的预览中查找（仅编辑模式会自动切到分栏）。<br><br>"
           "<b>文件</b><br>Ctrl+O 导入 PDF · Ctrl+S 保存标注 · Ctrl+W 关闭当前阅读标签"
           "<br>笔记草稿请在编辑器中显式保存。")
            .arg(m_undoAction->shortcut().toString(QKeySequence::NativeText).toHtmlEscaped(),
                 m_redoAction->shortcut().toString(QKeySequence::NativeText).toHtmlEscaped()));
}

void MainWindow::openHelpDocument(const QString &title, const QStringList &relativePaths)
{
    const QDir applicationDir(QCoreApplication::applicationDirPath());
    QStringList checkedPaths;
    for (const QString &relativePath : relativePaths) {
        const QFileInfo file(applicationDir.filePath(relativePath));
        if (file.isFile() && file.isReadable()
            && QDesktopServices::openUrl(QUrl::fromLocalFile(file.absoluteFilePath()))) {
            return;
        }
        checkedPaths.append(QDir::toNativeSeparators(file.absoluteFilePath()));
    }

    QMessageBox box(QMessageBox::Information, title,
                    tr("无法打开本地文档。请确认已完整解压软件包，并用文本编辑器或浏览器打开以下位置的文件。\n\n%1")
                        .arg(checkedPaths.join(QLatin1Char('\n'))),
                    QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    box.exec();
}

void MainWindow::openProjectHome()
{
    if (!QDesktopServices::openUrl(QUrl(QString::fromLatin1(projectHomepage))))
        QMessageBox::warning(this, tr("项目主页"),
                             tr("无法打开系统浏览器。项目地址为 %1。").arg(QString::fromLatin1(projectHomepage)));
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this, tr("关于 PANO"),
        tr("<h3>PANO</h3><p>版本 %1</p>"
           "<p>本地优先的 PDF 阅读与标注工作台。</p>"
           "<p>PANO 原创代码采用 MIT 许可证，第三方组件各自适用其许可证。</p>"
           "<p><a href=\"%2\">项目主页</a></p>"
           "<p>基于 Qt %3 · Qt PDF · C++20</p>")
            .arg(Version::applicationVersion(), QString::fromLatin1(projectHomepage),
                 QString::fromLatin1(qVersion())));
}

void MainWindow::showDiagnostics()
{
    QStringList lines;
    lines << tr("PANO %1").arg(Version::applicationVersion());
    lines << tr("数据格式版本：%1").arg(Version::dataFormatVersion());
    lines << tr("Qt 运行时：%1").arg(QString::fromLatin1(qVersion()));
    lines << tr("构建模式：%1").arg(Version::buildMode());
    lines << tr("平台：%1 · %2").arg(QSysInfo::prettyProductName(), QSysInfo::buildCpuArchitecture());
    if (!Version::compiler().isEmpty())
        lines << tr("编译器：%1").arg(Version::compiler());
    if (!Version::buildCommit().isEmpty())
        lines << tr("Git 提交：%1").arg(Version::buildCommit());
    lines << tr("本机配置目录：%1").arg(m_settings->configDirectory());
    lines.append(m_settings->diagnostics());
    if (!m_workspaceSaveError.isEmpty())
        lines << m_workspaceSaveError;
    if (m_manager->isOpen()) {
        lines << tr("书库：%1").arg(m_manager->rootPath());
        lines << tr("书库 ID：%1").arg(m_manager->libraryId());
        lines << tr("书籍：%1 本").arg(m_manager->data().books.size());
        for (const QString &line : m_manager->diagnostics(true))
            lines << QStringLiteral("  · %1").arg(line);
    } else {
        lines << tr("书库：未打开");
    }
    lines << tr("打开会话：%1").arg(m_sessions.size());
    QMessageBox box(QMessageBox::Information, tr("诊断信息"), lines.join(QLatin1Char('\n')),
                    QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

void MainWindow::toggleFullscreen()
{
    if (!m_activeWorkspace)
        return;
    if (!m_fullscreen) {
        m_savedWindowState = saveState();
        m_savedGeometry = saveGeometry();
        m_savedWindowFlags = windowState();
        m_fullscreen = true;
        m_fullscreenAction->setChecked(true);
        m_fullscreenAction->setText(tr("退出全屏"));
        m_activeWorkspace->setFullscreenMode(true);
        if (ribbonBar()->isMinimumMode())
            ribbonBar()->ribbonStackedWidget()->hide();
        ribbonBar()->hide();
        statusBar()->hide();
        m_tabs->tabBar()->hide();
        showFullScreen();
    } else {
        m_fullscreen = false;
        m_fullscreenAction->setChecked(false);
        m_fullscreenAction->setText(tr("全屏"));
        m_activeWorkspace->setFullscreenMode(false);
        showNormal();
        restoreGeometry(m_savedGeometry);
        setWindowState(m_savedWindowFlags);
        ribbonBar()->show();
        statusBar()->show();
        m_tabs->tabBar()->show();
        scheduleRibbonLayout();
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    Q_UNUSED(watched);
    if (event->type() != QEvent::KeyPress)
        return SARibbonMainWindow::eventFilter(watched, event);
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (keyEvent->key() != Qt::Key_Escape || keyEvent->isAutoRepeat())
        return SARibbonMainWindow::eventFilter(watched, event);
    if (QApplication::activeWindow() != this)
        return SARibbonMainWindow::eventFilter(watched, event);
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return SARibbonMainWindow::eventFilter(watched, event);

    QWidget *focus = QApplication::focusWidget();
    if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QPlainTextEdit *>(focus)
        || qobject_cast<QTextEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus))
        return SARibbonMainWindow::eventFilter(watched, event);

    if (ReaderWorkspace *workspace = currentWorkspace()) {
        if (workspace->closeTransientUi())
            return true;
        if (m_fullscreen) {
            toggleFullscreen();
            return true;
        }
    }
    return SARibbonMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_changingLibrary || m_libraryView->isBusy()) {
        setStatus(tr("书库正在处理任务，请完成后再关闭窗口。"));
        event->ignore();
        return;
    }
    const QScopedValueRollback closing(m_changingLibrary, true);
    if (m_sessions.isEmpty() && !persistWorkspace() && QMessageBox::warning(this, tr("无法保存本机工作区"),
            tr("%1\n\n是否关闭窗口并保留磁盘上的原配置？").arg(m_workspaceSaveError),
            QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard) {
        event->ignore();
        return;
    }
    if (!closeAllSessions(true)) {
        event->ignore();
        return;
    }
    QSettings settings;
    if (m_fullscreen && !m_savedGeometry.isEmpty()) {
        settings.setValue(QStringLiteral("window/geometry"), m_savedGeometry);
        settings.setValue(QStringLiteral("window/state"), m_savedWindowState);
    } else {
        settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
        settings.setValue(QStringLiteral("window/state"), saveState());
    }
    event->accept();
}


void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event || !m_manager->isOpen())
        return;
    if (!event->mimeData()->hasUrls())
        return;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile()
            && url.toLocalFile().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (!event || !m_manager->isOpen())
        return;
    QStringList paths;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)
            && !paths.contains(path))
            paths.append(path);
    }
    if (paths.isEmpty())
        return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    importDroppedFiles(paths);
}

void MainWindow::importDroppedFiles(const QStringList &paths)
{
    if (!m_manager->isOpen() || paths.isEmpty())
        return;
    if (m_tabs->currentIndex() != 0)
        m_tabs->setCurrentIndex(0);
    m_libraryView->importFiles(paths);
}
} // namespace pano
