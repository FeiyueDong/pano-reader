#include "app/LibraryView.h"

#include "common/PerformanceTrace.h"

#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QRegularExpressionValidator>
#include <QPlainTextEdit>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QTreeWidgetItemIterator>
#include <QLocale>
#include <QDir>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QItemSelectionModel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

#include "app/IconManager.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"

namespace pano {

namespace {

QString humanSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

QSize coverGridSize(const QListWidget *list)
{
    return QSize(156, list->iconSize().height() + 32 + 2 * list->fontMetrics().height());
}

class BookCoverDelegate : public QStyledItemDelegate
{
public:
    using Cover = std::function<const QPixmap *(const QModelIndex &)>;
    BookCoverDelegate(Cover cover, QListWidget *parent)
        : QStyledItemDelegate(parent), m_cover(std::move(cover))
    {
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (const auto *cover = m_cover(index); cover && !cover->isNull()) {
            option->icon = QIcon(*cover);
            // The base delegate sized the decoration for the placeholder icon.
            option->decorationSize = cover->deviceIndependentSize().toSize();
        }
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto *list = static_cast<const QListWidget *>(parent());
        if (list->gridSize().isValid())
            return list->gridSize();
        const bool shelf = index.data(Qt::UserRole).toString() == QStringLiteral("shelf");
        return QSize(0, qMax(shelf ? 52 : 66, 2 * option.fontMetrics.height() + 8));
    }

private:
    Cover m_cover;
};

class BookListWidget : public QListWidget
{
public:
    explicit BookListWidget(QWidget *parent = nullptr)
        : QListWidget(parent)
    {
    }

protected:
    void startDrag(Qt::DropActions) override
    {
        const QListWidgetItem *item = currentItem();
        if (!item || item->data(Qt::UserRole).toString() != QStringLiteral("book"))
            return;
        auto *mime = new QMimeData;
        mime->setData(QStringLiteral("application/x-pano-book"), QByteArrayLiteral("selection"));
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        const QPixmap pixmap = item->icon().pixmap(48, 64);
        if (!pixmap.isNull())
            drag->setPixmap(pixmap);
        drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
    }
};

} // namespace

LibraryView::LibraryView(LibraryManager *manager, SettingsManager *settings, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_settings(settings)
{
    setAcceptDrops(true);
    if (m_settings)
        m_coverMode = m_settings->settings().libraryCoverView;
    m_coverCache = std::make_unique<LibraryCoverCache>(
        [this](const LibraryCoverCache::Key &key) { coverReady(key); });
    buildUi();
    if (m_settings) {
        connect(m_settings, &SettingsManager::settingsChanged, this, [this](SettingsManager::Changes changes) {
            if (changes.testFlag(SettingsManager::LibraryViewMode))
                applyViewMode(m_settings->settings().libraryCoverView);
        });
    }
    if (m_manager) {
        connect(m_manager, &LibraryManager::libraryChanged, this, [this] {
            m_reloadPending = true;
            applyPendingChanges();
        });
        connect(m_manager, &LibraryManager::shelvesChanged, this, [this] {
            m_shelvesPending = true;
            applyPendingChanges();
        });
        connect(m_manager, &LibraryManager::bookChanged, this, [this](const QString &id, BookChange change) {
            m_pendingBookChanges[id].insert(change);
            applyPendingChanges();
        });
    }
    refresh();
}

LibraryView::~LibraryView() = default;

void LibraryView::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_navigation = new QTreeWidget(m_splitter);
    m_navigation->setObjectName(QStringLiteral("libraryNavigation"));
    m_navigation->setHeaderHidden(true);
    m_navigation->setMinimumWidth(135);
    m_navigation->setMaximumWidth(300);
    m_navigation->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_navigation, &QTreeWidget::customContextMenuRequested, this, &LibraryView::showNavContextMenu);
    connect(m_navigation, &QTreeWidget::currentItemChanged, this, &LibraryView::onNavigationChanged);
    connect(m_navigation, &QTreeWidget::itemExpanded, this, &LibraryView::saveExpandedState);
    connect(m_navigation, &QTreeWidget::itemCollapsed, this, &LibraryView::saveExpandedState);

    auto *center = new QWidget(m_splitter);
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(12, 2, 12, 0);
    centerLayout->setSpacing(8);
    auto *range = new QHBoxLayout;
    m_breadcrumb = new QLabel(center);
    m_breadcrumb->setTextFormat(Qt::RichText);
    m_breadcrumb->setWordWrap(true);
    m_breadcrumb->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(m_breadcrumb, &QLabel::linkActivated, this, &LibraryView::onBreadcrumbActivated);
    range->addWidget(m_breadcrumb, 1);
    m_matchCount = new QLabel(center);
    m_matchCount->setProperty("role", "muted");
    range->addWidget(m_matchCount);
    centerLayout->addLayout(range);
    auto *top = new QHBoxLayout;
    m_search = new QLineEdit(center);
    m_search->setObjectName(QStringLiteral("librarySearch"));
    m_search->setPlaceholderText(tr("搜索书名、作者、标签或备注…"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("搜索书库"));
    auto *find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [this] {
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    });
    m_search->setMinimumWidth(110);
    m_searchTimer = new QTimer(this);
    m_searchTimer->setInterval(150);
    m_searchTimer->setSingleShot(true);
    connect(m_searchTimer, &QTimer::timeout, this, &LibraryView::refreshBooks);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &query) {
        if (query.trimmed().isEmpty())
            refreshBooks();
        else
            m_searchTimer->start();
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (m_searchTimer->isActive())
            refreshBooks();
    });
    top->addWidget(m_search, 1);

    m_filterToggle = new QToolButton(center);
    m_filterToggle->setObjectName(QStringLiteral("libraryFilterToggle"));
    m_filterToggle->setText(tr("筛选"));
    m_filterToggle->setIcon(IconManager::instance()->icon(QStringLiteral("sliders-horizontal")));
    m_filterToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_filterToggle->setCheckable(true);
    top->addWidget(m_filterToggle);

    m_sort = new QComboBox(center);
    m_sort->setObjectName(QStringLiteral("librarySort"));
    m_sort->setAccessibleName(tr("书籍排序"));
    m_sort->addItem(tr("按书名"), QStringLiteral("title"));
    m_sort->addItem(tr("按作者"), QStringLiteral("author"));
    m_sort->addItem(tr("按导入时间"), QStringLiteral("imported"));
    m_sort->addItem(tr("按最近阅读"), QStringLiteral("recent"));
    m_sort->addItem(tr("收藏优先"), QStringLiteral("favorite"));
    m_sort->addItem(tr("出版年份（新到旧）"), QStringLiteral("year"));
    connect(m_sort, &QComboBox::currentIndexChanged, this, &LibraryView::refreshBooks);
    top->addWidget(m_sort);

    m_viewToggle = new QToolButton(center);
    connect(m_viewToggle, &QToolButton::clicked, this, [this] { onViewModeToggled(!m_coverMode); });
    top->addWidget(m_viewToggle);
    centerLayout->addLayout(top);

    auto *filterPane = new QWidget(center);
    auto *filters = new QGridLayout(filterPane);
    filters->setContentsMargins(0, 0, 0, 0);
    m_tagFilter = new QComboBox(filterPane);
    m_tagFilter->setObjectName(QStringLiteral("libraryTagFilter"));
    m_tagFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_tagFilter->setMinimumContentsLength(10);
    m_statusFilter = new QComboBox(filterPane);
    m_statusFilter->setObjectName(QStringLiteral("libraryStatusFilter"));
    m_modeFilter = new QComboBox(filterPane);
    m_sourceFilter = new QComboBox(filterPane);
    m_tagFilter->setAccessibleName(tr("标签"));
    m_statusFilter->setAccessibleName(tr("阅读状态"));
    m_modeFilter->setAccessibleName(tr("存储模式"));
    m_sourceFilter->setAccessibleName(tr("源文件状态"));
    m_tagFilter->addItem(tr("所有标签"));
    m_statusFilter->addItem(tr("所有阅读状态"));
    for (auto status : {ReadingStatus::Unread, ReadingStatus::Reading, ReadingStatus::Finished})
        m_statusFilter->addItem(readingStatusLabel(status), int(status));
    m_modeFilter->addItem(tr("所有存储模式"));
    for (auto mode : {ImportMode::Copy, ImportMode::Reference})
        m_modeFilter->addItem(importModeDisplayName(mode), int(mode));
    m_sourceFilter->addItem(tr("所有源文件状态"));
    for (auto status : {SourceStatus::Unverified, SourceStatus::Verified, SourceStatus::Missing,
                        SourceStatus::Mismatch, SourceStatus::Error})
        m_sourceFilter->addItem(sourceStatusLabel(status), int(status));
    const QList<QComboBox *> fields{m_tagFilter, m_statusFilter, m_modeFilter, m_sourceFilter};
    for (int i = 0; i < fields.size(); ++i) {
        filters->addWidget(fields[i], i / 2, i % 2);
        connect(fields[i], &QComboBox::currentIndexChanged, this, &LibraryView::refreshBooks);
    }
    m_clearFilters = new QPushButton(tr("清除筛选"), filterPane);
    connect(m_clearFilters, &QPushButton::clicked, this, &LibraryView::clearFilters);
    filters->addWidget(m_clearFilters, 0, 2, 2, 1, Qt::AlignVCenter);
    filters->setColumnStretch(0, 1);
    filters->setColumnStretch(1, 1);
    centerLayout->addWidget(filterPane);
    filterPane->hide();
    connect(m_filterToggle, &QToolButton::toggled, filterPane, &QWidget::setVisible);

    m_books = new BookListWidget(center);
    m_books->setObjectName(QStringLiteral("libraryBooks"));
    m_books->setItemDelegate(new BookCoverDelegate([this](const QModelIndex &index) -> const QPixmap * {
        const auto key = m_coverKeys.constFind(index.data(Qt::UserRole + 1).toString());
        return key != m_coverKeys.cend() ? m_coverCache->pixmap(key.value()) : nullptr;
    }, m_books));
    m_coverTimer = new QTimer(this);
    m_coverTimer->setSingleShot(true);
    connect(m_coverTimer, &QTimer::timeout, this, &LibraryView::requestCovers);
    connect(m_books->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { scheduleCovers(50); });
    connect(m_books->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { scheduleCovers(50); });
    m_books->viewport()->installEventFilter(this);
    m_books->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_books->setDragEnabled(true);
    m_books->setDragDropMode(QAbstractItemView::DragOnly);
    m_books->setDefaultDropAction(Qt::MoveAction);
    m_books->setSpacing(4);
    m_books->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_books->setAlternatingRowColors(true);
    m_books->setUniformItemSizes(false);
    connect(m_books, &QListWidget::itemSelectionChanged, this, &LibraryView::onBookSelectionChanged);
    connect(m_books, &QListWidget::itemActivated, this, [this](QListWidgetItem *) {
        onBookActivated();
    });
    m_books->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_books, &QListWidget::customContextMenuRequested, this,
            &LibraryView::showBookContextMenu);

    auto *viewportLayout = new QVBoxLayout(m_books->viewport());
    m_emptyPane = new QWidget(m_books->viewport());
    auto *emptyLayout = new QVBoxLayout(m_emptyPane);
    emptyLayout->setAlignment(Qt::AlignCenter);
    m_emptyMessage = new QLabel(m_emptyPane);
    m_emptyMessage->setAlignment(Qt::AlignCenter);
    m_emptyMessage->setWordWrap(true);
    m_emptyMessage->setProperty("role", "muted");
    emptyLayout->addWidget(m_emptyMessage);
    m_emptyImport = new QPushButton(tr("导入 PDF…"), m_emptyPane);
    connect(m_emptyImport, &QPushButton::clicked, this, &LibraryView::importBooks);
    emptyLayout->addWidget(m_emptyImport, 0, Qt::AlignHCenter);
    m_emptyClear = new QPushButton(tr("清除筛选"), m_emptyPane);
    m_emptyClear->setObjectName(QStringLiteral("clearEmptyLibraryFilters"));
    connect(m_emptyClear, &QPushButton::clicked, this, &LibraryView::clearFilters);
    emptyLayout->addWidget(m_emptyClear, 0, Qt::AlignHCenter);
    viewportLayout->addWidget(m_emptyPane);
    m_emptyPane->hide();

    m_infoPane = buildInfoPane();
    m_splitter->addWidget(m_navigation);
    centerLayout->addWidget(m_books, 1);
    m_splitter->addWidget(center);
    m_splitter->addWidget(m_infoPane);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setChildrenCollapsible(false);
    if (m_settings) {
        m_splitter->setSizes({m_settings->settings().libraryNavWidth, 520,
                              m_settings->settings().libraryInfoWidth});
    } else {
        m_splitter->setSizes({230, 520, 340});
    }
    connect(m_splitter, &QSplitter::splitterMoved, this, &LibraryView::onSplitterMoved);
    layout->addWidget(m_splitter, 1);

    applyViewMode(m_coverMode);
    rebuildNavigation();
}

QWidget *LibraryView::buildInfoPane()
{
    auto *pane = new QWidget(this);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(12, 8, 12, 8);

    m_cover = new QLabel(pane);
    m_cover->setObjectName(QStringLiteral("libraryDetailCover"));
    m_cover->setAlignment(Qt::AlignCenter);
    m_cover->hide();
    layout->addWidget(m_cover);

    m_title = new QLabel(pane);
    m_title->setWordWrap(true);
    QFont titleFont = m_title->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() + 5);
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    layout->addWidget(m_title);

    m_author = new QLabel(pane);
    m_author->setProperty("role", "muted");
    m_author->setWordWrap(true);
    layout->addWidget(m_author);

    m_meta = new QLabel(pane);
    m_meta->setWordWrap(true);
    layout->addWidget(m_meta);

    m_source = new QLabel(pane);
    m_source->setWordWrap(true);
    layout->addWidget(m_source);

    m_counts = new QLabel(pane);
    m_counts->setWordWrap(true);
    layout->addWidget(m_counts);

    auto *actions = new QGridLayout;
    const QList<std::pair<Command, QString>> shortcuts{
        {Command::Open, tr("阅读")}, {Command::Edit, tr("编辑信息…")},
        {Command::Restore, tr("恢复")}, {Command::Delete, tr("永久删除")},
        {Command::Verify, tr("检查源文件")}, {Command::Relocate, tr("重新定位…")}
    };
    for (int i = 0; i < shortcuts.size(); ++i) {
        const auto &[command, label] = shortcuts[i];
        auto *button = new QPushButton(label, pane);
        connect(button, &QPushButton::clicked, this, [this, command] { runCommand(command); });
        m_detailActions.insert(command, button);
        actions->addWidget(button, i / 2, i % 2);
    }
    layout->addLayout(actions);
    m_statsButton = new QPushButton(tr("读取标注与笔记数量"), pane);
    connect(m_statsButton, &QPushButton::clicked, this, [this] {
        const BookInfo book = m_manager->bookInfo(selectedBookId(), true);
        m_counts->setText(book.readingDataError.isEmpty()
            ? tr("标注：%1 个\n笔记：%2 个").arg(book.annotationCount).arg(book.noteCount)
            : book.readingDataError);
        m_counts->show();
    });
    layout->addWidget(m_statsButton);
    for (QLabel *label : {m_title, m_author, m_meta, m_source, m_counts}) {
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    layout->addStretch(1);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("libraryDetails"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(225);
    scroll->setWidget(pane);
    return scroll;
}

void LibraryView::clearFilters()
{
    const QSignalBlocker search(m_search), tag(m_tagFilter), status(m_statusFilter),
        mode(m_modeFilter), source(m_sourceFilter);
    m_search->clear();
    for (QComboBox *filter : {m_tagFilter, m_statusFilter, m_modeFilter, m_sourceFilter})
        filter->setCurrentIndex(0);
    refreshBooks();
}

void LibraryView::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() != QEvent::PaletteChange && event->type() != QEvent::StyleChange
        && event->type() != QEvent::FontChange)
        return;
    PerformanceTrace::count("library_appearance_events");
    if (m_books && !m_appearanceUpdatePending) {
        m_appearanceUpdatePending = true;
        QTimer::singleShot(0, this, [this] {
            m_appearanceUpdatePending = false;
            updatePresentation(false);
        });
    }
}

void LibraryView::refresh()
{
    if (!m_busy)
        reloadBookCache(true);
}

void LibraryView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyPendingChanges();
    scheduleCovers();
}

void LibraryView::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_coverTimer->stop();
    m_coverCache->setRequests({});
}

bool LibraryView::eventFilter(QObject *object, QEvent *event)
{
    if (m_books && object == m_books->viewport()
        && (event->type() == QEvent::Resize || event->type() == QEvent::DevicePixelRatioChange))
        scheduleCovers(50);
    return QWidget::eventFilter(object, event);
}

void LibraryView::reloadBookCache(bool retryCovers)
{
    PerformanceTrace::count("library_data_refreshes");
    m_reloadPending = false;
    m_shelvesPending = false;
    const auto pending = std::exchange(m_pendingBookChanges, {});
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        if (it.value().contains(BookChange::Cover)) {
            ++m_coverRevisions[it.key()];
            m_coverCache->invalidate(it.key());
        }
    }
    m_bookCache.clear();
    m_bookIndexes.clear();
    const quint64 generation = m_manager ? m_manager->generation() : 0;
    if (generation != m_displayedGeneration) {
        m_displayedGeneration = generation;
        m_displayedLibrary = m_manager->libraryId();
        m_coverRevisions.clear();
        m_coverCache->clear();
        m_coverKeys.clear();
        m_visibleCovers.clear();
        const QSignalBlocker books(m_books), navigation(m_navigation);
        m_bookItems.clear();
        m_books->clear();
        m_navigation->setCurrentItem(nullptr);
        const QSignalBlocker search(m_search), tag(m_tagFilter), status(m_statusFilter),
            mode(m_modeFilter), source(m_sourceFilter);
        m_search->clear();
        for (QComboBox *filter : {m_tagFilter, m_statusFilter, m_modeFilter, m_sourceFilter})
            filter->setCurrentIndex(0);
    }
    if (!m_manager || !m_manager->isOpen()) {
        m_bookItems.clear();
        m_books->clear();
        m_navigation->clear();
        m_matchingBooks = 0;
        refreshTagFilter();
        refreshInfo();
        return;
    }
    PerformanceTimer cache("library_collect_book_info");
    m_bookCache = m_manager->books(true, false);
    if (retryCovers) {
        m_coverCache->clear();
        m_coverKeys.clear();
    }
    m_bookIndexes.reserve(m_bookCache.size());
    for (qsizetype row = 0; row < m_bookCache.size(); ++row) {
        const QString &id = m_bookCache.at(row).id;
        m_bookIndexes.insert(id, row);
        if (retryCovers)
            ++m_coverRevisions[id];
    }
    m_coverRevisions.removeIf([this](auto it) { return !m_bookIndexes.contains(it.key()); });
    cache.finish();
    rebuildNavigation();
    refreshTagFilter();
    refreshBooks();
}

void LibraryView::applyPendingChanges()
{
    if (m_busy || !isVisible())
        return;
    if (m_reloadPending) {
        reloadBookCache(false);
        return;
    }
    const bool shelvesChanged = std::exchange(m_shelvesPending, false);
    const auto pending = std::exchange(m_pendingBookChanges, {});
    if (pending.isEmpty() && !shelvesChanged)
        return;

    const auto navigation = currentNavigation().kind;
    const QString sort = m_sort->currentData().toString();
    const bool queried = !m_search->text().trimmed().isEmpty();
    const QStringList selected = selectedBookIds();
    bool updateDetails = false;
    bool rebuild = shelvesChanged;
    bool tagsChanged = false;
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        const QString &id = it.key();
        const auto &changes = it.value();
        updateDetails |= selected.contains(id) || changes.contains(BookChange::Organization);
        if (changes.contains(BookChange::History))
            rebuild |= navigation == Navigation::Recent || sort == QStringLiteral("recent");
        if (changes.size() == 1 && changes.contains(BookChange::History))
            continue;
        const qsizetype index = m_bookIndexes.value(id, -1);
        if (index < 0) {
            reloadBookCache(false);
            return;
        }
        PerformanceTimer timer("library_collect_one_book");
        const BookInfo before = m_bookCache.at(index);
        auto &book = m_bookCache[index];
        book = m_manager->bookInfo(id, false);
        timer.finish();
        if (changes.contains(BookChange::Cover) || before.coverPath != book.coverPath) {
            ++m_coverRevisions[id];
            m_coverCache->invalidate(id);
            m_coverKeys.remove(id);
            scheduleCovers();
        }
        tagsChanged |= before.deleted != book.deleted || before.tags != book.tags;
        rebuild |= before.title != book.title || before.deleted != book.deleted
            || ((navigation == Navigation::Favorites || sort == QStringLiteral("favorite")) && before.favorite != book.favorite)
            || (sort == QStringLiteral("author") && before.author != book.author)
            || (sort == QStringLiteral("year") && before.publicationYear != book.publicationYear)
            || (m_tagFilter->currentIndex() > 0 && before.tags != book.tags)
            || (m_statusFilter->currentIndex() > 0 && before.readingStatus != book.readingStatus)
            || (m_modeFilter->currentIndex() > 0 && before.mode != book.mode)
            || ((m_modeFilter->currentIndex() > 0 || m_statusFilter->currentIndex() > 0)
                && before.schemaVersion != book.schemaVersion)
            || (m_sourceFilter->currentIndex() > 0 && before.sourceStatus != book.sourceStatus)
            || (queried && (before.author != book.author || before.tags != book.tags || before.remark != book.remark));
        if (auto *item = m_bookItems.value(id))
            updateBookItem(item, book);
    }
    if (shelvesChanged)
        rebuildNavigation();
    if (tagsChanged)
        refreshTagFilter();
    if (rebuild)
        refreshBooks();
    else if (updateDetails)
        refreshInfo();
}

void LibraryView::rebuildNavigation()
{
    PerformanceTimer timer("library_navigation_update");
    const Navigation previous = currentNavigation();

    QSignalBlocker blocker(m_navigation);
    m_navigation->clear();

    auto *all = new QTreeWidgetItem(m_navigation, {tr("全部书籍")});
    all->setData(0, Qt::UserRole, QStringLiteral("all"));
    all->setIcon(0, IconManager::instance()->icon(QStringLiteral("book-open")));
    auto *recent = new QTreeWidgetItem(m_navigation, {tr("最近阅读")});
    recent->setData(0, Qt::UserRole, QStringLiteral("recent"));
    recent->setIcon(0, IconManager::instance()->icon(QStringLiteral("clock")));
    auto *favorites = new QTreeWidgetItem(m_navigation, {tr("收藏")});
    favorites->setData(0, Qt::UserRole, QStringLiteral("favorites"));
    favorites->setIcon(0, IconManager::instance()->icon(QStringLiteral("star")));
    auto *shelvesRoot = new QTreeWidgetItem(m_navigation, {tr("书架")});
    shelvesRoot->setData(0, Qt::UserRole, QStringLiteral("shelves-root"));
    shelvesRoot->setIcon(0, IconManager::instance()->icon(QStringLiteral("folder")));
    auto *trash = new QTreeWidgetItem(m_navigation, {tr("回收站")});
    trash->setData(0, Qt::UserRole, QStringLiteral("trash"));
    trash->setIcon(0, IconManager::instance()->icon(QStringLiteral("trash-2")));

    if (m_manager) {
        QHash<QString, QTreeWidgetItem *> shelfItems;
        for (const ShelfRecord &shelf : m_manager->data().shelves) {
            auto *item = new QTreeWidgetItem({shelf.name});
            item->setData(0, Qt::UserRole, QStringLiteral("shelf"));
            item->setData(0, Qt::UserRole + 1, shelf.id);
            item->setIcon(0, IconManager::instance()->icon(QStringLiteral("folder")));
            shelfItems.insert(shelf.id, item);
        }
        // Attach after all items exist, so parents can themselves be nested.
        for (const ShelfRecord &shelf : m_manager->data().shelves) {
            QTreeWidgetItem *item = shelfItems.value(shelf.id);
            QTreeWidgetItem *parentItem = shelfItems.value(shelf.parentId, shelvesRoot);
            if (!item || parentItem == item)
                parentItem = shelvesRoot;
            parentItem->addChild(item);
        }
    }

    // Restore the closest navigation selection.
    QTreeWidgetItem *target = all;
    if (previous.kind == Navigation::Trash)
        target = trash;
    else if (previous.kind == Navigation::Recent)
        target = recent;
    else if (previous.kind == Navigation::Favorites)
        target = favorites;
    else if (previous.kind == Navigation::ShelfRoot)
        target = shelvesRoot;
    else if (previous.kind == Navigation::Shelf) {
        target = shelvesRoot;
        QList<QTreeWidgetItem *> matches =
            m_navigation->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive);
        for (QTreeWidgetItem *item : matches) {
            if (item->data(0, Qt::UserRole + 1).toString() == previous.shelfId) {
                target = item;
                break;
            }
        }
    }
    const QString rootKey = QStringLiteral("shelves-root");
    const auto expanded = QSettings().value(QStringLiteral("library/expanded/") + m_displayedLibrary,
                                             QStringList{rootKey}).toStringList();
    for (QTreeWidgetItemIterator iter(m_navigation); *iter; ++iter) {
        QTreeWidgetItem *item = *iter;
        const QString id = item == shelvesRoot ? rootKey : item->data(0, Qt::UserRole + 1).toString();
        item->setExpanded(expanded.contains(id));
    }
    for (auto *ancestor = target->parent(); ancestor; ancestor = ancestor->parent())
        ancestor->setExpanded(true);
    m_navigation->setCurrentItem(target);
    updateBreadcrumb();
}

LibraryView::Navigation LibraryView::currentNavigation() const
{
    Navigation nav;
    const QTreeWidgetItem *item = m_navigation ? m_navigation->currentItem() : nullptr;
    if (!item)
        return nav;
    const QString kind = item->data(0, Qt::UserRole).toString();
    if (kind == QStringLiteral("favorites"))
        nav.kind = Navigation::Favorites;
    else if (kind == QStringLiteral("recent"))
        nav.kind = Navigation::Recent;
    else if (kind == QStringLiteral("trash"))
        nav.kind = Navigation::Trash;
    else if (kind == QStringLiteral("shelves-root"))
        nav.kind = Navigation::ShelfRoot;
    else if (kind == QStringLiteral("shelf")) {
        nav.kind = Navigation::Shelf;
        nav.shelfId = item->data(0, Qt::UserRole + 1).toString();
    }
    return nav;
}

QString LibraryView::currentShelfId() const
{
    const Navigation nav = currentNavigation();
    return nav.kind == Navigation::Shelf ? nav.shelfId : QString();
}

QString LibraryView::shelfPath(const QString &shelfId) const
{
    QStringList parts;
    QString id = shelfId;
    QSet<QString> seen;
    while (!id.isEmpty() && !seen.contains(id)) {
        seen.insert(id);
        const ShelfRecord *shelf = m_manager ? m_manager->data().shelf(id) : nullptr;
        if (!shelf)
            break;
        parts.prepend(shelf->name);
        id = shelf->parentId;
    }
    return parts.join(QStringLiteral(" / "));
}

void LibraryView::updateBreadcrumb()
{
    if (!m_breadcrumb)
        return;
    const Navigation nav = currentNavigation();
    const QString home = QStringLiteral("<a href=\"all\">全部书籍</a>");
    QString text;
    if (nav.kind == Navigation::Favorites) {
        text = home + QStringLiteral(" / <a href=\"favorites\">收藏</a>");
    } else if (nav.kind == Navigation::Recent) {
        text = home + QStringLiteral(" / 最近阅读");
    } else if (nav.kind == Navigation::Trash) {
        text = home + QStringLiteral(" / <a href=\"trash\">回收站</a>");
    } else if (nav.kind == Navigation::ShelfRoot) {
        text = home + QStringLiteral(" / 书架");
    } else if (nav.kind == Navigation::Shelf) {
        text = home + QStringLiteral(" / <a href=\"shelves\">书架</a>");
        QStringList ids;
        QString id = nav.shelfId;
        QSet<QString> seen;
        while (!id.isEmpty() && !seen.contains(id)) {
            seen.insert(id);
            ids.prepend(id);
            const ShelfRecord *shelf = m_manager ? m_manager->data().shelf(id) : nullptr;
            if (!shelf)
                break;
            id = shelf->parentId;
        }
        for (const QString &shelfId : ids) {
            const ShelfRecord *shelf = m_manager->data().shelf(shelfId);
            if (!shelf)
                continue;
            text += QStringLiteral(" / <a href=\"shelf:%1\">%2</a>")
                        .arg(shelfId.toHtmlEscaped(), shelf->name.toHtmlEscaped());
        }
    } else {
        text = QStringLiteral("<b>全部书籍</b>");
    }
    m_breadcrumb->setText(text);
}

void LibraryView::onBreadcrumbActivated(const QString &target)
{
    if (target == QStringLiteral("all")) {
        for (int i = 0; i < m_navigation->topLevelItemCount(); ++i) {
            if (m_navigation->topLevelItem(i)->data(0, Qt::UserRole).toString()
                == QStringLiteral("all")) {
                m_navigation->setCurrentItem(m_navigation->topLevelItem(i));
                return;
            }
        }
    } else if (target == QStringLiteral("favorites")) {
        for (int i = 0; i < m_navigation->topLevelItemCount(); ++i) {
            if (m_navigation->topLevelItem(i)->data(0, Qt::UserRole).toString()
                == QStringLiteral("favorites")) {
                m_navigation->setCurrentItem(m_navigation->topLevelItem(i));
                return;
            }
        }
    } else if (target == QStringLiteral("trash")) {
        for (int i = 0; i < m_navigation->topLevelItemCount(); ++i) {
            if (m_navigation->topLevelItem(i)->data(0, Qt::UserRole).toString()
                == QStringLiteral("trash")) {
                m_navigation->setCurrentItem(m_navigation->topLevelItem(i));
                return;
            }
        }
    } else if (target == QStringLiteral("shelves")) {
        for (int i = 0; i < m_navigation->topLevelItemCount(); ++i) {
            if (m_navigation->topLevelItem(i)->data(0, Qt::UserRole).toString()
                == QStringLiteral("shelves-root")) {
                m_navigation->setCurrentItem(m_navigation->topLevelItem(i));
                return;
            }
        }
    } else if (target.startsWith(QStringLiteral("shelf:"))) {
        selectShelf(target.mid(6));
    }
}

void LibraryView::selectShelf(const QString &shelfId)
{
    const QList<QTreeWidgetItem *> items =
        m_navigation->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive);
    for (QTreeWidgetItem *item : items) {
        if (item->data(0, Qt::UserRole + 1).toString() == shelfId) {
            for (auto *parent = item->parent(); parent; parent = parent->parent())
                parent->setExpanded(true);
            m_navigation->setCurrentItem(item);
            m_navigation->scrollToItem(item);
            return;
        }
    }
}

void LibraryView::onViewModeToggled(bool cover)
{
    if (m_settings)
        m_settings->setLibraryCoverView(cover);
    else
        applyViewMode(cover);
}

void LibraryView::onSplitterMoved()
{
    if (!m_settings || !m_splitter)
        return;
    const QList<int> sizes = m_splitter->sizes();
    if (sizes.size() == 3)
        m_settings->setLibraryPanelState(true, true, sizes.at(0), sizes.at(2));
}

QStringList LibraryView::visibleRowKey(const QListWidgetItem *item) const
{
    if (!item || item->data(Qt::UserRole + 1).toString().isEmpty())
        return {};
    return {item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString()};
}

QListWidgetItem *LibraryView::topVisibleItem() const
{
    const QRect viewport = m_books->viewport()->rect();
    for (int row = firstRowAtY(viewport.top()); row < m_books->count(); ++row) {
        auto *item = m_books->item(row);
        const QRect rect = m_books->visualItemRect(item);
        if (rect.top() > viewport.bottom())
            break;
        if (rect.intersects(viewport))
            return item;
    }
    return nullptr;
}

int LibraryView::firstRowAtY(int y) const
{
    int first = 0;
    int pastLast = m_books->count();
    while (first < pastLast) {
        const int middle = first + (pastLast - first) / 2;
        if (m_books->visualItemRect(m_books->item(middle)).bottom() < y)
            first = middle + 1;
        else
            pastLast = middle;
    }
    return first;
}

void LibraryView::scheduleCovers(int delay)
{
    if (m_coverTimer && isVisible()
        && (delay == 0 || !m_coverTimer->isActive() || m_coverTimer->remainingTime() > 0))
        m_coverTimer->start(delay);
}

LibraryCoverCache::Key LibraryView::coverKey(const BookInfo &book, const QSize &size) const
{
    const qreal deviceRatio = m_books->devicePixelRatioF();
    const QSize pixels = (size * deviceRatio).expandedTo(QSize(1, 1));
    const QSize limit(1024, 1024);
    const QFileInfo cover(book.coverPath);
    return {book.id, book.coverPath, m_displayedGeneration, m_coverRevisions.value(book.id),
        cover.size(), cover.lastModified().toMSecsSinceEpoch(),
        pixels.boundedTo(limit), deviceRatio};
}

void LibraryView::requestCovers()
{
    if (!isVisible())
        return;
    PerformanceTimer timer("library_request_covers");
    const QRect viewport = m_books->viewport()->rect();
    const int start = firstRowAtY(viewport.top() - viewport.height());
    const int endY = viewport.bottom() + viewport.height();
    QList<LibraryCoverCache::Key> preload;
    m_coverKeys.clear();
    m_visibleCovers.clear();
    for (int row = start; row < m_books->count(); ++row) {
        const auto *item = m_books->item(row);
        const QRect rect = m_books->visualItemRect(item);
        if (rect.top() > endY)
            break;
        if (item->data(Qt::UserRole).toString() != QStringLiteral("book"))
            continue;
        const qsizetype index = m_bookIndexes.value(item->data(Qt::UserRole + 1).toString(), -1);
        if (index < 0 || m_bookCache.at(index).coverPath.isEmpty())
            continue;
        auto key = coverKey(m_bookCache.at(index), m_books->iconSize());
        m_coverKeys.insert(key.bookId, key);
        if (rect.intersects(viewport))
            m_visibleCovers.append(std::move(key));
        else if (preload.size() < 128)
            preload.append(std::move(key));
    }
    QList<LibraryCoverCache::Key> requests = m_visibleCovers;
    if (!m_detailCover.path.isEmpty()) {
        BookInfo detail;
        detail.id = m_detailCover.bookId;
        detail.coverPath = m_detailCover.path;
        const auto key = coverKey(detail, QSize(184, 184));
        if (m_detailCover != key) {
            m_cover->clear();
            m_cover->hide();
            m_detailCover = key;
            coverReady(key);
        }
        requests.append(m_detailCover);
    }
    requests.append(preload);
    PerformanceTrace::observe("library_visible_cover_count", m_visibleCovers.size());
    m_coverCache->setRequests(requests);
    m_books->viewport()->update();
}

void LibraryView::coverReady(const LibraryCoverCache::Key &key)
{
    if (key == m_detailCover && !key.path.isEmpty()) {
        if (const auto *pixmap = m_coverCache->pixmap(key); pixmap && !pixmap->isNull()) {
            m_cover->setPixmap(*pixmap);
            m_cover->show();
        }
    }
    if (m_coverKeys.value(key.bookId) == key) {
        if (auto *item = m_bookItems.value(key.bookId))
            m_books->viewport()->update(m_books->visualItemRect(item));
    }
}

bool LibraryView::visibleCoversReady() const
{
    return !m_coverTimer->isActive() && std::all_of(m_visibleCovers.cbegin(), m_visibleCovers.cend(),
        [this](const LibraryCoverCache::Key &key) { return m_coverCache->contains(key); });
}

void LibraryView::applyViewMode(bool cover)
{
    const bool changed = m_coverMode != cover;
    m_coverMode = cover;
    if (!m_books)
        return;
    QListWidgetItem *anchor = changed ? topVisibleItem() : nullptr;
    if (m_viewToggle) {
        const QString label = cover ? tr("切换为列表视图") : tr("切换为封面视图");
        m_viewToggle->setToolTip(label);
        m_viewToggle->setAccessibleName(label);
        m_viewToggle->setIcon(IconManager::instance()->icon(
            cover ? QStringLiteral("list") : QStringLiteral("layout-grid")));
    }
    if (cover) {
        m_books->setViewMode(QListView::IconMode);
        m_books->setFlow(QListView::LeftToRight);
        m_books->setWrapping(true);
        m_books->setIconSize(QSize(126, 168));
        m_books->setGridSize(coverGridSize(m_books));
        m_books->setWordWrap(true);
        m_books->setResizeMode(QListView::Adjust);
        m_books->setMovement(QListView::Static);
    } else {
        m_books->setViewMode(QListView::ListMode);
        m_books->setFlow(QListView::TopToBottom);
        m_books->setWrapping(false);
        m_books->setIconSize(QSize(44, 58));
        m_books->setGridSize(QSize());
        m_books->setWordWrap(false);
        m_books->setResizeMode(QListView::Adjust);
        m_books->setMovement(QListView::Static);
    }
    if (changed) {
        updatePresentation(true);
        if (anchor)
            m_books->scrollToItem(anchor, QAbstractItemView::PositionAtTop);
        emit commandStateChanged();
    }
}

void LibraryView::updateBookItem(QListWidgetItem *item, const BookInfo &book)
{
    const QString author = book.author.isEmpty() ? tr("未知作者") : book.author;
    QString text = (m_coverMode ? QStringLiteral("%1\n%2") : QStringLiteral("%1 — %2"))
                       .arg(book.title, author);
    if (book.deleted)
        text += QStringLiteral("\n") + tr("（回收站）");
    item->setText(text);
    if (item->icon().isNull())
        item->setIcon(IconManager::instance()->icon(QStringLiteral("book-open")));
    item->setData(Qt::UserRole + 2, book.schemaVersion);
    item->setData(Qt::UserRole + 3, int(book.sourceStatus));
    item->setData(Qt::UserRole + 4, int(book.mode));
    item->setData(Qt::UserRole + 5, book.favorite);
    item->setToolTip(QStringLiteral("%1\n%2\n%3").arg(book.title, book.author, book.pdfPath));
}

void LibraryView::updatePresentation(bool modeChanged)
{
    PerformanceTimer timer("library_presentation_update");
    if (!modeChanged) {
        if (m_coverMode)
            m_books->setGridSize(coverGridSize(m_books));
        m_books->viewport()->update();
        return;
    }
    m_coverKeys.clear();
    m_coverCache->setRequests({});
    for (int row = 0; row < m_books->count(); ++row) {
        auto *item = m_books->item(row);
        const auto index = m_bookIndexes.value(item->data(Qt::UserRole + 1).toString(), -1);
        if (index >= 0 && item->data(Qt::UserRole).toString() == QStringLiteral("book"))
            updateBookItem(item, m_bookCache.at(index));
    }
    scheduleCovers();
}

void LibraryView::onNavigationChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous)
{
    if (!current)
        return;
    const bool recent = currentNavigation().kind == Navigation::Recent;
    const bool wasRecent = previous && previous->data(0, Qt::UserRole).toString() == QStringLiteral("recent");
    if (recent != wasRecent) {
        const QSignalBlocker sortSignals(m_sort);
        if (recent)
            m_regularSort = m_sort->currentIndex();
        m_sort->setCurrentIndex(recent ? m_sort->findData(QStringLiteral("recent")) : m_regularSort);
    }
    const QSignalBlocker block(m_books);
    m_books->clearSelection();
    m_books->setCurrentItem(nullptr);
    updateBreadcrumb();
    refreshBooks();
}

void LibraryView::refreshTagFilter()
{
    const QSignalBlocker tagSignals(m_tagFilter);
    const QString oldTag = m_tagFilter->currentData().toString();
    QStringList allTags;
    for (const BookInfo &book : std::as_const(m_bookCache)) {
        if (!book.deleted)
            allTags.append(book.tags);
    }
    allTags = normalizedBookTags(allTags);
    std::sort(allTags.begin(), allTags.end(), [](const QString &a, const QString &b) {
        return a.localeAwareCompare(b) < 0;
    });
    while (m_tagFilter->count() > 1)
        m_tagFilter->removeItem(1);
    for (const QString &tag : std::as_const(allTags))
        m_tagFilter->addItem(tag, tag.toCaseFolded());
    if (!oldTag.isEmpty() && m_tagFilter->findData(oldTag) < 0)
        m_tagFilter->addItem(oldTag, oldTag);
    m_tagFilter->setCurrentIndex(qMax(0, m_tagFilter->findData(oldTag)));
}

void LibraryView::refreshBooks()
{
    if (m_busy || !m_manager || !m_manager->isOpen())
        return;
    m_searchTimer->stop();
    PerformanceTimer refresh("library_refresh_books");
    PerformanceTimer filtering("library_filter_sort");
    const QStringList keepIds = selectedBookIds();
    const QSet<QString> kept(keepIds.begin(), keepIds.end());
    const QListWidgetItem *current = m_books->currentItem();
    const QString currentId = current ? current->data(Qt::UserRole + 1).toString() : QString();
    const Navigation nav = currentNavigation();
    const QString query = m_search ? m_search->text().trimmed() : QString();

    QVector<ShelfRecord> folders;
    const QVector<BookInfo> &books = m_bookCache;
    int filterCount = 0;
    for (const auto *field : {m_tagFilter, m_statusFilter, m_modeFilter, m_sourceFilter})
        filterCount += field->currentIndex() > 0;
    const bool hasFilters = !query.isEmpty() || filterCount > 0;
    m_filterToggle->setText(filterCount ? tr("筛选 (%1)").arg(filterCount) : tr("筛选"));
    m_clearFilters->setEnabled(hasFilters);
    QVector<BookInfo> filtered;
    filtered.reserve(books.size());

    const ShelfRecord *selectedShelf = nav.kind == Navigation::Shelf
        ? m_manager->data().shelf(nav.shelfId) : nullptr;
    QSet<QString> directBookIds;
    if (selectedShelf)
        directBookIds = QSet<QString>(selectedShelf->bookIds.begin(), selectedShelf->bookIds.end());

    for (const BookInfo &book : books) {
        if (nav.kind == Navigation::Trash) {
            if (!book.deleted)
                continue;
        } else if (book.deleted) {
            continue;
        }
        if (nav.kind == Navigation::Favorites && !book.favorite)
            continue;
        if (nav.kind == Navigation::ShelfRoot || (nav.kind == Navigation::Shelf && !directBookIds.contains(book.id)))
            continue;
        if (nav.kind == Navigation::Recent && !m_manager->data().history.contains(book.id))
            continue;
        if (m_tagFilter->currentIndex() > 0
            && std::none_of(book.tags.begin(), book.tags.end(), [&](const QString &tag) {
                return tag.toCaseFolded() == m_tagFilter->currentData().toString();
            }))
            continue;
        if ((m_statusFilter->currentIndex() > 0
             && (!book.schemaVersion || m_statusFilter->currentData().toInt() != int(book.readingStatus)))
            || (m_modeFilter->currentIndex() > 0
                && (!book.schemaVersion || m_modeFilter->currentData().toInt() != int(book.mode))))
            continue;
        if (!query.isEmpty()
            && !book.title.contains(query, Qt::CaseInsensitive)
            && !book.author.contains(query, Qt::CaseInsensitive)
            && !book.remark.contains(query, Qt::CaseInsensitive)
            && std::none_of(book.tags.begin(), book.tags.end(), [&](const QString &tag) {
                return tag.contains(query, Qt::CaseInsensitive);
            }))
            continue;
        if (m_sourceFilter->currentIndex() == 0 || m_sourceFilter->currentData().toInt() == int(book.sourceStatus))
            filtered.append(book);
    }

    if (nav.kind == Navigation::Shelf || nav.kind == Navigation::ShelfRoot) {
        for (const ShelfRecord &shelf : m_manager->data().shelves) {
            if (shelf.parentId != nav.shelfId)
                continue;
            if (!query.isEmpty() && !shelf.name.contains(query, Qt::CaseInsensitive))
                continue;
            folders.append(shelf);
        }
    }

    const QString sortKey = m_sort->currentData().toString();
    std::sort(filtered.begin(), filtered.end(), [this, sortKey](const BookInfo &a, const BookInfo &b) {
        if (sortKey == QStringLiteral("favorite") && a.favorite != b.favorite)
            return a.favorite;
        if (sortKey == QStringLiteral("imported") && a.importedAt != b.importedAt)
            return a.importedAt > b.importedAt;
        if (sortKey == QStringLiteral("author") && a.author.localeAwareCompare(b.author) != 0)
            return a.author.localeAwareCompare(b.author) < 0;
        const auto &history = m_manager->data().history;
        if (sortKey == QStringLiteral("recent") && history.value(a.id) != history.value(b.id))
            return history.value(a.id) > history.value(b.id);
        if (sortKey == QStringLiteral("year") && a.publicationYear != b.publicationYear)
            return a.publicationYear > b.publicationYear;
        const int title = a.title.localeAwareCompare(b.title);
        return title == 0 ? a.id < b.id : title < 0;
    });
    std::sort(folders.begin(), folders.end(), [](const ShelfRecord &a, const ShelfRecord &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });

    filtering.finish();
    PerformanceTimer list("library_list_update");
    PerformanceTrace::count("library_list_rebuilds");
    const QStringList anchorKey = visibleRowKey(topVisibleItem());
    QSignalBlocker blocker(m_books);
    m_bookItems.clear();
    m_coverKeys.clear();
    m_coverCache->setRequests({});
    m_books->clear();
    for (const ShelfRecord &shelf : folders) {
        auto *item = new QListWidgetItem(
            IconManager::instance()->icon(QStringLiteral("folder")), shelf.name);
        item->setData(Qt::UserRole, QStringLiteral("shelf"));
        item->setData(Qt::UserRole + 1, shelf.id);
        item->setToolTip(tr("打开书架：%1").arg(shelf.name));
        m_books->addItem(item);
    }
    for (const BookInfo &book : filtered) {
        auto *item = new QListWidgetItem;
        item->setData(Qt::UserRole, QStringLiteral("book"));
        item->setData(Qt::UserRole + 1, book.id);
        updateBookItem(item, book);
        m_books->addItem(item);
        m_bookItems.insert(book.id, item);
    }
    QListWidgetItem *firstKept = nullptr;
    QListWidgetItem *active = nullptr;
    QListWidgetItem *anchor = nullptr;
    for (int row = 0; row < m_books->count(); ++row) {
        QListWidgetItem *item = m_books->item(row);
        if (!anchorKey.isEmpty() && visibleRowKey(item) == anchorKey)
            anchor = item;
        const QString id = item->data(Qt::UserRole + 1).toString();
        if (item->data(Qt::UserRole).toString() != QStringLiteral("book") || !kept.contains(id))
            continue;
        item->setSelected(true);
        if (!firstKept)
            firstKept = item;
        if (id == currentId)
            active = item;
    }
    if (active || firstKept)
        m_books->setCurrentItem(active ? active : firstKept, QItemSelectionModel::NoUpdate);
    if (anchor)
        m_books->scrollToItem(anchor, QAbstractItemView::PositionAtTop);
    const bool empty = m_books->count() == 0;
    if (empty) {
        QString message;
        if (hasFilters)
            message = tr("没有匹配的结果");
        else {
            switch (nav.kind) {
            case Navigation::All: message = tr("拖入 PDF，开始建立你的书库"); break;
            case Navigation::Recent: message = tr("读过的书会出现在这里"); break;
            case Navigation::Favorites: message = tr("收藏的书会出现在这里"); break;
            case Navigation::Trash: message = tr("回收站为空"); break;
            case Navigation::ShelfRoot: message = tr("尚未创建书架"); break;
            case Navigation::Shelf: message = tr("此书架为空"); break;
            }
        }
        m_emptyMessage->setText(message);
        m_emptyClear->setVisible(hasFilters);
        m_emptyImport->setVisible(!hasFilters && nav.kind == Navigation::All);
    }
    m_emptyPane->setVisible(empty);
    m_matchingBooks = filtered.size();
    PerformanceTrace::observe("library_matching_books", m_matchingBooks);
    refreshInfo();
}

QStringList LibraryView::selectedBookIds() const
{
    QStringList ids;
    if (!m_books)
        return ids;
    for (const QListWidgetItem *item : m_books->selectedItems()) {
        if (!item->isHidden() && item->data(Qt::UserRole).toString() == QStringLiteral("book"))
            ids.append(item->data(Qt::UserRole + 1).toString());
    }
    return ids;
}

QString LibraryView::selectedBookId() const
{
    const QStringList ids = selectedBookIds();
    return ids.size() == 1 ? ids.first() : QString();
}

BookInfo LibraryView::selectedBook() const
{
    return m_manager ? m_manager->bookInfo(selectedBookId(), false) : BookInfo();
}

QVector<BookInfo> LibraryView::selectedBooks() const
{
    QVector<BookInfo> books;
    for (const QString &id : selectedBookIds())
        books.append(m_manager->bookInfo(id, false));
    return books;
}

bool LibraryView::coverView() const
{
    return m_coverMode;
}

bool LibraryView::canRunCommand(Command command) const
{
    if (m_busy || !m_manager)
        return false;
    if (command == Command::RestoreBackup || command == Command::Migration)
        return true;
    if (!m_manager->isOpen())
        return false;
    switch (command) {
    case Command::Information: case Command::NewShelf: case Command::Covers: case Command::List:
    case Command::Sort: case Command::Filter: case Command::ImportPackage: case Command::BackupLibrary:
    case Command::CheckLibrary: case Command::Storage:
        return true;
    case Command::RenameShelf: case Command::MoveShelf: case Command::DeleteShelf:
        return !targetShelfId().isEmpty();
    default:
        break;
    }
    const auto selected = m_books->selectedItems();
    qsizetype books = 0;
    qsizetype valid = 0;
    bool available = false;
    bool relocatable = false;
    bool favorites = false;
    bool unfavorited = false;
    for (const QListWidgetItem *item : selected) {
        if (item->isHidden() || item->data(Qt::UserRole).toString() != QStringLiteral("book"))
            continue;
        ++books;
        if (item->data(Qt::UserRole + 5).toBool())
            favorites = true;
        else
            unfavorited = true;
        if (!item->data(Qt::UserRole + 2).toInt())
            continue;
        ++valid;
        const auto source = SourceStatus(item->data(Qt::UserRole + 3).toInt());
        available |= source == SourceStatus::Verified || source == SourceStatus::Unverified;
        relocatable |= source == SourceStatus::Missing
            || ImportMode(item->data(Qt::UserRole + 4).toInt()) == ImportMode::Reference;
    }
    if (!books)
        return false;
    const bool trash = currentNavigation().kind == Navigation::Trash;
    if (command == Command::Restore || command == Command::Delete)
        return trash;
    if (command == Command::Verify || command == Command::ExportPackage || command == Command::CheckBooks
        || command == Command::RefreshAssets)
        return valid > 0;
    if (trash)
        return false;
    switch (command) {
    case Command::Favorite: return unfavorited;
    case Command::Unfavorite: return favorites;
    case Command::Open: return available;
    case Command::Edit: case Command::CustomCover: return books == 1 && valid == 1;
    case Command::RestoreCover: return books == 1 && available;
    case Command::AddToShelf: case Command::RemoveFromShelf:
        return !m_manager->data().shelves.isEmpty();
    case Command::Relocate: return relocatable;
    case Command::Convert: case Command::AddTags: case Command::RemoveTags: case Command::ReadingState:
        return valid > 0;
    case Command::Trash: return true;
    default: return false;
    }
}

void LibraryView::runCommand(Command command)
{
    if (!canRunCommand(command))
        return;
    switch (command) {
    case Command::Information: {
        QMessageBox info(QMessageBox::Information, tr("书库信息"), libraryOverview(), QMessageBox::Ok, this);
        info.setTextFormat(Qt::PlainText);
        info.exec();
        break;
    }
    case Command::NewShelf: createShelf(); break;
    case Command::RenameShelf: renameShelf(); break;
    case Command::MoveShelf: moveShelfDialog(); break;
    case Command::DeleteShelf: deleteShelf(); break;
    case Command::Favorite: setFavorite(true); break;
    case Command::Unfavorite: setFavorite(false); break;
    case Command::Trash: moveToTrash(); break;
    case Command::Restore: restoreBook(); break;
    case Command::Delete: deletePermanently(); break;
    case Command::Open: openSelected(); break;
    case Command::Edit: editBook(); break;
    case Command::CustomCover: changeCover(false); break;
    case Command::RestoreCover: changeCover(true); break;
    case Command::AddTags: editTags(false); break;
    case Command::RemoveTags: editTags(true); break;
    case Command::ReadingState: setReadingStatus(); break;
    case Command::AddToShelf: changeShelfMembership(false); break;
    case Command::RemoveFromShelf: changeShelfMembership(true); break;
    case Command::Verify: verifySelectedSources(); break;
    case Command::Relocate: changeSource(); break;
    case Command::Convert: convertSelectedSources(); break;
    case Command::Covers: onViewModeToggled(true); break;
    case Command::List: onViewModeToggled(false); break;
    case Command::Sort: m_sort->showPopup(); break;
    case Command::Filter:
        m_filterToggle->setChecked(true);
        m_tagFilter->setFocus();
        break;
    case Command::ImportPackage: importBookPackages(); break;
    case Command::ExportPackage: exportBookPackages(); break;
    case Command::BackupLibrary: backupLibrary(); break;
    case Command::RestoreBackup: restoreLibraryBackup(); break;
    case Command::Migration: migrationGuide(); break;
    case Command::CheckLibrary: showDataCheck(false, false); break;
    case Command::CheckBooks: showDataCheck(true, false); break;
    case Command::Storage: showDataCheck(false, true); break;
    case Command::RefreshAssets: emit refreshBookAssetsRequested(selectedBookIds()); break;
    }
}

void LibraryView::onBookSelectionChanged()
{
    refreshInfo();
}

QString LibraryView::libraryOverview() const
{
    const auto &data = m_manager->data();
    qsizetype favorites = 0;
    qsizetype trashed = 0;
    for (const BookRecord &book : data.books) {
        if (!book.deletedAt.isEmpty())
            ++trashed;
        else if (book.favorite)
            ++favorites;
    }
    return tr("%1\n\n书籍 %2　收藏 %3\n书架 %4　回收站 %5")
        .arg(QDir(data.rootPath).absolutePath()).arg(data.books.size() - trashed)
        .arg(favorites).arg(data.shelves.size()).arg(trashed);
}

void LibraryView::refreshInfo()
{
    PerformanceTimer timer("library_details_update");
    const QStringList ids = selectedBookIds();
    const BookInfo book = ids.size() == 1 && m_manager && m_manager->isOpen()
        ? m_manager->bookInfo(ids.constFirst(), false) : BookInfo();
    if (auto *item = m_bookItems.value(book.id)) {
        item->setData(Qt::UserRole + 2, book.schemaVersion);
        item->setData(Qt::UserRole + 3, int(book.sourceStatus));
        item->setData(Qt::UserRole + 4, int(book.mode));
    }
    m_matchCount->setText(ids.isEmpty() ? tr("%1 本书籍").arg(m_matchingBooks)
                                        : tr("%1 本书籍 · 已选 %2").arg(m_matchingBooks).arg(ids.size()));
    for (auto it = m_detailActions.cbegin(); it != m_detailActions.cend(); ++it)
        it.value()->setVisible(canRunCommand(it.key()));
    emit commandStateChanged();

    m_cover->clear();
    m_cover->hide();
    m_detailCover = {};
    scheduleCovers();
    m_author->clear();
    m_meta->clear();
    m_source->clear();
    m_counts->clear();
    m_counts->hide();
    m_author->setVisible(ids.size() == 1 && book.schemaVersion);
    m_source->setVisible(ids.size() == 1);
    m_statsButton->hide();

    if (!m_manager || !m_manager->isOpen()) {
        m_title->clear();
        return;
    }
    if (ids.isEmpty()) {
        const QString shelfId = targetShelfId();
        if (const ShelfRecord *shelf = m_manager->data().shelf(shelfId)) {
            m_title->setText(shelf->name);
            m_meta->setText(tr("所属书架：%1\n书籍 %2")
                .arg(shelf->parentId.isEmpty() ? tr("根书架") : shelfPath(shelf->parentId))
                .arg(shelf->bookIds.size()));
            return;
        }
        m_title->setText(QDir(m_manager->rootPath()).dirName());
        m_meta->setText(libraryOverview());
        return;
    }

    if (ids.size() > 1) {
        const QSet<QString> chosen(ids.cbegin(), ids.cend());
        QVector<BookInfo> books;
        for (const BookInfo &book : std::as_const(m_bookCache)) {
            if (chosen.contains(book.id))
                books.append(book);
        }
        m_title->setText(tr("已选 %1 本书籍").arg(ids.size()));
        if (books.isEmpty())
            return;
        const bool allValid = std::all_of(books.cbegin(), books.cend(),
            [](const BookInfo &book) { return book.schemaVersion > 0; });
        const auto &first = books.first();
        const auto common = [&](auto predicate, const QString &value) {
            return std::all_of(books.cbegin(), books.cend(), predicate) ? value : tr("混合");
        };
        QStringList tags = first.tags;
        for (const BookInfo &book : std::as_const(books)) {
            tags.removeIf([&](const QString &tag) {
                return !std::any_of(book.tags.cbegin(), book.tags.cend(), [&](const QString &other) {
                    return tag.toCaseFolded() == other.toCaseFolded();
                });
            });
        }
        m_meta->setText(tr("收藏：%1\n阅读状态：%2\n存储模式：%3\n共同标签：%4")
            .arg(common([&](const BookInfo &b) { return b.favorite == first.favorite; },
                    first.favorite ? tr("已收藏") : tr("未收藏")),
                 allValid ? common([&](const BookInfo &b) { return b.readingStatus == first.readingStatus; },
                    readingStatusLabel(first.readingStatus)) : tr("含异常清单"),
                 allValid ? common([&](const BookInfo &b) { return b.mode == first.mode; },
                    importModeDisplayName(first.mode)) : tr("含异常清单"),
                 tags.isEmpty() ? tr("无") : tags.join(QStringLiteral("、"))));
        return;
    }

    m_detailCover = coverKey(book, QSize(184, 184));
    coverReady(m_detailCover);
    m_title->setText(book.title);
    if (!book.schemaVersion) {
        m_source->setText(book.sourceError);
        return;
    }
    m_author->setText(book.author.isEmpty() ? tr("未知作者") : book.author);
    QStringList shelves;
    for (const ShelfRecord &shelf : m_manager->data().shelves) {
        if (shelf.bookIds.contains(book.id))
            shelves.append(shelfPath(shelf.id));
    }
    const ReadingState reading = m_manager->readingState(book.id);
    const QString readingText = reading.valid ? tr("\n上次阅读：第 %1 页").arg(reading.pageIndex + 1)
                                              : QString();
    m_meta->setText(tr("出版：%1　导入：%2\n阅读状态：%3\n标签：%4\n书架：%5%6%7")
        .arg(book.publicationYear ? QString::number(*book.publicationYear) : tr("未知"),
             book.importedAt.left(10), readingStatusLabel(book.readingStatus),
             book.tags.isEmpty() ? tr("无") : book.tags.join(QStringLiteral("、")),
             shelves.isEmpty() ? tr("无") : shelves.join(QStringLiteral("、")),
             readingText, book.remark.isEmpty() ? QString() : tr("\n备注：%1").arg(book.remark)));

    QString source = tr("%1 · %2\n%3：%4")
        .arg(importModeDisplayName(book.mode), sourceStatusLabel(book.sourceStatus),
             book.mode == ImportMode::Copy ? tr("书库内路径")
                 : book.sourceOverride ? tr("本机覆盖") : tr("清单路径"), book.resolvedSourcePath);
    source += book.sourceModified.isValid()
        ? tr("\n%1 · 修改于 %2").arg(humanSize(book.sourceActualSize),
                QLocale().toString(book.sourceModified.toLocalTime(), QLocale::ShortFormat))
        : tr("\n记录大小：%1").arg(humanSize(book.sizeBytes));
    if (!book.sourceError.isEmpty())
        source += QStringLiteral("\n") + book.sourceError;
    if (book.mode == ImportMode::Reference) {
        const QFileInfo retained(QDir(m_manager->rootPath()).filePath(book.directory + QStringLiteral("/source.pdf")));
        if (retained.isFile() && !retained.isSymLink())
            source += tr("\n内部副本仍占用 %1。").arg(humanSize(retained.size()));
    }
    m_source->setText(source);
    m_statsButton->show();
}

void LibraryView::onBookActivated()
{
    const QListWidgetItem *item = m_books ? m_books->currentItem() : nullptr;
    if (item && item->data(Qt::UserRole).toString() == QStringLiteral("shelf")) {
        selectShelf(item->data(Qt::UserRole + 1).toString());
        return;
    }
    if (!item || item->data(Qt::UserRole).toString() != QStringLiteral("book"))
        return;
    const BookInfo book = m_manager->bookInfo(item->data(Qt::UserRole + 1).toString(), false);
    if (!book.deleted)
        emit bookOpenRequested(book.id);
}

void LibraryView::editBook()
{
    const BookInfo book = selectedBook();
    if (!book.schemaVersion || book.deleted)
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("编辑书籍信息"));
    auto *form = new QFormLayout(&dialog);
    auto *title = new QLineEdit(book.title, &dialog);
    auto *author = new QLineEdit(book.author, &dialog);
    auto *year = new QLineEdit(&dialog);
    year->setPlaceholderText(tr("未知"));
    year->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[1-9][0-9]{3}")), year));
    if (book.publicationYear)
        year->setText(QString::number(*book.publicationYear));
    auto *remark = new QPlainTextEdit(book.remark, &dialog);
    auto *tags = new QPlainTextEdit(book.tags.join(QLatin1Char('\n')), &dialog);
    tags->setPlaceholderText(tr("每行一个标签"));
    tags->setMaximumHeight(90);
    auto *status = new QComboBox(&dialog);
    for (auto value : {ReadingStatus::Unread, ReadingStatus::Reading, ReadingStatus::Finished})
        status->addItem(readingStatusLabel(value), int(value));
    status->setCurrentIndex(status->findData(int(book.readingStatus)));

    form->addRow(tr("书名"), title);
    form->addRow(tr("作者"), author);
    form->addRow(tr("出版年份"), year);
    form->addRow(tr("备注"), remark);
    form->addRow(tr("标签"), tags);
    form->addRow(tr("阅读状态"), status);

    auto *extract = new QPushButton(tr("从 PDF 重新提取…"), &dialog);
    extract->setEnabled(book.sourceStatus == SourceStatus::Verified || book.sourceStatus == SourceStatus::Unverified);
    form->addRow(extract);
    connect(extract, &QPushButton::clicked, &dialog, [&] {
        BookMetadata candidates;
        QString error;
        if (!extractBookMetadata(book.id, &candidates, &error)) {
            if (!error.isEmpty())
                QMessageBox::warning(&dialog, tr("无法提取书籍信息"), error);
            return;
        }
        QDialog preview(&dialog);
        preview.setWindowTitle(tr("选择要采用的 PDF 元信息"));
        auto *layout = new QFormLayout(&preview);
        auto addCandidate = [&](const QString &label, const QString &value) {
            auto *select = new QCheckBox(&preview);
            select->setEnabled(!value.isEmpty());
            auto *text = new QLabel(value.isEmpty() ? tr("PDF 未提供") : value, &preview);
            text->setTextFormat(Qt::PlainText);
            text->setWordWrap(true);
            auto *row = new QHBoxLayout;
            row->addWidget(select);
            row->addWidget(text, 1);
            layout->addRow(label, row);
            return select;
        };
        auto *useTitle = addCandidate(tr("书名"), candidates.title);
        auto *useAuthor = addCandidate(tr("作者"), candidates.author);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, &preview);
        connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &preview, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
        layout->addRow(buttons);
        if (preview.exec() != QDialog::Accepted)
            return;
        if (useTitle->isChecked())
            title->setText(candidates.title);
        if (useAuthor->isChecked())
            author->setText(candidates.author);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        BookMetadata metadata;
        metadata.title = title->text().trimmed();
        metadata.author = author->text().trimmed();
        if (metadata.title.isEmpty() || (!year->text().isEmpty() && !year->hasAcceptableInput())) {
            QMessageBox::warning(&dialog, tr("书籍信息无效"), tr("请输入书名，出版年份留空或填写 1000–9999。"));
            return;
        }
        if (!year->text().isEmpty())
            metadata.publicationYear = year->text().toInt();
        metadata.remark = remark->toPlainText();
        metadata.tags = normalizedBookTags(tags->toPlainText().split(QLatin1Char('\n')));
        metadata.readingStatus = ReadingStatus(status->currentData().toInt());
        const bool upgrade = book.schemaVersion == 1 && static_cast<const BookMetadata &>(book) != metadata;
        if (upgrade && QMessageBox::question(&dialog, tr("升级书籍清单"),
                tr("保存时将此书清单升级至 schema 2，并保留原始清单副本。是否继续？"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        QString error;
        if (!m_manager->updateMetadata(book.id, metadata, book.fingerprint, upgrade, &error)) {
            QMessageBox::warning(&dialog, tr("无法保存书籍信息"), error);
            return;
        }
        dialog.accept();
    });
    dialog.resize(510, 430);
    dialog.exec();
}

void LibraryView::setStatus(const QString &message)
{
    emit statusMessage(message);
}

bool LibraryView::askImportMode(ImportMode *mode)
{
    const QStringList options{tr("复制到书库"), tr("引用原文件（不复制）")};
    bool accepted = false;
    const int initial = m_settings
            && m_settings->settings().defaultImportMode == ImportMode::Reference
        ? 1
        : 0;
    const QString choice = QInputDialog::getItem(this, tr("导入方式"), tr("选择导入方式："), options,
                                                 initial, false, &accepted);
    if (!accepted)
        return false;
    if (mode)
        *mode = choice == options.at(1) ? ImportMode::Reference : ImportMode::Copy;
    return true;
}

void LibraryView::importBooks()
{
    if (m_busy || !m_manager || !m_manager->isOpen())
        return;
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, tr("导入 PDF"), QString(), tr("PDF 文件 (*.pdf);;所有文件 (*)"));
    if (!paths.isEmpty())
        importFiles(paths);
}

void LibraryView::createShelf()
{
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("新建书架"), tr("书架名称："), QLineEdit::Normal,
                                                QString(), &accepted);
    if (!accepted || name.trimmed().isEmpty())
        return;
    const QString parentId = targetShelfId();
    QString error;
    QString id;
    if (!m_manager->createShelf(name.trimmed(), parentId, &error, &id)) {
        QMessageBox::warning(this, tr("新建书架失败"), error);
        return;
    }
    selectShelf(id);
}

void LibraryView::renameShelf()
{
    const ShelfRecord *shelf = m_manager->data().shelf(targetShelfId());
    if (!shelf)
        return;
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("重命名书架"), tr("书架名称："),
                                                QLineEdit::Normal, shelf->name, &accepted);
    if (!accepted || name.trimmed().isEmpty())
        return;
    QString error;
    if (!m_manager->renameShelf(shelf->id, name.trimmed(), &error))
        QMessageBox::warning(this, tr("重命名失败"), error);
}

void LibraryView::deleteShelf()
{
    const ShelfRecord *shelf = m_manager->data().shelf(targetShelfId());
    if (!shelf)
        return;
    const auto answer = QMessageBox::question(
        this, tr("删除书架"), tr("删除书架《%1》？书籍本身不会被删除；直接子书架会移到上一级。").arg(shelf->name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    QString error;
    if (!m_manager->deleteShelf(shelf->id, &error))
        QMessageBox::warning(this, tr("删除书架失败"), error);
}

void LibraryView::moveShelfDialog()
{
    const QString shelfId = targetShelfId();
    const ShelfRecord *selected = m_manager->data().shelf(shelfId);
    if (!selected)
        return;
    QStringList names{tr("根目录")};
    QStringList ids{QString()};
    for (const ShelfRecord &shelf : m_manager->data().shelves) {
        if (shelf.id == selected->id)
            continue;
        bool descendant = false;
        QString cursor = shelf.id;
        while (!cursor.isEmpty()) {
            if (cursor == selected->id) {
                descendant = true;
                break;
            }
            const ShelfRecord *parent = m_manager->data().shelf(cursor);
            cursor = parent ? parent->parentId : QString();
        }
        if (descendant)
            continue;
        names.append(shelfPath(shelf.id));
        ids.append(shelf.id);
    }
    bool accepted = false;
    const QString chosen = QInputDialog::getItem(this, tr("移动书架"), tr("目标位置："),
                                                  names, 0, false, &accepted);
    if (!accepted)
        return;
    const int index = names.indexOf(chosen);
    if (index < 0)
        return;
    QString error;
    if (!m_manager->moveShelf(shelfId, ids.value(index), &error)) {
        QMessageBox::warning(this, tr("移动书架失败"), error);
        return;
    }
    selectShelf(shelfId);
}

void LibraryView::showNavContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_navigation->itemAt(position);
    if (!item)
        return;
    m_navigation->setCurrentItem(item);
    m_books->clearSelection();
    QMenu menu(this);
    auto add = [this, &menu](const QString &label, Command command) {
        if (canRunCommand(command))
            menu.addAction(label, this, [this, command] { runCommand(command); });
    };
    add(tr("新建书架…"), Command::NewShelf);
    add(tr("重命名书架…"), Command::RenameShelf);
    add(tr("移动书架…"), Command::MoveShelf);
    add(tr("删除书架"), Command::DeleteShelf);
    menu.exec(m_navigation->viewport()->mapToGlobal(position));
}

void LibraryView::showBookContextMenu(const QPoint &position)
{
    QListWidgetItem *item = m_books->itemAt(position);
    if (!item)
        return;
    if (!item->isSelected())
        m_books->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
    if (item->data(Qt::UserRole).toString() == QStringLiteral("shelf")) {
        QMenu menu(this);
        const QString id = item->data(Qt::UserRole + 1).toString();
        m_books->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
        menu.addAction(tr("进入书架"), this, [this, id] { selectShelf(id); });
        menu.addAction(tr("新建子书架…"), this, [this] { runCommand(Command::NewShelf); });
        menu.addAction(tr("重命名书架…"), this, [this] { runCommand(Command::RenameShelf); });
        menu.addAction(tr("移动书架…"), this, [this] { runCommand(Command::MoveShelf); });
        menu.addAction(tr("删除书架"), this, [this] { runCommand(Command::DeleteShelf); });
        menu.exec(m_books->viewport()->mapToGlobal(position));
        return;
    }
    using C = Command;
    QMenu menu(this);
    auto add = [&](QMenu *target, const QString &label, C command) {
        target->addAction(label, this, [this, command] { runCommand(command); })
            ->setEnabled(canRunCommand(command));
    };
    if (currentNavigation().kind == Navigation::Trash) {
        add(&menu, tr("恢复"), C::Restore);
        add(&menu, tr("永久删除"), C::Delete);
        add(&menu, tr("检查源文件"), C::Verify);
    } else {
        add(&menu, tr("阅读"), C::Open);
        add(&menu, tr("编辑书籍信息…"), C::Edit);
        if (canRunCommand(C::Edit)) {
            auto *covers = menu.addMenu(tr("封面"));
            add(covers, tr("更换封面…"), C::CustomCover);
            add(covers, tr("恢复 PDF 首页封面"), C::RestoreCover);
        }
        auto *organize = menu.addMenu(tr("组织书籍"));
        add(organize, tr("收藏"), C::Favorite);
        add(organize, tr("取消收藏"), C::Unfavorite);
        add(organize, tr("加入书架…"), C::AddToShelf);
        add(organize, tr("移出书架…"), C::RemoveFromShelf);
        add(organize, tr("添加标签…"), C::AddTags);
        add(organize, tr("删除标签…"), C::RemoveTags);
        add(organize, tr("设置阅读状态…"), C::ReadingState);
        auto *sources = menu.addMenu(tr("源文件"));
        add(sources, tr("检查源文件"), C::Verify);
        add(sources, tr("重新定位…"), C::Relocate);
        add(sources, tr("转换存储模式…"), C::Convert);
        menu.addSeparator();
        add(&menu, tr("移入回收站"), C::Trash);
    }
    menu.addSeparator();
    add(&menu, tr("导出书籍包…"), C::ExportPackage);
    add(&menu, tr("检查所选书籍…"), C::CheckBooks);
    menu.exec(m_books->viewport()->mapToGlobal(position));
}

void LibraryView::selectBook(const QString &bookId)
{
    for (int row = 0; row < m_books->count(); ++row) {
        if (m_books->item(row)->data(Qt::UserRole).toString() == QStringLiteral("book")
            && m_books->item(row)->data(Qt::UserRole + 1).toString() == bookId) {
            m_books->setCurrentRow(row, QItemSelectionModel::ClearAndSelect);
            return;
        }
    }
}

void LibraryView::saveExpandedState()
{
    if (m_displayedLibrary.isEmpty())
        return;
    QStringList expanded;
    for (QTreeWidgetItemIterator iter(m_navigation); *iter; ++iter) {
        const QTreeWidgetItem *item = *iter;
        if (item->isExpanded()) {
            const QString type = item->data(0, Qt::UserRole).toString();
            expanded.append(type == QStringLiteral("shelves-root") ? type
                : item->data(0, Qt::UserRole + 1).toString());
        }
    }
    QSettings().setValue(QStringLiteral("library/expanded/") + m_displayedLibrary, expanded);
}

QString LibraryView::targetShelfId() const
{
    const auto selected = m_books->selectedItems();
    if (selected.size() == 1 && selected.first()->data(Qt::UserRole).toString() == QStringLiteral("shelf"))
        return selected.first()->data(Qt::UserRole + 1).toString();
    return currentShelfId();
}


void LibraryView::dragEnterEvent(QDragEnterEvent *event)
{
    if (m_busy || !m_manager || !m_manager->isOpen())
        return;
    if (event->source() == m_books && event->mimeData()->hasFormat(QStringLiteral("application/x-pano-book"))) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
        return;
    }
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

void LibraryView::dragMoveEvent(QDragMoveEvent *event)
{
    if (m_busy || !m_manager || !m_manager->isOpen())
        return;
    if (event->source() == m_books && event->mimeData()->hasFormat(QStringLiteral("application/x-pano-book"))) {
        const QPoint pos = m_navigation->viewport()->mapFrom(this, event->position().toPoint());
        if (m_navigation->itemAt(pos)) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
        }
        return;
    }
    event->acceptProposedAction();
}

void LibraryView::dropEvent(QDropEvent *event)
{
    if (m_busy || !m_manager || !m_manager->isOpen())
        return;

    if (event->source() == m_books && event->mimeData()->hasFormat(QStringLiteral("application/x-pano-book"))) {
        const QStringList ids = selectedBookIds();
        const QPoint pos = m_navigation->viewport()->mapFrom(this, event->position().toPoint());
        QTreeWidgetItem *target = m_navigation->itemAt(pos);
        if (!target || ids.isEmpty() || currentNavigation().kind == Navigation::Trash)
            return;
        const QString kind = target->data(0, Qt::UserRole).toString();
        const QString targetShelf = target->data(0, Qt::UserRole + 1).toString();
        const QString sourceShelf = currentShelfId();
        const bool additive = event->modifiers().testFlag(Qt::ControlModifier);
        if (kind != QStringLiteral("favorites") && kind != QStringLiteral("trash")
            && kind != QStringLiteral("shelf"))
            return;
        event->acceptProposedAction();
        if (kind == QStringLiteral("favorites"))
            setFavorite(true);
        else if (kind == QStringLiteral("trash"))
            moveToTrash();
        else {
            applyToBooks(tr("调整书架成员"), ids, [=, this](const BookInfo &book, const LibraryIo &,
                                                             QString *error, QString *) {
                if (!additive && !sourceShelf.isEmpty() && sourceShelf != targetShelf)
                    return m_manager->moveBookBetweenShelves(sourceShelf, targetShelf, book.id, error);
                return m_manager->addBookToShelf(targetShelf, book.id, error);
            });
        }
        return;
    }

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
    importFiles(paths);
}
} // namespace pano
