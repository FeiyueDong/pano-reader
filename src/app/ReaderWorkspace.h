#pragma once

#include <QHash>
#include <QList>
#include <QPointer>
#include <QWidget>
#include <QPoint>

#include "annotation/Annotation.h"
#include "reader/PdfView.h"

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QMenu;
class QLineEdit;
class QPdfSearchModel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTimer;
class QToolButton;
class QTreeView;
class QSplitter;
class QPdfBookmarkModel;
class QTreeWidget;
class QTreeWidgetItem;

namespace pano {

class DocumentSession;
class NoteEditDialog;
class NoteReviewWindow;
class MarkdownPreview;
class PageRenderer;
class PdfSearchController;
struct NoteDocumentRange;

// Document workspace: PDF canvas, sidebars, transient tools and note editor.
class ReaderWorkspace : public QWidget
{
    Q_OBJECT

public:
    explicit ReaderWorkspace(DocumentSession *session, QWidget *parent = nullptr);
    ~ReaderWorkspace() override;

public:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    PdfView *view() const { return m_view; }
    DocumentSession *session() const { return m_session; }

    bool isEditingNote() const;
    void beginNoteEdit();
    void commitNoteEdit();
    void cancelNoteEdit();
    bool commitPendingNote(QString *errorMessage = nullptr);
    void insertImageIntoNote();
    void startRegionCapture();
    void refreshAll();
    void refreshReadingData();
    void flushPendingStyle();
    void reloadToolPreset();
    void leaveWorkspace();
    QWidget *toolStyleWidget() const { return m_contextWidget; }
    QWidget *quickColorsWidget() const { return m_quickColorsWidget; }
    bool hasQuickColors() const;
    bool hasToolStyle() const;
    bool sidebarVisible(bool left) const;
    void setSidebarVisible(bool left, bool visible);
    void showFormatPanel();
    bool canNavigateBack() const { return m_historyIndex > 0; }
    bool canNavigateForward() const { return m_historyIndex >= 0 && m_historyIndex + 1 < m_history.size(); }
    enum class NoteCommand {
        NewNote, NewGroup, Edit, Rename, Move, Up, Down, Delete, Link, Unlink, Locate,
        Browse, Find, Preview, Review, ReviewBook, ReviewGroup, ReviewNote, ReportZip,
        Markdown, BookMarkdown, Json
    };
    QSet<QString> draftAssets() const;
    bool canRunNoteCommand(NoteCommand command) const;
    void runNoteCommand(NoteCommand command);
    void setFullscreenMode(bool fullscreen);
    bool closeTransientUi();
    void toggleSearchBar();
    void openSearchPanel();
    void navigateBack();
    void navigateForward();
    void clearNavigationHistory();
    void addBookmarkHere();
    bool prepareToClose();
    void exportNoteMarkdown(const QString &noteId, const QString &path, QString *error);
    void exportBookMarkdown(const QString &directory, QString *error);
    void exportBookJson(const QString &path, QString *error);
    void openNoteReview();

signals:
    void commandStateChanged();
    void statusMessage(const QString &message);
    void fullscreenRequested();
    void activationRequested();

private slots:
    void onAnnotationsChanged();
    void onSelectionChanged(const QString &annotationId);
    void onNoteRequested(const QString &annotationId);
    void onNotePointRequested(int pageIndex, const QPointF &pagePoint, const AnnotationStyle &style);
    void onNoteDeleteRequested(const QString &annotationId);
    void onNoteListItemActivated(QListWidgetItem *item);
    void onToolChanged(PdfView::Tool tool);
    void chooseStrokeColor();
    void chooseFillColor();
    void updateNotePanel();
    void updateDetailPanel();
    void applyFormatPanel();
    void finishCapture(int sourcePage, const QImage &image);
    void refreshOutline();
    void refreshThumbnails();
    void requestNearbyThumbnails(bool requested = false);
    void onThumbnailRendered(int page, const QSize &size, const QImage &image, quint64 requestId);
    void onThumbnailFailed(int page, const QSize &size, quint64 requestId);
    void onThumbnailActivated(QListWidgetItem *item);
    void onOutlineActivated(const QModelIndex &index);
    void onPageChanged(int page);
    void onRotationChanged(int degrees);
    void scheduleStyleApply();
    void schedulePresetSave();
    void saveToolPresets();
    void persistPanelState();
    void updateFloatingToolBars();
    void onNavigated(int pageIndex, const QPointF &pagePoint, int reason);
    void onAboutToNavigate(int fromPage, const QPointF &fromPoint, int targetPage,
                           const QPointF &targetPoint, int reason);
    void runSearch();
    void refreshSearchResults(const QList<int> &pages);
    void activateSearchResult(QListWidgetItem *item);
    void nextSearchResult();
    void previousSearchResult();
    void refreshBookmarks();
    void activateBookmark(QListWidgetItem *item);
    bool addBookmarkAt(int pageIndex, const QPointF &pagePoint);
    void renameSelectedBookmark();
    void deleteSelectedBookmark();
    void updateHistoryActions();

private:
    void buildUi();
    void buildToolStyleWidget();
    void editContentAnnotation(Annotation annotation);
    void editContentById(const QString &id);
    void openContentLink(const QString &id);
    void editObjectTextStyle();
    void editPresetTextStyle();
    void buildQuickColorsWidget();
    void syncToolControls();
    void syncQuickColors();
    void editQuickColors();
    void exportSelectedMarkdown();
    NoteDocumentRange selectedReportRange() const;
    QString reportRangeName(const NoteDocumentRange &range) const;
    void openNoteReview(const NoteDocumentRange &range);
    void chooseReportZip();
    void chooseBookMarkdown();
    void chooseBookJson();
    void linkSelectedNote();
    void unlinkSelectedNote();
    void locateSelectedNote();
    void positionFullscreenExit();
    void buildFloatingToolBars();
    void applyTextMarkup(AnnotationType type, bool withNote = false);
    void applyRegionAction(PdfView::RegionAction action);
    QWidget *buildSearchBar();
    QWidget *buildBookmarkTab();
    QWidget *buildAnnotationTab();
    QWidget *buildNoteTab();
    QWidget *buildLeftDock();
    QWidget *buildRightDock();
    QWidget *buildDetailPane();
    void refreshAnnotationList();
    void refreshAuxiliaryPanels(bool requested = false);
    void resetSearch();
    void refreshAnnotationPreview();
    void updateThumbnailLayout();
    QSize thumbnailRequestSize(int page) const;
    void showThumbnail(int page, const QImage &image);
    QListWidgetItem *makeAnnotationItem(const Annotation &annotation) const;
    const Annotation *currentAnnotation() const;
    AnnotationStyle styleFromControls() const;
    void setControlsFromStyle(const AnnotationStyle &style);
    void updateColorButton(QPushButton *button, const QColor &color);
    void applyToolPreset(PdfView::Tool tool);
    QString presetIdFor(PdfView::Tool tool) const;
    void refreshNoteTree();
    void updateNotePreview();
    void openNoteForAnnotation(const QString &annotationId);
    void openNoteEditor(const QString &noteId);
    enum class ExcerptTarget { New, Current, Chosen };
    void addExcerptActions(QMenu *menu, const std::function<void(ExcerptTarget)> &insert);
    NoteEditDialog *excerptTarget(ExcerptTarget target, const QString &boundNoteId = {});
    void insertTextExcerpt(ExcerptTarget target);
    void insertRegionExcerpt(const QImage &image, int sourcePage, ExcerptTarget target,
                             const QString &boundNoteId = {});
    void chooseRegionExcerptTarget(const QImage &image, int sourcePage);
    void startEditorCapture();
    QString excerptSourceLine(int pageIndex) const;
    NoteEditDialog *ensureNoteDialog();
    void createIndependentNote(const QString &parentGroupId = QString());
    void createGroupUnder(const QString &parentGroupId = QString());
    void renameSelectedNoteNode();
    void moveSelectedNoteNode();
    void deleteSelectedNoteNode();
    void showNoteContextMenu(const QPoint &pos);
    void applyNoteFilter();
    QString selectedNoteNodeId() const;
    QString selectedParentGroupId() const;
    void showStatus(const QString &text);

    DocumentSession *m_session = nullptr;
    PdfView *m_view = nullptr;
    NoteEditDialog *m_noteDialog = nullptr;
    QPointer<NoteReviewWindow> m_reviewWindow;
    QTreeWidget *m_noteTreeWidget = nullptr;
    bool m_noteTreeInitialized = false;
    MarkdownPreview *m_notePreview = nullptr;
    QLabel *m_noteInfoLabel = nullptr;
    QLineEdit *m_noteFilterEdit = nullptr;
    QLabel *m_noteFilterCount = nullptr;
    QStringList m_preFilterExpanded;
    bool m_filterActive = false;
    QComboBox *m_noteSortCombo = nullptr;
    QString m_captureNoteId;
    QWidget *m_textFloat = nullptr;
    QWidget *m_regionFloat = nullptr;

    QSplitter *m_splitter = nullptr;
    int m_leftWidth = 240;
    int m_rightWidth = 340;
    QWidget *m_leftDock = nullptr;
    QWidget *m_rightDock = nullptr;
    QWidget *m_leftPanel = nullptr;
    QWidget *m_rightPanel = nullptr;
    QTabWidget *m_leftTabs = nullptr;
    QTabWidget *m_rightTabs = nullptr;

    QTreeView *m_outlineView = nullptr;
    QPdfBookmarkModel *m_outlineModel = nullptr;
    QLabel *m_outlineEmpty = nullptr;
    bool m_firstPageReady = false;
    bool m_outlinePending = false;
    bool m_thumbnailPending = false;
    bool m_bookmarksPending = false;
    bool m_notesPending = false;
    bool m_annotationsPending = false;
    QListWidget *m_thumbnailList = nullptr;
    PageRenderer *m_thumbRenderer = nullptr;
    QTimer *m_thumbRefreshTimer = nullptr;
    QHash<int, quint64> m_thumbRequests;
    QSet<int> m_thumbGenerated;
    QSet<int> m_thumbFailed;
    QHash<int, int> m_thumbRetries;
    QListWidget *m_annotationList = nullptr;
    QListWidget *m_bookmarkList = nullptr;
    QPushButton *m_bookmarkAddButton = nullptr;
    QPushButton *m_bookmarkDeleteButton = nullptr;
    QComboBox *m_annotationFilter = nullptr;
    QComboBox *m_annotationSort = nullptr;
    QCheckBox *m_noteOnlyCheck = nullptr;
    QLabel *m_annotationPreview = nullptr;
    QLabel *m_annotationNotShown = nullptr;

    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailMeta = nullptr;
    QWidget *m_detailFields = nullptr;
    QPushButton *m_formatEditContent = nullptr;
    QPushButton *m_formatTextStyle = nullptr;
    QPushButton *m_formatColorButton = nullptr;
    QDoubleSpinBox *m_formatWidthSpin = nullptr;
    QComboBox *m_formatLineStyle = nullptr;
    QComboBox *m_formatStartEnding = nullptr;
    QComboBox *m_formatEndEnding = nullptr;
    QComboBox *m_formatBlend = nullptr;
    QFormLayout *m_formatForm = nullptr;
    QWidget *m_formatFillRow = nullptr;
    QCheckBox *m_formatStrokeCheck = nullptr;
    QCheckBox *m_formatFillCheck = nullptr;
    QPushButton *m_formatFillButton = nullptr;
    QSlider *m_formatOpacity = nullptr;
    QLabel *m_formatOpacityValue = nullptr;
    bool m_syncingFormat = false;

    QToolButton *m_exitFullscreenButton = nullptr;
    int m_fullscreenAnchorPage = -1;
    QPointF m_fullscreenAnchorPoint;



    QWidget *m_contextWidget = nullptr;
    QWidget *m_quickColorsWidget = nullptr;
    QList<QToolButton *> m_quickColorButtons;
    QToolButton *m_currentColorButton = nullptr;
    AnnotationStyle m_displayedToolStyle;
    QWidget *m_colorWidget = nullptr;
    QWidget *m_fillWidget = nullptr;
    QWidget *m_widthWidget = nullptr;
    QWidget *m_opacityWidget = nullptr;
    QWidget *m_lineStyleWidget = nullptr;
    QWidget *m_blendWidget = nullptr;
    QPushButton *m_toolTextStyle = nullptr;
    QPushButton *m_colorButton = nullptr;
    QPushButton *m_fillButton = nullptr;
    QCheckBox *m_fillCheck = nullptr;
    QDoubleSpinBox *m_widthSpin = nullptr;
    QSlider *m_opacitySlider = nullptr;
    QLabel *m_opacityValue = nullptr;
    QComboBox *m_lineStyleCombo = nullptr;
    QCheckBox *m_strokeCheck = nullptr;
    QComboBox *m_blendCombo = nullptr;
    QWidget *m_eraserWidget = nullptr;
    QSpinBox *m_eraserRadiusSpin = nullptr;

    QTimer *m_styleTimer = nullptr;
    QTimer *m_presetTimer = nullptr;
    QTimer *m_panelSaveTimer = nullptr;
    QTimer *m_searchTimer = nullptr;
    PdfSearchController *m_search = nullptr;
    QWidget *m_searchBar = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_searchCount = nullptr;
    QListWidget *m_searchResults = nullptr;
    QToolButton *m_searchStop = nullptr;
    QHash<int, qsizetype> m_searchPublished;
    QHash<int, QVector<QRectF>> m_searchHighlightRects;

    QString m_styleTargetTool;
    AnnotationStyle m_styleSnapshot;
    bool m_applyingSelection = false;
    bool m_syncingControls = false;
    bool m_fullscreen = false;
    QList<int> m_fullscreenSplitterSizes;
    bool m_fullscreenLeftVisible = true;
    bool m_fullscreenRightVisible = true;
    struct NavPoint { int page = 0; QPointF point; QString label; };
    int m_previousLeftTab = 0;
    QVector<NavPoint> m_history;
    int m_historyIndex = -1;
    NavPoint m_pendingHistoryStart;
    bool m_pendingHistoryValid = false;
};

} // namespace pano
