#pragma once

#include <QWidget>
#include <QSet>

#include <functional>
#include <memory>

#include "app/LibraryCoverCache.h"
#include "common/LibraryTypes.h"

class QComboBox;
class QDragMoveEvent;
class QLabel;
class QHideEvent;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSplitter;
class QShowEvent;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace pano {

class LibraryManager;
struct LibraryIo;
struct BatchResult;
struct ExchangeSnapshot;
enum class ExchangeMode;
class SettingsManager;

// Library tab: navigation tree, book list with search/sort, and the selected
// book's details/actions. It never opens a document itself; MainWindow owns
// reader tabs and sessions.
class LibraryView : public QWidget
{
    Q_OBJECT

public:
    explicit LibraryView(LibraryManager *manager, SettingsManager *settings = nullptr,
                         QWidget *parent = nullptr);
    ~LibraryView() override;

    void refresh();
    void refreshBooks();
    void selectBook(const QString &bookId);
    void importBooks();
    void importFiles(const QStringList &paths);
    enum class Command {
        Information, NewShelf, RenameShelf, MoveShelf, DeleteShelf, Favorite, Unfavorite, Trash,
        Restore, Delete, Open, Edit, CustomCover, RestoreCover, AddTags, RemoveTags, ReadingState,
        AddToShelf, RemoveFromShelf, Verify, Relocate, Convert, Covers, List, Sort, Filter, ImportPackage, ExportPackage, BackupLibrary, RestoreBackup, Migration, CheckLibrary, CheckBooks, Storage, RefreshAssets
    };
    bool isBusy() const { return m_busy; }
    bool canRunCommand(Command command) const;
    void runCommand(Command command);
    bool coverView() const;
    bool visibleCoversReady() const;
    void setBeforeBookChangeHandler(std::function<bool(const QString &)> handler)
    {
        m_beforeBookChange = std::move(handler);
    }

    using SnapshotHandler = std::function<bool(const QStringList &, QHash<QString, QSet<QString>> *, QString *)>;
    void setSnapshotHandler(SnapshotHandler handler) { m_prepareSnapshot = std::move(handler); }

signals:
    void bookOpenRequested(const QString &bookId);
    void booksOpenRequested(const QStringList &bookIds);
    void commandStateChanged();
    void restoredLibraryOpenRequested(const QString &path);
    void refreshBookAssetsRequested(const QStringList &ids);
    void statusMessage(const QString &message);

private slots:
    void onNavigationChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void onBookSelectionChanged();
    void onBookActivated();
    void moveToTrash();
    void restoreBook();
    void deletePermanently();
    void changeSource();
    void verifySelectedSources();
    void convertSelectedSources();
    void openSelected();
    void editTags(bool remove);
    void setReadingStatus();
    void setFavorite(bool favorite);
    void changeShelfMembership(bool remove);
    void editBook();
    void changeCover(bool restore);
    bool extractBookMetadata(const QString &bookId, BookMetadata *metadata, QString *error);
    void createShelf();
    void renameShelf();
    void deleteShelf();
    void showBookContextMenu(const QPoint &position);
    void showNavContextMenu(const QPoint &position);
    void moveShelfDialog();
    void onViewModeToggled(bool cover);
    void onSplitterMoved();
    void onBreadcrumbActivated(const QString &target);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Navigation {
        enum Kind { All, Recent, Favorites, ShelfRoot, Shelf, Trash } kind = All;
        QString shelfId;
    };

    void buildUi();
    void rebuildNavigation();
    void reloadBookCache(bool retryCovers);
    void refreshTagFilter();
    void applyPendingChanges();
    QStringList visibleRowKey(const QListWidgetItem *item) const;
    QListWidgetItem *topVisibleItem() const;
    int firstRowAtY(int y) const;
    void refreshInfo();
    Navigation currentNavigation() const;
    void saveExpandedState();
    QString libraryOverview() const;
    void clearFilters();
    QString targetShelfId() const;
    QString selectedBookId() const;
    QStringList selectedBookIds() const;
    QVector<BookInfo> selectedBooks() const;
    bool confirmBooks(const QString &title, const QString &message, const QStringList &ids);
    using BookOperation = std::function<bool(const BookInfo &, const LibraryIo &, QString *, QString *)>;
    void applyToBooks(const QString &action, const QStringList &ids, const BookOperation &operation,
                      bool closeSessions = false, bool writes = true);
    QVector<BatchResult> runBatch(const QString &action, const QStringList &targets,
        const std::function<BatchResult(const QString &, const LibraryIo &)> &operation);
    void showBatchResults(const QString &action, const QVector<BatchResult> &results);
    QHash<QString, QString> previewSourceMatches(const QVector<BookInfo> &books);
    void exportBookPackages();
    void importBookPackages();
    void backupLibrary();
    void restoreLibraryBackup();
    void migrationGuide();
    void showDataCheck(bool selected, bool storageOnly);
    bool chooseExchangeMode(const QString &title, ExchangeMode *mode, bool *includeHistory = nullptr);
    bool makeSnapshot(const QStringList &ids, ExchangeSnapshot *snapshot, QString *error);
    void withTask(const QString &title, const std::function<void(const LibraryIo &)> &operation);
    class Task;
    void setStatus(const QString &message);
    BookInfo selectedBook() const;
    // Returns the already loaded row for a book without re-reading and
    // re-parsing document.json from disk.  Used by batch operations whose
    // targets are normally visible in the library list.
    const BookInfo *cachedBook(const QString &id) const
    {
        const auto it = m_bookIndexes.constFind(id);
        if (it == m_bookIndexes.cend())
            return nullptr;
        const qsizetype index = it.value();
        if (index < 0 || index >= m_bookCache.size() || m_bookCache.at(index).id != id)
            return nullptr;
        return &m_bookCache.at(index);
    }
    bool askImportMode(ImportMode *mode);
    QWidget *buildInfoPane();
    void applyViewMode(bool cover);
    void updateBookItem(QListWidgetItem *item, const BookInfo &book);
    void updatePresentation(bool modeChanged);
    void scheduleCovers(int delay = 0);
    void requestCovers();
    LibraryCoverCache::Key coverKey(const BookInfo &book, const QSize &size) const;
    void coverReady(const LibraryCoverCache::Key &key);
    void updateBreadcrumb();
    void selectShelf(const QString &shelfId);
    QString shelfPath(const QString &shelfId) const;
    QString currentShelfId() const;

    LibraryManager *m_manager = nullptr;
    SettingsManager *m_settings = nullptr;
    QTreeWidget *m_navigation = nullptr;
    QLineEdit *m_search = nullptr;
    QTimer *m_searchTimer = nullptr;
    QComboBox *m_sort = nullptr;
    QComboBox *m_tagFilter = nullptr;
    QComboBox *m_statusFilter = nullptr;
    QComboBox *m_modeFilter = nullptr;
    QComboBox *m_sourceFilter = nullptr;
    QToolButton *m_filterToggle = nullptr;
    QPushButton *m_clearFilters = nullptr;
    QLabel *m_matchCount = nullptr;
    int m_matchingBooks = 0;
    QListWidget *m_books = nullptr;
    QWidget *m_emptyPane = nullptr;
    QLabel *m_emptyMessage = nullptr;
    QPushButton *m_emptyImport = nullptr;
    QPushButton *m_emptyClear = nullptr;
    QSplitter *m_splitter = nullptr;
    QLabel *m_breadcrumb = nullptr;
    QToolButton *m_viewToggle = nullptr;
    QWidget *m_infoPane = nullptr;
    QLabel *m_cover = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_author = nullptr;
    QLabel *m_meta = nullptr;
    QLabel *m_source = nullptr;
    QLabel *m_counts = nullptr;
    QHash<Command, QPushButton *> m_detailActions;
    QPushButton *m_statsButton = nullptr;
    QVector<BookInfo> m_bookCache;
    QHash<QString, qsizetype> m_bookIndexes;
    QHash<QString, QListWidgetItem *> m_bookItems;
    QHash<QString, quint64> m_coverRevisions;
    std::unique_ptr<LibraryCoverCache> m_coverCache;
    QTimer *m_coverTimer = nullptr;
    QHash<QString, LibraryCoverCache::Key> m_coverKeys;
    QList<LibraryCoverCache::Key> m_visibleCovers;
    LibraryCoverCache::Key m_detailCover;
    QHash<QString, QSet<BookChange>> m_pendingBookChanges;
    QString m_displayedLibrary;
    quint64 m_displayedGeneration = 0;
    bool m_reloadPending = false;
    bool m_shelvesPending = false;
    int m_regularSort = 0;
    bool m_busy = false;
    bool m_coverMode = true;
    bool m_appearanceUpdatePending = false;
    std::function<bool(const QString &)> m_beforeBookChange;
    SnapshotHandler m_prepareSnapshot;
};

} // namespace pano
