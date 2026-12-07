#include "app/MainWindow.h"

#include <QTabWidget>

#include <QActionGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

#include <SARibbonBar.h>
#include <SARibbonBarLayout.h>
#include <SARibbonButtonGroupWidget.h>
#include <SARibbonCategory.h>
#include <SARibbonCategoryLayout.h>
#include <SARibbonPanel.h>
#include <SARibbonPanelLayout.h>
#include <SARibbonStackedWidget.h>
#include <SARibbonTabBar.h>
#include <SARibbonThemeManager.h>
#include <SARibbonToolButton.h>

#include <algorithm>
#include <cmath>

#include "app/IconManager.h"
#include "app/LibraryView.h"
#include "app/ReaderWorkspace.h"
#include "common/PerformanceTrace.h"
#include "document/DocumentSession.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"
#include "settings/ThemeManager.h"

namespace pano {

namespace {

enum RibbonPage { File, Library, Reading, Markup, Notes };
using Tool = PdfView::Tool;

void setCommandIcon(QAction *action, const QString &name)
{
    action->setProperty("panoRibbonIcon", name);
    action->setIcon(IconManager::instance()->icon(name));
}

constexpr double MinZoom = 0.05;
constexpr double MaxZoom = 12.0;
constexpr int ZoomSliderSteps = 220;

int zoomToSlider(double zoom)
{
    return qRound(ZoomSliderSteps * std::log(zoom / MinZoom) / std::log(MaxZoom / MinZoom));
}

double sliderToZoom(int value)
{
    return MinZoom * std::pow(MaxZoom / MinZoom, double(value) / ZoomSliderSteps);
}

void addSmallActions(SARibbonPanel *panel, std::initializer_list<QAction *> actions)
{
    for (QAction *action : actions)
        panel->addSmallAction(action);
}

QToolButton *statusButton(QWidget *parent, QAction *action)
{
    auto *button = new QToolButton(parent);
    button->setDefaultAction(action);
    button->setAutoRaise(true);
    button->setIconSize(QSize(16, 16));
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

QString toolIconName(PdfView::Tool tool)
{
    switch (tool) {
    case PdfView::Tool::Select: return QStringLiteral("mouse-pointer-2");
    case PdfView::Tool::Hand: return QStringLiteral("hand");
    case PdfView::Tool::RegionSelect: return QStringLiteral("scan");
    case PdfView::Tool::TextSelect: return QStringLiteral("text-cursor");
    case PdfView::Tool::Highlight: return QStringLiteral("annotation-text-highlight");
    case PdfView::Tool::RegionHighlight: return QStringLiteral("annotation-region-highlight");
    case PdfView::Tool::Underline: return QStringLiteral("underline");
    case PdfView::Tool::StrikeOut: return QStringLiteral("strikethrough");
    case PdfView::Tool::Squiggly: return QStringLiteral("annotation-squiggly");
    case PdfView::Tool::Line: return QStringLiteral("annotation-line");
    case PdfView::Tool::ArrowSingle: return QStringLiteral("arrow-up-right");
    case PdfView::Tool::ArrowDouble: return QStringLiteral("move-diagonal");
    case PdfView::Tool::Polyline: return QStringLiteral("annotation-polyline");
    case PdfView::Tool::Polygon: return QStringLiteral("pentagon");
    case PdfView::Tool::Rectangle: return QStringLiteral("square");
    case PdfView::Tool::Ellipse: return QStringLiteral("circle");
    case PdfView::Tool::Pencil: return QStringLiteral("pencil");
    case PdfView::Tool::Highlighter: return QStringLiteral("highlighter");
    case PdfView::Tool::Eraser: return QStringLiteral("eraser");
    case PdfView::Tool::Note: return QStringLiteral("sticky-note");
    case PdfView::Tool::TextBox: return QStringLiteral("file-text");
    case PdfView::Tool::Image: return QStringLiteral("image-plus");
    case PdfView::Tool::Link: return QStringLiteral("link");
    default: return QStringLiteral("mouse-pointer-2");
    }
}

QString toolStableId(PdfView::Tool tool)
{
    switch (tool) {
    case PdfView::Tool::Select: return QStringLiteral("select");
    case PdfView::Tool::Hand: return QStringLiteral("hand");
    case PdfView::Tool::RegionSelect: return QStringLiteral("region");
    case PdfView::Tool::TextSelect: return QStringLiteral("text");
    case PdfView::Tool::Highlight: return QStringLiteral("text_highlight");
    case PdfView::Tool::RegionHighlight: return QStringLiteral("region_highlight");
    case PdfView::Tool::Underline: return QStringLiteral("underline");
    case PdfView::Tool::StrikeOut: return QStringLiteral("strikeout");
    case PdfView::Tool::Squiggly: return QStringLiteral("squiggly");
    case PdfView::Tool::Line: return QStringLiteral("line");
    case PdfView::Tool::ArrowSingle: return QStringLiteral("arrow_single");
    case PdfView::Tool::ArrowDouble: return QStringLiteral("arrow_double");
    case PdfView::Tool::Polyline: return QStringLiteral("polyline");
    case PdfView::Tool::Polygon: return QStringLiteral("polygon");
    case PdfView::Tool::Rectangle: return QStringLiteral("rectangle");
    case PdfView::Tool::Ellipse: return QStringLiteral("ellipse");
    case PdfView::Tool::Pencil: return QStringLiteral("pencil");
    case PdfView::Tool::Highlighter: return QStringLiteral("highlighter");
    case PdfView::Tool::Eraser: return QStringLiteral("eraser");
    case PdfView::Tool::Note: return QStringLiteral("note_point");
    case PdfView::Tool::TextBox: return QStringLiteral("text_box");
    case PdfView::Tool::Image: return QStringLiteral("image");
    case PdfView::Tool::Link: return QStringLiteral("link");
    default: return QString();
    }
}

} // namespace

QAction *MainWindow::ribbonAction(const QString &label, const QString &icon, bool reader,
                                 const std::function<void()> &run)
{
    auto *action = new QAction(label, this);
    if (!icon.isEmpty())
        setCommandIcon(action, icon);
    connect(action, &QAction::triggered, this, run);
    if (reader)
        m_readerActions.append(action);
    return action;
}

void MainWindow::buildRibbon()
{
    auto *bar = ribbonBar();
    bar->setObjectName(QStringLiteral("mainRibbon"));
    bar->setApplicationButton(nullptr);
    bar->setTitleVisible(false);
    bar->setRibbonStyle(SARibbonBar::RibbonStyleCompactThreeRow);
    bar->setTabDoubleClickToMinimumMode();
    bar->setEnableShowPanelTitle(true);
    bar->ribbonTabBar()->setExpanding(false);

    setCommandIcon(m_newLibraryAction, QStringLiteral("folder-plus"));
    setCommandIcon(m_openLibraryAction, QStringLiteral("folder-open"));
    setCommandIcon(m_importAction, QStringLiteral("file-plus"));
    setCommandIcon(m_saveAction, QStringLiteral("save"));
    setCommandIcon(m_closeTabAction, QStringLiteral("x"));
    setCommandIcon(m_quitAction, QStringLiteral("x"));
    setCommandIcon(m_settingsAction, QStringLiteral("settings"));
    setCommandIcon(m_undoAction, QStringLiteral("undo-2"));
    setCommandIcon(m_redoAction, QStringLiteral("redo-2"));
    setCommandIcon(m_deleteAction, QStringLiteral("trash-2"));
    setCommandIcon(m_editNoteAction, QStringLiteral("sticky-note"));
    for (QAction *action : m_toolActions) {
        const auto tool = Tool(action->data().toInt());
        setCommandIcon(action, toolIconName(tool));
        action->setObjectName(QStringLiteral("tool_") + toolStableId(tool));
        if (action->shortcut().isEmpty())
            action->setToolTip(action->text());
    }
    m_canvasShortcuts = {m_undoAction, m_redoAction, m_deleteAction, m_editNoteAction};

    auto *file = bar->addCategoryPage(tr("文件"));
    auto *libraries = file->addPanel(tr("书库与文件"));
    libraries->addLargeAction(m_newLibraryAction);
    libraries->addLargeAction(m_openLibraryAction, QToolButton::MenuButtonPopup);
    libraries->addLargeAction(m_importAction);
    auto *session = file->addPanel(tr("会话"));
    addSmallActions(session, {m_saveAction, m_closeTabAction, m_quitAction});
    auto *preferences = file->addPanel(tr("软件配置"));
    preferences->addLargeAction(m_settingsAction);
    auto *import = ribbonAction(tr("导入配置"), QStringLiteral("folder-open"), false,
                                [this] { importPreferences(); });
    auto *exportAction = ribbonAction(tr("导出配置"), QStringLiteral("download"), false,
                                      [this] { exportPreferences(); });
    const QString preferencesTip = tr(".panoconfig 包含外观、行为和工具预设，可按类别交换。");
    import->setToolTip(preferencesTip);
    exportAction->setToolTip(preferencesTip);
    addSmallActions(preferences, {import, exportAction});
    auto *help = file->addPanel(tr("帮助"));
    auto *manual = ribbonAction(tr("用户手册"), QStringLiteral("book-open-text"), false, [this] {
        openHelpDocument(tr("用户手册"), {QStringLiteral("docs/user/index.html"),
                                             QStringLiteral("docs/user/README.md")});
    });
    auto *licenses = ribbonAction(tr("开源许可"), QStringLiteral("file-text"), false, [this] {
        openHelpDocument(tr("开源许可"), {QStringLiteral("docs/THIRD_PARTY_NOTICES.md"),
                                             QStringLiteral("LICENSE")});
    });
    auto *project = ribbonAction(tr("项目主页"), QStringLiteral("external-link"), false,
                                 [this] { openProjectHome(); });
    addSmallActions(help, {manual, licenses, project});
    addSmallActions(help, {m_shortcutsAction, m_diagnosticsAction, m_aboutAction});

    buildLibraryRibbon(bar->addCategoryPage(tr("书库")));
    libraries->addLargeAction(m_libraryActions.value(int(LibraryView::Command::RestoreBackup)));
    buildReadingRibbon(bar->addCategoryPage(tr("阅读")));
    buildMarkupRibbon(bar->addCategoryPage(tr("标注")));
    buildNotesRibbon(bar->addCategoryPage(tr("笔记")));

    auto *quick = bar->rightButtonGroup();
    quick->setObjectName(QStringLiteral("ribbonQuickActions"));
    for (QAction *action : {m_saveAction, m_undoAction, m_redoAction, m_toolActions.first(),
                            m_settingsAction}) {
        quick->addAction(action);
    }
    m_ribbonFold = ribbonAction(tr("折叠 Ribbon"), QStringLiteral("chevron-down"), false, [bar] {
        bar->setMinimumMode(!bar->isMinimumMode());
    });
    m_ribbonFold->setObjectName(QStringLiteral("ribbonFoldAction"));
    m_ribbonFold->setCheckable(true);
    quick->addAction(m_ribbonFold);
    connect(bar, &SARibbonBar::ribbonModeChanged, this, [this, bar] {
        scheduleRibbonLayout();
        const bool collapsed = bar->isMinimumMode();
        m_ribbonFold->setChecked(collapsed);
        m_ribbonFold->setText(collapsed ? tr("展开 Ribbon") : tr("折叠 Ribbon"));
        m_ribbonFold->setToolTip(m_ribbonFold->text());
        if (!m_restoringRibbonMode && collapsed != m_settings->settings().ribbonCollapsed) {
            m_settings->setRibbonCollapsed(collapsed);
            persistWorkspace();
        }
    });
    bar->setMinimumMode(m_settings->settings().ribbonCollapsed);
    m_restoringRibbonMode = false;
    connect(bar, &SARibbonBar::currentRibbonTabChanged, this, [this, bar](int index) {
        if (m_ribbonScene == Reading && index >= Reading && index <= Notes)
            m_lastReaderRibbon = index;
        if (auto *category = bar->categoryByIndex(index))
            category->updateItemGeometry();
    });
    connect(bar, &SARibbonBar::panelLayoutModeChanged, this, &MainWindow::scheduleRibbonLayout);
}

void MainWindow::buildLibraryRibbon(SARibbonCategory *library)
{
    using L = LibraryView::Command;
    const auto command = [this](L id, const char *name, const QString &label, const char *icon) {
        auto *action = ribbonAction(label, QString::fromLatin1(icon), false, [this, id] {
            if (!currentWorkspace() || id == L::Information || id == L::RestoreBackup || id == L::Migration)
                m_libraryView->runCommand(id);
        });
        action->setObjectName(QStringLiteral("libraryAction_") + QString::fromLatin1(name));
        m_libraryActions.insert(int(id), action);
        return action;
    };
    const auto menu = [this](SARibbonPanel *panel, const QString &label, const char *icon,
                             std::initializer_list<QAction *> children) {
        auto *header = ribbonAction(label, QString::fromLatin1(icon), false, [] {});
        auto *popup = new QMenu(panel);
        QList<QAction *> actions;
        for (QAction *child : children) {
            popup->addAction(child);
            actions.append(child);
        }
        auto update = [header, actions] {
            header->setEnabled(std::any_of(actions.cbegin(), actions.cend(),
                [](QAction *action) { return action->isEnabled(); }));
        };
        for (QAction *child : actions)
            connect(child, &QAction::changed, header, update);
        header->setMenu(popup);
        panel->addSmallAction(header, QToolButton::InstantPopup);
        update();
    };
    auto *management = library->addPanel(tr("书库管理"));
    management->addLargeAction(m_newLibraryAction);
    management->addLargeAction(m_openLibraryAction, QToolButton::MenuButtonPopup);
    m_closeLibraryAction = ribbonAction(tr("关闭书库"), QStringLiteral("x"), false, [this] { closeLibrary(); });
    management->addSmallAction(m_closeLibraryAction);
    management->addSmallAction(command(L::Information, "information", tr("书库信息"), "info"));

    auto *books = library->addPanel(tr("书籍管理"));
    books->addLargeAction(m_importAction);
    books->addSmallAction(command(L::Open, "open", tr("阅读"), "book-open"));
    books->addSmallAction(command(L::Edit, "edit", tr("编辑信息"), "pen-line"));
    menu(books, tr("封面"), "images", {
        command(L::CustomCover, "customCover", tr("更换封面…"), "images"),
        command(L::RestoreCover, "restoreCover", tr("恢复 PDF 首页"), "undo-2")
    });
    menu(books, tr("收藏"), "star", {
        command(L::Favorite, "favorite", tr("收藏"), "star"),
        command(L::Unfavorite, "unfavorite", tr("取消收藏"), "star")
    });
    menu(books, tr("回收站"), "trash-2", {
        command(L::Trash, "trash", tr("移入回收站"), "trash-2"),
        command(L::Restore, "restore", tr("恢复"), "undo-2"),
        command(L::Delete, "delete", tr("永久删除"), "trash-2")
    });

    auto *organization = library->addPanel(tr("组织管理"));
    organization->addSmallAction(command(L::NewShelf, "newShelf", tr("新建书架"), "folder-plus"));
    menu(organization, tr("管理书架"), "folder", {
        command(L::RenameShelf, "renameShelf", tr("重命名…"), "pen-line"),
        command(L::MoveShelf, "moveShelf", tr("移动到…"), "folder-input"),
        command(L::DeleteShelf, "deleteShelf", tr("删除书架"), "trash-2")
    });
    menu(organization, tr("书架成员"), "list-tree", {
        command(L::AddToShelf, "addToShelf", tr("加入书架…"), "folder-plus"),
        command(L::RemoveFromShelf, "removeFromShelf", tr("移出书架…"), "folder")
    });
    menu(organization, tr("标签"), "bookmark", {
        command(L::AddTags, "addTags", tr("添加标签…"), "bookmark"),
        command(L::RemoveTags, "removeTags", tr("删除标签…"), "x")
    });
    organization->addSmallAction(command(L::ReadingState, "readingState", tr("阅读状态"), "check"));

    auto *sources = library->addPanel(tr("源文件管理"));
    sources->addSmallAction(command(L::Verify, "verify", tr("检查源文件"), "check"));
    sources->addSmallAction(command(L::Relocate, "relocate", tr("重新定位"), "search"));
    sources->addSmallAction(command(L::Convert, "convert", tr("转换存储模式"), "settings"));

    auto *exchange = library->addPanel(tr("数据交换"));
    exchange->addSmallAction(command(L::ImportPackage, "importPackage", tr("导入书籍包"), "folder-input"));
    exchange->addSmallAction(command(L::ExportPackage, "exportPackage", tr("导出书籍包"), "file-plus"));

    auto *backup = library->addPanel(tr("备份与迁移"));
    backup->addSmallAction(command(L::BackupLibrary, "backup", tr("备份书库"), "file-plus"));
    backup->addSmallAction(command(L::RestoreBackup, "restoreBackup", tr("恢复书库"), "folder-open"));
    backup->addSmallAction(command(L::Migration, "migration", tr("迁移或副本"), "folder-input"));

    auto *maintenance = library->addPanel(tr("数据维护"));
    menu(maintenance, tr("数据检查"), "search", {
        command(L::CheckLibrary, "checkLibrary", tr("检查书库…"), "search"),
        command(L::CheckBooks, "checkBooks", tr("检查所选书籍…"), "check"),
        command(L::Storage, "storage", tr("存储统计"), "info"),
        command(L::RefreshAssets, "refreshAssets", tr("刷新所选书籍的图片"), "images")
    });

    auto *views = library->addPanel(tr("视图"));
    auto *mode = new QActionGroup(this);
    for (QAction *action : {command(L::Covers, "covers", tr("封面"), "layout-grid"),
                            command(L::List, "list", tr("列表"), "list")}) {
        action->setCheckable(true);
        mode->addAction(action);
        views->addSmallAction(action);
    }
    views->addSmallAction(command(L::Sort, "sort", tr("排序"), "list-ordered"));
    views->addSmallAction(command(L::Filter, "filter", tr("筛选"), "search"));
}

void MainWindow::buildReadingRibbon(SARibbonCategory *page)
{
    const auto command = [this](const QString &label, const QString &icon, auto run) {
        return ribbonAction(label, icon, true, [this, run] {
            if (auto *workspace = currentWorkspace())
                std::invoke(run, workspace->view());
        });
    };
    auto *zoom = page->addPanel(tr("页面缩放"));
    setCommandIcon(m_zoomInAction, QStringLiteral("zoom-in"));
    setCommandIcon(m_zoomOutAction, QStringLiteral("zoom-out"));
    setCommandIcon(m_fitWidthAction, QStringLiteral("fit-width"));
    setCommandIcon(m_fitPageAction, QStringLiteral("maximize"));
    m_fitWidthAction->setCheckable(true);
    m_fitPageAction->setCheckable(true);
    addSmallActions(zoom, {m_zoomInAction, m_zoomOutAction,
                           command(tr("实际大小"), QStringLiteral("scan"), &PdfView::resetZoom),
                           m_fitWidthAction, m_fitPageAction});
    zoom->addSmallWidget(addZoomField(zoom));

    auto *rotation = page->addPanel(tr("旋转查看"));
    setCommandIcon(m_rotateAction, QStringLiteral("rotate-cw"));
    m_rotateAction->setText(tr("顺时针"));
    auto *rotateLeft = command(tr("逆时针"), QStringLiteral("rotate-ccw"),
                               [](PdfView *view) { view->rotateBy(-90); });
    rotateLeft->setToolTip(tr("逆时针旋转 90°"));
    rotation->addMediumAction(rotateLeft);
    rotation->addMediumAction(command(tr("旋转 180°"), QStringLiteral("rotate-half"),
                                      [](PdfView *view) { view->rotateBy(180); }));
    rotation->addMediumAction(m_rotateAction);
    auto *resetRotation = command(tr("恢复 0°"), QStringLiteral("rotate-reset"),
                                  [](PdfView *view) { view->setRotation(0); });
    resetRotation->setToolTip(tr("恢复至原始方向（0°）"));
    rotation->addMediumAction(resetRotation);
    if (auto *button = rotation->actionToRibbonToolButton(m_rotateAction))
        button->setObjectName(QStringLiteral("readerRotateButton"));

    auto *layout = page->addPanel(tr("页面布局"));
    const auto applyLayout = [this](PdfView *view) {
        const bool facing = m_facingPages->isChecked();
        const bool continuous = m_continuous->isChecked();
        view->setLayoutMode(facing ? (continuous ? PageLayoutMode::ContinuousFacing : PageLayoutMode::FacingPages)
                                   : (continuous ? PageLayoutMode::ContinuousSingle : PageLayoutMode::SinglePage));
    };
    m_singlePage = command(tr("单页"), QStringLiteral("file-text"), applyLayout);
    m_facingPages = command(tr("双页"), QStringLiteral("book-open"), applyLayout);
    m_continuous = command(tr("连续阅读"), QStringLiteral("list"), applyLayout);
    m_firstPageAlone = command(tr("首页单独显示"), QStringLiteral("layout-cover"), [this](PdfView *view) {
        view->setFirstPageAlone(m_firstPageAlone->isChecked());
    });
    for (auto *action : {m_singlePage, m_facingPages, m_continuous, m_firstPageAlone})
        action->setCheckable(true);
    auto *pageMode = new QActionGroup(this);
    pageMode->addAction(m_singlePage);
    pageMode->addAction(m_facingPages);
    for (auto *action : {m_singlePage, m_facingPages, m_continuous, m_firstPageAlone})
        layout->addMediumAction(action);

    auto *navigation = page->addPanel(tr("页面导航"));
    m_firstPage = command(tr("首页"), QStringLiteral("chevrons-left"), [](PdfView *view) { view->goToPage(0); });
    m_prevPage = command(tr("上一页"), QStringLiteral("chevron-left"), [](PdfView *view) { view->navigatePageStep(-1, true); });
    m_nextPage = command(tr("下一页"), QStringLiteral("chevron-right"), [](PdfView *view) { view->navigatePageStep(1, true); });
    m_lastPage = command(tr("末页"), QStringLiteral("chevrons-right"), [](PdfView *view) { view->goToPage(view->pageCount() - 1); });
    for (auto *action : {m_firstPage, m_lastPage, m_prevPage, m_nextPage})
        navigation->addMediumAction(action);
    auto *pageInput = new QWidget(navigation);
    auto *pageLayout = new QHBoxLayout(pageInput);
    pageLayout->setContentsMargins(6, 0, 6, 0);
    pageLayout->addWidget(addPageField(pageInput), 0, Qt::AlignVCenter);
    pageLayout->addWidget(m_pageFields.last().total, 0, Qt::AlignVCenter);
    navigation->addLargeWidget(pageInput);
    navigation->addSeparator();
    const auto workspaceAction = [this](const QString &text, const QString &icon, auto run) {
        return ribbonAction(text, icon, true, [this, run] {
            if (auto *workspace = currentWorkspace())
                std::invoke(run, workspace);
        });
    };
    m_back = workspaceAction(tr("导航后退"), QStringLiteral("arrow-left"), &ReaderWorkspace::navigateBack);
    m_forward = workspaceAction(tr("导航前进"), QStringLiteral("arrow-right"), &ReaderWorkspace::navigateForward);
    m_back->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    m_forward->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    navigation->addMediumAction(m_back);
    navigation->addMediumAction(m_forward);

    auto *aux = page->addPanel(tr("阅读辅助"));
    auto *find = workspaceAction(tr("全文查找"), QStringLiteral("search"), &ReaderWorkspace::openSearchPanel);
    auto *bookmark = workspaceAction(tr("添加书签"), QStringLiteral("bookmark"), &ReaderWorkspace::addBookmarkHere);
    find->setShortcut(QKeySequence::Find);
    bookmark->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    // These shortcuts also apply when a reader sidebar has focus.
    for (auto *action : {m_back, m_forward, bookmark})
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    for (auto *action : {m_back, m_forward, find, bookmark}) {
        action->setToolTip(tr("%1 (%2)").arg(action->text(), action->shortcut().toString(QKeySequence::NativeText)));
    }
    m_workspaceShortcuts = {m_back, m_forward, bookmark};
    addAction(find);
    aux->addMediumAction(find);
    aux->addMediumAction(bookmark);

    auto *interaction = page->addPanel(tr("交互工具"));
    addSmallActions(interaction, {toolAction(Tool::Hand), toolAction(Tool::RegionSelect),
                                  toolAction(Tool::TextSelect)});

    auto *workspace = page->addPanel(tr("工作区"));
    m_leftSidebar = workspaceAction(tr("左侧栏"), QStringLiteral("panel-left-close"), [this](ReaderWorkspace *view) {
        view->setSidebarVisible(true, m_leftSidebar->isChecked());
    });
    m_rightSidebar = workspaceAction(tr("右侧栏"), QStringLiteral("panel-right-close"), [this](ReaderWorkspace *view) {
        view->setSidebarVisible(false, m_rightSidebar->isChecked());
    });
    m_leftSidebar->setCheckable(true);
    m_rightSidebar->setCheckable(true);
    setCommandIcon(m_fullscreenAction, QStringLiteral("maximize"));
    addSmallActions(workspace, {m_leftSidebar, m_rightSidebar, m_fullscreenAction});
}

void MainWindow::buildMarkupRibbon(SARibbonCategory *page)
{
    auto *text = page->addPanel(tr("文字"));
    addSmallActions(text, {toolAction(Tool::Highlight), toolAction(Tool::RegionHighlight),
                           toolAction(Tool::Underline),
                           toolAction(Tool::StrikeOut), toolAction(Tool::Squiggly)});
    auto *draw = page->addPanel(tr("绘图"));
    addSmallActions(draw, {toolAction(Tool::Line), toolAction(Tool::Polyline),
                           toolAction(Tool::Rectangle), toolAction(Tool::ArrowSingle),
                           toolAction(Tool::ArrowDouble), toolAction(Tool::Ellipse), toolAction(Tool::Polygon)});

    auto *brush = page->addPanel(tr("画笔"));
    addSmallActions(brush, {toolAction(Tool::Pencil), toolAction(Tool::Highlighter),
                            toolAction(Tool::Eraser)});
    auto *notes = page->addPanel(tr("注释与附件"));
    auto *capture = ribbonAction(tr("截图笔记"), QStringLiteral("scan"), true, [this] {
        if (auto *workspace = currentWorkspace())
            workspace->startRegionCapture();
    });
    m_formatPanel = ribbonAction(tr("对象格式"), QStringLiteral("settings"), true, [this] {
        if (auto *workspace = currentWorkspace())
            workspace->showFormatPanel();
    });
    addSmallActions(notes, {toolAction(Tool::Note), capture, toolAction(Tool::TextBox),
                            toolAction(Tool::Link), toolAction(Tool::Image)});
    addSmallActions(page->addPanel(tr("对象操作")), {m_formatPanel, m_editNoteAction, m_deleteAction});
    m_colorsHost = new QStackedWidget(page);
    m_styleHost = new QStackedWidget(page);
    // Hold each group's width while its fields or active document change.
    m_colorsHost->setMinimumWidth(175);
    m_styleHost->setMinimumWidth(390);
    m_colorsPanel = page->addPanel(tr("快捷颜色"));
    m_colorsPanel->setObjectName(QStringLiteral("ribbonQuickColorsPanel"));
    m_colorsPanel->addLargeWidget(m_colorsHost);
    m_stylePanel = page->addPanel(tr("工具样式"));
    m_stylePanel->setObjectName(QStringLiteral("ribbonToolStylePanel"));
    m_stylePanel->addLargeWidget(m_styleHost);
}

QAction *MainWindow::toolAction(PdfView::Tool tool) const
{
    for (auto *action : m_toolActions) {
        if (action->data().toInt() == int(tool))
            return action;
    }
    return nullptr;
}

void MainWindow::buildNotesRibbon(SARibbonCategory *page)
{
    using N = ReaderWorkspace::NoteCommand;
    const auto noteAction = [this](SARibbonPanel *panel, N command, const QString &text, const QString &icon) {
        auto *action = ribbonAction(text, icon, false, [this, command] {
            if (auto *workspace = currentWorkspace())
                workspace->runNoteCommand(command);
        });
        m_noteActions.insert(int(command), action);
        panel->addSmallAction(action);
    };
    auto *manage = page->addPanel(tr("笔记管理"));
    noteAction(manage, N::NewNote, tr("新建笔记"), QStringLiteral("file-plus"));
    noteAction(manage, N::Edit, tr("编辑笔记"), QStringLiteral("pen-line"));
    noteAction(manage, N::Rename, tr("重命名"), QStringLiteral("pen-line"));
    noteAction(manage, N::Delete, tr("删除"), QStringLiteral("trash-2"));
    auto *structure = page->addPanel(tr("结构组织"));
    noteAction(structure, N::NewGroup, tr("新建分组"), QStringLiteral("folder-plus"));
    noteAction(structure, N::Move, tr("移动到…"), QStringLiteral("folder-input"));
    noteAction(structure, N::Up, tr("上移"), QStringLiteral("arrow-up"));
    noteAction(structure, N::Down, tr("下移"), QStringLiteral("arrow-down"));
    auto *link = page->addPanel(tr("关联与定位"));
    noteAction(link, N::Link, tr("关联标注"), QStringLiteral("link"));
    noteAction(link, N::Unlink, tr("解除关联"), QStringLiteral("unlink"));
    noteAction(link, N::Locate, tr("定位原文"), QStringLiteral("scan"));
    auto *browse = page->addPanel(tr("笔记浏览"));
    noteAction(browse, N::Browse, tr("笔记树"), QStringLiteral("list"));
    noteAction(browse, N::Find, tr("查找笔记"), QStringLiteral("search"));
    noteAction(browse, N::Preview, tr("笔记预览"), QStringLiteral("file-text"));
    auto *report = page->addPanel(tr("阅读报告"));
    noteAction(report, N::ReviewBook, tr("整书阅读"), QStringLiteral("book-open"));
    noteAction(report, N::ReviewGroup, tr("当前分组"), QStringLiteral("folder"));
    noteAction(report, N::ReviewNote, tr("当前笔记"), QStringLiteral("sticky-note"));
    auto *exportPanel = page->addPanel(tr("导出"));
    noteAction(exportPanel, N::ReportZip, tr("导出阅读报告"), QStringLiteral("download"));
    noteAction(exportPanel, N::Markdown, tr("导出当前笔记"), QStringLiteral("file-text"));
    noteAction(exportPanel, N::BookMarkdown, tr("导出笔记树"), QStringLiteral("folder"));
    noteAction(exportPanel, N::Json, tr("导出 JSON"), QStringLiteral("download"));
}

void MainWindow::bindWorkspace(ReaderWorkspace *workspace)
{
    if (m_activeWorkspace == workspace)
        return;
    if (ReaderWorkspace *old = m_activeWorkspace) {
        if (m_fullscreen)
            toggleFullscreen();
        old->leaveWorkspace();
        for (auto *action : m_toolActions)
            old->view()->removeAction(action);
        for (auto *action : m_canvasShortcuts)
            old->view()->removeAction(action);
        for (auto *action : m_workspaceShortcuts)
            old->removeAction(action);
        for (auto *host : {m_colorsHost, m_styleHost}) {
            QWidget *controls = host->currentWidget();
            host->removeWidget(controls);
            controls->setParent(old);
            controls->hide();
        }
    }
    for (const auto &field : m_pageFields)
        field.edit->setModified(false);
    for (auto *edit : m_zoomFields)
        edit->setModified(false);
    m_activeWorkspace = workspace;
    if (!workspace)
        return;
    for (auto *action : m_toolActions)
        workspace->view()->addAction(action);
    for (auto *action : m_canvasShortcuts)
        workspace->view()->addAction(action);
    for (auto *action : m_workspaceShortcuts)
        workspace->addAction(action);
    workspace->reloadToolPreset();
    m_colorsHost->addWidget(workspace->quickColorsWidget());
    m_styleHost->addWidget(workspace->toolStyleWidget());
}

void MainWindow::updateRibbonState()
{
    auto *workspace = currentWorkspace();
    auto *view = workspace ? workspace->view() : nullptr;
    const bool libraryOpen = m_manager->isOpen();
    const bool libraryActive = m_tabs->currentIndex() == 0;
    const int scene = view ? Reading : (libraryOpen ? Library : File);
    m_closeLibraryAction->setEnabled(libraryOpen && !m_libraryView->isBusy());
    if (m_ribbonScene != scene) {
        auto *bar = ribbonBar();
        auto *tabs = bar->ribbonTabBar();
        const QSignalBlocker blocker(tabs);
        for (int index = Reading; index <= Notes; ++index)
            tabs->setTabEnabled(index, view != nullptr);
        m_ribbonScene = scene;
        // Tab enabling may change QTabBar's current index while its signals are blocked.
        // Raise the corresponding category explicitly to synchronize its stack.
        const int index = view ? m_lastReaderRibbon : scene;
        bar->setCurrentIndex(index);
        bar->categoryByIndex(index)->updateItemGeometry();
    }
    for (auto it = m_libraryActions.cbegin(); it != m_libraryActions.cend(); ++it) {
        const auto command = LibraryView::Command(it.key());
        const bool global = command == LibraryView::Command::Information
            || command == LibraryView::Command::RestoreBackup || command == LibraryView::Command::Migration;
        it.value()->setEnabled((libraryActive || global) && m_libraryView->canRunCommand(command));
    }
    m_libraryActions.value(int(LibraryView::Command::Covers))->setChecked(m_libraryView->coverView());
    m_libraryActions.value(int(LibraryView::Command::List))->setChecked(!m_libraryView->coverView());
    for (auto *action : m_readerActions)
        action->setEnabled(view != nullptr);
    for (auto it = m_noteActions.cbegin(); it != m_noteActions.cend(); ++it) {
        it.value()->setEnabled(workspace
            && workspace->canRunNoteCommand(ReaderWorkspace::NoteCommand(it.key())));
    }

    if (view) {
        if (auto *action = toolAction(view->tool()))
            action->setChecked(true);
        else {
            const bool exclusive = m_toolGroup->isExclusive();
            m_toolGroup->setExclusive(false);
            if (auto *action = m_toolGroup->checkedAction())
                action->setChecked(false);
            m_toolGroup->setExclusive(exclusive);
        }
    }
    const bool showColors = workspace && workspace->hasQuickColors();
    const bool showStyle = workspace && workspace->hasToolStyle();
    if (m_colorsPanel->isHidden() == showColors || m_stylePanel->isHidden() == showStyle) {
        m_colorsPanel->setVisible(showColors);
        m_stylePanel->setVisible(showStyle);
        auto *markup = ribbonBar()->categoryByIndex(Markup);
        markup->updateItemGeometry();
        // Dropping a panel can put the existing scroll offset past the new end.
        if (auto *layout = qobject_cast<SARibbonCategoryLayout *>(markup->layout())) {
            layout->setScrollPosition(layout->scrollPosition());
            layout->doLayout();
        }
    }

    m_back->setEnabled(workspace && workspace->canNavigateBack());
    m_forward->setEnabled(workspace && workspace->canNavigateForward());
    const int page = view ? view->currentPage() : 0;
    const int last = view ? view->pageCount() - 1 : 0;
    m_firstPage->setEnabled(view && page > 0);
    const auto spread = view ? view->layout().spreadPages(page) : QVector<int>();
    m_prevPage->setEnabled(view && (spread.isEmpty() ? page : spread.first()) > 0);
    m_nextPage->setEnabled(view && (spread.isEmpty() ? page : spread.last()) < last);
    m_lastPage->setEnabled(view && page < last);
    const bool facing = view && view->layout().isFacing();
    m_singlePage->setChecked(view && !facing);
    m_facingPages->setChecked(facing);
    m_continuous->setChecked(view && view->layout().isContinuous());
    m_firstPageAlone->setEnabled(facing);
    m_firstPageAlone->setChecked(view && view->firstPageAlone());
    m_leftSidebar->setChecked(workspace && workspace->sidebarVisible(true));
    m_rightSidebar->setChecked(workspace && workspace->sidebarVisible(false));
    m_formatPanel->setEnabled(view && !view->selectedAnnotationId().isEmpty());
    m_fitWidthAction->setChecked(view && view->zoomMode() == ZoomMode::FitWidth);
    m_fitPageAction->setChecked(view && view->zoomMode() == ZoomMode::FitPage);
    m_rotateAction->setToolTip(view ? tr("顺时针旋转 90° (Ctrl+R) · 当前 %1°").arg(view->rotation())
                                    : tr("顺时针旋转 90° (Ctrl+R)"));
}

QLineEdit *MainWindow::addPageField(QWidget *parent)
{
    auto *edit = new QLineEdit(parent);
    edit->setObjectName(QStringLiteral("ribbonPageEdit"));
    edit->setAccessibleName(tr("页码"));
    edit->setAlignment(Qt::AlignCenter);
    edit->setFixedWidth(fontMetrics().horizontalAdvance(QStringLiteral("000000")) + 14);
    edit->setMaxLength(7);
    auto *total = new QLabel(parent);
    m_pageFields.append({edit, total});
    connect(edit, &QLineEdit::returnPressed, this, [this, edit] {
        edit->setModified(false);
        bool ok = false;
        const int page = edit->text().trimmed().toInt(&ok);
        if (auto *session = currentSession(); session && ok && page >= 1 && page <= session->view()->pageCount())
            session->view()->goToPage(page - 1);
        updateSessionStatus();
    });
    connect(edit, &QLineEdit::editingFinished, this, [this, edit] {
        edit->setModified(false);
        updateSessionStatus();
    });
    return edit;
}

QLineEdit *MainWindow::addZoomField(QWidget *parent)
{
    auto *edit = new QLineEdit(parent);
    edit->setObjectName(QStringLiteral("readerZoomEdit"));
    edit->setAccessibleName(tr("缩放比例"));
    edit->setAlignment(Qt::AlignCenter);
    edit->setFixedWidth(fontMetrics().horizontalAdvance(QStringLiteral("0000.0%")) + 14);
    m_zoomFields.append(edit);
    connect(edit, &QLineEdit::returnPressed, this, [this, edit] {
        edit->setModified(false);
        QString text = edit->text().trimmed();
        if (text.endsWith(QLatin1Char('%')))
            text.chop(1);
        bool ok = false;
        const double zoom = text.toDouble(&ok) / 100.0;
        if (auto *session = currentSession(); session && ok && zoom >= MinZoom && zoom <= MaxZoom)
            session->view()->setZoom(zoom);
        updateSessionStatus();
    });
    connect(edit, &QLineEdit::editingFinished, this, [this, edit] {
        edit->setModified(false);
        updateSessionStatus();
    });
    return edit;
}

void MainWindow::buildStatusBar()
{
    auto *bar = statusBar();
    bar->setObjectName(QStringLiteral("sharedReaderStatusBar"));
    bar->setSizeGripEnabled(false);
    auto *content = new QWidget(bar);
    auto *row = new QHBoxLayout(content);
    row->setContentsMargins(6, 2, 6, 2);
    row->setSpacing(8);
    const auto controls = [content, row](QWidget *&group) {
        group = new QWidget(content);
        auto *layout = new QHBoxLayout(group);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);
        row->addWidget(group);
        return layout;
    };
    auto *navigation = controls(m_statusNavigation);
    for (auto *action : {m_leftSidebar, m_firstPage, m_prevPage})
        navigation->addWidget(statusButton(m_statusNavigation, action));
    auto *page = addPageField(m_statusNavigation);
    page->setObjectName(QStringLiteral("readerPageEdit"));
    navigation->addWidget(page);
    navigation->addWidget(m_pageFields.last().total);
    for (auto *action : {m_nextPage, m_lastPage})
        navigation->addWidget(statusButton(m_statusNavigation, action));

    m_statusLabel = new QLabel(content);
    m_statusLabel->setObjectName(QStringLiteral("readerSessionStatus"));
    m_statusLabel->setProperty("role", "muted");
    row->addWidget(m_statusLabel);
    m_feedbackLabel = new QLabel(content);
    m_feedbackLabel->setTextFormat(Qt::PlainText);
    m_feedbackLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(m_feedbackLabel, 3);
    m_feedbackTimer = new QTimer(this);
    m_feedbackTimer->setSingleShot(true);
    m_feedbackTimer->setInterval(5000);
    connect(m_feedbackTimer, &QTimer::timeout, this, [this] { setStatus({}); });

    auto *zoom = controls(m_statusZoom);
    for (auto *action : {m_fitWidthAction, m_fitPageAction, m_zoomOutAction})
        zoom->addWidget(statusButton(m_statusZoom, action));
    m_zoomSlider = new QSlider(Qt::Horizontal, m_statusZoom);
    m_zoomSlider->setObjectName(QStringLiteral("readerZoomSlider"));
    m_zoomSlider->setRange(0, ZoomSliderSteps);
    m_zoomSlider->setMaximumWidth(120);
    m_zoomSlider->setAccessibleName(tr("缩放"));
    zoom->addWidget(m_zoomSlider, 1);
    const auto applyZoom = [this](int value) {
        if (auto *session = currentSession())
            session->view()->setZoom(sliderToZoom(value));
    };
    connect(m_zoomSlider, &QSlider::valueChanged, this, applyZoom);
    connect(m_zoomSlider, &QSlider::sliderMoved, this, [this, applyZoom](int value) {
        if (const auto *session = currentSession(); session && session->view()->zoomMode() != ZoomMode::Fixed)
            applyZoom(value);
    });
    zoom->addWidget(statusButton(m_statusZoom, m_zoomInAction));
    zoom->addWidget(addZoomField(m_statusZoom));
    zoom->addWidget(statusButton(m_statusZoom, m_fullscreenAction));
    zoom->addWidget(statusButton(m_statusZoom, m_rightSidebar));
    bar->addPermanentWidget(content, 1);
}

void MainWindow::updateSessionStatus()
{
    const auto *session = currentSession();
    const auto *view = session ? session->view() : nullptr;
    m_statusNavigation->setVisible(view != nullptr);
    m_statusZoom->setVisible(view != nullptr);
    for (const auto &field : m_pageFields) {
        const QSignalBlocker blocker(field.edit);
        field.edit->setEnabled(view);
        if (!field.edit->hasFocus() || !field.edit->isModified()) {
            const QString text = view ? QString::number(view->currentPage() + 1) : QString();
            if (field.edit->text() != text)
                field.edit->setText(text);
        }
        field.total->setText(view ? QStringLiteral("/ %1").arg(view->pageCount()) : QString());
    }
    for (auto *edit : m_zoomFields) {
        const QSignalBlocker blocker(edit);
        edit->setEnabled(view);
        if (!edit->hasFocus() || !edit->isModified()) {
            const QString text = view ? tr("%1%").arg(view->zoom() * 100, 0, 'f', 1) : QString();
            if (edit->text() != text)
                edit->setText(text);
        }
    }
    const QSignalBlocker blocker(m_zoomSlider);
    m_zoomSlider->setEnabled(view);
    m_zoomSlider->setValue(view ? zoomToSlider(view->zoom()) : 0);
    const QStringList warnings = session ? session->readingSaveWarnings() : QStringList{};
    if (!warnings.isEmpty()) {
        m_statusLabel->setText(tr("阅读记录保存失败"));
        QStringList details = warnings;
        if (!session->canEditReadingData())
            details.append(tr("标注与笔记受保护：%1").arg(session->readingProtection()));
        else if (session->isDirty())
            details.append(tr("标注、笔记或书签尚未保存。"));
        m_statusLabel->setToolTip(details.join(QLatin1Char('\n')));
        return;
    }
    if (view && !session->canEditReadingData()) {
        m_statusLabel->setText(tr("标注与笔记受保护"));
        m_statusLabel->setToolTip(session->readingProtection());
        return;
    }
    if (view)
        m_statusLabel->setText(tr("%1 · %2").arg(PdfView::toolDisplayName(view->tool()),
                                                session->isDirty() ? tr("未保存") : tr("已保存")));
    else if (m_tabs->currentIndex() > 0)
        m_statusLabel->setText(tr("打开书籍"));
    else
        m_statusLabel->setText(m_manager->isOpen() ? tr("书库") : tr("尚未打开书库"));
    m_statusLabel->setToolTip(m_statusLabel->text());
}

void MainWindow::applyRibbonAppearance()
{
    const ThemeId theme = m_themes->currentTheme();
    const auto base = theme == ThemeId::ModernDark ? SARibbonTheme::RibbonThemeDark
                                                   : SARibbonTheme::RibbonThemeOffice2021Blue;
    auto *bar = ribbonBar();
    if (ribbonTheme() != base)
        setRibbonTheme(base);
    const auto c = ThemeManager::colors(theme);
    // SARibbon reapplies its window stylesheet after construction. Keep our
    // application palette overrides on the Ribbon itself across that update.
    bar->setStyleSheet(QStringLiteral(R"(
SARibbonBar, SARibbonTabBar { background: %1; color: %2; }
SARibbonCategory, SARibbonPanel, SARibbonPanelLabel { background: %3; color: %2; }
SARibbonPanelLabel { color: %4; }
SARibbonTabBar::tab:!selected { background: %1; color: %4; }
SARibbonTabBar::tab:hover:!selected { background: %5; color: %2; }
SARibbonTabBar::tab:selected { background: %3; color: %2; border-bottom: 2px solid %6; }
SARibbonTabBar::tab:disabled { color: %7; }
SARibbonToolButton, SARibbonCategoryScrollButton { background: %3; color: %2; }
SARibbonToolButton { padding: 0; min-width: 0; min-height: 0; border: 1px solid transparent; }
SARibbonToolButton:disabled, SARibbonCategoryScrollButton:disabled { color: %7; }
SARibbonToolButton:hover, SARibbonCategoryScrollButton:hover { background: %5; }
SARibbonToolButton:checked { background: %5; border: 1px solid %6; border-radius: 3px; }
QWidget#ribbonToolStyle QComboBox, QWidget#ribbonToolStyle QSpinBox,
QWidget#ribbonToolStyle QDoubleSpinBox, SARibbonPanel QLineEdit { padding: 0px 3px; }
)").arg(c.window.name(), c.text.name(), c.panel.name(), c.muted.name(),
         c.hover.name(), c.accent.name(), c.disabled.name()));
    const int icon = m_settings->settings().iconSize;
    for (auto *action : findChildren<QAction *>(QString(), Qt::FindDirectChildrenOnly)) {
        const auto name = action->property("panoRibbonIcon").toString();
        if (!name.isEmpty())
            action->setIcon(IconManager::instance()->icon(name, icon));
    }
    if (m_ribbonShown)
        scheduleRibbonLayout();
    else
        refreshRibbonLayout();
}

void MainWindow::scheduleRibbonLayout()
{
    if (!m_ribbonShown || m_ribbonLayoutPending)
        return;
    m_ribbonLayoutPending = true;
    QTimer::singleShot(0, this, [this] {
        m_ribbonLayoutPending = false;
        refreshRibbonLayout();
    });
}

void MainWindow::refreshRibbonLayout()
{
    PerformanceTrace::count("ribbon_layout_updates");
    auto *bar = ribbonBar();
    bar->ensurePolished();
    const int icon = m_settings->settings().iconSize;
    const QSize small(icon, icon), large(icon + 10, icon + 10);
    if (bar->panelToolButtonIconSize() != qMakePair(small, large))
        bar->setPanelToolButtonIconSize(small, large);
    const int height = bar->ribbonTabBar()->fontMetrics().height();
    bar->setTabBarHeight(qMax(30, height + 10), false);
    const int titleHeight = qMax(20, height + 4);
    if (bar->panelTitleHeight() != titleHeight)
        bar->setPanelTitleHeight(titleHeight);
    for (const auto &field : m_pageFields)
        field.edit->setFixedWidth(field.edit->fontMetrics().horizontalAdvance(QStringLiteral("000000")) + 14);
    for (auto *edit : m_zoomFields)
        edit->setFixedWidth(edit->fontMetrics().horizontalAdvance(QStringLiteral("0000.0%")) + 14);

    const int rows = bar->isThreeRowStyle() ? 3 : (bar->isSingleRowStyle() ? 1 : 2);
    // Preserve SARibbon's font-based height when it already fits the controls.
    const double textLines = rows == 1 ? 2.0 : rows * 1.6;
    int categoryHeight = static_cast<int>(bar->fontMetrics().lineSpacing() * textLines)
        + (rows == 1 ? 0 : titleHeight);
    constexpr int rowSpacing = 1; // SARibbonPanelLayout's vertical gap between rows.
    for (auto *category : bar->categoryPages()) {
        category->ensurePolished();
        const auto categoryMargins = category->layout()->contentsMargins();
        for (auto *panel : category->panelList()) {
            panel->ensurePolished();
            auto *layout = panel->panelLayout();
            int rowHeight = 0;
            for (auto *action : panel->actions()) {
                const auto *item = layout->panelItem(action);
                if (!item || !item->widget() || action->isSeparator()
                    || (rows > 1 && item->rowProportion == SARibbonPanelItem::Large))
                    continue;
                auto *widget = item->widget();
                widget->ensurePolished();
                int contentHeight;
                if (auto *button = qobject_cast<SARibbonToolButton *>(widget)) {
                    // The small-button size hint uses its current rectangle for text height.
                    const int text = button->text().isEmpty() ? 0 : button->fontMetrics().lineSpacing();
                    const int icon = button->icon().isNull() ? 0 : button->iconSize().height();
                    contentHeight = qMax(text, icon) + 2 * button->spacing();
                } else {
                    contentHeight = widget->sizeHint().height();
                }
                rowHeight = qMax(rowHeight, qMax(contentHeight, widget->minimumHeight()));
            }
            if (rowHeight > 0) {
                const auto panelMargins = layout->contentsMargins();
                const int title = layout->isEnableShowPanelTitle()
                    ? qMax(0, layout->panelTitleHeight()) + layout->panelTitleSpace() : 0;
                categoryHeight = qMax(categoryHeight, categoryMargins.top() + categoryMargins.bottom()
                    + panelMargins.top() + panelMargins.bottom() + title
                    + rows * rowHeight + (rows - 1) * rowSpacing);
            }
            panel->resetToolButtonSize();
            layout->invalidate();
        }
        category->layout()->invalidate();
    }

    auto *layout = qobject_cast<SARibbonBarLayout *>(bar->layout());
    layout->setCategoryHeight(categoryHeight);
    bar->updateRibbonGeometry();
    // Apply the stack geometry even if the outer Ribbon height has not changed.
    layout->invalidate();
    layout->activate();
    bar->ribbonStackedWidget()->layoutRequestInnerWidgets();
}

} // namespace pano
