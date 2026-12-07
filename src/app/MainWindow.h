#pragma once

#include <QByteArray>
#include <SARibbonMainWindow.h>
#include <QHash>
#include <QVector>

#include <functional>
#include <memory>

#include "reader/PdfView.h"

class QAction;
class QActionGroup;
class QCloseEvent;
class QLabel;
class QLineEdit;
class QMenu;
class QSlider;
class QTimer;
class SARibbonCategory;
class SARibbonPanel;
class QStackedWidget;
class QTabWidget;
class QThread;

namespace pano {

class DocumentSession;
class LibraryView;
class ReaderWorkspace;
class LibraryManager;
class SettingsManager;
class ThemeManager;
struct LibraryWorkspace;

class MainWindow : public SARibbonMainWindow
{
    Q_OBJECT

public:
    enum class OpenOutcome { Ready, Failed, Cancelled };
    Q_ENUM(OpenOutcome)

    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool openLibraryPath(const QString &path, bool createIfMissing = false);
    bool openBook(const QString &bookId, QString *errorMessage = nullptr);
    bool requestOpenBook(const QString &bookId);
    void restoreLastSession(bool afterFailedSwitch = false);
    void restoreStartup(const QString &path = {});

signals:
    void bookOpenFinished(const QString &bookId, OpenOutcome outcome, const QString &error);
    void activeLibraryChanged();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void newLibrary();
    void openLibrary();
    void importIntoLibrary();
    void saveCurrent();
    void closeCurrentTab();
    void onTabChanged(int index);
    void importDroppedFiles(const QStringList &paths);
    void onTabCloseRequested(int index);
    void openBookFromLibrary(const QString &bookId);
    void setToolFromAction();
    void updateActions();
    void updateSessionStatus();
    void showPreferences();
    void toggleFullscreen();
    void showShortcuts();
    void showAbout();
    void showDiagnostics();
    void zoomIn();
    void zoomOut();
    void fitWidth();
    void fitPage();
    void rotateClockwise();

private:
    void openHelpDocument(const QString &title, const QStringList &relativePaths);
    void openProjectHome();

    struct PendingOpen;
    struct OpenBatch {
        QSet<QString> pending;
        int succeeded = 0;
        int failed = 0;
        int cancelled = 0;
    };
    void requestOpenBooks(const QStringList &bookIds);
    bool queueOpenBook(const QString &bookId, bool activate, bool restoring = false);
    void advanceOpenQueue();
    void finishOpenWorker(const std::shared_ptr<PendingOpen> &request);
    void publishOpen(const std::shared_ptr<PendingOpen> &request);
    void failOpen(const std::shared_ptr<PendingOpen> &request, const QString &error);
    bool cancelPendingOpen(const QString &bookId, bool saveWorkspace = true);
    void cancelPendingOpens();
    void stopOpenWorker();
    bool restoringBooks() const;
    bool initializeBook(const QString &bookId, VerifiedPdfSource source, QWidget *loadingTab,
                        QString *error);
    void exportPreferences();
    void importPreferences();
    void buildUi();
    void buildActions();
    void buildRibbon();
    void buildLibraryRibbon(SARibbonCategory *page);
    void buildReadingRibbon(SARibbonCategory *page);
    void buildMarkupRibbon(SARibbonCategory *page);
    void buildNotesRibbon(SARibbonCategory *page);
    void buildStatusBar();
    QLineEdit *addPageField(QWidget *parent);
    QLineEdit *addZoomField(QWidget *parent);
    void bindWorkspace(ReaderWorkspace *workspace);
    void updateRibbonState();
    void applyRibbonAppearance();
    void refreshRibbonLayout();
    void scheduleRibbonLayout();
    QAction *toolAction(PdfView::Tool tool) const;
    QAction *ribbonAction(const QString &label, const QString &icon, bool reader,
                          const std::function<void()> &run);
    QWidget *buildWelcomePage();
    QWidget *buildLibraryEntries(QWidget *parent);
    void populateLibraryMenu();
    void manageLibraries();
    void openLibraryEntry(const QString &id);
    void relocateLibraryEntry(const QString &id);
    void removeLibraryEntry(const QString &id);
    bool closeLibrary();
    bool switchLibrary(const QString &path, bool createIfMissing, const QString &expectedId);
    bool persistWorkspace();
    DocumentSession *currentSession() const;
    ReaderWorkspace *currentWorkspace() const;
    void attachSession(DocumentSession *session, QWidget *loadingTab);
    void detachSession(DocumentSession *session);
    void connectSession(DocumentSession *session);
    void addReaderTab(DocumentSession *session);
    bool updateOpenTabs();
    bool closeAllSessions(bool prompt, bool requireSaved = false);
    bool closeSessionForBook(const QString &bookId);
    bool saveSession(DocumentSession *session, bool promptOnFailure, bool requireSaved = false);
    void updateTabTitle(DocumentSession *session);
    void updateWindowTitle();
    void applyThemeFromSettings();
    void applyBaseAppearance();
    void setStatus(const QString &message);
    void showError(const QString &title, const QString &message);
    void updateLibraryTab();

    LibraryManager *m_manager = nullptr;
    SettingsManager *m_settings = nullptr;
    ThemeManager *m_themes = nullptr;
    QMetaObject::Connection m_screenDpiChanged;
    bool m_ribbonLayoutPending = false;
    bool m_ribbonShown = false;
    QTabWidget *m_tabs = nullptr;
    LibraryView *m_libraryView = nullptr;
    QStackedWidget *m_libraryPage = nullptr;
    QWidget *m_welcome = nullptr;
    QLabel *m_workspaceDiagnostic = nullptr;
    QMenu *m_openLibraryMenu = nullptr;
    QString m_activeLibraryEntry;
    QString m_workspaceSaveError;
    bool m_changingLibrary = false;
    QLabel *m_statusLabel = nullptr;
    QWidget *m_statusNavigation = nullptr;
    QWidget *m_statusZoom = nullptr;
    QVector<DocumentSession *> m_sessions;
    QHash<QString, std::shared_ptr<PendingOpen>> m_pendingOpens;
    QList<QString> m_openQueue;
    QList<OpenBatch> m_openBatches;
    std::shared_ptr<PendingOpen> m_waitingOpen;
    QThread *m_openWorker = nullptr;
    QTimer *m_openDispatch = nullptr;

    QAction *m_newLibraryAction = nullptr;
    QAction *m_openLibraryAction = nullptr;
    QAction *m_importAction = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_closeLibraryAction = nullptr;
    QAction *m_closeTabAction = nullptr;
    QAction *m_quitAction = nullptr;
    QAction *m_undoAction = nullptr;
    QAction *m_redoAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QAction *m_editNoteAction = nullptr;
    QAction *m_zoomInAction = nullptr;
    QAction *m_zoomOutAction = nullptr;
    QAction *m_fitWidthAction = nullptr;
    QAction *m_fitPageAction = nullptr;
    QAction *m_rotateAction = nullptr;
    QAction *m_settingsAction = nullptr;
    QAction *m_shortcutsAction = nullptr;
    QAction *m_aboutAction = nullptr;
    QAction *m_diagnosticsAction = nullptr;
    QAction *m_fullscreenAction = nullptr;
    QActionGroup *m_toolGroup = nullptr;
    QVector<QAction *> m_toolActions;
    struct PageField { QLineEdit *edit; QLabel *total; };
    QList<PageField> m_pageFields;
    QList<QLineEdit *> m_zoomFields;
    QList<QAction *> m_readerActions;
    QList<QAction *> m_canvasShortcuts;
    QList<QAction *> m_workspaceShortcuts;
    QHash<int, QAction *> m_noteActions;
    QHash<int, QAction *> m_libraryActions;
    QAction *m_firstPage = nullptr;
    QAction *m_prevPage = nullptr;
    QAction *m_nextPage = nullptr;
    QAction *m_lastPage = nullptr;
    QAction *m_back = nullptr;
    QAction *m_forward = nullptr;
    QAction *m_singlePage = nullptr;
    QAction *m_facingPages = nullptr;
    QAction *m_continuous = nullptr;
    QAction *m_firstPageAlone = nullptr;
    QAction *m_leftSidebar = nullptr;
    QAction *m_rightSidebar = nullptr;
    QAction *m_formatPanel = nullptr;
    QAction *m_ribbonFold = nullptr;
    SARibbonPanel *m_stylePanel = nullptr;
    SARibbonPanel *m_colorsPanel = nullptr;
    QStackedWidget *m_styleHost = nullptr;
    QStackedWidget *m_colorsHost = nullptr;
    QLabel *m_feedbackLabel = nullptr;
    QTimer *m_feedbackTimer = nullptr;
    QSlider *m_zoomSlider = nullptr;
    ReaderWorkspace *m_activeWorkspace = nullptr;
    int m_ribbonScene = -1;
    int m_lastReaderRibbon = 2;
    bool m_restoringRibbonMode = true;
    bool m_fullscreen = false;
    Qt::WindowStates m_savedWindowFlags;
    QByteArray m_savedWindowState;
    QByteArray m_savedGeometry;
};

} // namespace pano
