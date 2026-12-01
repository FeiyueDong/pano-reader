#include "RibbonDemoWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDebug>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVariant>
#include <QVBoxLayout>

#include <SARibbonBar.h>
#include <SARibbonButtonGroupWidget.h>
#include <SARibbonCategory.h>
#include <SARibbonPanel.h>
#include <SARibbonThemeManager.h>

#include "app/IconManager.h"

namespace {

const QStringList zoomOptions{
    QStringLiteral("适合宽度"), QStringLiteral("适合页面"), QStringLiteral("100%"),
    QStringLiteral("125%"), QStringLiteral("150%")
};

QLabel *heading(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("demoHeading", true);
    return label;
}

QLabel *muted(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("role", "muted");
    return label;
}

QIcon commandIcon(const QString &name, const QColor &color)
{
    QIcon icon;
    for (const int size : {18, 32}) {
        const auto source = pano::IconManager::instance()->icon(name, color, size);
        for (const auto mode : {QIcon::Normal, QIcon::Disabled})
            icon.addPixmap(source.pixmap(QSize(size, size), 2.0, mode), mode);
    }
    return icon;
}

} // namespace

RibbonDemoWindow::RibbonDemoWindow()
    : SARibbonMainWindow(nullptr, SARibbonMainWindowStyleFlag::UseNativeFrame
                                     | SARibbonMainWindowStyleFlag::UseRibbonMenuBar)
{
    setWindowTitle(tr("PANO · Ribbon 集成 Demo"));
    setWindowIcon(pano::IconManager::instance()->icon(QStringLiteral("book-open")));
    setMinimumSize(460, 400);
    resize(1180, 800);

    ribbonBar()->setApplicationButton(nullptr);
    ribbonBar()->setTitleVisible(false);
    ribbonBar()->setTabDoubleClickToMinimumMode();
    ribbonBar()->setPanelToolButtonIconSize(QSize(18, 18), QSize(30, 30));

    buildWorkspace();
    buildFilePage();
    buildLibraryPage();
    buildReadingPage();
    buildAnnotationPage();
    buildNotesPage();
    buildRibbonControls();

    m_context = new QLabel(this);
    statusBar()->addPermanentWidget(m_context);
    connect(m_workspace, &QTabWidget::currentChanged, this, &RibbonDemoWindow::syncWorkspace);
    m_workspace->setCurrentIndex(1);
    ribbonBar()->setCurrentIndex(2);

    // The base window reapplies its initial QSS once after construction.
    QTimer::singleShot(0, this, &RibbonDemoWindow::applyAppearance);
}

QAction *RibbonDemoWindow::command(const char *id, const QString &text, const char *icon,
                                  Scope scope, std::function<void()> handler)
{
    auto *action = new QAction(text, this);
    action->setObjectName(QString::fromLatin1(id));
    action->setProperty("demoIcon", QString::fromLatin1(icon));
    addAction(action);
    if (scope == Scope::Library)
        m_libraryCommands.append(action);
    else if (scope == Scope::Reading)
        m_readingCommands.append(action);

    connect(action, &QAction::triggered, this, [this, action, handler = std::move(handler)] {
        if (!action->shortcut().isEmpty())
            qInfo().noquote() << "[Ribbon Demo]" << action->objectName();
        if (handler)
            handler();
        else
            statusBar()->showMessage(tr("模拟命令 · %1").arg(action->text()), 3500);
    });
    return action;
}

void RibbonDemoWindow::buildWorkspace()
{
    m_workspace = new QTabWidget(this);
    m_workspace->setObjectName(QStringLiteral("demoWorkspace"));
    m_workspace->setDocumentMode(true);
    setCentralWidget(m_workspace);

    m_documents[0].title = tr("材料力学");
    m_documents[0].pageCount = 24;
    m_documents[1].title = tr("实验札记");
    m_documents[1].pageCount = 16;
    m_documents[1].page = 4;

    auto *library = new QSplitter(Qt::Horizontal, m_workspace);
    auto *shelves = new QTreeWidget(library);
    shelves->setHeaderLabel(tr("书架"));
    auto *allBooks = new QTreeWidgetItem(shelves, {tr("全部书籍")});
    new QTreeWidgetItem(allBooks, {tr("课程资料")});
    new QTreeWidgetItem(allBooks, {tr("研究摘录")});
    shelves->expandAll();
    shelves->setCurrentItem(allBooks);
    auto *listing = new QWidget(library);
    auto *listLayout = new QVBoxLayout(listing);
    listLayout->setContentsMargins(20, 18, 20, 20);
    listLayout->addWidget(heading(tr("示例书库"), listing));
    auto *instructions = muted(tr("双击书籍可打开对应的模拟阅读标签。"), listing);
    instructions->setWordWrap(true);
    listLayout->addWidget(instructions);
    m_books = new QListWidget(listing);
    m_books->setObjectName(QStringLiteral("demoBooks"));
    m_books->setViewMode(QListView::IconMode);
    m_books->setFlow(QListView::LeftToRight);
    m_books->setWrapping(true);
    m_books->setGridSize(QSize(148, 78));
    m_books->setIconSize(QSize(32, 32));
    for (const Document &document : m_documents)
        m_books->addItem(document.title);
    listLayout->addWidget(m_books, 1);
    library->setStretchFactor(1, 1);
    library->setSizes({180, 900});
    m_workspace->addTab(library, tr("书库"));

    connect(m_books, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        m_workspace->setCurrentIndex(m_books->row(item) + 1);
        ribbonBar()->setCurrentIndex(2);
    });
    for (auto &document : m_documents)
        m_workspace->addTab(buildDocument(document), document.title);
}

QWidget *RibbonDemoWindow::buildDocument(Document &document)
{
    auto *splitter = new QSplitter(Qt::Horizontal, m_workspace);
    splitter->setChildrenCollapsible(false);

    document.navigation = new QWidget(splitter);
    auto *navigationLayout = new QVBoxLayout(document.navigation);
    navigationLayout->setContentsMargins(10, 12, 10, 10);
    navigationLayout->addWidget(heading(tr("文档导航"), document.navigation));
    document.search = new QLineEdit(document.navigation);
    document.search->setPlaceholderText(tr("筛选目录"));
    document.search->setClearButtonEnabled(true);
    navigationLayout->addWidget(document.search);
    document.outline = new QTreeWidget(document.navigation);
    document.outline->setHeaderHidden(true);
    document.outline->setRootIsDecorated(false);
    navigationLayout->addWidget(document.outline, 1);
    const QStringList chapters{tr("概述"), tr("基本假设"), tr("方法与示例"), tr("讨论")};
    for (qsizetype index = 0; index < chapters.size(); ++index) {
        auto *item = new QTreeWidgetItem(document.outline, {chapters.at(index)});
        item->setData(0, Qt::UserRole, 1 + int(index) * (document.pageCount / 4));
    }
    connect(document.search, &QLineEdit::textChanged, document.outline,
            [outline = document.outline](const QString &query) {
        for (int index = 0; index < outline->topLevelItemCount(); ++index) {
            auto *item = outline->topLevelItem(index);
            item->setHidden(!item->text(0).contains(query, Qt::CaseInsensitive));
        }
    });
    connect(document.outline, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem *item) { setPage(item->data(0, Qt::UserRole).toInt()); });

    auto *scroll = new QScrollArea(splitter);
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(150);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *canvas = new QWidget;
    canvas->setProperty("role", "canvas");
    auto *canvasLayout = new QVBoxLayout(canvas);
    canvasLayout->setContentsMargins(16, 20, 16, 20);
    auto *paper = new QFrame(canvas);
    paper->setObjectName(QStringLiteral("mockPaper"));
    paper->setMinimumHeight(430);
    paper->setMaximumWidth(620);
    paper->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *pageLayout = new QVBoxLayout(paper);
    pageLayout->setContentsMargins(30, 30, 30, 22);
    pageLayout->setSpacing(12);
    pageLayout->addWidget(muted(tr("模拟文档"), paper));
    pageLayout->addWidget(heading(document.title, paper));
    auto *section = new QLabel(tr("阅读状态预览"), paper);
    pageLayout->addWidget(section);
    document.pageSummary = new QLabel(paper);
    document.pageSummary->setWordWrap(true);
    pageLayout->addWidget(document.pageSummary);
    pageLayout->addStretch(1);
    document.pageNumber = muted({}, paper);
    document.pageNumber->setAlignment(Qt::AlignRight);
    pageLayout->addWidget(document.pageNumber);
    auto *pageRow = new QHBoxLayout;
    pageRow->addStretch(1);
    pageRow->addWidget(paper, 8);
    pageRow->addStretch(1);
    canvasLayout->addLayout(pageRow);
    canvasLayout->addStretch(1);
    scroll->setWidget(canvas);

    auto *inspector = new QTabWidget(splitter);
    for (const auto &title : {tr("标注"), tr("笔记")}) {
        auto *list = new QListWidget(inspector);
        if (title == tr("标注"))
            list->addItems({tr("高亮 · 术语"), tr("下划线 · 结论")});
        else
            list->addItems({tr("阅读提纲"), tr("摘录与问题")});
        inspector->addTab(list, title);
    }
    document.inspector = inspector;
    document.navigation->setMinimumWidth(110);
    inspector->setMinimumWidth(136);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({180, 710, 210});
    return splitter;
}

void RibbonDemoWindow::buildFilePage()
{
    auto *panel = ribbonBar()->addCategoryPage(tr("文件"))->addPanel(tr("文档"));
    auto *open = command("openExample", tr("打开样例"), "folder-open", Scope::Always, [this] {
        const int row = qMax(0, m_books->currentRow());
        m_workspace->setCurrentIndex(row + 1);
        statusBar()->showMessage(tr("打开样例 · %1").arg(m_documents.at(size_t(row)).title), 3500);
    });
    open->setShortcut(QKeySequence::Open);
    panel->addLargeAction(open);
    panel->addSmallAction(command("save", tr("保存"), "save", Scope::Reading));

    auto *appearance = new QMenu(tr("外观"), this);
    auto *themes = appearance->addMenu(tr("主题"));
    auto *themeGroup = new QActionGroup(themes);
    const auto addTheme = [this, themes, themeGroup](const QString &title, pano::ThemeId theme, bool builtin) {
        auto *action = themes->addAction(title);
        action->setCheckable(true);
        themeGroup->addAction(action);
        action->setChecked(!builtin && theme == m_themeId);
        connect(action, &QAction::triggered, this, [this, theme, builtin] {
            m_themeId = theme;
            m_useBuiltinTheme = builtin;
            applyAppearance();
        });
    };
    for (const auto &theme : pano::ThemeManager::themes())
        addTheme(theme.name, theme.id, false);
    themes->addSeparator();
    addTheme(tr("SARibbon 浅色"), pano::ThemeId::ModernLight, true);
    addTheme(tr("SARibbon 深色"), pano::ThemeId::ModernDark, true);

    auto *fonts = appearance->addMenu(tr("字号"));
    auto *fontGroup = new QActionGroup(fonts);
    for (const int points : {11, 15}) {
        auto *action = fonts->addAction(tr("%1 pt").arg(points));
        action->setCheckable(true);
        action->setChecked(points == m_fontSize);
        fontGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, points] {
            m_fontSize = points;
            applyAppearance();
        });
    }
    appearance->menuAction()->setProperty("demoIcon", QStringLiteral("settings"));
    appearance->menuAction()->setToolTip(tr("外观"));
    ribbonBar()->rightButtonGroup()->addMenuAction(appearance);
}

void RibbonDemoWindow::buildLibraryPage()
{
    auto *page = ribbonBar()->addCategoryPage(tr("书库"));
    auto *manage = page->addPanel(tr("书籍与书架"));
    manage->addLargeAction(command("import", tr("导入"), "folder-input", Scope::Library));
    manage->addSmallAction(command("newShelf", tr("新建书架"), "folder-plus", Scope::Library));

    auto *view = page->addPanel(tr("书库视图"));
    auto *cover = command("coverView", tr("封面"), "layout-grid", Scope::Library);
    auto *list = command("listView", tr("列表"), "list", Scope::Library);
    auto *modes = new QActionGroup(this);
    for (auto *action : {cover, list}) {
        action->setCheckable(true);
        modes->addAction(action);
        view->addSmallAction(action);
    }
    cover->setChecked(true);
    connect(modes, &QActionGroup::triggered, this, [this, cover](QAction *action) {
        const bool covers = action == cover;
        m_books->setViewMode(covers ? QListView::IconMode : QListView::ListMode);
        m_books->setFlow(covers ? QListView::LeftToRight : QListView::TopToBottom);
        m_books->setWrapping(covers);
        m_books->setGridSize(covers ? QSize(148, 78) : QSize());
        m_books->setIconSize(covers ? QSize(32, 32) : QSize(18, 18));
    });
}

void RibbonDemoWindow::buildReadingPage()
{
    auto *page = ribbonBar()->addCategoryPage(tr("阅读"));
    auto *navigation = page->addPanel(tr("页码"));
    m_previous = command("previousPage", tr("上一页"), "arrow-left", Scope::Reading, [this] {
        setPage(m_pageInput->value() - 1);
    });
    m_next = command("nextPage", tr("下一页"), "arrow-right", Scope::Reading, [this] {
        setPage(m_pageInput->value() + 1);
    });
    navigation->addSmallAction(m_previous);
    navigation->addSmallAction(m_next);

    m_pageInput = new QSpinBox(this);
    m_pageInput->setObjectName(QStringLiteral("demoPageInput"));
    m_pageInput->setAccessibleName(tr("页码"));
    m_pageInput->setPrefix(tr("第 "));
    m_pageInput->setSuffix(tr(" 页"));
    m_pageInput->setKeyboardTracking(false);
    m_pageInput->setRange(1, m_documents[0].pageCount);
    navigation->addSmallWidget(m_pageInput);
    connect(m_pageInput, &QSpinBox::valueChanged, this, &RibbonDemoWindow::setPage);

    auto *geometry = page->addPanel(tr("页面显示"));
    m_zoomInput = new QComboBox(this);
    m_zoomInput->setObjectName(QStringLiteral("demoZoomInput"));
    m_zoomInput->setAccessibleName(tr("缩放"));
    m_zoomInput->addItems(zoomOptions);
    geometry->addSmallWidget(m_zoomInput);
    connect(m_zoomInput, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (auto *document = activeDocument()) {
            document->zoom = index;
            syncWorkspace();
        }
    });
    auto *layout = new QMenu(tr("页面布局"), this);
    m_layoutMenu = layout->menuAction();
    m_layoutMenu->setProperty("demoIcon", QStringLiteral("layout-grid"));
    auto *layouts = new QActionGroup(layout);
    const QStringList layoutNames{tr("单页"), tr("连续单页"), tr("双页"), tr("连续双页")};
    for (const QString &name : layoutNames) {
        auto *action = layout->addAction(name);
        action->setCheckable(true);
        action->setData(m_layoutActions.size());
        m_layoutActions.append(action);
        layouts->addAction(action);
    }
    connect(layouts, &QActionGroup::triggered, this, [this](QAction *action) {
        if (auto *document = activeDocument()) {
            document->layout = action->data().toInt();
            syncWorkspace();
        }
    });
    geometry->addLargeMenu(layout);
    geometry->addSmallAction(command("rotate", tr("顺时针旋转"), "rotate-cw", Scope::Reading, [this] {
        if (auto *document = activeDocument()) {
            document->rotation = (document->rotation + 90) % 360;
            syncWorkspace();
        }
    }));

    auto *panels = page->addPanel(tr("工作区"));
    auto *outline = command("showNavigation", tr("文档导航"), "panel-left-close", Scope::Reading);
    auto *inspector = command("showInspector", tr("标注与笔记"), "panel-right-open", Scope::Reading);
    for (auto *action : {outline, inspector}) {
        action->setCheckable(true);
        action->setChecked(true);
        panels->addSmallAction(action);
    }
    connect(outline, &QAction::toggled, this, [this](bool on) {
        for (auto &document : m_documents)
            document.navigation->setVisible(on);
    });
    connect(inspector, &QAction::toggled, this, [this](bool on) {
        for (auto &document : m_documents)
            document.inspector->setVisible(on);
    });
    auto *find = command("findOutline", tr("查找目录"), "search", Scope::Reading, [this, outline] {
        if (auto *document = activeDocument()) {
            outline->setChecked(true);
            document->search->setFocus();
            document->search->selectAll();
            statusBar()->showMessage(tr("查找目录"), 2500);
        }
    });
    find->setShortcut(QKeySequence::Find);
    panels->addLargeAction(find);

    auto *fullscreen = command("fullscreen", tr("全屏"), "maximize", Scope::Always,
                               [this] { toggleFullscreen(); });
    fullscreen->setShortcut(Qt::Key_F11);
    panels->addSmallAction(fullscreen);
    m_exitFullscreen = command("exitFullscreen", tr("退出全屏"), "minimize", Scope::Always,
                              [this] { toggleFullscreen(); });
    m_exitFullscreen->setShortcut(Qt::Key_Escape);
    m_exitFullscreen->setEnabled(false);
}

void RibbonDemoWindow::buildAnnotationPage()
{
    auto *page = ribbonBar()->addCategoryPage(tr("标注"));
    auto *tools = page->addPanel(tr("选择与绘制"));
    auto *toolGroup = new QActionGroup(this);

    const auto tool = [this, toolGroup](const char *id, const QString &text, const char *icon,
                                        const QKeySequence &shortcut = {}) {
        auto *action = command(id, text, icon, Scope::Reading);
        action->setCheckable(true);
        action->setShortcut(shortcut);
        toolGroup->addAction(action);
        return action;
    };
    m_tool = tool("selectTool", tr("选择"), "mouse-pointer-2", Qt::Key_V);
    m_tool->setChecked(true);
    tools->addLargeAction(m_tool);
    tools->addSmallAction(tool("textTool", tr("文本"), "text-cursor", Qt::Key_T));

    auto *lineMenu = new QMenu(tr("线工具"), this);
    const QList<QAction *> lines{
        tool("lineTool", tr("直线"), "annotation-line", Qt::Key_L),
        tool("arrowTool", tr("箭头"), "arrow-up-right"),
        tool("polylineTool", tr("折线"), "annotation-polyline")
    };
    lineMenu->addActions(lines);
    auto *lineButton = command("lineButton", lines.first()->text(), "annotation-line",
                               Scope::Reading, [] {});
    lineButton->setCheckable(true);
    lineButton->setMenu(lineMenu);
    lineButton->setData(QVariant::fromValue(lines.first()));
    tools->addLargeAction(lineButton, QToolButton::MenuButtonPopup);
    connect(lineButton, &QAction::triggered, this, [lineButton] {
        lineButton->data().value<QAction *>()->trigger();
    });
    tools->addSmallAction(tool("shapeTool", tr("矩形"), "square"));
    tools->addSmallAction(tool("pencilTool", tr("铅笔"), "pencil", Qt::Key_P));
    tools->addSmallAction(tool("eraserTool", tr("橡皮"), "eraser", Qt::Key_E));
    connect(toolGroup, &QActionGroup::triggered, this, [this, lines, lineButton](QAction *action) {
        m_tool = action;
        const bool lineSelected = lines.contains(action);
        lineButton->setChecked(lineSelected);
        if (lineSelected) {
            lineButton->setData(QVariant::fromValue(action));
            lineButton->setText(action->text());
            lineButton->setProperty("demoIcon", action->property("demoIcon"));
            lineButton->setIcon(action->icon());
        }
        syncWorkspace();
    });

    auto *colors = page->addPanel(tr("快捷颜色"));
    m_colors = new QWidget(this);
    auto *colorLayout = new QVBoxLayout(m_colors);
    colorLayout->setContentsMargins(4, 2, 4, 2);
    colorLayout->setSpacing(2);
    auto *swatches = new QHBoxLayout;
    swatches->setSpacing(2);
    colorLayout->addLayout(swatches);
    auto *current = muted({}, m_colors);
    current->setObjectName(QStringLiteral("demoCurrentColor"));
    colorLayout->addWidget(current);
    auto *group = new QButtonGroup(m_colors);
    int slot = 0;
    for (const auto *value : {"#F4D35E", "#E47F79", "#6AB49C", "#63A7D8",
                              "#9B8DCE", "#DDA76A", "#8895A5"}) {
        auto *button = new QToolButton(m_colors);
        button->setProperty("ribbonSwatch", true);
        button->setCheckable(true);
        button->setAccessibleName(tr("颜色 %1 · %2").arg(++slot).arg(QString::fromLatin1(value)));
        button->setToolTip(button->accessibleName());
        QPixmap sample(14, 14);
        sample.fill(QColor(QString::fromLatin1(value)));
        button->setIcon(QIcon(sample));
        button->setIconSize(QSize(14, 14));
        group->addButton(button);
        swatches->addWidget(button);
        connect(button, &QToolButton::toggled, current, [current, value](bool on) {
            if (on)
                current->setText(QString::fromLatin1(value));
        });
        button->setChecked(slot == 1);
    }
    colors->addLargeWidget(m_colors);
}

void RibbonDemoWindow::buildNotesPage()
{
    auto *page = ribbonBar()->addCategoryPage(tr("笔记"));
    auto *edit = page->addPanel(tr("笔记组织"));
    edit->addLargeAction(command("newNote", tr("新建笔记"), "sticky-note", Scope::Reading));
    edit->addSmallAction(command("newGroup", tr("新建分组"), "folder-plus", Scope::Reading));

    auto *read = page->addPanel(tr("阅读与导出"));
    read->addLargeAction(command("readNotes", tr("阅读笔记"), "book-open-text", Scope::Reading));
    read->addSmallAction(command("exportNotes", tr("导出"), "download", Scope::Reading));
}

void RibbonDemoWindow::buildRibbonControls()
{
    auto *controls = ribbonBar()->rightButtonGroup();
    auto *styles = new QMenu(tr("Ribbon 布局"), this);
    styles->menuAction()->setProperty("demoIcon", QStringLiteral("sliders-horizontal"));
    styles->menuAction()->setToolTip(tr("Ribbon 布局"));
    auto *styleGroup = new QActionGroup(styles);
    const auto addStyle = [this, styles, styleGroup](const QString &name, SARibbonBar::RibbonStyles style) {
        auto *action = styles->addAction(name);
        action->setCheckable(true);
        action->setChecked(ribbonBar()->currentRibbonStyle() == style);
        styleGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, style] {
            ribbonBar()->setRibbonStyle(style);
            ribbonBar()->setEnableShowPanelTitle(true);
            // Loose layout reserves an extra strip. Keep the native caption the only title.
            ribbonBar()->setTitleVisible(false);
        });
    };
    addStyle(tr("紧凑三行"), SARibbonBar::RibbonStyleCompactThreeRow);
    addStyle(tr("紧凑两行"), SARibbonBar::RibbonStyleCompactTwoRow);
    addStyle(tr("宽松三行"), SARibbonBar::RibbonStyleLooseThreeRow);
    controls->addMenuAction(styles);
    ribbonBar()->setEnableShowPanelTitle(true);
    auto *collapse = command("collapseRibbon", tr("折叠 Ribbon"), "chevron-down",
                             Scope::Always, [this] {
        ribbonBar()->setMinimumMode(!ribbonBar()->isMinimumMode());
    });
    collapse->setCheckable(true);
    controls->addAction(collapse);
    connect(ribbonBar(), &SARibbonBar::ribbonModeChanged, collapse, [this, collapse] {
        const bool folded = ribbonBar()->isMinimumMode();
        collapse->setChecked(folded);
        collapse->setToolTip(folded ? tr("展开 Ribbon") : tr("折叠 Ribbon"));
    });
}

RibbonDemoWindow::Document *RibbonDemoWindow::activeDocument()
{
    const int index = m_workspace->currentIndex();
    return index > 0 ? &m_documents.at(size_t(index - 1)) : nullptr;
}

void RibbonDemoWindow::syncWorkspace()
{
    auto *document = activeDocument();
    for (auto *action : m_libraryCommands)
        action->setEnabled(!document);
    for (auto *action : m_readingCommands)
        action->setEnabled(document);
    m_pageInput->setEnabled(document);
    m_zoomInput->setEnabled(document);
    m_layoutMenu->setEnabled(document);
    m_colors->setEnabled(document);

    if (!document) {
        m_context->setText(tr("书库 · 模拟工作区"));
        return;
    }

    const QSignalBlocker pageBlocker(m_pageInput);
    const QSignalBlocker zoomBlocker(m_zoomInput);
    m_pageInput->setMaximum(document->pageCount);
    m_pageInput->setValue(document->page);
    m_zoomInput->setCurrentIndex(document->zoom);
    m_previous->setEnabled(document->page > 1);
    m_next->setEnabled(document->page < document->pageCount);
    auto *layout = m_layoutActions.at(document->layout);
    layout->setChecked(true);
    document->pageSummary->setText(
        tr("布局：%1\n缩放：%2\n旋转：%3°").arg(layout->text(), zoomOptions.at(document->zoom))
                                            .arg(document->rotation));
    document->pageNumber->setText(tr("第 %1 / %2 页").arg(document->page).arg(document->pageCount));
    m_context->setText(tr("%1 · 第 %2 页 · %3").arg(document->title).arg(document->page).arg(m_tool->text()));
}

void RibbonDemoWindow::setPage(int page)
{
    if (auto *document = activeDocument()) {
        document->page = qBound(1, page, document->pageCount);
        syncWorkspace();
    }
}

void RibbonDemoWindow::toggleFullscreen()
{
    if (isFullScreen()) {
        setWindowState(m_windowedState);
        ribbonBar()->show();
        m_exitFullscreen->setEnabled(false);
        return;
    }
    m_windowedState = windowState();
    ribbonBar()->hide();
    m_exitFullscreen->setEnabled(true);
    showFullScreen();
}

void RibbonDemoWindow::applyAppearance()
{
    const auto colors = pano::ThemeManager::colors(m_themeId);
    const auto builtin = m_themeId == pano::ThemeId::ModernDark ? SARibbonTheme::RibbonThemeDark
                                                               : SARibbonTheme::RibbonThemeOffice2021Blue;
    m_theme.applyAppearance(m_themeId, m_fontSize);

    // Reapply the upstream base first, so switching back to a built-in palette
    // removes the previous overlay instead of accumulating window styles.
    setRibbonTheme(builtin);
    SA::applyRibbonTheme(this, ribbonBar(), builtin);
    QString qss = styleSheet();
    if (!m_useBuiltinTheme) {
        qss += QStringLiteral(R"(
SARibbonBar, SARibbonTabBar { background: %1; color: %2; }
SARibbonCategory, SARibbonPanel, SARibbonPanelLabel { background: %3; color: %2; }
SARibbonPanelLabel { color: %4; }
SARibbonTabBar::tab:!selected { background: %1; color: %4; }
SARibbonTabBar::tab:hover:!selected { background: %5; color: %2; }
SARibbonTabBar::tab:selected { background: %3; color: %2; border-bottom: 2px solid %6; }
SARibbonToolButton, SARibbonToolButton:disabled { background: %3; }
SARibbonToolButton { color: %2; }
SARibbonToolButton:disabled { color: %7; }
SARibbonToolButton:hover { background: %5; }
SARibbonToolButton:checked { background: %5; color: %2; border-bottom: 2px solid %6; }
SARibbonToolButton:pressed { background: %5; }
QMenu { background: %3; color: %2; }
QMenu::item:selected { background: %8; color: %9; }
)").arg(colors.window.name(), colors.text.name(), colors.panel.name(), colors.muted.name(),
         colors.hover.name(), colors.accent.name(), colors.disabled.name(),
         colors.selected.name(), colors.selectedText.name());
    }
    qss += QStringLiteral(R"(
QLabel[demoHeading="true"] { font-weight: 600; }
QFrame#mockPaper { background: %1; border: 1px solid %2; }
QToolButton[ribbonSwatch="true"] { min-width: 16px; min-height: 16px; padding: 2px; margin: 0; }
QToolButton[ribbonSwatch="true"]:checked { border: 2px solid %3; }
)").arg(colors.panel.name(), colors.border.name(), colors.accent.name());
    setStyleSheet(qss);

    for (auto *action : findChildren<QAction *>()) {
        const QString iconName = action->property("demoIcon").toString();
        if (!iconName.isEmpty())
            action->setIcon(commandIcon(iconName, colors.text));
    }

    const auto bookIcon = commandIcon(QStringLiteral("book-open-text"), colors.text);
    for (int row = 0; row < m_books->count(); ++row)
        m_books->item(row)->setIcon(bookIcon);

    // The embedded inputs inherit the current font. Recompute the compact
    // layout's fixed heights as well so the larger font can fit.
    const int lineHeight = fontMetrics().height();
    ribbonBar()->setTabBarHeight(qMax(30, lineHeight + 10));
    ribbonBar()->setPanelTitleHeight(qMax(20, lineHeight + 4));
    ribbonBar()->setMinimumMode(ribbonBar()->isMinimumMode());
}
