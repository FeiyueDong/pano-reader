#pragma once

#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QImage>
#include <optional>
#include <QPdfSelection>
#include <QPointer>
#include <QSet>
#include <QUndoStack>
#include <QVector>

#include "annotation/Annotation.h"
#include "annotation/AnnotationModel.h"
#include "pdf/PdfDocument.h"
#include "pdf/PageRenderer.h"
#include "common/LibraryTypes.h"
#include "reader/PageLayout.h"

class QRubberBand;

namespace pano {

class PdfView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    enum class Tool {
        Select,
        Hand,
        RegionSelect,
        TextSelect,
        Highlight,
        RegionHighlight,
        Underline,
        StrikeOut,
        Squiggly,
        Line,
        ArrowSingle,
        ArrowDouble,
        Polyline,
        Polygon,
        Rectangle,
        Ellipse,
        Pencil,
        Highlighter,
        Eraser,
        Note,
        TextBox,
        Image,
        Link
    };
    Q_ENUM(Tool)

    enum class RegionAction { Copy, Save, Rectangle, Highlight, Note, Excerpt };

    enum class NavigationAlignment {
        PageTop,
        Center,
        PageBottom
    };

    enum class NavigationReason {
        Programmatic,
        Restore,
        History,
        Outline,
        Thumbnail,
        Search,
        Bookmark,
        Annotation,
        PageInput,
        Internal
    };
    Q_ENUM(NavigationReason)

    explicit PdfView(QWidget *parent = nullptr);
    ~PdfView() override;

    struct InitialViewState {
        PageLayoutMode layout = PageLayoutMode::ContinuousSingle;
        int page = 0;
        QPointF point;
        int rotation = 0;
        ZoomMode zoomMode = ZoomMode::FitPage;
        qreal zoom = 1.0;
        int gap = 16;
        bool firstPageAlone = true;
    };

    bool openFile(const QString &filePath, QString *errorMessage = nullptr,
                  const QString &expectedSha256 = QString());
    bool openFile(const QString &filePath, QString *errorMessage, const QString &expectedSha256,
                  const InitialViewState &initial);
    bool openVerified(VerifiedPdfSource source, QString *errorMessage, const InitialViewState &initial);
    void closeDocument();
    bool hasDocument() const;
    PdfDocument *document() const { return const_cast<PdfDocument *>(&m_document); }
    PageRenderer *renderer() { return &m_renderer; }
    AnnotationModel *annotations() { return &m_annotations; }
    QUndoStack *undoStack() { return &m_undoStack; }

    void setTool(Tool tool);
    void setAnnotationsReadOnly(bool readOnly);
    void setAnnotationEditGuard(std::function<bool(QString *)> guard) { m_editGuard = std::move(guard); }
    static bool isEditingTool(Tool tool);
    Tool tool() const { return m_tool; }
    static QString toolDisplayName(Tool tool);

    void setDefaultStyle(const AnnotationStyle &style);
    void applyToolPreset(Tool tool);
    void refreshToolPreset();
    AnnotationStyle defaultStyle() const { return m_defaultStyle; }

    qreal zoom() const;
    void setZoom(qreal zoom);
    void zoomIn();
    void zoomOut();
    void fitWidth();
    void fitPage();
    void resetZoom();
    int rotation() const;
    void setRotation(int degrees);
    void rotateBy(int degrees);

    const PageLayout &layout() const { return m_layout; }
    PageLayoutMode layoutMode() const;
    void setLayoutMode(PageLayoutMode mode);
    bool firstPageAlone() const;
    void setFirstPageAlone(bool firstAlone);
    int pageGap() const;
    void setPageGap(int gap);
    bool wheelTurnsPage() const;
    void setWheelTurnsPage(bool enabled);
    ZoomMode zoomMode() const { return m_zoomMode; }
    void setZoomMode(ZoomMode mode);

    int currentPage() const { return m_currentPage; }
    void goToPage(int pageIndex);
    void goToPosition(int pageIndex, const QPointF &pagePoint);
    void navigatePageStep(int direction, bool history = false);
    void scrollPageViewport(int direction);
    void navigateTo(int pageIndex, const QPointF &pagePoint = QPointF(),
                    NavigationAlignment alignment = NavigationAlignment::PageTop,
                    NavigationReason reason = NavigationReason::Programmatic);
    QPointF viewportAnchor(int *pageIndex) const;
    void restoreViewportAnchor(int pageIndex, const QPointF &pagePoint);
    void revealPageRegion(int pageIndex, const QRectF &pageBounds);
    void revealAnnotation(const QString &annotationId);
    int pageCount() const;

    QString selectedAnnotationId() const { return m_selectedId; }
    void selectAnnotation(const QString &annotationId);
    void deleteAnnotation(const QString &annotationId, bool confirmed = false);
    void deleteSelected();
    void applyStyleToSelected(const AnnotationStyle &style);
    void applyStyleToAnnotation(const QString &annotationId, const AnnotationStyle &style);
    void setNoteQuery(std::function<bool(const QString &)> query);
    void setSelectionOverlayVisible(bool visible);
    void copySelectedText();

    QString selectedText() const;
    int textSelectionPage() const { return m_textSelectionPage; }
    int regionSelectionPage() const { return m_regionSelectionPage; }
    QString createTextAnnotationFromSelection(AnnotationType type, const AnnotationStyle &style);
    QString createRegionAnnotation(bool highlighter, const AnnotationStyle &style);
    QImage regionImage() const;
    void beginRegionCapture();
    bool isCapturingRegion() const { return m_regionCapture; }
    QRectF textSelectionViewRect() const;
    QRectF regionViewRect() const;
    bool hasTextSelection() const;
    bool hasRegionSelection() const;
    void clearTemporarySelections();
    bool cancelTransientInteraction();
    bool handleEscape();
    bool copySelectionOrAnnotation();
    bool pasteAnnotation(const QPointF &viewPos = QPointF());
    bool submitContentAnnotation(Annotation annotation, QString *error = nullptr);
    void setAnnotationImageHandlers(std::function<QImage(const QString &)> render,
                                    std::function<QByteArray(const QString &)> read,
                                    std::function<QString(const QByteArray &, QSize *, QString *)> import,
                                    std::function<void(const QString &)> discard,
                                    std::function<AnnotationStyle()> preset);
    bool duplicateSelected();
    void setEraserRadius(int radius);
    void updateEraserCursor();
    void cancelErase();
    void setSearchHighlights(const QHash<int, QVector<QRectF>> &highlights,
                             int currentPage = -1,
                             const QVector<QRectF> &currentRects = QVector<QRectF>());
    void clearSearchHighlights();
    QImage selectedRegionImage() const;
    int eraserRadius() const { return m_eraserRadius; }

signals:
    void diagnosticPagePainted(int pageIndex);
    void firstPagePainted();
    void pageChanged(int pageIndex);
    void readingAnchorChanged();
    void zoomChanged(qreal zoom);
    void zoomModeChanged(pano::ZoomMode mode);
    void rotationChanged(int degrees);
    void layoutModeChanged(pano::PageLayoutMode mode);
    void firstPageAloneChanged(bool firstAlone);
    void navigated(int pageIndex, const QPointF &pagePoint, int reason);
    void aboutToNavigate(int fromPage, const QPointF &fromPoint, int targetPage,
                         const QPointF &targetPoint, int reason);
    void bookmarkRequested(int pageIndex, const QPointF &pagePoint);
    void toolChanged(PdfView::Tool tool);
    void annotationSelectionChanged(const QString &annotationId);
    void annotationsChanged();
    void documentChanged();
    void textSelectionChanged();
    void regionSelectionChanged();
    void regionCaptureFinished(int page, const QImage &image);
    void regionActionRequested(PdfView::RegionAction action);
    void textMarkupRequested(pano::AnnotationType type);
    void contentCreationRequested(const pano::Annotation &draft);
    void contentEditRequested(const QString &annotationId);
    void contentLinkRequested(const QString &annotationId);
    void noteRequested(const QString &annotationId);
    void notePointRequested(int pageIndex, const QPointF &pagePoint, const AnnotationStyle &style);
    void noteDeleteRequested(const QString &annotationId);
    void openFileRequested(const QString &filePath);
    void statusMessage(const QString &message);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    enum class DragMode {
        None,
        TextSelection,
        RegionSelection,
        DragAnnotation,
        ResizeAnnotation,
        DrawShape,
        DrawPath,
        DrawMultiPoint,
        Erase
    };

    QTransform pageToViewTransform(int pageIndex) const;
    QRectF pageRectInView(int pageIndex) const;
    QPointF viewToContent(const QPointF &viewPos) const;
    QPointF contentToView(const QPointF &contentPos) const;
    int pageAtViewPos(const QPointF &viewPos) const;
    QPointF viewToPage(const QPointF &viewPos, int pageIndex) const;
    QPointF clampToPage(const QPointF &pagePoint, int pageIndex) const;
    QRectF annotationPageRegion(const Annotation &annotation) const;
    bool isPageVisible(int pageIndex) const;
    void ensurePageImage(int pageIndex);
    void initializeDocumentView(const InitialViewState &initial);
    void applyInitialLayout();
    void requestFirstPage();
    QSize pagePixelSize(int pageIndex) const;
    void updateScrollBars();
    void updatePageMetrics();
    void updateCurrentPage();
    void applyFitZoom();
    QRectF currentSpreadRect() const;
    void rebuildLayoutAndKeepAnchor(qreal newZoom, int newRotation, const QPointF &viewAnchor);
    void centerPage(int pageIndex);
    void requestRepaint();

    QString annotationAt(const QPointF &viewPos, int *handleIndex = nullptr) const;
    bool noteHitAtViewPos(const Annotation &annotation, const QPointF &viewPos) const;
    QPolygonF annotationViewPolygon(const Annotation &annotation, int pageIndex) const;
    QVector<QPointF> handlePointsInPage(const Annotation &annotation) const;
    QRectF resizedBounds(const QRectF &original, int handle, const QPointF &pagePoint,
                         bool keepAspect) const;
    void beginTextSelection(const QPointF &viewPos);
    void updateToolCursor();
    void beginRegionSelection(const QPointF &viewPos);
    void updateRegionSelection(const QPointF &viewPos);
    void finishRegionSelection();
    bool textAtPagePoint(const QPointF &pagePoint, int pageIndex);
    void updateTextSelection(const QPointF &viewPos);
    void finishTextSelection();
    void beginDraw(int pageIndex, const QPointF &pagePoint);
    void finishMultiPoint();
    void resetMultiPointState();
    void updateMultiPointPreview(const QPointF &viewPos);
    void paintMultiPointPreview(QPainter &painter);
    void updateDraw(int pageIndex, const QPointF &pagePoint);
    void finishDraw();
    void beginAnnotationDrag(const QString &annotationId, const QPointF &viewPos);
    void updateAnnotationDrag(const QPointF &viewPos);
    void finishAnnotationDrag();
    void startResize(const QString &annotationId, int handle, const QPointF &viewPos);
    void createTextAnnotation(const QPdfSelection &selection, int pageIndex);
    QString addTextAnnotation(const QPdfSelection &selection, int pageIndex,
                              AnnotationType type, const AnnotationStyle &style);
    Annotation makeBaseAnnotation(AnnotationType type, int pageIndex) const;
    bool requestAnnotationEdit(QString *error = nullptr);
    bool addAnnotation(const Annotation &annotation, bool selectAfter, QString *error = nullptr);
    void eraseAt(const QPointF &viewPos);
    void eraseSegment(const QPointF &from, const QPointF &to);
    void commitErase();
    QString annotationClipboardJson() const;
    QImage imageForAnnotation(const Annotation &annotation) const;
    QRectF contentRect(int page, const QSizeF &size, const QPointF &center) const;
    std::function<QImage(const QString &)> m_renderImage;
    std::function<QByteArray(const QString &)> m_readImage;
    std::function<QString(const QByteArray &, QSize *, QString *)> m_importImage;
    std::function<void(const QString &)> m_discardImage;
    std::function<AnnotationStyle()> m_imagePreset;
    std::function<bool(QString *)> m_editGuard;
    bool m_annotationsReadOnly = false;
    bool paintPage(QPainter &painter, int pageIndex, const QRectF &pageRectInView, const QTransform &pageToView);
    void paintSelectionOverlay(QPainter &painter);
    void paintSelectedAnnotationOutline(QPainter &painter);
    void paintEmptyState(QPainter &painter);

    PdfDocument m_document;
    PageRenderer m_renderer;
    AnnotationModel m_annotations;
    QUndoStack m_undoStack;
    PageLayout m_layout;

    QVector<QSizeF> m_pageSizes;
    int m_currentPage = 0;
    Tool m_tool = Tool::Select;
    AnnotationStyle m_defaultStyle;
    bool m_styleUserModified = false;
    bool m_fitPending = false;
    std::optional<InitialViewState> m_initialView;
    bool m_firstPagePending = false;
    bool m_applyingInitialLayout = false;
    bool m_wheelTurnsPage = false;
    ZoomMode m_zoomMode = ZoomMode::FitPage;
    QString m_selectedId;

    bool m_regionCapture = false;
    DragMode m_dragMode = DragMode::None;
    int m_dragPage = -1;
    QPointF m_dragStartPage;
    QPointF m_dragCurrentPage;
    QPointF m_dragStartView;
    QPointF m_handLastView;
    std::function<bool(const QString &)> m_noteQuery;
    QPointF m_dragLastPage;
    int m_resizeHandle = -1;
    bool m_dragMoved = false;
    Annotation m_draft;
    QVector<QPointF> m_multiPoints;
    int m_multiPage = -1;
    bool m_multiActive = false;
    QPointF m_multiPreviewPage;
    bool m_multiPreviewValid = false;
    Annotation m_editOriginal;
    QString m_editId;

    bool m_selectionOverlayVisible = true;
    bool m_textSelecting = false;
    std::optional<QPdfSelection> m_textSelection;
    int m_textSelectionPage = -1;
    QRectF m_regionSelection;
    int m_regionSelectionPage = -1;

    QPoint m_lastMouseViewPos = QPoint(-1, -1);
    QPointF m_eraseLastView;
    QVector<QPointF> m_drawRawPath;
    int m_eraserRadius = 12;
    QSet<QString> m_eraseIds;
    QSet<QString> m_erasePreviewIds;
    QVector<Annotation> m_eraseRemoved;
    bool m_eraseProtectedHinted = false;
    int m_wheelAngleAccum = 0;
    qreal m_wheelPixelAccum = 0.0;
    int m_wheelLastDirection = 0;
    QElapsedTimer m_wheelCooldown;
    bool m_drawShift = false;

    int m_textHitPage = -1;
    QPointF m_textHitPoint;
    bool m_textHitValid = false;
    bool m_textHitResult = false;
    QHash<int, QVector<QRectF>> m_searchHighlights;
    int m_searchCurrentPage = -1;
    QVector<QRectF> m_searchCurrentRects;
};

} // namespace pano
