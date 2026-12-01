#include "app/MainWindow.h"
#include "app/NoteEditDialog.h"
#include "note/MarkdownPreview.h"

#include <QAction>
#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSysInfo>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QUrl>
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

namespace pano {

namespace {

QString libraryDisplayName(const QString &path)
{
    if (path.isEmpty())
        return QStringLiteral("书库");
    return QFileInfo(path).fileName();
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    m_manager = new LibraryManager(this);
    m_settings = new SettingsManager(this);
    m_themes = new ThemeManager(this);
    m_settings->load();

    buildUi();
    buildActions();
    buildMenus();
    buildStatusBar();
    applyThemeFromSettings();

    connect(m_manager, &LibraryManager::libraryChanged, this, &MainWindow::updateLibraryTab);
    connect(m_manager, &LibraryManager::libraryChanged, this, &MainWindow::updateWindowTitle);
    connect(m_manager, &LibraryManager::errorOccurred, this, &MainWindow::setStatus);
    connect(m_settings, &SettingsManager::settingsChanged, this, &MainWindow::applyThemeFromSettings);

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
    for (DocumentSession *session : m_sessions)
        session->flush();
    while (!m_sessions.isEmpty()) {
        DocumentSession *session = m_sessions.takeFirst();
        const int index = m_tabs ? m_tabs->indexOf(session->workspace()) : -1;
        if (index > 0)
            m_tabs->removeTab(index);
        delete session;
    }
}

void MainWindow::buildUi()
{
    m_tabs = new QTabWidget(this);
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
    connect(m_libraryView, &LibraryView::statusMessage, this, &MainWindow::setStatus);
    m_libraryView->setBeforeTrashHandler([this](const QString &bookId) {
        return closeSessionForBook(bookId);
    });
}

QWidget *MainWindow::buildWelcomePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setAlignment(Qt::AlignCenter);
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
        if (currentSession())
            currentSession()->view()->undoStack()->undo();
    });

    m_redoAction = new QAction(tr("重做"), this);
    m_redoAction->setShortcut(QKeySequence::Redo);
    m_redoAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_redoAction, &QAction::triggered, this, [this]() {
        if (currentSession())
            currentSession()->view()->undoStack()->redo();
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
        {PdfView::Tool::Highlight, "高亮", "H"},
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
        {PdfView::Tool::Note, "笔记", "N"},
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
}

void MainWindow::buildMenus()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("文件"));
    fileMenu->addAction(m_newLibraryAction);
    fileMenu->addAction(m_openLibraryAction);
    fileMenu->addSeparator();
    fileMenu->addAction(m_importAction);
    fileMenu->addAction(m_saveAction);
    fileMenu->addAction(m_closeTabAction);
    fileMenu->addSeparator();
    fileMenu->addAction(m_quitAction);

    QMenu *editMenu = menuBar()->addMenu(tr("编辑"));
    editMenu->addAction(m_undoAction);
    editMenu->addAction(m_redoAction);
    editMenu->addSeparator();
    editMenu->addAction(m_deleteAction);
    editMenu->addAction(m_editNoteAction);
    QAction *findAction = editMenu->addAction(tr("查找…"));
    connect(findAction, &QAction::triggered, this, [this] {
        if (ReaderWorkspace *workspace = currentWorkspace())
            workspace->openSearchPanel();
    });

    QMenu *viewMenu = menuBar()->addMenu(tr("视图"));
    viewMenu->addAction(m_zoomInAction);
    viewMenu->addAction(m_zoomOutAction);
    viewMenu->addAction(m_fitWidthAction);
    viewMenu->addAction(m_fitPageAction);
    viewMenu->addSeparator();
    QMenu *rotateMenu = viewMenu->addMenu(tr("整体旋转"));
    rotateMenu->addAction(m_rotateAction);
    QAction *ccw = rotateMenu->addAction(tr("逆时针旋转 90°"));
    QAction *half = rotateMenu->addAction(tr("旋转 180°"));
    QAction *reset = rotateMenu->addAction(tr("恢复原始方向"));
    connect(ccw, &QAction::triggered, this, [this] {
        if (currentSession()) currentSession()->view()->rotateBy(-90);
    });
    connect(half, &QAction::triggered, this, [this] {
        if (currentSession()) currentSession()->view()->rotateBy(180);
    });
    connect(reset, &QAction::triggered, this, [this] {
        if (currentSession()) currentSession()->view()->setRotation(0);
    });
    viewMenu->addSeparator();
    viewMenu->addAction(m_fullscreenAction);

    QMenu *annotationMenu = menuBar()->addMenu(tr("标注"));
    for (QAction *action : m_toolActions)
        annotationMenu->addAction(action);
    annotationMenu->addSeparator();
    annotationMenu->addAction(m_editNoteAction);
    annotationMenu->addAction(m_deleteAction);

    QMenu *notesMenu = menuBar()->addMenu(tr("笔记"));
    QAction *reviewAction = notesMenu->addAction(tr("阅读笔记 / 笔记总览"));
    connect(reviewAction, &QAction::triggered, this, [this] {
        if (ReaderWorkspace *workspace = currentWorkspace())
            workspace->openNoteReview();
    });
    QMenu *settingsMenu = menuBar()->addMenu(tr("设置"));
    settingsMenu->addAction(m_settingsAction);

    QMenu *helpMenu = menuBar()->addMenu(tr("帮助"));
    helpMenu->addAction(m_shortcutsAction);
    helpMenu->addAction(m_diagnosticsAction);
    helpMenu->addAction(m_aboutAction);
}

void MainWindow::buildToolBar()
{
    auto *mainToolBar = addToolBar(tr("主工具栏"));
    mainToolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    mainToolBar->addAction(m_openLibraryAction);
    mainToolBar->addAction(m_importAction);
    mainToolBar->addAction(m_saveAction);
    mainToolBar->addSeparator();
    mainToolBar->addAction(m_undoAction);
    mainToolBar->addAction(m_redoAction);
    mainToolBar->addAction(m_deleteAction);
    mainToolBar->addSeparator();

    m_pageLabel = new QLabel(tr("页码"), this);
    mainToolBar->addWidget(m_pageLabel);
    m_pageSpin = new QSpinBox(this);
    m_pageSpin->setRange(1, 1);
    m_pageSpin->setMaximumWidth(80);
    connect(m_pageSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::pageChanged);
    mainToolBar->addWidget(m_pageSpin);

    m_zoomCombo = new QComboBox(this);
    m_zoomCombo->setEditable(true);
    m_zoomCombo->setMinimumWidth(100);
    for (int percent : {25, 50, 75, 100, 125, 150, 200, 300, 400})
        m_zoomCombo->addItem(QStringLiteral("%1%").arg(percent), percent);
    connect(m_zoomCombo->lineEdit(), &QLineEdit::editingFinished, this, &MainWindow::zoomEdited);
    connect(m_zoomCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (!currentSession())
            return;
        currentSession()->setZoomMode(ZoomMode::Fixed);
        currentSession()->view()->setZoom(m_zoomCombo->itemData(index).toInt() / 100.0);
    });
    mainToolBar->addWidget(m_zoomCombo);
    mainToolBar->addAction(m_fitWidthAction);
    mainToolBar->addAction(m_fitPageAction);
    mainToolBar->addAction(m_rotateAction);

    auto *toolsToolBar = new QToolBar(tr("标注工具"), this);
    addToolBar(Qt::LeftToolBarArea, toolsToolBar);
    toolsToolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    toolsToolBar->setMovable(false);
    for (QAction *action : m_toolActions)
        toolsToolBar->addAction(action);
}

void MainWindow::buildStatusBar()
{
    m_statusLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_statusLabel);
    statusBar()->showMessage(tr("就绪"));
}

void MainWindow::applyThemeFromSettings()
{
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

    ThemeId id = ThemeId::ModernLight;
    if (!ThemeManager::fromKey(m_settings->settings().themeKey, &id))
        id = ThemeId::ModernLight;
    const int uiPt = m_settings->settings().uiFontSize;
    qApp->setProperty("panoEditorFontPt", m_settings->settings().editorFontSize);
    qApp->setProperty("panoReadFontPt", m_settings->settings().readFontSize);
    qApp->setProperty("panoIconSize", m_settings->settings().iconSize);
    qApp->setProperty("panoDefaultEditorMode", m_settings->settings().defaultEditorMode);
    m_themes->applyAppearance(id, uiPt, qApp);
    const QList<QWidget *> widgets = qApp->allWidgets();
    const QSize iconSize(m_settings->settings().iconSize, m_settings->settings().iconSize);
    for (QWidget *widget : widgets) {
        if (auto *toolbar = qobject_cast<QToolBar *>(widget))
            toolbar->setIconSize(iconSize);
        if (auto *dialog = qobject_cast<NoteEditDialog *>(widget))
            dialog->applyFontRoles();
        else if (auto *preview = qobject_cast<MarkdownPreview *>(widget)) {
            QFont font = preview->font();
            font.setPointSize(m_settings->settings().readFontSize);
            preview->setFont(font);
        }
    }

    for (const Anchor &anchor : std::as_const(anchors)) {
        if (anchor.session->view()->hasDocument())
            anchor.session->view()->restoreViewportAnchor(anchor.page, anchor.point);
    }
}

void MainWindow::newLibrary()
{
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString directory = QFileDialog::getExistingDirectory(
        this, tr("选择新书库目录"), documents.isEmpty() ? QDir::homePath() : documents,
        QFileDialog::ShowDirsOnly);
    if (directory.isEmpty())
        return;
    openLibraryPath(directory, true);
}

void MainWindow::openLibrary()
{
    const QString directory = QFileDialog::getExistingDirectory(
        this, tr("打开书库"), m_settings->settings().lastLibraryPath, QFileDialog::ShowDirsOnly);
    if (!directory.isEmpty())
        openLibraryPath(directory, false);
}

bool MainWindow::openLibraryPath(const QString &path, bool createIfMissing)
{
    const QString absolutePath = QFileInfo(path).absoluteFilePath();
    const QString previousPath = m_manager->isOpen() ? m_manager->rootPath() : QString();
    const bool reopening = !createIfMissing && !previousPath.isEmpty()
                           && QFileInfo(absolutePath).canonicalFilePath() == previousPath;
    if (createIfMissing) {
        const QFileInfo info(absolutePath);
        if (info.exists() && (!info.isDir()
                              || !QDir(absolutePath).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty())) {
            showError(tr("新建书库失败"), tr("所选目录必须是空目录或不存在的目录。"));
            return false;
        }
    } else if (!reopening) {
        // Validate and lock the target before touching the current sessions.
        // A bad path or a locked library must not close the open library.
        LibraryStore probeStore;
        LibraryData probeData;
        QString probeError;
        if (!probeStore.open(absolutePath, &probeData, &probeError)) {
            showError(tr("打开书库失败"), probeError);
            return false;
        }
    }

    if (!closeAllSessions(true))
        return false;
    QString error;
    const bool ok = createIfMissing ? m_manager->createLibrary(absolutePath, &error)
                                    : m_manager->openLibrary(absolutePath, &error);
    if (!ok) {
        if (!previousPath.isEmpty() && !reopening) {
            QString ignored;
            if (m_manager->openLibrary(previousPath, &ignored))
                restoreLastSession();
        }
        showError(createIfMissing ? tr("新建书库失败") : tr("打开书库失败"), error);
        return false;
    }
    if (!previousPath.isEmpty() && !reopening) {
        m_settings->setLastBookId(QString());
        m_settings->setLastOpenBooks(QStringList());
    }
    m_settings->setLastLibraryPath(m_manager->rootPath());
    if (reopening)
        restoreLastSession();
    QString saveError;
    m_settings->save(&saveError);
    updateActions();
    const QStringList diagnostics = m_manager->diagnostics();
    if (diagnostics.isEmpty()) {
        setStatus(tr("书库已打开：%1").arg(m_manager->rootPath()));
    } else {
        setStatus(tr("书库已打开，有 %1 项诊断信息可查看。").arg(diagnostics.size()));
    }
    return true;
}

void MainWindow::importIntoLibrary()
{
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

bool MainWindow::openBook(const QString &bookId)
{
    const bool timing = qEnvironmentVariableIsSet("PANO_OPEN_TIMING");
    QElapsedTimer openTimer;
    if (timing) {
        openTimer.start();
        qInfo().noquote() << QStringLiteral("[PANO_TIMING] openBook begin book=%1").arg(bookId);
    }
    if (!m_manager->isOpen()) {
        setStatus(tr("请先打开书库。"));
        return false;
    }
    for (int index = 1; index < m_tabs->count(); ++index) {
        auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->widget(index));
        if (workspace && workspace->session() && workspace->session()->bookId() == bookId) {
            m_tabs->setCurrentIndex(index);
            return true;
        }
    }

    BookInfo book;
    book.id = bookId;
    auto *session = new DocumentSession(m_manager, book, m_settings, this);
    QString error;
    if (!session->load(&error)) {
        delete session;
        showError(tr("无法打开书籍"), error);
        return false;
    }
    if (timing)
        qInfo().noquote() << QStringLiteral("[PANO_TIMING] session loaded pages=%1 ms=%2")
                                 .arg(session->view()->pageCount())
                                 .arg(openTimer.elapsed());
    session->setAutosaveSeconds(m_settings->settings().autosaveSeconds);
    attachSession(session);
    if (timing)
        qInfo().noquote() << QStringLiteral("[PANO_TIMING] window attached ms=%1")
                                 .arg(openTimer.elapsed());
    m_settings->setLastBookId(bookId);
    QString saveError;
    m_settings->save(&saveError);
    return true;
}

void MainWindow::openBookFromLibrary(const QString &bookId)
{
    openBook(bookId);
}

void MainWindow::attachSession(DocumentSession *session)
{
    m_sessions.append(session);
    addReaderTab(session);
    connectSession(session);
    updateOpenTabs();
    updateActions();
}

void MainWindow::addReaderTab(DocumentSession *session)
{
    const int index = m_tabs->addTab(session->workspace(), session->title());
    m_tabs->setTabToolTip(index, session->book().pdfPath);
    m_tabs->setCurrentIndex(index);
    updateTabTitle(session);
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
            showError(tr("保存失败"), message);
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

    PdfView *view = session->view();
    connect(view, &PdfView::pageChanged, this, [this, session](int) {
        if (session == currentSession())
            updateSessionStatus();
    });
    connect(view, &PdfView::zoomChanged, this, [this, session](qreal) {
        if (session == currentSession())
            updateSessionStatus();
    });
    connect(view, &PdfView::rotationChanged, this, [this, session](int) {
        if (session == currentSession())
            updateSessionStatus();
    });
    connect(view, &PdfView::toolChanged, this, [this, session](PdfView::Tool tool) {
        if (session != currentSession())
            return;
        for (QAction *action : m_toolActions) {
            if (action->data().toInt() == static_cast<int>(tool))
                action->setChecked(true);
        }
    });
    connect(view, &PdfView::annotationsChanged, this, [this, session]() {
        if (session == currentSession())
            updateActions();
    });
    connect(view, &PdfView::annotationSelectionChanged, this, [this, session](const QString &) {
        if (session == currentSession())
            updateActions();
    });
    connect(view, &PdfView::openFileRequested, this, [this](const QString &path) {
        importDroppedFiles({path});
    });
}

void MainWindow::detachSession(DocumentSession *session)
{
    if (!session)
        return;
    const int index = m_tabs->indexOf(session->workspace());
    if (index > 0)
        m_tabs->removeTab(index);
    m_sessions.removeAll(session);
    if (m_shortcutView && m_shortcutView == session->view())
        setShortcutScope(nullptr);
    delete session;
}

void MainWindow::updateOpenTabs()
{
    if (!m_settings)
        return;
    QStringList books;
    for (DocumentSession *session : m_sessions) {
        if (session && !session->bookId().isEmpty() && !books.contains(session->bookId()))
            books.append(session->bookId());
    }
    m_settings->setLastOpenBooks(books);
    if (!books.contains(m_settings->settings().lastBookId))
        m_settings->setLastBookId(books.isEmpty() ? QString() : books.last());
    QString error;
    m_settings->save(&error);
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
    if (index <= 0)
        setShortcutScope(nullptr);
    else if (auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->widget(index))) {
        setShortcutScope(workspace->view());
        m_settings->setLastBookId(workspace->session()->bookId());
    }

    // R01: switching tabs must not submit or close an editor draft. Only
    // formal reading data is flushed here.
    for (DocumentSession *session : m_sessions) {
        if (session->workspace() == m_tabs->currentWidget())
            continue;
        if (session->isDirty())
            session->flush();
    }
    updateActions();
    updateWindowTitle();
    updateSessionStatus();
    if (!m_fullscreen)
        statusBar()->setVisible(index == 0);
}

void MainWindow::onTabCloseRequested(int index)
{
    if (index <= 0)
        return;
    auto *workspace = qobject_cast<ReaderWorkspace *>(m_tabs->widget(index));
    DocumentSession *session = workspace ? workspace->session() : nullptr;
    if (!session)
        return;
    if (!session->workspace()->prepareToClose())
        return;
    if (!saveSession(session, true))
        return;
    m_tabs->removeTab(index);
    m_sessions.removeAll(session);
    if (m_shortcutView == session->view())
        setShortcutScope(nullptr);
    delete session;
    updateOpenTabs();
    updateActions();
    updateWindowTitle();
}


void MainWindow::closeCurrentTab()
{
    onTabCloseRequested(m_tabs->currentIndex());
}

bool MainWindow::saveSession(DocumentSession *session, bool promptOnFailure)
{
    if (!session)
        return true;
    // Save commands only persist formal data. A note draft is owned by the
    // editor and is handled by prepareToClose() on destructive lifecycle paths.
    if (!session->isDirty())
        return true;
    QString error;
    if (session->saveNow(&error))
        return true;
    if (!promptOnFailure)
        return false;
    const auto answer = QMessageBox::warning(
        this, tr("保存失败"),
        tr("无法保存《%1》的标注：\n\n%2\n\n如果继续关闭，未保存的修改会丢失。")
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
    for (DocumentSession *session : std::as_const(m_sessions)) {
        if (session->bookId() != bookId)
            continue;
        if (!session->workspace()->prepareToClose())
            return false;
        if (!saveSession(session, true))
            return false;
        const int index = m_tabs->indexOf(session->workspace());
        if (index > 0)
            m_tabs->removeTab(index);
        m_sessions.removeAll(session);
        if (m_shortcutView == session->view())
            setShortcutScope(nullptr);
        delete session;
        updateOpenTabs();
        updateActions();
        updateWindowTitle();
        return true;
    }
    return true;
}

bool MainWindow::closeAllSessions(bool prompt)
{
    const QVector<DocumentSession *> sessions = m_sessions;
    for (DocumentSession *session : sessions) {
        if (!session->workspace()->prepareToClose())
            return false;
        if (!saveSession(session, prompt))
            return false;
    }
    if (sessions.isEmpty())
        return true;

    updateOpenTabs();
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

void MainWindow::pageChanged(int page)
{
    if (!currentSession())
        return;
    currentSession()->view()->goToPage(page - 1);
}

void MainWindow::zoomEdited()
{
    if (!currentSession() || !m_zoomCombo)
        return;
    QString text = m_zoomCombo->currentText().trimmed();
    text.remove(QLatin1Char('%'));
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok || value < 25.0 || value > 1200.0) {
        updateSessionStatus();
        return;
    }
    currentSession()->setZoomMode(ZoomMode::Fixed);
    currentSession()->view()->setZoom(value / 100.0);
}

void MainWindow::updateActions()
{
    DocumentSession *session = currentSession();
    const bool reader = session != nullptr;
    m_saveAction->setEnabled(reader);
    m_closeTabAction->setEnabled(reader);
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
    if (m_pageSpin)
        m_pageSpin->setEnabled(reader);
    if (m_zoomCombo)
        m_zoomCombo->setEnabled(reader);
    for (QAction *action : m_toolActions)
        action->setEnabled(reader);
    m_importAction->setEnabled(m_manager && m_manager->isOpen());
    updateSessionStatus();
}

void MainWindow::updateSessionStatus()
{
    DocumentSession *session = currentSession();
    if (!session) {
        m_statusLabel->setText(tr("书库模式"));
        if (m_pageSpin) {
            QSignalBlocker blocker(m_pageSpin);
            m_pageSpin->setRange(1, 1);
            m_pageSpin->setValue(1);
        }
        if (m_zoomCombo) {
            QSignalBlocker blocker(m_zoomCombo);
            m_zoomCombo->setEditText(QString());
        }
        return;
    }
    PdfView *view = session->view();
    const int pageCount = std::max(1, view->pageCount());
    if (m_pageSpin) {
        QSignalBlocker blocker(m_pageSpin);
        m_pageSpin->setRange(1, pageCount);
        m_pageSpin->setValue(view->currentPage() + 1);
    }
    if (m_zoomCombo) {
        QSignalBlocker blocker(m_zoomCombo);
        m_zoomCombo->setEditText(QStringLiteral("%1%").arg(qRound(view->zoom() * 100.0)));
    }
    if (m_pageLabel)
        m_pageLabel->setText(tr("页码 / %1").arg(pageCount));
    m_statusLabel->setText(tr("第 %1 / %2 页 · %3% · 旋转 %4° · 缓存 %5 MiB")
                               .arg(view->currentPage() + 1)
                               .arg(pageCount)
                               .arg(qRound(view->zoom() * 100.0))
                               .arg(view->rotation())
                               .arg(view->renderer()->cacheBytes() / (1024.0 * 1024.0), 0, 'f', 1));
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
}

void MainWindow::updateWindowTitle()
{
    QString title = tr("PANO");
    if (m_manager && m_manager->isOpen())
        title += QStringLiteral(" — %1").arg(libraryDisplayName(m_manager->rootPath()));
    DocumentSession *session = currentSession();
    if (session)
        title += QStringLiteral(" — %1[*]").arg(session->title());
    setWindowTitle(title);
    setWindowModified(session ? session->isDirty() : false);
}

void MainWindow::updateToolBarState()
{
    updateActions();
}

void MainWindow::updatePageControls()
{
    updateSessionStatus();
}

void MainWindow::setShortcutScope(QWidget *view)
{
    if (m_shortcutView) {
        for (QAction *action : m_toolActions)
            m_shortcutView->removeAction(action);
        for (QAction *action : {m_undoAction, m_redoAction, m_deleteAction, m_editNoteAction})
            m_shortcutView->removeAction(action);
    }
    m_shortcutView = view;
    if (view) {
        for (QAction *action : m_toolActions)
            view->addAction(action);
        for (QAction *action : {m_undoAction, m_redoAction, m_deleteAction, m_editNoteAction})
            view->addAction(action);
    }
}

void MainWindow::setStatus(const QString &message)
{
    statusBar()->showMessage(message, 5000);
}

void MainWindow::showError(const QString &title, const QString &message)
{
    QMessageBox::warning(this, title, message);
}

void MainWindow::showPreferences()
{
    SettingsDialog dialog(m_settings, m_themes, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    for (DocumentSession *session : m_sessions) {
        session->setAutosaveSeconds(m_settings->settings().autosaveSeconds);
        session->view()->setWheelTurnsPage(m_settings->settings().wheelTurnsPage);
        session->workspace()->reloadToolPreset();
    }
    updateActions();
    setStatus(tr("设置已保存。"));
}

void MainWindow::showShortcuts()
{
    QMessageBox::information(
        this, tr("快捷键"),
        tr("<b>工具</b><br>V 选择 · T 文本选择 · H 高亮 · U 下划线 · S 删除线<br>"
           "L 直线 · R 矩形 · O 椭圆 · P 铅笔 · M 荧光笔 · E 橡皮 · N 笔记<br><br>"
           "<b>编辑</b><br>Ctrl+Z 撤销 · Ctrl+Shift+Z 重做 · Delete 删除<br>"
           "Ctrl+C 复制选中文本 · Ctrl+E 编辑笔记<br><br>"
           "<b>视图</b><br>Ctrl++ 放大 · Ctrl+- 缩小 · Ctrl+1 适合宽度 · Ctrl+2 适合页面 · "
           "Ctrl+R 顺时针旋转<br><br><b>文件</b><br>Ctrl+O 导入 PDF · Ctrl+S 保存标注 · Ctrl+W 关闭标签"));
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this, tr("关于 PANO"),
        tr("<h3>PANO</h3><p>版本 %1</p>"
           "<p>本地优先的 PDF 阅读与标注工作台。</p>"
           "<p>基于 Qt %2 · Qt PDF · C++20</p>")
            .arg(QApplication::applicationVersion(), QString::fromLatin1(qVersion())));
}

void MainWindow::showDiagnostics()
{
    QStringList lines;
    lines << tr("PANO %1").arg(QApplication::applicationVersion());
    lines << tr("Qt：%1").arg(QString::fromLatin1(qVersion()));
    lines << tr("平台：%1").arg(QSysInfo::prettyProductName());
    if (m_manager->isOpen()) {
        lines << tr("书库：%1").arg(m_manager->rootPath());
        lines << tr("书库 ID：%1").arg(m_manager->libraryId());
        lines << tr("书籍：%1 本").arg(m_manager->data().books.size());
        for (const QString &line : m_manager->diagnostics())
            lines << QStringLiteral("  · %1").arg(line);
    } else {
        lines << tr("书库：未打开");
    }
    lines << tr("打开会话：%1").arg(m_sessions.size());
    QMessageBox::information(this, tr("诊断信息"), lines.join(QLatin1Char('\n')));
}

void MainWindow::restoreLastSession()
{
    if (!m_manager->isOpen())
        return;
    const AppSettings &settings = m_settings->settings();
    const QString activeBook = settings.lastBookId;
    QStringList books;
    if (settings.restoreOpenTabs)
        books = settings.lastOpenBooks;
    if (books.isEmpty() && !activeBook.isEmpty())
        books.append(activeBook);
    for (const QString &bookId : books) {
        if (m_manager->hasBook(bookId))
            openBook(bookId);
    }
    if (books.size() > 1 && books.contains(activeBook) && m_manager->hasBook(activeBook)) {
        openBook(activeBook);
        updateOpenTabs();
    }
}

void MainWindow::toggleFullscreen()
{
    if (!currentWorkspace())
        return;
    if (!m_fullscreen) {
        m_savedWindowState = saveState();
        m_savedGeometry = saveGeometry();
        m_savedMenuVisible = menuBar()->isVisible();
        m_savedStatusVisible = statusBar()->isVisible();
        m_savedTabBarVisible = m_tabs->tabBar()->isVisible();
        m_fullscreen = true;
        if (m_fullscreenAction) {
            m_fullscreenAction->setChecked(true);
            m_fullscreenAction->setText(tr("退出全屏"));
        }
        menuBar()->hide();
        statusBar()->hide();
        m_tabs->tabBar()->hide();
        if (ReaderWorkspace *workspace = currentWorkspace())
            workspace->setFullscreenMode(true);
        showFullScreen();
    } else {
        m_fullscreen = false;
        if (m_fullscreenAction) {
            m_fullscreenAction->setChecked(false);
            m_fullscreenAction->setText(tr("全屏"));
        }
        showNormal();
        if (!m_savedGeometry.isEmpty())
            restoreGeometry(m_savedGeometry);
        if (!m_savedWindowState.isEmpty())
            restoreState(m_savedWindowState);
        menuBar()->setVisible(m_savedMenuVisible);
        statusBar()->setVisible(m_savedStatusVisible && m_tabs->currentIndex() == 0);
        m_tabs->tabBar()->setVisible(m_savedTabBarVisible);
        if (ReaderWorkspace *workspace = currentWorkspace())
            workspace->setFullscreenMode(false);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    Q_UNUSED(watched);
    if (event->type() != QEvent::KeyPress)
        return QMainWindow::eventFilter(watched, event);
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (keyEvent->key() != Qt::Key_Escape || keyEvent->isAutoRepeat())
        return QMainWindow::eventFilter(watched, event);
    if (QApplication::activeWindow() != this)
        return QMainWindow::eventFilter(watched, event);
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return QMainWindow::eventFilter(watched, event);

    QWidget *focus = QApplication::focusWidget();
    if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QPlainTextEdit *>(focus)
        || qobject_cast<QTextEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus))
        return QMainWindow::eventFilter(watched, event);

    if (ReaderWorkspace *workspace = currentWorkspace()) {
        if (workspace->closeTransientUi())
            return true;
        if (m_fullscreen) {
            toggleFullscreen();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!closeAllSessions(true)) {
        event->ignore();
        return;
    }
    QString error;
    m_settings->save(&error);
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
