#include "app/ReaderWorkspace.h"

#include "common/DataCompatibility.h"
#include "app/PdfSearchController.h"
#include "common/PerformanceTrace.h"

#include <utility>

#include <QAction>
#include <functional>
#include <QActionGroup>
#include <QApplication>
#include <algorithm>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>
#include <QTemporaryDir>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QInputDialog>
#include <QRegularExpression>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPdfBookmarkModel>
#include <QPdfLink>
#include <QPdfDocument>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include "annotation/AnnotationRenderer.h"
#include "common/JsonUtils.h"
#include "common/TimeUtils.h"
#include "app/IconManager.h"
#include "app/NoteEditDialog.h"
#include "app/NoteReviewWindow.h"
#include "note/NoteDocumentBuilder.h"
#include "document/BookmarkStore.h"
#include "document/DocumentSession.h"
#include "note/MarkdownPreview.h"
#include "note/MarkdownRenderer.h"
#include "note/MarkdownEscaping.h"
#include "note/NoteDocumentExporter.h"
#include "pdf/PageRenderer.h"
#include "reader/PageLayout.h"
#include "reader/PdfView.h"
#include "settings/SettingsManager.h"
#include "settings/ToolPresets.h"

namespace pano {

namespace {

constexpr int ReaderTreeIndentation = 16;

class ReaderOutlineModel final : public QPdfBookmarkModel
{
public:
    using QPdfBookmarkModel::QPdfBookmarkModel;

    QVariant data(const QModelIndex &index, int role) const override
    {
        return QPdfBookmarkModel::data(index, role == Qt::ToolTipRole ? Qt::DisplayRole : role);
    }
};

} // namespace

namespace {

QPixmap quickColorPreview(PdfView::Tool tool, const QColor &color)
{
    QPixmap pixmap(48, 30);
    pixmap.fill(QColor(QStringLiteral("#F8F9FB")));
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(QStringLiteral("#D5DBE3")), 1));
    painter.drawRoundedRect(QRectF(0.5, 0.5, 47, 29), 3, 3);
    painter.setPen(QPen(color, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(color);
    switch (tool) {
    case PdfView::Tool::Highlight:
    case PdfView::Tool::Underline:
    case PdfView::Tool::StrikeOut:
    case PdfView::Tool::Squiggly: {
        const QRectF band(8, 11, 32, 8);
        QColor fill = color;
        fill.setAlpha(90);
        painter.fillRect(band, fill);
        if (tool == PdfView::Tool::Underline)
            painter.drawLine(QPointF(8, 21), QPointF(40, 21));
        else if (tool == PdfView::Tool::StrikeOut)
            painter.drawLine(QPointF(8, 15), QPointF(40, 15));
        else if (tool == PdfView::Tool::Squiggly) {
            QPainterPath wave;
            wave.moveTo(8, 22);
            for (int x = 9; x <= 40; ++x)
                wave.lineTo(x, 22 + ((x / 2) % 2 ? -1.2 : 1.2));
            painter.drawPath(wave);
        }
        break;
    }
    case PdfView::Tool::ArrowSingle:
        painter.drawLine(QPointF(9, 22), QPointF(38, 8));
        painter.drawLine(QPointF(38, 8), QPointF(30, 9));
        painter.drawLine(QPointF(38, 8), QPointF(35, 16));
        break;
    case PdfView::Tool::ArrowDouble:
        painter.drawLine(QPointF(9, 22), QPointF(38, 8));
        painter.drawLine(QPointF(38, 8), QPointF(30, 9));
        painter.drawLine(QPointF(38, 8), QPointF(35, 16));
        painter.drawLine(QPointF(9, 22), QPointF(17, 21));
        painter.drawLine(QPointF(9, 22), QPointF(12, 14));
        break;
    case PdfView::Tool::Line:
    case PdfView::Tool::Polyline:
        painter.drawLine(QPointF(8, 22), QPointF(24, 10));
        painter.drawLine(QPointF(24, 10), QPointF(40, 20));
        break;
    case PdfView::Tool::Rectangle:
        painter.drawRoundedRect(QRectF(9, 7, 30, 17), 2, 2);
        break;
    case PdfView::Tool::Ellipse:
        painter.drawEllipse(QRectF(9, 7, 30, 17));
        break;
    case PdfView::Tool::Polygon: {
        QPolygonF poly;
        poly << QPointF(10, 22) << QPointF(18, 7) << QPointF(36, 9) << QPointF(39, 22);
        painter.drawPolygon(poly);
        break;
    }
    case PdfView::Tool::Pencil:
    case PdfView::Tool::Highlighter: {
        QPainterPath path;
        path.moveTo(8, 21);
        path.cubicTo(17, 4, 26, 27, 40, 10);
        painter.drawPath(path);
        break;
    }
    case PdfView::Tool::Eraser:
        painter.drawEllipse(QPointF(24, 15), 8, 8);
        break;
    case PdfView::Tool::Note:
        painter.drawEllipse(QPointF(24, 11), 5, 5);
        painter.drawLine(QPointF(24, 16), QPointF(24, 23));
        break;
    default:
        painter.drawLine(QPointF(9, 15), QPointF(39, 15));
        break;
    }
    return pixmap;
}

QString annotationExcerpt(const Annotation &annotation, int maxLength = 42)
{
    if (annotation.type == AnnotationType::TextBox)
        return annotation.content.text.simplified().left(120);
    if (annotation.type == AnnotationType::Link)
        return annotation.content.label.left(120);

    QString text = annotation.text.simplified();
    if (text.size() > maxLength)
        text = text.left(maxLength - 1) + QChar(0x2026);
    return text;
}

QString geometryText(const Annotation &annotation)
{
    const QRectF box = annotation.bounds();
    switch (annotation.type) {
    case AnnotationType::Line:
        return QStringLiteral("(%1, %2) → (%3, %4)")
            .arg(annotation.p1.x(), 0, 'f', 1).arg(annotation.p1.y(), 0, 'f', 1)
            .arg(annotation.p2.x(), 0, 'f', 1).arg(annotation.p2.y(), 0, 'f', 1);
    case AnnotationType::Pencil:
    case AnnotationType::Highlighter:
        return QStringLiteral("%1 个点 · 包围盒 %2 × %3 pt")
            .arg(annotation.path.size()).arg(box.width(), 0, 'f', 1).arg(box.height(), 0, 'f', 1);
    case AnnotationType::Highlight:
    case AnnotationType::Underline:
    case AnnotationType::StrikeOut:
        return QStringLiteral("%1 个文本片段 · 包围盒 %2 × %3 pt")
            .arg(annotation.polygons.size()).arg(box.width(), 0, 'f', 1).arg(box.height(), 0, 'f', 1);
    default:
        return QStringLiteral("x %1 · y %2 · %3 × %4 pt")
            .arg(box.x(), 0, 'f', 1).arg(box.y(), 0, 'f', 1)
            .arg(box.width(), 0, 'f', 1).arg(box.height(), 0, 'f', 1);
    }
}

QColor safeColor(const QColor &color, const QColor &fallback)
{
    return color.isValid() ? color : fallback;
}

} // namespace

ReaderWorkspace::ReaderWorkspace(DocumentSession *session, QWidget *parent)
    : QWidget(parent)
    , m_session(session)
{
    m_view = new PdfView(this);
    m_view->setNoteQuery([this](const QString &annotationId) {
        return m_session && m_session->hasLinkedNote(annotationId);
    });
    m_noteDialog = nullptr;
    m_thumbRenderer = new PageRenderer(this);
    // Thumbnail rasters are small and regenerable; keep only a modest budget
    // instead of another full 128 MiB cache per open book.
    m_thumbRenderer->setCacheLimit(16LL * 1024 * 1024);

    m_styleTimer = new QTimer(this);
    m_styleTimer->setSingleShot(true);
    m_styleTimer->setInterval(140);
    connect(m_styleTimer, &QTimer::timeout, this, &ReaderWorkspace::flushPendingStyle);

    m_presetTimer = new QTimer(this);
    m_presetTimer->setSingleShot(true);
    m_presetTimer->setInterval(350);
    connect(m_presetTimer, &QTimer::timeout, this, &ReaderWorkspace::saveToolPresets);

    m_panelSaveTimer = new QTimer(this);
    m_panelSaveTimer->setSingleShot(true);
    m_panelSaveTimer->setInterval(450);
    connect(m_panelSaveTimer, &QTimer::timeout, this, &ReaderWorkspace::persistPanelState);

    m_search = new PdfSearchController(this);
    m_searchTimer = new QTimer(this);
    m_searchTimer->setSingleShot(true);
    m_searchTimer->setInterval(250);
    connect(m_searchTimer, &QTimer::timeout, this, &ReaderWorkspace::runSearch);

    buildUi();
    buildFloatingToolBars();
    connect(m_search, &PdfSearchController::updated, this, &ReaderWorkspace::refreshSearchResults);

    connect(m_view, &PdfView::pageChanged, this, &ReaderWorkspace::onPageChanged);
    connect(m_view, &PdfView::rotationChanged, this, &ReaderWorkspace::onRotationChanged);
    connect(m_view, &PdfView::navigated, this, &ReaderWorkspace::onNavigated);
    connect(m_view, &PdfView::aboutToNavigate, this, &ReaderWorkspace::onAboutToNavigate);
    connect(m_view, &PdfView::bookmarkRequested, this, &ReaderWorkspace::addBookmarkAt);
    if (m_session && m_session->bookmarks()) {
        connect(m_session->bookmarks(), &BookmarkStore::bookmarksChanged, this, [this] {
            m_bookmarksPending = true;
            if (m_leftTabs->currentWidget() == m_bookmarkList->parentWidget())
                refreshBookmarks();
        });
    }
    connect(m_view, &PdfView::toolChanged, this, &ReaderWorkspace::onToolChanged);
    connect(m_view, &PdfView::annotationSelectionChanged, this,
            &ReaderWorkspace::onSelectionChanged);
    connect(m_view, &PdfView::annotationsChanged, this, &ReaderWorkspace::onAnnotationsChanged);
    connect(m_view, &PdfView::documentChanged, this, [this] {
        refreshAll();
    });
    connect(m_view, &PdfView::firstPagePainted, this, [this] {
        m_firstPageReady = true;
        refreshAuxiliaryPanels();
    }, Qt::QueuedConnection);
    connect(m_view->renderer(), &PageRenderer::pageFailed, this, [this](int page) {
        if (!m_firstPageReady && page == m_view->currentPage())
            refreshAuxiliaryPanels(true);
    });
    if (m_session) {
        connect(m_session, &DocumentSession::readingDataChanged, this,
                &ReaderWorkspace::refreshReadingData);
    }
    connect(m_view, &PdfView::contentCreationRequested, this, &ReaderWorkspace::editContentAnnotation);
    connect(m_view, &PdfView::contentEditRequested, this, &ReaderWorkspace::editContentById);
    connect(m_view, &PdfView::contentLinkRequested, this, &ReaderWorkspace::openContentLink);
    connect(m_view, &PdfView::noteRequested, this, &ReaderWorkspace::onNoteRequested);
    connect(m_view, &PdfView::notePointRequested, this, &ReaderWorkspace::onNotePointRequested);
    connect(m_view, &PdfView::noteDeleteRequested, this,
            &ReaderWorkspace::onNoteDeleteRequested);
    connect(m_view, &PdfView::statusMessage, this, &ReaderWorkspace::showStatus);
    connect(m_view, &PdfView::textSelectionChanged, this,
            &ReaderWorkspace::updateFloatingToolBars);
    connect(m_view, &PdfView::regionSelectionChanged, this,
            &ReaderWorkspace::updateFloatingToolBars);
    connect(m_view, &PdfView::readingAnchorChanged, this,
            &ReaderWorkspace::updateFloatingToolBars);
    connect(m_view, &PdfView::zoomChanged, this, &ReaderWorkspace::updateFloatingToolBars);
    connect(m_view, &PdfView::pageChanged, this, &ReaderWorkspace::updateFloatingToolBars);
    connect(m_view, &PdfView::rotationChanged, this, &ReaderWorkspace::updateFloatingToolBars);

    connect(m_view, &PdfView::regionCaptureFinished, this, &ReaderWorkspace::finishCapture);
    connect(m_view, &PdfView::regionActionRequested, this, &ReaderWorkspace::applyRegionAction);
    connect(m_view, &PdfView::textMarkupRequested, this,
            [this](AnnotationType type) { applyTextMarkup(type); });

    connect(m_thumbRenderer, &PageRenderer::pageReady, this,
            &ReaderWorkspace::onThumbnailRendered);
    connect(m_thumbRenderer, &PageRenderer::pageFailed, this,
            &ReaderWorkspace::onThumbnailFailed);
    connect(m_thumbRenderer, &PageRenderer::cacheChanged, this, [this] {
        if (m_thumbRefreshTimer)
            m_thumbRefreshTimer->start();
    });

    m_thumbRefreshTimer = new QTimer(this);
    m_thumbRefreshTimer->setSingleShot(true);
    m_thumbRefreshTimer->setInterval(250);
    connect(m_thumbRefreshTimer, &QTimer::timeout, this, [this] { requestNearbyThumbnails(); });
    if (m_thumbnailList) {
        m_thumbnailList->viewport()->installEventFilter(this);
        connect(m_thumbnailList->verticalScrollBar(), &QScrollBar::valueChanged,
                m_thumbRefreshTimer, [this] { m_thumbRefreshTimer->start(); });
    }

    reloadToolPreset();
    refreshAll();
}

ReaderWorkspace::~ReaderWorkspace()
{
    blockSignals(true);
    m_search->clear();
    if (m_view) {
        m_view->blockSignals(true);
        disconnect(m_view, nullptr, this, nullptr);
    }
    if (m_noteDialog) {
        disconnect(m_noteDialog, nullptr, this, nullptr);
        m_noteDialog->deleteLater();
        m_noteDialog = nullptr;
    }
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
}

void ReaderWorkspace::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    buildToolStyleWidget();
    buildQuickColorsWidget();

    m_searchBar = buildSearchBar();

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_leftDock = buildLeftDock();
    m_rightDock = buildRightDock();
    m_splitter->addWidget(m_leftDock);
    m_splitter->addWidget(m_view);
    m_view->setMinimumWidth(280);
    m_splitter->setCollapsible(1, false);
    m_splitter->addWidget(m_rightDock);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setChildrenCollapsible(true);
    if (m_session && m_session->settings()) {
        const AppSettings &settings = m_session->settings()->settings();
        m_leftWidth = settings.readerLeftWidth;
        m_rightWidth = settings.readerRightWidth;
        m_splitter->setSizes({m_leftWidth, 800, m_rightWidth});
        if (m_leftDock)
            m_leftDock->setVisible(settings.readerLeftVisible);
        if (m_rightDock)
            m_rightDock->setVisible(settings.readerRightVisible);
    } else {
        m_splitter->setSizes({250, 900, 340});
    }
    root->addWidget(m_splitter, 1);

    m_exitFullscreenButton = new QToolButton(m_view);
    m_exitFullscreenButton->setObjectName(QStringLiteral("readerExitFullscreen"));
    m_exitFullscreenButton->setIcon(IconManager::instance()->icon(QStringLiteral("x")));
    m_exitFullscreenButton->setText(tr("退出全屏"));
    m_exitFullscreenButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_exitFullscreenButton->setAutoRaise(false);
    m_exitFullscreenButton->setToolTip(tr("退出全屏 (F11 / Esc)"));
    m_exitFullscreenButton->setStyleSheet(QStringLiteral(
        "QToolButton#readerExitFullscreen { background: rgba(20, 24, 32, 190);"
        " color: white; border: 1px solid rgba(255,255,255,90); border-radius: 6px;"
        " padding: 4px 10px; } QToolButton#readerExitFullscreen:hover {"
        " background: rgba(47, 111, 237, 220); }"));
    m_exitFullscreenButton->hide();
    connect(m_exitFullscreenButton, &QToolButton::clicked, this,
            [this] { emit fullscreenRequested(); });

    connect(m_splitter, &QSplitter::splitterMoved, this, [this] {
        if (!m_fullscreen) {
            const auto sizes = m_splitter->sizes();
            if (sidebarVisible(true))
                m_leftWidth = sizes.at(0);
            if (sidebarVisible(false))
                m_rightWidth = sizes.at(2);
            m_panelSaveTimer->start();
            emit commandStateChanged();
        }
    });
}

void ReaderWorkspace::buildFloatingToolBars()
{
    QWidget *viewport = m_view->viewport();
    auto makeButton = [](QWidget *parent, const QString &text, const QString &tip,
                         const std::function<void()> &handler) {
        auto *button = new QToolButton(parent);
        button->setText(text);
        button->setToolTip(tip);
        button->setAutoRaise(true);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setCursor(Qt::PointingHandCursor);
        QObject::connect(button, &QToolButton::clicked, parent, handler);
        if (auto *layout = qobject_cast<QBoxLayout *>(parent->layout()))
            layout->addWidget(button);
        return button;
    };

    m_textFloat = new QWidget(viewport);
    m_textFloat->setObjectName(QStringLiteral("textSelectionToolbar"));
    auto *textLayout = new QHBoxLayout(m_textFloat);
    textLayout->setContentsMargins(6, 4, 6, 4);
    textLayout->setSpacing(2);
    textLayout->setSizeConstraint(QLayout::SetFixedSize);
    makeButton(m_textFloat, tr("文本高亮"), tr("用当前文本高亮预设创建标注"),
               [this] { applyTextMarkup(AnnotationType::Highlight); });
    makeButton(m_textFloat, tr("下划线"), tr("用当前下划线预设创建标注"),
               [this] { applyTextMarkup(AnnotationType::Underline); });
    makeButton(m_textFloat, tr("删除线"), tr("用当前删除线预设创建标注"),
               [this] { applyTextMarkup(AnnotationType::StrikeOut); });
    makeButton(m_textFloat, tr("波浪线"), tr("用当前波浪线预设创建标注"),
               [this] { applyTextMarkup(AnnotationType::Squiggly); });
    makeButton(m_textFloat, tr("笔记"), tr("为选中文字创建标注并添加笔记"),
               [this] { applyTextMarkup(AnnotationType::Highlight, true); });
    makeButton(m_textFloat, tr("复制"), tr("复制选中的原文"),
               [this] { m_view->copySelectedText(); });
    auto *textExcerpt = new QToolButton(m_textFloat);
    textExcerpt->setText(tr("摘录"));
    textExcerpt->setToolTip(tr("把选中文字摘录到笔记"));
    textExcerpt->setAutoRaise(true);
    textExcerpt->setPopupMode(QToolButton::InstantPopup);
    auto *textExcerptMenu = new QMenu(textExcerpt);
    addExcerptActions(textExcerptMenu, [this](ExcerptTarget target) { insertTextExcerpt(target); });
    textExcerpt->setMenu(textExcerptMenu);
    textLayout->addWidget(textExcerpt);
    m_textFloat->setStyleSheet(QStringLiteral(
        "QWidget#textSelectionToolbar { background: palette(window); border: 1px solid palette(mid); "
        "border-radius: 6px; } QToolButton { padding: 3px 6px; }"));
    m_textFloat->hide();

    m_regionFloat = new QWidget(viewport);
    m_regionFloat->setObjectName(QStringLiteral("regionSelectionToolbar"));
    auto *regionLayout = new QHBoxLayout(m_regionFloat);
    regionLayout->setContentsMargins(6, 4, 6, 4);
    regionLayout->setSpacing(2);
    regionLayout->setSizeConstraint(QLayout::SetFixedSize);
    makeButton(m_regionFloat, tr("复制图片"), tr("把框选区域复制为图片"),
               [this] { applyRegionAction(PdfView::RegionAction::Copy); });
    makeButton(m_regionFloat, tr("保存图片"), tr("把框选区域保存为 PNG"),
               [this] { applyRegionAction(PdfView::RegionAction::Save); });
    makeButton(m_regionFloat, tr("矩形"), tr("用当前矩形预设创建标注"),
               [this] { applyRegionAction(PdfView::RegionAction::Rectangle); });
    makeButton(m_regionFloat, tr("区域高亮"), tr("创建无边框的半透明区域高亮"),
               [this] { applyRegionAction(PdfView::RegionAction::Highlight); });
    auto *regionExcerpt = new QToolButton(m_regionFloat);
    regionExcerpt->setText(tr("摘录"));
    regionExcerpt->setToolTip(tr("把框选区域摘录到笔记"));
    regionExcerpt->setAutoRaise(true);
    connect(regionExcerpt, &QToolButton::clicked, this, [this] {
        applyRegionAction(PdfView::RegionAction::Excerpt);
    });
    regionLayout->addWidget(regionExcerpt);
    m_regionFloat->setStyleSheet(QStringLiteral(
        "QWidget#regionSelectionToolbar { background: palette(window); border: 1px solid palette(mid); "
        "border-radius: 6px; } QToolButton { padding: 3px 6px; }"));
    m_regionFloat->hide();
}

void ReaderWorkspace::updateFloatingToolBars()
{
    auto place = [this](QWidget *bar, const QRectF &viewRect) {
        if (!bar)
            return;
        QWidget *viewport = m_view->viewport();
        if (viewRect.isEmpty() || !QRectF(viewport->rect()).intersects(viewRect)) {
            bar->hide();
            return;
        }
        bar->adjustSize();
        const QPoint preferred = viewRect.bottomRight().toPoint() + QPoint(8, 8);
        int x = qBound(4, preferred.x(), qMax(4, viewport->width() - bar->width() - 4));
        int y = qBound(4, preferred.y(), qMax(4, viewport->height() - bar->height() - 4));
        bar->move(x, y);
        bar->raise();
        bar->show();
    };
    if (m_view->tool() == PdfView::Tool::Select || m_view->tool() == PdfView::Tool::TextSelect)
        place(m_textFloat, m_view->textSelectionViewRect());
    else
        m_textFloat->hide();
    place(m_regionFloat, m_view->isCapturingRegion() ? QRectF() : m_view->regionViewRect());
}

QString ReaderWorkspace::excerptSourceLine(int pageIndex) const
{
    return tr("*来源：第 %1 页*").arg(pageIndex + 1);
}

void ReaderWorkspace::addExcerptActions(
    QMenu *menu, const std::function<void(ExcerptTarget)> &insert)
{
    const auto add = [this, menu, &insert](const QString &label, ExcerptTarget target) {
        return menu->addAction(label, this, [insert, target] { insert(target); });
    };
    add(tr("摘录为新笔记"), ExcerptTarget::New);
    auto *current = add(tr("追加到当前笔记"), ExcerptTarget::Current);
    auto *chosen = add(tr("追加到指定笔记…"), ExcerptTarget::Chosen);
    connect(menu, &QMenu::aboutToShow, this, [this, current, chosen] {
        current->setEnabled(m_noteDialog && m_noteDialog->isVisible()
                            && !m_noteDialog->currentNoteId().isEmpty());
        chosen->setEnabled(!m_session->notes()->notes().isEmpty());
    });
}

NoteEditDialog *ReaderWorkspace::excerptTarget(ExcerptTarget target, const QString &boundNoteId)
{
    auto *dialog = ensureNoteDialog();
    QString expected;
    switch (target) {
    case ExcerptTarget::New:
        if (!dialog->openNewNote(QString()))
            return nullptr;
        expected = dialog->currentNoteId();
        break;
    case ExcerptTarget::Current:
        expected = boundNoteId.isEmpty() ? dialog->currentNoteId() : boundNoteId;
        break;
    case ExcerptTarget::Chosen: {
        const auto notes = m_session->notes()->notes();
        QStringList choices;
        for (qsizetype i = 0; i < notes.size(); ++i)
            choices << tr("%1. %2").arg(i + 1).arg(notes.at(i).displayTitle());
        if (choices.isEmpty())
            return nullptr;
        bool ok = false;
        const QString choice = QInputDialog::getItem(this, tr("追加到指定笔记"), tr("笔记"),
                                                      choices, 0, false, &ok);
        if (!ok)
            return nullptr;
        const qsizetype index = choices.indexOf(choice);
        if (index < 0)
            return nullptr;
        expected = notes.at(index).id;
        if (!dialog->openExistingNote(expected))
            return nullptr;
        break;
    }
    }
    if (!dialog->isVisible() || expected.isEmpty() || dialog->currentNoteId() != expected) {
        showStatus(tr("截图或摘录的目标笔记已关闭或切换"));
        return nullptr;
    }
    return dialog;
}

static QString quoteExcerpt(const QString &text)
{
    return MarkdownText::quoteBlock(text);
}

void ReaderWorkspace::insertTextExcerpt(ExcerptTarget target)
{
    const QString text = m_view->selectedText();
    const int sourcePage = m_view->textSelectionPage();
    if (text.isEmpty() || sourcePage < 0)
        return;
    if (auto *dialog = excerptTarget(target)) {
        dialog->insertMarkdown(quoteExcerpt(text) + QStringLiteral("\n\n")
                               + excerptSourceLine(sourcePage) + QStringLiteral("\n\n"));
    }
}

void ReaderWorkspace::insertRegionExcerpt(const QImage &image, int sourcePage, ExcerptTarget target,
                                         const QString &boundNoteId)
{
    if (image.isNull() || sourcePage < 0)
        return;
    if (!MarkdownRenderer::isUsableImageSize(image.width(), image.height())) {
        showStatus(tr("区域截图尺寸超过笔记图片上限（最长边 8000 像素，且不超过 4000 万像素）"));
        return;
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
        showStatus(tr("无法编码区域截图"));
        return;
    }
    auto *dialog = excerptTarget(target, boundNoteId);
    if (!dialog)
        return;
    QString relative;
    QString error;
    if (!m_session->writeAsset(QStringLiteral("capture"), QStringLiteral("png"), bytes, &relative,
                               &error)) {
        if (target == ExcerptTarget::New)
            dialog->close();
        showStatus(error);
        return;
    }
    dialog->insertAssetMarkdown(relative, tr("原文截图"));
    dialog->insertMarkdown(QStringLiteral("\n") + excerptSourceLine(sourcePage)
                           + QStringLiteral("\n\n"));
    dialog->raise();
    dialog->activateWindow();
    showStatus(tr("已插入区域截图"));
}

void ReaderWorkspace::chooseRegionExcerptTarget(const QImage &image, int sourcePage)
{
    if (image.isNull() || sourcePage < 0) {
        showStatus(tr("没有可用的页面截图"));
        return;
    }
    QMenu menu(this);
    addExcerptActions(&menu, [this, image, sourcePage](ExcerptTarget target) {
        insertRegionExcerpt(image, sourcePage, target);
    });
    menu.exec(QCursor::pos());
}

void ReaderWorkspace::applyTextMarkup(AnnotationType type, bool withNote)
{
    auto *presets = m_session->toolPresets();
    const QString preset = type == AnnotationType::Highlight ? QStringLiteral("text_highlight")
                                                            : annotationTypeName(type);
    const auto style = presets ? presets->style(preset) : ToolPresets::defaultStyle(preset);
    const QString id = m_view->createTextAnnotationFromSelection(type, style);
    if (!id.isEmpty() && withNote)
        onNoteRequested(id);
}

void ReaderWorkspace::applyRegionAction(PdfView::RegionAction action)
{
    if (!m_view->hasRegionSelection())
        return;
    using A = PdfView::RegionAction;
    if (action == A::Copy || action == A::Save || action == A::Excerpt) {
        const int sourcePage = m_view->regionSelectionPage();
        const QImage image = m_view->regionImage();
        if (image.isNull()) {
            showStatus(tr("没有可用的页面截图"));
            return;
        }
        if (action == A::Copy) {
            QApplication::clipboard()->setImage(image);
            showStatus(tr("已复制框选区域图片"));
        } else if (action == A::Save) {
            const QString path = QFileDialog::getSaveFileName(this, tr("保存框选区域"),
                QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation))
                    .filePath(QStringLiteral("pano-region.png")), tr("PNG 图片 (*.png)"));
            if (!path.isEmpty() && !image.save(path, "PNG"))
                showStatus(tr("无法写入图片：%1").arg(path));
        } else {
            chooseRegionExcerptTarget(image, sourcePage);
        }
        return;
    }
    const bool highlight = action == A::Highlight;
    const QString preset = highlight ? QStringLiteral("region_highlight") : QStringLiteral("rectangle");
    auto *presets = m_session->toolPresets();
    const auto style = presets ? presets->style(preset) : ToolPresets::defaultStyle(preset);
    const QString id = m_view->createRegionAnnotation(highlight, style);
    if (!id.isEmpty() && action == A::Note)
        onNoteRequested(id);
}

void ReaderWorkspace::buildToolStyleWidget()
{
    m_contextWidget = new QWidget(this);
    m_contextWidget->setObjectName(QStringLiteral("ribbonToolStyle"));
    auto *layout = new QGridLayout(m_contextWidget);
    layout->setContentsMargins(3, 0, 3, 0);
    layout->setVerticalSpacing(1);
    layout->setHorizontalSpacing(8);

    m_colorWidget = new QWidget(m_contextWidget);
    auto *colorLayout = new QHBoxLayout(m_colorWidget);
    colorLayout->setContentsMargins(0, 0, 0, 0);
    colorLayout->setSpacing(4);
    colorLayout->addWidget(new QLabel(tr("颜色"), m_colorWidget));
    m_colorButton = new QPushButton(m_colorWidget);
    m_colorButton->setFixedSize(34, 22);
    m_colorButton->setFlat(true);
    colorLayout->addWidget(m_colorButton);
    connect(m_colorButton, &QPushButton::clicked, this, &ReaderWorkspace::chooseStrokeColor);
    layout->addWidget(m_colorWidget, 0, 0);

    m_fillWidget = new QWidget(m_contextWidget);
    auto *fillLayout = new QHBoxLayout(m_fillWidget);
    fillLayout->setContentsMargins(0, 0, 0, 0);
    fillLayout->setSpacing(4);
    m_fillCheck = new QCheckBox(tr("填充"), m_fillWidget);
    m_fillButton = new QPushButton(m_fillWidget);
    m_fillButton->setFixedSize(34, 22);
    m_fillButton->setFlat(true);
    fillLayout->addWidget(m_fillCheck);
    fillLayout->addWidget(m_fillButton);
    connect(m_fillButton, &QPushButton::clicked, this, &ReaderWorkspace::chooseFillColor);
    connect(m_fillCheck, &QCheckBox::toggled, this, [this] { scheduleStyleApply(); });
    layout->addWidget(m_fillWidget, 1, 1);

    m_widthWidget = new QWidget(m_contextWidget);
    auto *widthLayout = new QHBoxLayout(m_widthWidget);
    widthLayout->setContentsMargins(0, 0, 0, 0);
    widthLayout->setSpacing(4);
    widthLayout->addWidget(new QLabel(tr("线宽"), m_widthWidget));
    m_widthSpin = new QDoubleSpinBox(m_widthWidget);
    m_widthSpin->setObjectName(QStringLiteral("ribbonToolWidth"));
    m_widthSpin->setRange(0.25, 200.0);
    m_widthSpin->setSingleStep(0.25);
    m_widthSpin->setDecimals(2);
    m_widthSpin->setSuffix(tr(" pt"));
    m_widthSpin->setKeyboardTracking(true);
    widthLayout->addWidget(m_widthSpin);
    connect(m_widthSpin, &QDoubleSpinBox::valueChanged, this, [this] { scheduleStyleApply(); });
    layout->addWidget(m_widthWidget, 1, 0);

    m_lineStyleWidget = new QWidget(m_contextWidget);
    auto *lineStyleLayout = new QHBoxLayout(m_lineStyleWidget);
    lineStyleLayout->setContentsMargins(0, 0, 0, 0);
    lineStyleLayout->setSpacing(4);
    lineStyleLayout->addWidget(new QLabel(tr("线型"), m_lineStyleWidget));
    m_lineStyleCombo = new QComboBox(m_lineStyleWidget);
    for (LineStyle style : {LineStyle::Solid, LineStyle::Dash, LineStyle::Dot,
                            LineStyle::DashDot, LineStyle::DashDotDot}) {
        m_lineStyleCombo->addItem(lineStyleDisplayName(style), static_cast<int>(style));
    }
    lineStyleLayout->addWidget(m_lineStyleCombo);
    m_strokeCheck = new QCheckBox(tr("描边"), m_lineStyleWidget);
    m_strokeCheck->setChecked(true);
    lineStyleLayout->addWidget(m_strokeCheck);
    connect(m_strokeCheck, &QCheckBox::toggled, this, [this] { scheduleStyleApply(); });
    connect(m_lineStyleCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] { scheduleStyleApply(); });
    layout->addWidget(m_lineStyleWidget, 2, 0);

    m_opacityWidget = new QWidget(m_contextWidget);
    auto *opacityLayout = new QHBoxLayout(m_opacityWidget);
    opacityLayout->setContentsMargins(0, 0, 0, 0);
    opacityLayout->setSpacing(4);
    opacityLayout->addWidget(new QLabel(tr("不透明度"), m_opacityWidget));
    m_opacitySlider = new QSlider(Qt::Horizontal, m_opacityWidget);
    m_opacitySlider->setRange(5, 100);
    m_opacitySlider->setFixedWidth(95);
    m_opacityValue = new QLabel(QStringLiteral("100%"), m_opacityWidget);
    m_opacityValue->setMinimumWidth(36);
    opacityLayout->addWidget(m_opacitySlider);
    opacityLayout->addWidget(m_opacityValue);
    connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int value) {
        m_opacityValue->setText(QStringLiteral("%1%").arg(value));
        scheduleStyleApply();
    });
    connect(m_opacitySlider, &QSlider::sliderReleased, this,
            &ReaderWorkspace::flushPendingStyle);
    layout->addWidget(m_opacityWidget, 0, 1);

    m_blendWidget = new QWidget(m_contextWidget);
    auto *blendLayout = new QHBoxLayout(m_blendWidget);
    blendLayout->setContentsMargins(0, 0, 0, 0);
    blendLayout->setSpacing(4);
    blendLayout->addWidget(new QLabel(tr("混合"), m_blendWidget));
    m_blendCombo = new QComboBox(m_blendWidget);
    m_blendCombo->addItem(tr("正常"), QStringLiteral("normal"));
    m_blendCombo->addItem(tr("正片叠底"), QStringLiteral("multiply"));
    blendLayout->addWidget(m_blendCombo);
    connect(m_blendCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] { scheduleStyleApply(); });
    layout->addWidget(m_blendWidget, 2, 1);
    m_toolTextStyle = new QPushButton(tr("文字样式…"), m_contextWidget);
    layout->addWidget(m_toolTextStyle, 2, 1);
    connect(m_toolTextStyle, &QPushButton::clicked, this, &ReaderWorkspace::editPresetTextStyle);

    m_eraserWidget = new QWidget(m_contextWidget);
    auto *eraserLayout = new QHBoxLayout(m_eraserWidget);
    eraserLayout->setContentsMargins(0, 0, 0, 0);
    eraserLayout->setSpacing(4);
    eraserLayout->addWidget(new QLabel(tr("橡皮半径"), m_eraserWidget));
    m_eraserRadiusSpin = new QSpinBox(m_eraserWidget);
    m_eraserRadiusSpin->setRange(4, 25);
    m_eraserRadiusSpin->setSuffix(tr(" px"));
    eraserLayout->addWidget(m_eraserRadiusSpin);
    connect(m_eraserRadiusSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int radius) {
                m_view->setEraserRadius(radius);
                if (m_session && m_session->settings()) {
                    m_session->settings()->toolPresets()->setEraserRadius(radius);
                    // Persist through the debounced tool-preset writer: tools.json
                    // is separate from general/workspace and save() does not write it.
                    schedulePresetSave();
                }
            });
    layout->addWidget(m_eraserWidget, 0, 0);
    for (QWidget *row : {m_colorWidget, m_widthWidget, m_lineStyleWidget, m_opacityWidget,
                         m_fillWidget, m_blendWidget}) {
        QSizePolicy policy = row->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        row->setSizePolicy(policy);
    }
    m_contextWidget->hide();
}

QWidget *ReaderWorkspace::buildLeftDock()
{
    m_leftTabs = new QTabWidget(this);
    m_leftTabs->setDocumentMode(true);

    auto *outlinePage = new QWidget(m_leftTabs);
    auto *outlineLayout = new QVBoxLayout(outlinePage);
    outlineLayout->setContentsMargins(2, 2, 2, 2);
    m_outlineView = new QTreeView(outlinePage);
    m_outlineView->setObjectName(QStringLiteral("readerOutline"));
    m_outlineView->setIndentation(ReaderTreeIndentation);
    m_outlineView->setHeaderHidden(true);
    m_outlineView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_outlineModel = new ReaderOutlineModel(this);
    m_outlineView->setModel(m_outlineModel);
    m_outlineEmpty = new QLabel(tr("此 PDF 没有目录"), outlinePage);
    m_outlineEmpty->setAlignment(Qt::AlignCenter);
    m_outlineEmpty->setWordWrap(true);
    outlineLayout->addWidget(m_outlineView, 1);
    outlineLayout->addWidget(m_outlineEmpty);
    connect(m_outlineView, &QTreeView::activated, this,
            &ReaderWorkspace::onOutlineActivated);
    connect(m_outlineView, &QTreeView::clicked, this, &ReaderWorkspace::onOutlineActivated);
    m_leftTabs->addTab(outlinePage, tr("目录"));

    m_thumbnailList = new QListWidget(m_leftTabs);
    m_thumbnailList->setObjectName(QStringLiteral("readerThumbnails"));
    m_thumbnailList->setViewMode(QListView::IconMode);
    m_thumbnailList->setFlow(QListView::LeftToRight);
    m_thumbnailList->setWrapping(true);
    m_thumbnailList->setIconSize(QSize(160, 226));
    m_thumbnailList->setResizeMode(QListView::Adjust);
    m_thumbnailList->setMovement(QListView::Static);
    m_thumbnailList->setSpacing(6);
    m_thumbnailList->setUniformItemSizes(true);
    connect(m_thumbnailList, &QListWidget::itemClicked, this,
            &ReaderWorkspace::onThumbnailActivated);
    m_leftTabs->addTab(m_thumbnailList, tr("页面"));

    m_leftTabs->addTab(buildBookmarkTab(), tr("书签"));
    m_leftTabs->addTab(m_searchBar, tr("查找"));
    m_previousLeftTab = 0;

    m_leftTabs->tabBar()->setExpanding(true);
    m_leftTabs->tabBar()->setUsesScrollButtons(false);
    m_leftTabs->tabBar()->setStyleSheet(QStringLiteral(
        "QTabBar::tab { padding-left: 3px; padding-right: 3px; }"));
    connect(m_leftTabs, &QTabWidget::currentChanged, this, [this](int) {
        const bool enteringSearch = m_leftTabs->currentWidget() == m_searchBar;
        if (!enteringSearch && m_searchBar) {
            resetSearch();
        } else if (enteringSearch && m_searchEdit && !m_searchEdit->text().trimmed().isEmpty()) {
            // Leaving the tab clears transient results but keeps the query;
            // when the user comes back, run that query again so the panel does
            // not show a query with an empty result list.
            runSearch();
        }
        refreshAuxiliaryPanels(true);
    });
    m_leftTabs->setMinimumWidth(160);
    return m_leftTabs;
}

QWidget *ReaderWorkspace::buildRightDock()
{
    m_rightTabs = new QTabWidget(this);
    m_rightTabs->setObjectName(QStringLiteral("readerRightTabs"));
    m_rightTabs->setDocumentMode(true);
    m_rightTabs->addTab(buildAnnotationTab(),
                        IconManager::instance()->icon(QStringLiteral("list")), tr("标注"));
    m_rightTabs->addTab(buildNoteTab(),
                        IconManager::instance()->icon(QStringLiteral("sticky-note")), tr("笔记"));

    auto *detailScroll = new QScrollArea(m_rightTabs);
    detailScroll->setWidgetResizable(true);
    detailScroll->setFrameShape(QFrame::NoFrame);
    detailScroll->setWidget(buildDetailPane());
    m_rightTabs->addTab(detailScroll,
                        IconManager::instance()->icon(QStringLiteral("settings")), tr("格式"));
    connect(m_rightTabs, &QTabWidget::currentChanged, this, [this](int) {
        refreshAuxiliaryPanels(true);
    });
    m_rightTabs->setMinimumWidth(260);
    return m_rightTabs;
}

QWidget *ReaderWorkspace::buildAnnotationTab()
{
    auto *page = new QWidget(m_rightTabs);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    auto *filterRow = new QHBoxLayout;
    m_annotationFilter = new QComboBox(page);
    m_annotationFilter->addItem(tr("全部类型"), QString());
    m_annotationFilter->addItem(tr("文本高亮"), QStringLiteral("text_highlight"));
    m_annotationFilter->addItem(tr("下划线"), QStringLiteral("underline"));
    m_annotationFilter->addItem(tr("删除线"), QStringLiteral("strikeout"));
    m_annotationFilter->addItem(tr("波浪线"), QStringLiteral("squiggly"));
    m_annotationFilter->addItem(tr("直线"), QStringLiteral("line"));
    m_annotationFilter->addItem(tr("单向箭头"), QStringLiteral("line"));
    m_annotationFilter->addItem(tr("双向箭头"), QStringLiteral("line"));
    m_annotationFilter->addItem(tr("折线"), QStringLiteral("polyline"));
    m_annotationFilter->addItem(tr("多边形"), QStringLiteral("polygon"));
    m_annotationFilter->addItem(tr("矩形"), QStringLiteral("rectangle"));
    m_annotationFilter->addItem(tr("椭圆"), QStringLiteral("ellipse"));
    m_annotationFilter->addItem(tr("铅笔"), QStringLiteral("pencil"));
    m_annotationFilter->addItem(tr("荧光笔"), QStringLiteral("highlighter"));
    m_annotationFilter->addItem(tr("便签"), QStringLiteral("note_point"));
    m_annotationFilter->addItem(tr("文本框"), QStringLiteral("text_box"));
    m_annotationFilter->addItem(tr("图片"), QStringLiteral("image"));
    m_annotationFilter->addItem(tr("链接"), QStringLiteral("link"));
    filterRow->addWidget(m_annotationFilter, 1);
    m_annotationSort = new QComboBox(page);
    m_annotationSort->addItem(tr("创建顺序"), 0);
    m_annotationSort->addItem(tr("按页"), 1);
    m_annotationSort->addItem(tr("最近修改"), 2);
    filterRow->addWidget(m_annotationSort);
    layout->addLayout(filterRow);

    m_noteOnlyCheck = new QCheckBox(tr("仅有笔记"), page);
    layout->addWidget(m_noteOnlyCheck);
    m_annotationList = new QListWidget(page);
    m_annotationList->setWordWrap(true);
    m_annotationList->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_annotationList, 1);
    m_annotationNotShown = new QLabel(tr("当前标注被筛选条件隐藏"), page);
    m_annotationNotShown->setWordWrap(true);
    m_annotationNotShown->hide();
    layout->addWidget(m_annotationNotShown);

    auto *splitter = new QSplitter(Qt::Vertical, page);
    m_annotationPreview = new QLabel(tr("选择页面中的标注，或从上方列表选择。"), page);
    m_annotationPreview->setTextFormat(Qt::PlainText);
    m_annotationPreview->setWordWrap(true);
    m_annotationPreview->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_annotationPreview->setMinimumHeight(64);
    splitter->addWidget(m_annotationPreview);
    auto *actions = new QWidget(page);
    auto *actionRow = new QHBoxLayout(actions);
    actionRow->setContentsMargins(0, 0, 0, 0);
    auto *locateButton = new QPushButton(tr("定位"), actions);
    auto *noteButton = new QPushButton(tr("笔记"), actions);
    auto *linkButton = new QToolButton(actions);
    linkButton->setIcon(IconManager::instance()->icon(QStringLiteral("link"), 18));
    linkButton->setToolTip(tr("关联/解除关联笔记"));
    linkButton->setPopupMode(QToolButton::InstantPopup);
    auto *linkMenu = new QMenu(linkButton);
    QAction *linkExisting = linkMenu->addAction(tr("关联已有笔记…"));
    QAction *unlinkAction = linkMenu->addAction(tr("解除关联"));
    linkButton->setMenu(linkMenu);
    auto *deleteButton = new QPushButton(tr("删除"), actions);
    actionRow->addWidget(locateButton);
    actionRow->addWidget(noteButton);
    actionRow->addWidget(linkButton);
    actionRow->addWidget(deleteButton);
    actionRow->addStretch(1);
    splitter->addWidget(actions);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    layout->addWidget(splitter, 1);

    connect(m_annotationList, &QListWidget::itemClicked, this,
            &ReaderWorkspace::onNoteListItemActivated);
    connect(m_annotationList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) {
                onNoteListItemActivated(item);
                beginNoteEdit();
            });
    connect(m_annotationFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ReaderWorkspace::refreshAnnotationList);
    connect(m_annotationSort, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ReaderWorkspace::refreshAnnotationList);
    connect(m_noteOnlyCheck, &QCheckBox::toggled, this,
            &ReaderWorkspace::refreshAnnotationList);
    connect(locateButton, &QPushButton::clicked, this, [this] {
        if (const Annotation *annotation = currentAnnotation())
            m_view->revealAnnotation(annotation->id);
    });
    connect(noteButton, &QPushButton::clicked, this, &ReaderWorkspace::beginNoteEdit);
    connect(deleteButton, &QPushButton::clicked, m_view, &PdfView::deleteSelected);
    connect(linkMenu, &QMenu::aboutToShow, this, [this, linkExisting, unlinkAction] {
        const Annotation *annotation = currentAnnotation();
        const Note *linked = (annotation && m_session)
            ? m_session->noteForAnnotation(annotation->id) : nullptr;
        linkExisting->setEnabled(annotation && !linked);
        unlinkAction->setEnabled(linked != nullptr);
    });
    connect(linkExisting, &QAction::triggered, this, [this] {
        const Annotation *annotation = currentAnnotation();
        if (!annotation || !m_session)
            return;
        QStringList labels;
        QStringList ids;
        for (const Note &note : m_session->notes()->notes()) {
            if (!note.annotationId.isEmpty())
                continue;
            labels << QStringLiteral("%1 [%2]").arg(note.displayTitle(), note.id.left(6));
            ids << note.id;
        }
        if (ids.isEmpty()) {
            showStatus(tr("没有可关联的未关联笔记。"));
            return;
        }
        bool ok = false;
        const QString choice = QInputDialog::getItem(this, tr("关联已有笔记"), tr("笔记"),
                                                     labels, 0, false, &ok);
        if (!ok)
            return;
        const int index = labels.indexOf(choice);
        if (index < 0)
            return;
        QString error;
        if (!m_session->linkNoteToAnnotation(ids.at(index), annotation->id, &error))
            showStatus(error);
        refreshReadingData();
    });
    connect(unlinkAction, &QAction::triggered, this, [this] {
        const Annotation *annotation = currentAnnotation();
        if (!annotation || !m_session)
            return;
        const Note *note = m_session->noteForAnnotation(annotation->id);
        if (!note)
            return;
        QString error;
        if (annotation->type == AnnotationType::NotePoint) {
            if (!m_session->deleteAnnotationKeepingNote(annotation->id, &error))
                showStatus(error);
            m_view->selectAnnotation(QString());
        } else if (!m_session->unlinkNote(note->id, &error)) {
            showStatus(error);
        }
        refreshReadingData();
    });
    return page;
}

QWidget *ReaderWorkspace::buildNoteTab()
{
    auto *page = new QWidget(m_rightTabs);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_noteFilterEdit = new QLineEdit(page);
    m_noteFilterEdit->setPlaceholderText(tr("过滤笔记树…"));
    m_noteFilterEdit->setClearButtonEnabled(true);
    layout->addWidget(m_noteFilterEdit);
    connect(m_noteFilterEdit, &QLineEdit::textChanged, this, [this] {
        applyNoteFilter();
        updateNotePreview();
    });
    m_noteFilterCount = new QLabel(page);
    m_noteFilterCount->setVisible(false);
    layout->addWidget(m_noteFilterCount);

    m_noteTreeWidget = new QTreeWidget(page);
    m_noteTreeWidget->setObjectName(QStringLiteral("noteTree"));
    m_noteTreeWidget->setIndentation(ReaderTreeIndentation);
    m_noteTreeWidget->setHeaderHidden(true);
    m_noteTreeWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    m_noteTreeWidget->setMinimumHeight(120);

    m_noteInfoLabel = new QLabel(page);
    m_noteInfoLabel->setWordWrap(true);
    m_noteInfoLabel->setTextFormat(Qt::RichText);
    m_noteInfoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_noteInfoLabel->setStyleSheet(
        QStringLiteral("QLabel { border: 1px solid palette(mid); border-radius: 4px; padding: 6px; }"));
    layout->addWidget(m_noteInfoLabel);

    m_notePreview = new MarkdownPreview(page);
    m_notePreview->setMinimumHeight(100);

    auto *noteSplitter = new QSplitter(Qt::Vertical, page);
    noteSplitter->addWidget(m_noteTreeWidget);
    noteSplitter->addWidget(m_notePreview);
    noteSplitter->setSizes({180, 360});
    noteSplitter->setStretchFactor(0, 1);
    noteSplitter->setStretchFactor(1, 2);
    layout->addWidget(noteSplitter, 1);

    connect(m_noteTreeWidget, &QTreeWidget::currentItemChanged, this,
            &ReaderWorkspace::updateNotePreview);
    connect(m_noteTreeWidget, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *item, int) {
                if (!item)
                    return;
                const QString nodeId = item->data(0, Qt::UserRole).toString();
                const NoteTreeNode *node = m_session ? m_session->noteTree().findNode(nodeId) : nullptr;
                if (!node || node->type != NoteNodeType::Note)
                    return;
                openNoteEditor(node->noteId);
                if (const Note *note = m_session->note(node->noteId); note && !note->annotationId.isEmpty())
                    m_view->revealAnnotation(note->annotationId);
            });
    connect(m_noteTreeWidget, &QTreeWidget::customContextMenuRequested, this,
            &ReaderWorkspace::showNoteContextMenu);
    return page;
}

QWidget *ReaderWorkspace::buildDetailPane()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    m_detailTitle = new QLabel(tr("选择一个标注以调整格式"), page);
    m_detailTitle->setWordWrap(true);
    QFont titleFont = m_detailTitle->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() + 1.0);
    m_detailTitle->setFont(titleFont);
    layout->addWidget(m_detailTitle);
    m_detailMeta = new QLabel(page);
    m_detailMeta->setWordWrap(true);
    layout->addWidget(m_detailMeta);

    m_detailFields = new QWidget(page);
    auto *form = new QFormLayout(m_detailFields);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);

    m_formatEditContent = new QPushButton(tr("编辑内容…"), m_detailFields);
    form->addRow(m_formatEditContent);
    connect(m_formatEditContent, &QPushButton::clicked, this, [this] {
        editContentById(m_view->selectedAnnotationId());
    });
    m_formatTextStyle = new QPushButton(tr("文字样式…"), m_detailFields);
    form->addRow(m_formatTextStyle);
    connect(m_formatTextStyle, &QPushButton::clicked, this, &ReaderWorkspace::editObjectTextStyle);
    m_formatColorButton = new QPushButton(tr("选择颜色…"), m_detailFields);
    m_formatColorButton->setMaximumWidth(230);
    form->addRow(tr("颜色"), m_formatColorButton);
    m_formatWidthSpin = new QDoubleSpinBox(m_detailFields);
    m_formatWidthSpin->setRange(1, 80);
    m_formatWidthSpin->setDecimals(1);
    m_formatWidthSpin->setSuffix(tr(" pt"));
    m_formatWidthSpin->setRange(0.25, 200.0);
    m_formatWidthSpin->setDecimals(2);
    m_formatWidthSpin->setSingleStep(0.25);
    m_formatWidthSpin->setMaximumWidth(230);
    m_formatWidthSpin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    form->addRow(tr("线宽"), m_formatWidthSpin);
    m_formatLineStyle = new QComboBox(m_detailFields);
    m_formatLineStyle->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_formatLineStyle->setMinimumContentsLength(8);
    m_formatLineStyle->setMaximumWidth(230);
    m_formatLineStyle->addItem(tr("实线"), int(LineStyle::Solid));
    m_formatLineStyle->addItem(tr("虚线"), int(LineStyle::Dash));
    m_formatLineStyle->addItem(tr("点线"), int(LineStyle::Dot));
    m_formatLineStyle->addItem(tr("点划线"), int(LineStyle::DashDot));
    m_formatLineStyle->addItem(tr("双点划线"), int(LineStyle::DashDotDot));
    form->addRow(tr("线型"), m_formatLineStyle);
    m_formatStrokeCheck = new QCheckBox(tr("显示描边"), m_detailFields);
    form->addRow(QString(), m_formatStrokeCheck);
    m_formatFillCheck = new QCheckBox(tr("填充"), m_detailFields);
    m_formatFillButton = new QPushButton(tr("填充颜色…"), m_detailFields);
    m_formatFillButton->setMaximumWidth(230);
    auto *fillRow = new QWidget(m_detailFields);
    m_formatFillRow = fillRow;
    auto *fillLayout = new QHBoxLayout(fillRow);
    fillLayout->setContentsMargins(0, 0, 0, 0);
    fillLayout->addWidget(m_formatFillCheck);
    fillLayout->addWidget(m_formatFillButton, 1);
    form->addRow(tr("填充"), fillRow);
    m_formatStartEnding = new QComboBox(m_detailFields);
    m_formatEndEnding = new QComboBox(m_detailFields);
    for (QComboBox *combo : {m_formatStartEnding, m_formatEndEnding}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setMaximumWidth(230);
        combo->addItem(tr("无"), int(LineEnding::None));
        combo->addItem(tr("开放箭头"), int(LineEnding::OpenArrow));
        combo->addItem(tr("实心箭头"), int(LineEnding::ClosedArrow));
    }
    form->addRow(tr("起点"), m_formatStartEnding);
    form->addRow(tr("终点"), m_formatEndEnding);
    m_formatOpacity = new QSlider(Qt::Horizontal, m_detailFields);
    m_formatOpacity->setRange(5, 100);
    m_formatOpacityValue = new QLabel(m_detailFields);
    auto *opacityRow = new QWidget(m_detailFields);
    auto *opacityLayout = new QHBoxLayout(opacityRow);
    opacityLayout->setContentsMargins(0, 0, 0, 0);
    opacityLayout->addWidget(m_formatOpacity, 1);
    opacityLayout->addWidget(m_formatOpacityValue);
    form->addRow(tr("不透明度"), opacityRow);
    m_formatBlend = new QComboBox(m_detailFields);
    m_formatBlend->addItem(tr("正常"), int(BlendMode::Normal));
    m_formatBlend->addItem(tr("正片叠底"), int(BlendMode::Multiply));
    m_formatBlend->setMaximumWidth(230);
    form->addRow(tr("混合模式"), m_formatBlend);
    m_formatForm = form;
    layout->addWidget(m_detailFields);
    layout->addStretch(1);

    connect(m_formatColorButton, &QPushButton::clicked, this, [this] {
        const Annotation *annotation = currentAnnotation();
        if (!annotation || !m_view)
            return;
        const QColor color = QColorDialog::getColor(annotation->style.strokeColor, this,
                                                    tr("标注颜色"),
                                                    QColorDialog::ShowAlphaChannel);
        if (!color.isValid())
            return;
        m_formatColorButton->setProperty("panoFormatColor", color);
        updateColorButton(m_formatColorButton, color);
        applyFormatPanel();
    });
    connect(m_formatFillButton, &QPushButton::clicked, this, [this] {
        const Annotation *annotation = currentAnnotation();
        if (!annotation || !m_view)
            return;
        const QColor color = QColorDialog::getColor(annotation->style.fillColor.isValid()
                                                        ? annotation->style.fillColor
                                                        : annotation->style.strokeColor,
                                                    this, tr("填充颜色"),
                                                    QColorDialog::ShowAlphaChannel);
        if (!color.isValid())
            return;
        m_formatFillButton->setProperty("panoFormatFill", color);
        updateColorButton(m_formatFillButton, color);
        m_formatFillCheck->setChecked(true);
        applyFormatPanel();
    });
    auto commitWidth = [this] { applyFormatPanel(); };
    connect(m_formatWidthSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, commitWidth](double) { if (!m_syncingFormat) commitWidth(); });
    connect(m_formatLineStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { applyFormatPanel(); });
    connect(m_formatStartEnding, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { applyFormatPanel(); });
    connect(m_formatEndEnding, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { applyFormatPanel(); });
    connect(m_formatStrokeCheck, &QCheckBox::toggled, this, [this](bool) { applyFormatPanel(); });
    connect(m_formatFillCheck, &QCheckBox::toggled, this, [this](bool) { applyFormatPanel(); });
    connect(m_formatBlend, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { applyFormatPanel(); });
    connect(m_formatOpacity, &QSlider::valueChanged, this, [this](int value) {
        if (m_formatOpacityValue)
            m_formatOpacityValue->setText(QStringLiteral("%1%").arg(value));
        if (!m_syncingFormat)
            applyFormatPanel();
    });
    return page;
}

void ReaderWorkspace::reloadToolPreset()
{
    flushPendingStyle();
    m_view->refreshToolPreset();
    applyToolPreset(m_view->tool());
    if (auto *presets = m_session->toolPresets())
        m_view->setEraserRadius(presets->eraserRadius());
    syncToolControls();
}

void ReaderWorkspace::refreshAll()
{
    m_firstPageReady = false;
    m_outlinePending = m_thumbnailPending = m_notesPending = m_annotationsPending = true;
    m_bookmarksPending = true;
    if (!m_view->hasDocument()) {
        m_outlineModel->setDocument(nullptr);
        m_thumbRenderer->setDocument(nullptr);
        m_thumbnailList->clear();
    }
    resetSearch();
    if (m_history.isEmpty() && m_view->hasDocument()) {
        int page = m_view->currentPage();
        const QPointF anchor = m_view->viewportAnchor(&page);
        m_history.append({page, anchor});
        m_historyIndex = 0;
    }
    updateHistoryActions();
    updateDetailPanel();
}

void ReaderWorkspace::refreshAuxiliaryPanels(bool requested)
{
    if ((!m_firstPageReady && !requested) || !m_view->hasDocument())
        return;
    PerformanceTimer timer("reader_auxiliary_prepare");
    if (m_outlinePending && m_leftTabs->currentIndex() == 0 && sidebarVisible(true)) {
        m_outlinePending = false;
        refreshOutline();
    }
    requestNearbyThumbnails(requested);
    if (m_bookmarksPending && m_leftTabs->currentWidget() == m_bookmarkList->parentWidget()
        && sidebarVisible(true))
        refreshBookmarks();
    if (m_annotationsPending && m_rightTabs->currentIndex() == 0 && sidebarVisible(false)) {
        m_annotationsPending = false;
        refreshAnnotationList();
    }
    if (m_notesPending && m_rightTabs->currentIndex() == 1 && sidebarVisible(false)) {
        m_notesPending = false;
        refreshNoteTree();
        updateNotePreview();
    }
}

void ReaderWorkspace::refreshOutline()
{
    if (!m_outlineModel || !m_outlineView)
        return;
    QPdfDocument *document = m_view->hasDocument() ? m_view->document()->pdf() : nullptr;
    m_outlineModel->setDocument(document);
    m_outlineView->expandAll();
    const bool empty = m_outlineModel->rowCount() == 0;
    m_outlineView->setVisible(!empty);
    m_outlineEmpty->setVisible(empty);
}

void ReaderWorkspace::refreshThumbnails()
{
    if (!m_thumbnailList)
        return;
    const QSignalBlocker blocker(m_thumbnailList);
    m_thumbnailList->clear();
    m_thumbRequests.clear();
    m_thumbGenerated.clear();
    m_thumbFailed.clear();
    m_thumbRetries.clear();
    if (!m_view->hasDocument()) {
        m_thumbRenderer->setDocument(nullptr);
        return;
    }
    m_thumbRenderer->setDocument(m_view->document());
    const int count = m_view->pageCount();
    QPixmap placeholder(160, 226);
    placeholder.fill(palette().color(QPalette::Base));
    const QIcon placeholderIcon(placeholder);
    for (int page = 0; page < count; ++page) {
        auto *item = new QListWidgetItem(QStringLiteral("%1").arg(page + 1), m_thumbnailList);
        item->setData(Qt::UserRole, page);
        item->setTextAlignment(Qt::AlignHCenter);
        item->setIcon(placeholderIcon);
    }
    if (m_view->currentPage() >= 0 && m_view->currentPage() < m_thumbnailList->count()) {
        m_thumbnailList->setCurrentRow(m_view->currentPage());
        m_thumbnailList->scrollToItem(m_thumbnailList->currentItem(), QAbstractItemView::EnsureVisible);
    }
}

QSize ReaderWorkspace::thumbnailRequestSize(int page) const
{
    const QSizeF pageSize = m_view->layout().pageSizePt(page);
    if (pageSize.isEmpty())
        return QSize(160, 220);
    qreal width = 360.0;
    qreal height = width * pageSize.height() / pageSize.width();
    if (height > 510.0) {
        height = 510.0;
        width = height * pageSize.width() / pageSize.height();
    }
    return QSize(qMax(48, qRound(width)), qMax(48, qRound(height)));
}

void ReaderWorkspace::showThumbnail(int page, const QImage &image)
{
    if (!m_thumbnailList || page < 0 || page >= m_thumbnailList->count() || image.isNull())
        return;
    m_thumbGenerated.insert(page);
    m_thumbFailed.remove(page);
    QImage oriented = image;
    if (m_view->rotation() != 0) {
        QTransform transform;
        transform.rotate(m_view->rotation());
        oriented = image.transformed(transform, Qt::SmoothTransformation);
    }
    // PDF rasterization at thumbnail scale gives thin glyphs very low alpha;
    // boost the coverage before compositing so sparse pages remain legible.
    QImage adjusted = oriented.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < adjusted.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(adjusted.scanLine(y));
        for (int x = 0; x < adjusted.width(); ++x) {
            const int alpha = qAlpha(line[x]);
            if (alpha != 0 && alpha < 255)
                line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]),
                                qMin(255, alpha * 2));
        }
    }
    QImage flattened(adjusted.size(), QImage::Format_ARGB32_Premultiplied);
    flattened.fill(Qt::white);
    {
        QPainter painter(&flattened);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.drawImage(0, 0, adjusted);
    }

    const QPixmap fullPixmap = QPixmap::fromImage(flattened);
    const QPixmap pixmap = fullPixmap.scaled(
        QSize(160, 226), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (QListWidgetItem *item = m_thumbnailList->item(page)) {
        item->setIcon(QIcon(pixmap));
        m_thumbnailList->viewport()->update();
    }
}

void ReaderWorkspace::requestNearbyThumbnails(bool requested)
{
    if ((!m_firstPageReady && !requested) || !m_view->hasDocument() || !m_thumbnailList || !m_leftTabs
        || m_leftTabs->currentWidget() != m_thumbnailList || !m_thumbnailList->isVisible())
        return;
    updateThumbnailLayout();
    if (m_thumbnailPending) {
        m_thumbnailPending = false;
        refreshThumbnails();
    }
    const QRect viewportRect = m_thumbnailList->viewport()->rect();
    const int count = m_thumbnailList->count();
    int first = 0;
    int end = count;
    // With a left-to-right grid, item tops are sorted by grid row. Include
    // a cell above the viewport so partially visible items are also checked.
    const int searchTop = viewportRect.top() - m_thumbnailList->gridSize().height();
    while (first < end) {
        const int middle = first + (end - first) / 2;
        if (m_thumbnailList->visualItemRect(m_thumbnailList->item(middle)).top() < searchTop)
            first = middle + 1;
        else
            end = middle;
    }

    QVector<int> pages;
    for (int row = first; row < count; ++row) {
        const QRect rect = m_thumbnailList->visualItemRect(m_thumbnailList->item(row));
        if (rect.top() > viewportRect.bottom())
            break;
        if (rect.intersects(viewportRect))
            pages.append(row);
    }
    if (!pages.isEmpty()) {
        const int firstVisible = pages.first();
        const int lastVisible = pages.last();
        for (int page = qMax(0, firstVisible - 2); page < firstVisible; ++page)
            pages.append(page);
        for (int page = lastVisible + 1; page <= qMin(count - 1, lastVisible + 2); ++page)
            pages.append(page);
    }
    const int current = m_view->currentPage();
    for (int page = qMax(0, current - 1); page <= qMin(count - 1, current + 1); ++page) {
        if (!pages.contains(page))
            pages.append(page);
    }

    int issued = 0;
    for (int page : pages) {
        if (issued >= 32)
            break;
        if (m_thumbGenerated.contains(page) || m_thumbFailed.contains(page)
            || m_thumbRequests.contains(page))
            continue;
        const QSize pixelSize = thumbnailRequestSize(page);
        const QImage cached = m_thumbRenderer->cachedImage(page, pixelSize);
        if (!cached.isNull()) {
            showThumbnail(page, cached);
            continue;
        }
        const quint64 request = m_thumbRenderer->requestPage(page, pixelSize);
            if (request != 0) {
            m_thumbRequests.insert(page, request);
            ++issued;
        }
    }
}

void ReaderWorkspace::onThumbnailRendered(int page, const QSize &size, const QImage &image,
                                          quint64 requestId)
{
    Q_UNUSED(size);
    if (!m_thumbnailList || page < 0 || page >= m_thumbnailList->count())
        return;
    if (!m_thumbRequests.contains(page) || m_thumbRequests.value(page) != requestId)
        return;
    m_thumbRequests.remove(page);
    showThumbnail(page, image);
}

void ReaderWorkspace::onThumbnailFailed(int page, const QSize &size, quint64 requestId)
{
    Q_UNUSED(size);
    if (!m_thumbnailList || page < 0 || page >= m_thumbnailList->count())
        return;
    if (!m_thumbRequests.contains(page) || m_thumbRequests.value(page) != requestId)
        return;
    m_thumbRequests.remove(page);
    const int retries = m_thumbRetries.value(page, 0);
    if (retries < 1) {
        m_thumbRetries.insert(page, retries + 1);
        const quint64 request = m_thumbRenderer->requestPage(page, thumbnailRequestSize(page));
        if (request != 0) {
            m_thumbRequests.insert(page, request);
            return;
        }
    }
    m_thumbFailed.insert(page);
}

void ReaderWorkspace::onThumbnailActivated(QListWidgetItem *item)
{
    if (!item)
        return;
    m_view->goToPage(item->data(Qt::UserRole).toInt());
}

void ReaderWorkspace::onOutlineActivated(const QModelIndex &index)
{
    if (!index.isValid() || !m_outlineModel)
        return;
    const int page = index.data(static_cast<int>(QPdfBookmarkModel::Role::Page)).toInt();
    const QPointF location =
        index.data(static_cast<int>(QPdfBookmarkModel::Role::Location)).toPointF();
    m_view->navigateTo(page, location,
                       location.isNull() ? PdfView::NavigationAlignment::PageTop
                                         : PdfView::NavigationAlignment::Center,
                       PdfView::NavigationReason::Outline);
    m_view->setFocus();
}

void ReaderWorkspace::refreshAnnotationList()
{
    if (!m_annotationList)
        return;
    const QString id = m_view->selectedAnnotationId();
    const QSignalBlocker blocker(m_annotationList);
    m_annotationList->clear();
    const QString filter = m_annotationFilter ? m_annotationFilter->currentData().toString()
                                              : QString();
    const bool noteOnly = m_noteOnlyCheck && m_noteOnlyCheck->isChecked();
    QVector<Annotation> annotations = m_view->annotations()->annotations();
    const int sortMode = m_annotationSort ? m_annotationSort->currentData().toInt() : 0;
    if (sortMode == 1) {
        std::stable_sort(annotations.begin(), annotations.end(),
                         [](const Annotation &a, const Annotation &b) {
                             return a.pageIndex < b.pageIndex;
                         });
    } else if (sortMode == 2) {
        std::stable_sort(annotations.begin(), annotations.end(),
                         [](const Annotation &a, const Annotation &b) {
                             return a.modifiedAt > b.modifiedAt;
                         });
    }
    bool selectedWasShown = false;
    for (const Annotation &annotation : annotations) {
        if (!filter.isEmpty() && annotationTypeName(annotation.type) != filter)
            continue;
        if (noteOnly && !(m_session && m_session->hasLinkedNote(annotation.id)))
            continue;
        QListWidgetItem *item = makeAnnotationItem(annotation);
        m_annotationList->addItem(item);
        if (annotation.id == id) {
            m_annotationList->setCurrentItem(item);
            selectedWasShown = true;
        }
    }
    if (m_annotationNotShown)
        m_annotationNotShown->setVisible(!id.isEmpty() && !selectedWasShown);
    refreshAnnotationPreview();
}

void ReaderWorkspace::refreshAnnotationPreview()
{
    if (!m_annotationPreview)
        return;
    const Annotation *annotation = currentAnnotation();
    if (!annotation) {
        m_annotationPreview->setText(tr("选择页面中的标注，或从上方列表选择。"));
        return;
    }
    QString text = QStringLiteral("P%1 · %2\n%3")
                       .arg(annotation->pageIndex + 1)
                       .arg(annotationTypeDisplayName(annotation->type))
                       .arg(annotationExcerpt(*annotation));
    if (m_session) {
        if (const Note *note = m_session->noteForAnnotation(annotation->id))
            text += QStringLiteral("\n笔记：%1").arg(note->markdown.left(160));
    }
    m_annotationPreview->setText(text);
}

QListWidgetItem *ReaderWorkspace::makeAnnotationItem(const Annotation &annotation) const
{
    const Note *note = m_session ? m_session->noteForAnnotation(annotation.id) : nullptr;
    QString title = note ? note->displayTitle() : annotationTypeDisplayName(annotation.type);
    const QString excerpt = annotationExcerpt(annotation);
    QString text = QStringLiteral("P%1 · %2").arg(annotation.pageIndex + 1).arg(title);
    if (!excerpt.isEmpty())
        text += QStringLiteral("\n%1").arg(excerpt);
    if (note)
        text += QStringLiteral("  ✎");

    auto *item = new QListWidgetItem(text);
    item->setData(Qt::UserRole, annotation.id);
    if (annotation.isContentType()) {
        const QString icon = annotation.type == AnnotationType::TextBox ? QStringLiteral("file-text")
            : annotation.type == AnnotationType::Image ? QStringLiteral("images") : QStringLiteral("link");
        item->setIcon(IconManager::instance()->icon(icon));
        return item;
    }
    QPixmap swatch(14, 14);
    swatch.fill(Qt::transparent);
    QPainter painter(&swatch);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor color = safeColor(annotation.style.strokeColor, QColor(0x47, 0x7E, 0xB8));
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(1, 1, 12, 12);
    item->setIcon(QIcon(swatch));
    item->setToolTip(note ? note->markdown : annotation.text);
    return item;
}

void ReaderWorkspace::onNoteListItemActivated(QListWidgetItem *item)
{
    if (!item)
        return;
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty())
        return;
    m_applyingSelection = true;
    m_view->selectAnnotation(id);
    m_applyingSelection = false;
    m_view->revealAnnotation(id);
    onSelectionChanged(id);
}

const Annotation *ReaderWorkspace::currentAnnotation() const
{
    if (!m_view)
        return nullptr;
    const QString id = m_view->selectedAnnotationId();
    return id.isEmpty() ? nullptr : m_view->annotations()->find(id);
}

void ReaderWorkspace::onAnnotationsChanged()
{
    m_annotationsPending = true;
    updateDetailPanel();
    refreshAuxiliaryPanels();
    if (m_firstPageReady && m_rightTabs->currentIndex() == 1)
        updateNotePreview();
}

void ReaderWorkspace::onSelectionChanged(const QString &annotationId)
{
    Q_UNUSED(annotationId);
    if (m_applyingSelection)
        return;
    flushPendingStyle();
    refreshAnnotationList();
    updateDetailPanel();
    updateNotePreview();
    // Selection is deliberately not navigation.  The annotation list, outline,
    // thumbnails and explicit "reveal" actions call revealAnnotation().
}

void ReaderWorkspace::onNoteRequested(const QString &annotationId)
{
    if (annotationId.isEmpty())
        return;
    if (m_view->selectedAnnotationId() != annotationId) {
        m_applyingSelection = true;
        m_view->selectAnnotation(annotationId);
        m_applyingSelection = false;
        updateDetailPanel();
    }
    if (m_rightTabs)
        m_rightTabs->setCurrentIndex(1);
    openNoteForAnnotation(annotationId);
}

void ReaderWorkspace::onNoteDeleteRequested(const QString &annotationId)
{
    if (!m_session || !m_view)
        return;
    const Annotation *annotation = m_view->annotations()->find(annotationId);
    if (!annotation)
        return;
    const Note *note = m_session->noteForAnnotation(annotationId);
    QMessageBox box(QMessageBox::Question, tr("删除附带笔记的批注"),
                    tr("该批注关联了笔记“%1”。删除时如何处理笔记？")
                        .arg(note ? note->displayTitle() : tr("未命名笔记")),
                    QMessageBox::NoButton, this);
    QPushButton *keepButton = box.addButton(tr("删除批注，保留笔记"), QMessageBox::AcceptRole);
    QPushButton *deleteBothButton = box.addButton(tr("批注和笔记都删除"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != keepButton && box.clickedButton() != deleteBothButton)
        return;
    QString error;
    if (box.clickedButton() == keepButton) {
        if (m_session->deleteAnnotationKeepingNote(annotationId, &error))
            m_view->selectAnnotation(QString());
        else
            showStatus(error);
    } else if (note) {
        if (!m_session->deleteAnnotationAndNote(annotationId, &error))
            showStatus(error);
        else
            m_view->selectAnnotation(QString());
    }
    refreshReadingData();
}

void ReaderWorkspace::updateDetailPanel()
{
    const Annotation *annotation = currentAnnotation();
    const bool has = annotation != nullptr;
    if (m_detailFields)
        m_detailFields->setVisible(has);
    if (!m_detailTitle)
        return;
    if (!has) {
        m_detailTitle->setText(tr("选择一个标注以调整格式"));
        m_detailMeta->clear();
        return;
    }
    m_detailTitle->setText(tr("%1 · 第 %2 页")
                               .arg(annotationTypeDisplayName(annotation->type))
                               .arg(annotation->pageIndex + 1));
    m_detailMeta->setText(m_session && m_session->hasLinkedNote(annotation->id)
                              ? tr("已关联笔记 · 格式修改仅用于此标注")
                              : tr("格式修改仅用于此标注"));

    const AnnotationStyle &style = annotation->style;
    m_syncingFormat = true;
    updateColorButton(m_formatColorButton, style.strokeColor);
    m_formatColorButton->setProperty("panoFormatColor", style.strokeColor);
    m_formatWidthSpin->setValue(style.strokeWidthPt);
    m_formatLineStyle->setCurrentIndex(qMax(0, m_formatLineStyle->findData(int(style.lineStyle))));
    m_formatStartEnding->setCurrentIndex(qMax(0, m_formatStartEnding->findData(int(style.startEnding))));
    m_formatEndEnding->setCurrentIndex(qMax(0, m_formatEndEnding->findData(int(style.endEnding))));
    m_formatStrokeCheck->setChecked(style.strokeEnabled);
    m_formatFillCheck->setChecked(style.hasFill());
    updateColorButton(m_formatFillButton,
                      style.hasFill() ? style.fillColor : safeColor(style.strokeColor, QColor(0x47, 0x7E, 0xB8)));
    m_formatFillButton->setProperty("panoFormatFill",
                                    style.hasFill() ? style.fillColor : style.strokeColor);
    m_formatOpacity->setValue(qBound(5, qRound(style.opacity * 100.0), 100));
    m_formatOpacityValue->setText(QStringLiteral("%1%").arg(m_formatOpacity->value()));
    m_formatBlend->setCurrentIndex(qMax(0, m_formatBlend->findData(int(style.blend))));

    const AnnotationType type = annotation->type;
    const bool highlight = type == AnnotationType::Highlight;
    const bool underlineLike = type == AnnotationType::Underline
        || type == AnnotationType::StrikeOut;
    const bool squiggly = type == AnnotationType::Squiggly;
    const bool lineLike = type == AnnotationType::Line || type == AnnotationType::Polyline;
    const bool fillable = type == AnnotationType::Rectangle || type == AnnotationType::Ellipse
        || type == AnnotationType::Polygon || type == AnnotationType::TextBox || type == AnnotationType::Link;
    const bool content = annotation->isContentType();
    const bool pencil = type == AnnotationType::Pencil;
    const bool highlighter = type == AnnotationType::Highlighter;
    const bool notePoint = type == AnnotationType::NotePoint;

    const bool showColor = type != AnnotationType::Image;
    const bool showWidth = underlineLike || squiggly || lineLike || fillable || pencil || highlighter;
    const bool showLineStyle = underlineLike || lineLike || fillable || pencil;
    const bool showStroke = fillable;
    const bool showFill = fillable;
    const bool showEndings = lineLike;
    const bool showBlend = !notePoint && !content;
    const bool showOpacity = true;

    auto showRow = [this](QWidget *field, bool visible) {
        if (!field)
            return;
        field->setVisible(visible);
        field->setEnabled(visible);
        if (m_formatForm) {
            if (QWidget *label = m_formatForm->labelForField(field))
                label->setVisible(visible);
        }
    };
    Q_UNUSED(highlight);
    m_formatEditContent->setText(type == AnnotationType::Image ? tr("替换图片…")
        : type == AnnotationType::Link ? tr("编辑链接…") : tr("编辑内容…"));
    showRow(m_formatEditContent, content);
    showRow(m_formatTextStyle, type == AnnotationType::TextBox || type == AnnotationType::Link);
    showRow(m_formatColorButton, showColor);
    showRow(m_formatWidthSpin, showWidth);
    showRow(m_formatLineStyle, showLineStyle);
    showRow(m_formatStrokeCheck, showStroke);
    showRow(m_formatFillRow, showFill);
    showRow(m_formatStartEnding, showEndings);
    showRow(m_formatEndEnding, showEndings);
    showRow(m_formatOpacity, showOpacity);
    showRow(m_formatBlend, showBlend);
    m_formatFillButton->setEnabled(showFill && m_formatFillCheck->isChecked());
    m_syncingFormat = false;
}

void ReaderWorkspace::applyFormatPanel()
{
    if (m_syncingFormat || !m_view)
        return;
    const Annotation *annotation = currentAnnotation();
    if (!annotation)
        return;
    const AnnotationStyle &base = annotation->style;
    AnnotationStyle style = base;
    if (m_formatColorButton->isVisible()) {
        const QColor color = m_formatColorButton->property("panoFormatColor").value<QColor>();
        if (color.isValid())
            style.strokeColor = color;
    }
    if (m_formatWidthSpin->isVisible()) {
        const qreal value = m_formatWidthSpin->value();
        if (std::abs(value - base.strokeWidthPt) > 0.001)
            style.strokeWidthPt = value;
    }
    if (m_formatLineStyle->isVisible()) {
        const LineStyle value = static_cast<LineStyle>(m_formatLineStyle->currentData().toInt());
        if (value != base.lineStyle)
            style.lineStyle = value;
    }
    if (m_formatStrokeCheck->isVisible())
        style.strokeEnabled = m_formatStrokeCheck->isChecked();
    if (m_formatFillCheck->isVisible()) {
        if (m_formatFillCheck->isChecked()) {
            const QColor fill = m_formatFillButton->property("panoFormatFill").value<QColor>();
            if (fill.isValid())
                style.fillColor = fill;
        } else {
            style.fillColor = QColor();
        }
    }
    if (m_formatStartEnding->isVisible()) {
        const LineEnding value = static_cast<LineEnding>(m_formatStartEnding->currentData().toInt());
        if (value != base.startEnding)
            style.startEnding = value;
    }
    if (m_formatEndEnding->isVisible()) {
        const LineEnding value = static_cast<LineEnding>(m_formatEndEnding->currentData().toInt());
        if (value != base.endEnding)
            style.endEnding = value;
    }
    if (m_formatBlend->isVisible()) {
        const BlendMode value = static_cast<BlendMode>(m_formatBlend->currentData().toInt());
        if (value != base.blend)
            style.blend = value;
    }
    if (m_formatOpacity->isVisible()) {
        const int quantized = qBound(5, qRound(base.opacity * 100.0), 100);
        if (m_formatOpacity->value() != quantized)
            style.opacity = qBound(0.05, m_formatOpacity->value() / 100.0, 1.0);
    }
    if ((annotation->type == AnnotationType::Rectangle
         || annotation->type == AnnotationType::Ellipse
         || annotation->type == AnnotationType::Polygon)
        && !style.strokeEnabled && !style.hasFill()) {
        showStatus(tr("形状的描边和填充不能同时关闭。"));
        return;
    }
    m_view->applyStyleToAnnotation(annotation->id, style);
}

void ReaderWorkspace::updateNotePanel()
{
    updateNotePreview();
}

void ReaderWorkspace::refreshNoteTree()
{
    if (!m_noteTreeWidget)
        return;
    const QString selected = selectedNoteNodeId();
    const bool firstInitialization = !m_noteTreeInitialized;
    QSet<QString> expandedNodes;
    if (m_noteTreeInitialized) {
        QTreeWidgetItemIterator it(m_noteTreeWidget);
        while (*it) {
            if ((*it)->childCount() > 0 && (*it)->isExpanded())
                expandedNodes.insert((*it)->data(0, Qt::UserRole).toString());
            ++it;
        }
    }
    m_noteTreeInitialized = true;
    const int oldScroll = m_noteTreeWidget ? m_noteTreeWidget->verticalScrollBar()->value() : 0;
    m_noteTreeWidget->clear();
    if (!m_session)
        return;

    std::function<void(const QString &, QTreeWidgetItem *)> addChildren =
        [&](const QString &parentId, QTreeWidgetItem *parentItem) {
            QStringList childIds = m_session->noteTree().childIds(parentId);
            const int sortMode = m_noteSortCombo ? m_noteSortCombo->currentIndex() : 0;
            if (sortMode == 1) {
                std::sort(childIds.begin(), childIds.end(), [this](const QString &a, const QString &b) {
                    const NoteTreeNode *na = m_session->noteTree().findNode(a);
                    const NoteTreeNode *nb = m_session->noteTree().findNode(b);
                    const QString ta = na && na->type == NoteNodeType::Note && m_session->note(na->noteId)
                                           ? m_session->note(na->noteId)->displayTitle()
                                           : (na ? na->title : QString());
                    const QString tb = nb && nb->type == NoteNodeType::Note && m_session->note(nb->noteId)
                                           ? m_session->note(nb->noteId)->displayTitle()
                                           : (nb ? nb->title : QString());
                    return QString::localeAwareCompare(ta, tb) < 0;
                });
            } else if (sortMode == 2) {
                std::sort(childIds.begin(), childIds.end(), [this](const QString &a, const QString &b) {
                    const NoteTreeNode *na = m_session->noteTree().findNode(a);
                    const NoteTreeNode *nb = m_session->noteTree().findNode(b);
                    const Note *noteA = na && na->type == NoteNodeType::Note ? m_session->note(na->noteId) : nullptr;
                    const Note *noteB = nb && nb->type == NoteNodeType::Note ? m_session->note(nb->noteId) : nullptr;
                    if (noteA && noteB)
                        return noteA->modifiedAt > noteB->modifiedAt;
                    return noteA != nullptr;
                });
            }
            for (const QString &nodeId : childIds) {
                const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
                if (!node)
                    continue;
                if (node->type == NoteNodeType::Group) {
                    auto *item = parentItem ? new QTreeWidgetItem(parentItem)
                                            : new QTreeWidgetItem(m_noteTreeWidget);
                    item->setText(0, node->title.isEmpty() ? tr("未命名分组") : node->title);
                    item->setToolTip(0, item->text(0));
                    item->setIcon(0, IconManager::instance()->icon(QStringLiteral("folder"), 18));
                    item->setData(0, Qt::UserRole, node->id);
                    addChildren(node->id, item);
                    item->setExpanded(firstInitialization || expandedNodes.contains(node->id));
                } else {
                    const Note *note = m_session->note(node->noteId);
                    if (!note)
                        continue;
                    auto *item = parentItem ? new QTreeWidgetItem(parentItem)
                                            : new QTreeWidgetItem(m_noteTreeWidget);
                    QString label = note->displayTitle();
                    if (!note->annotationId.isEmpty()) {
                        if (const Annotation *annotation = m_session->annotationForNote(note->id))
                            label += tr("  · 第 %1 页").arg(annotation->pageIndex + 1);
                    }
                    item->setText(0, label);
                    item->setIcon(0, IconManager::instance()->icon(QStringLiteral("sticky-note"), 18));
                    item->setData(0, Qt::UserRole, node->id);
                    item->setToolTip(0, label);
                }
            }
        };
    // R12: the book is a virtual root. It is never persisted, never renamed and
    // never moved; it lets the tree always start from an unambiguous parent.
    auto *rootItem = new QTreeWidgetItem(m_noteTreeWidget);
    rootItem->setText(0, m_session->title().isEmpty() ? tr("本书") : m_session->title());
    rootItem->setToolTip(0, rootItem->text(0));
    rootItem->setIcon(0, IconManager::instance()->icon(QStringLiteral("book-open"), 18));
    rootItem->setData(0, Qt::UserRole, QString());
    rootItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    addChildren(QString(), rootItem);
    rootItem->setExpanded(true);
    if (rootItem->childCount() == 0) {
        auto *empty = new QTreeWidgetItem(rootItem);
        empty->setText(0, tr("暂无笔记，点击“新建笔记”开始"));
        empty->setFlags(Qt::NoItemFlags);
    }
    applyNoteFilter();
    m_noteTreeWidget->verticalScrollBar()->setValue(oldScroll);
    if (!selected.isEmpty()) {
        QTreeWidgetItemIterator it(m_noteTreeWidget);
        while (*it) {
            if (!(*it)->isHidden() && (*it)->data(0, Qt::UserRole).toString() == selected) {
                m_noteTreeWidget->setCurrentItem(*it);
                break;
            }
            ++it;
        }
    }
}

namespace {

QString safeExportName(QString name)
{
    name = name.trimmed();
    if (name.isEmpty())
        name = QStringLiteral("未命名");
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\r\\n]")), QStringLiteral("_"));
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    if (name.isEmpty())
        name = QStringLiteral("未命名");
    static const QSet<QString> reserved = {
        QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
        QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"),
        QStringLiteral("LPT4"), QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"),
        QStringLiteral("LPT8"), QStringLiteral("LPT9")};
    if (reserved.contains(name.toUpper()))
        name.prepend(QLatin1Char('_'));
    return name.left(80);
}

bool externalExportPath(const QString &libraryRoot, const QFileInfo &target)
{
    const QFileInfo parent(target.absolutePath());
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    return !libraryRoot.isEmpty() && !target.isSymLink() && parent.isDir()
           && parent.canonicalFilePath().compare(parent.absoluteFilePath(), pathCase) == 0
           && !isPathInside(parent.absoluteFilePath(), libraryRoot)
           && (!target.exists() || !isPathInside(target.absoluteFilePath(), libraryRoot));
}

} // namespace

void ReaderWorkspace::exportNoteMarkdown(const QString &noteId, const QString &path, QString *error)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("会话不可用。");
        return;
    }
    const Note *note = m_session->note(noteId);
    if (!note) {
        if (error) *error = QStringLiteral("笔记不存在。");
        return;
    }
    if (!externalExportPath(m_session->libraryDirectory(), QFileInfo(path))) {
        if (error) *error = QStringLiteral("请在书库之外选择导出位置，路径不能包含符号链接。");
        return;
    }
    NoteDocumentExporter::writeNoteMarkdown(m_session->bookDirectory(), note->displayTitle(),
                                             note->markdown, path, error);
}

void ReaderWorkspace::exportBookMarkdown(const QString &directory, QString *error)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("会话不可用。");
        return;
    }
    const QFileInfo target(directory);
    const QString targetPath = target.absoluteFilePath();
    if (!externalExportPath(m_session->libraryDirectory(), target)) {
        if (error) *error = QStringLiteral("请在书库之外选择导出位置，路径不能包含符号链接。");
        return;
    }
    const bool hadTarget = target.exists();
    constexpr auto entries = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;
    if (hadTarget && (!target.isDir() || !QDir(targetPath).isEmpty(entries))) {
        if (error) *error = QStringLiteral("导出目录必须为空，不能覆盖已有内容。");
        return;
    }

    QTemporaryDir staged(QDir(target.absolutePath()).filePath(QStringLiteral(".pano-notes-XXXXXX")));
    const QDir root(staged.filePath(QStringLiteral("notes")));
    if (!staged.isValid() || !QDir().mkpath(root.path())) {
        if (error) *error = QStringLiteral("无法创建导出临时目录。");
        return;
    }
    QStringList documents;
    for (const Note &note : m_session->notes()->notes())
        documents.append(note.markdown);
    if (!NoteDocumentExporter::copyReferencedAssets(m_session->bookDirectory(), documents,
                                                   root.path(), error)) {
        return;
    }

    int sequence = 0;
    std::function<bool(const QString &, const QDir &, const QString &)> writeGroup =
        [&](const QString &parentId, const QDir &dir, const QString &assetPrefix) {
            QStringList childIds = m_session->noteTree().childIds(parentId);
            for (const QString &nodeId : childIds) {
                const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
                if (!node)
                    continue;
                if (node->type == NoteNodeType::Group) {
                    QString name = safeExportName(node->title.isEmpty() ? tr("未命名分组") : node->title);
                    QString targetName = name;
                    int suffix = 2;
                    while (QDir(dir.filePath(targetName)).exists())
                        targetName = QStringLiteral("%1-%2").arg(name).arg(suffix++);
                    if (!dir.mkpath(targetName)) {
                        if (error) *error = QStringLiteral("无法创建分组目录：%1").arg(targetName);
                        return false;
                    }
                    if (!writeGroup(node->id, QDir(dir.filePath(targetName)),
                                    assetPrefix + QStringLiteral("../"))) {
                        return false;
                    }
                } else {
                    const Note *note = m_session->note(node->noteId);
                    if (!note)
                        continue;
                    ++sequence;
                    const QString name = QStringLiteral("%1-%2.md")
                                             .arg(sequence, 2, 10, QLatin1Char('0'))
                                             .arg(safeExportName(note->displayTitle()));
                    QString body;
                    if (!NoteDocumentExporter::rewriteImagePaths(note->markdown, assetPrefix, &body, error))
                        return false;
                    QSaveFile file(dir.filePath(name));
                    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                        if (error) *error = QStringLiteral("无法写入：%1").arg(name);
                        return false;
                    }
                    QTextStream stream(&file);
                    stream.setEncoding(QStringConverter::Utf8);
                    stream << "# " << MarkdownText::escapeHeading(note->displayTitle()) << "\n\n"
                           << body;
                    if (!note->markdown.endsWith(QLatin1Char('\n')))
                        stream << '\n';
                    if (!file.commit()) {
                        if (error) *error = QStringLiteral("写入失败：%1").arg(name);
                        return false;
                    }
                }
            }
            return true;
        };
    if (!writeGroup(QString(), root, QString()))
        return;

    const QFileInfo currentTarget(targetPath);
    if (!externalExportPath(m_session->libraryDirectory(), currentTarget)
        || currentTarget.exists() != hadTarget
        || (hadTarget && (!currentTarget.isDir() || !QDir(targetPath).isEmpty(entries)))) {
        if (error) *error = QStringLiteral("导出目录已变更，无法发布。");
        return;
    }
    if (!hadTarget) {
        if (!QDir().rename(root.path(), targetPath) && error)
            *error = QStringLiteral("无法发布笔记导出目录。");
        return;
    }

    // Preserve the permissions and ownership of a user-selected empty directory.
    const QDir destination(targetPath);
    QStringList published;
    for (const QString &name : root.entryList(entries)) {
        if (!QDir().rename(root.filePath(name), destination.filePath(name))) {
            bool rolledBack = true;
            for (const QString &previous : std::as_const(published)) {
                if (!QDir().rename(destination.filePath(previous), root.filePath(previous)))
                    rolledBack = false;
            }
            if (error) {
                *error = rolledBack ? QStringLiteral("无法发布笔记导出目录。")
                                    : QStringLiteral("导出失败，部分输出仍保留在目标目录。");
            }
            return;
        }
        published.append(name);
    }
}

void ReaderWorkspace::exportBookJson(const QString &path, QString *error)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("会话不可用。");
        return;
    }
    const QFileInfo target(path);
    if (target.exists() || !externalExportPath(m_session->libraryDirectory(), target)) {
        if (error) *error = target.exists()
            ? QStringLiteral("导出目标已存在，请选择其他文件名（本软件不覆盖已有文件）。")
            : QStringLiteral("不允许写入该导出路径。");
        return;
    }
    QJsonArray notes;
    for (const Note &note : m_session->notes()->notes())
        notes.append(note.toJson());
    QJsonObject root{
        {QStringLiteral("book_id"), m_session->bookId()},
        {QStringLiteral("title"), m_session->title()},
        {QStringLiteral("exported_at"), nowIsoUtc()},
        {QStringLiteral("notes"), notes},
        {QStringLiteral("note_tree"), m_session->noteTree().toJson()},
    };
    writeHeader(root, QStringLiteral("pano-notes-export"));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("无法写入：%1").arg(path);
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit() && error)
        *error = QStringLiteral("写入失败：%1").arg(path);
}

void ReaderWorkspace::applyNoteFilter()
{
    if (!m_noteTreeWidget)
        return;
    const QString filter = m_noteFilterEdit ? m_noteFilterEdit->text().trimmed() : QString();
    auto collectExpanded = [this] {
        QStringList ids;
        QTreeWidgetItemIterator it(m_noteTreeWidget);
        while (*it) {
            if ((*it)->isExpanded()) {
                const QString id = (*it)->data(0, Qt::UserRole).toString();
                if (!id.isEmpty())
                    ids.append(id);
            }
            ++it;
        }
        return ids;
    };
    auto restoreExpanded = [this](const QStringList &ids) {
        QTreeWidgetItemIterator it(m_noteTreeWidget);
        while (*it) {
            (*it)->setExpanded(ids.contains((*it)->data(0, Qt::UserRole).toString()));
            ++it;
        }
    };
    if (!filter.isEmpty() && !m_filterActive) {
        m_preFilterExpanded = collectExpanded();
        m_filterActive = true;
    }
    int matches = 0;
    std::function<bool(QTreeWidgetItem *)> apply = [&](QTreeWidgetItem *item) -> bool {
        bool visible = filter.isEmpty();
        const QString nodeId = item->data(0, Qt::UserRole).toString();
        const NoteTreeNode *node = m_session ? m_session->noteTree().findNode(nodeId) : nullptr;
        if (!visible && node) {
            if (node->type == NoteNodeType::Group) {
                visible = node->title.contains(filter, Qt::CaseInsensitive);
            } else if (const Note *note = m_session->note(node->noteId)) {
                visible = note->displayTitle().contains(filter, Qt::CaseInsensitive)
                          || note->markdown.contains(filter, Qt::CaseInsensitive);
                if (visible)
                    ++matches;
            }
        }
        for (int i = 0; i < item->childCount(); ++i) {
            if (apply(item->child(i)))
                visible = true;
        }
        item->setHidden(!visible);
        return visible;
    };
    for (int i = 0; i < m_noteTreeWidget->topLevelItemCount(); ++i)
        apply(m_noteTreeWidget->topLevelItem(i));
    if (filter.isEmpty()) {
        if (m_noteFilterCount)
            m_noteFilterCount->setVisible(false);
        if (m_filterActive) {
            m_filterActive = false;
            restoreExpanded(m_preFilterExpanded);
            m_preFilterExpanded.clear();
        }
    } else {
        QTreeWidgetItemIterator it(m_noteTreeWidget);
        while (*it) {
            if (!(*it)->isHidden() && (*it)->childCount() > 0
                && ((*it)->data(0, Qt::UserRole).toString() == QStringLiteral("__book_root__")
                    || (*it)->parent()))
                (*it)->setExpanded(true);
            ++it;
        }
        if (m_noteFilterCount) {
            m_noteFilterCount->setVisible(true);
            m_noteFilterCount->setText(tr("匹配 %1 篇笔记").arg(matches));
        }
    }
}

void ReaderWorkspace::updateNotePreview()
{
    emit commandStateChanged();
    if (!m_notePreview || !m_noteInfoLabel || !m_session)
        return;
    const Note *note = nullptr;
    const QString nodeId = selectedNoteNodeId();
    if (!nodeId.isEmpty()) {
        if (const NoteTreeNode *node = m_session->noteTree().findNode(nodeId))
            note = m_session->note(node->noteId);
        if (!note && m_session->noteTree().isGroup(nodeId)) {
            const NoteTreeNode *group = m_session->noteTree().findNode(nodeId);
            m_noteInfoLabel->setText(
                tr("<b>%1</b><br><span style=\"color:palette(mid);\">分组 · %2 个子节点</span>")
                    .arg(group->title.toHtmlEscaped())
                    .arg(m_session->noteTree().childIds(nodeId).size()));
            m_notePreview->setNoteMarkdown(QString(), m_session->bookDirectory());
            return;
        }
    }
    if (!note) {
        if (const Annotation *annotation = currentAnnotation())
            note = m_session->noteForAnnotation(annotation->id);
    }
    if (!note) {
        m_noteInfoLabel->setText(tr("选择笔记查看预览，或选择一个标注创建关联笔记。"));
        m_notePreview->setNoteMarkdown(QString(), m_session->bookDirectory());
        return;
    }
    const Annotation *annotation = note->annotationId.isEmpty()
                                       ? nullptr
                                       : m_session->view()->annotations()->find(note->annotationId);
    const QString linkText = annotation
        ? tr("关联：%1 · 第 %2 页")
              .arg(annotationTypeDisplayName(annotation->type))
              .arg(annotation->pageIndex + 1)
        : tr("独立笔记（未关联标注）");
    m_noteInfoLabel->setText(
        tr("<b>%1</b><br><span style=\"color:palette(mid);\">%2</span>"
           "<br><span style=\"color:palette(mid);\">创建 %3 · 修改 %4</span>")
            .arg(note->displayTitle().toHtmlEscaped(), linkText.toHtmlEscaped(),
                 note->createdAt.toHtmlEscaped(), note->modifiedAt.toHtmlEscaped()));
    m_notePreview->setNoteMarkdown(note->markdown, m_session->bookDirectory());
}

QString ReaderWorkspace::selectedNoteNodeId() const
{
    const auto *item = m_noteTreeWidget ? m_noteTreeWidget->currentItem() : nullptr;
    if (!item || item->isHidden() || !item->isSelected())
        return QString();
    const QString id = item->data(0, Qt::UserRole).toString();
    return id == QStringLiteral("__book_root__") ? QString() : id;
}

QString ReaderWorkspace::selectedParentGroupId() const
{
    if (!m_session)
        return QString();
    const QString nodeId = selectedNoteNodeId();
    if (nodeId.isEmpty())
        return QString();
    if (m_session->noteTree().isGroup(nodeId))
        return nodeId;
    return m_session->noteTree().parentOf(nodeId);
}

NoteEditDialog *ReaderWorkspace::ensureNoteDialog()
{
    if (m_noteDialog)
        return m_noteDialog;
    m_noteDialog = new NoteEditDialog(m_session, this);
    connect(m_noteDialog, &NoteEditDialog::imageRequested, this,
            &ReaderWorkspace::insertImageIntoNote);
    connect(m_noteDialog, &NoteEditDialog::captureRequested, this,
            &ReaderWorkspace::startEditorCapture);
    connect(m_noteDialog, &NoteEditDialog::saved, this, [this](const QString &) {
        refreshReadingData();
        if (m_rightTabs)
            m_rightTabs->setCurrentIndex(1);
    });
    connect(m_noteDialog, &NoteEditDialog::closed, this, [this] {
        if (!m_captureNoteId.isEmpty() && m_view->isCapturingRegion())
            m_view->cancelTransientInteraction();
        m_captureNoteId.clear();
        refreshReadingData();
    });
    return m_noteDialog;
}

void ReaderWorkspace::openNoteReview()
{
    openNoteReview(selectedReportRange());
}

NoteDocumentRange ReaderWorkspace::selectedReportRange() const
{
    if (!m_session)
        return {};
    const auto *node = m_session->noteTree().findNode(selectedNoteNodeId());
    if (!node)
        return {};
    if (node->type == NoteNodeType::Group)
        return {NoteDocumentRangeKind::Group, node->id};
    if (m_session->note(node->noteId))
        return {NoteDocumentRangeKind::Note, node->noteId};
    return {};
}

QString ReaderWorkspace::reportRangeName(const NoteDocumentRange &range) const
{
    if (range.kind == NoteDocumentRangeKind::Note) {
        if (const auto *note = m_session->note(range.id))
            return note->displayTitle();
    } else if (range.kind == NoteDocumentRangeKind::Group) {
        if (const auto *node = m_session->noteTree().findNode(range.id))
            return node->title;
    }
    return m_session->title();
}

void ReaderWorkspace::openNoteReview(const NoteDocumentRange &range)
{
    if (!m_session || !m_session->canEditReadingData())
        return;
    const QString name = reportRangeName(range);
    if (m_reviewWindow) {
        if (!m_reviewWindow->setRange(range, name)) {
            m_reviewWindow->raise();
            m_reviewWindow->activateWindow();
        }
        return;
    }
    m_reviewWindow = new NoteReviewWindow(m_session, range, name, this);
    connect(m_reviewWindow, &NoteReviewWindow::statusMessage, this, &ReaderWorkspace::statusMessage);
    m_reviewWindow->show();
}

void ReaderWorkspace::chooseReportZip()
{
    const NoteDocumentRange selected = selectedReportRange();
    QStringList choices{tr("整书")};
    if (selected.kind == NoteDocumentRangeKind::Group)
        choices.append(tr("当前分组 · %1").arg(reportRangeName(selected)));
    else if (selected.kind == NoteDocumentRangeKind::Note)
        choices.append(tr("当前笔记 · %1").arg(reportRangeName(selected)));
    bool accepted = false;
    const QString choice = QInputDialog::getItem(this, tr("导出阅读报告"), tr("报告范围"), choices,
                                                choices.size() - 1, false, &accepted);
    if (!accepted)
        return;
    const NoteDocumentRange range = choice == choices.first() ? NoteDocumentRange() : selected;
    const QString target = NoteReviewWindow::chooseReportZip(this, m_session, range, reportRangeName(range));
    if (!target.isEmpty())
        showStatus(tr("已导出阅读报告：%1").arg(target));
}

void ReaderWorkspace::openNoteEditor(const QString &noteId)
{
    if (!m_session || noteId.isEmpty())
        return;
    NoteEditDialog *dialog = ensureNoteDialog();
    if (dialog)
        dialog->openExistingNote(noteId);
}

void ReaderWorkspace::openNoteForAnnotation(const QString &annotationId)
{
    if (!m_session || annotationId.isEmpty())
        return;
    if (const Note *note = m_session->noteForAnnotation(annotationId)) {
        openNoteEditor(note->id);
        return;
    }
    if (m_noteDialog && m_noteDialog->isVisible() && m_noteDialog->hasUnsavedChanges()) {
        showStatus(tr("请先保存或取消当前笔记编辑，再切换笔记。"));
        return;
    }
    ensureNoteDialog();
    m_noteDialog->openNewNote(selectedParentGroupId(), annotationId);
}

void ReaderWorkspace::createIndependentNote(const QString &parentGroupId)
{
    if (!m_session)
        return;
    if (m_noteDialog && m_noteDialog->isVisible() && m_noteDialog->hasUnsavedChanges()) {
        showStatus(tr("请先保存或取消当前笔记编辑，再新建笔记。"));
        return;
    }
    ensureNoteDialog();
    m_noteDialog->openNewNote(parentGroupId);
}

void ReaderWorkspace::onNotePointRequested(int pageIndex, const QPointF &pagePoint,
                                           const AnnotationStyle &style)
{
    if (!m_session || pageIndex < 0)
        return;
    if (m_noteDialog && m_noteDialog->isVisible() && m_noteDialog->hasUnsavedChanges()) {
        showStatus(tr("请先保存或取消当前笔记编辑，再创建便签。"));
        return;
    }
    ensureNoteDialog();
    m_noteDialog->openNewNoteAtPoint(selectedParentGroupId(), pageIndex, pagePoint, style);
}

bool ReaderWorkspace::prepareToClose()
{
    flushPendingStyle();
    if (m_presetTimer->isActive())
        saveToolPresets();
    if (!m_noteDialog || !m_noteDialog->hasUnsavedChanges())
        return true;
    QString error;
    QWidget *promptParent = m_noteDialog->isVisible() ? static_cast<QWidget *>(m_noteDialog) : window();
    if (!m_noteDialog->prepareToClose(&error, promptParent)) {
        if (!error.isEmpty())
            showStatus(error);
        return false;
    }
    return true;
}

void ReaderWorkspace::createGroupUnder(const QString &parentGroupId)
{
    if (!m_session)
        return;
    bool ok = false;
    const QString title = QInputDialog::getText(this, tr("新建分组"), tr("分组名称"),
                                                QLineEdit::Normal, tr("新建分组"), &ok);
    if (!ok || title.trimmed().isEmpty())
        return;
    QString groupId;
    QString error;
    if (!m_session->createGroup(parentGroupId, title.trimmed(), &groupId, &error)) {
        showStatus(error);
        return;
    }
    refreshNoteTree();
    QTreeWidgetItemIterator it(m_noteTreeWidget);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole).toString() == groupId) {
            m_noteTreeWidget->setCurrentItem(*it);
            break;
        }
        ++it;
    }
    updateNotePreview();
}

void ReaderWorkspace::renameSelectedNoteNode()
{
    if (!m_session)
        return;
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    if (!node)
        return;
    if (node->type == NoteNodeType::Group) {
        bool ok = false;
        const QString title = QInputDialog::getText(this, tr("重命名分组"), tr("名称"),
                                                    QLineEdit::Normal, node->title, &ok);
        if (!ok || title.trimmed().isEmpty())
            return;
        QString error;
        if (!m_session->renameGroup(nodeId, title.trimmed(), &error))
            showStatus(error);
    } else if (const Note *note = m_session->note(node->noteId); note) {
        bool ok = false;
        const QString title = QInputDialog::getText(this, tr("重命名笔记"), tr("标题"),
                                                    QLineEdit::Normal, note->title, &ok);
        if (!ok || title.trimmed().isEmpty())
            return;
        Note updated = *note;
        updated.title = title.trimmed();
        QString error;
        if (!m_session->updateNote(updated, &error))
            showStatus(error);
    }
    refreshReadingData();
}

void ReaderWorkspace::moveSelectedNoteNode()
{
    if (!m_session)
        return;
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    if (!node)
        return;
    QStringList labels;
    QStringList ids;
    labels << tr("书库根目录");
    ids << QString();
    std::function<void(const QString &, const QString &)> collect =
        [&](const QString &parentId, const QString &prefix) {
            const QStringList children = m_session->noteTree().childIds(parentId);
            for (const QString &childId : children) {
                const NoteTreeNode *child = m_session->noteTree().findNode(childId);
                if (!child || child->type != NoteNodeType::Group || child->id == nodeId
                    || m_session->noteTree().isDescendant(child->id, nodeId))
                    continue;
                QString label = prefix + (child->title.isEmpty() ? tr("未命名分组") : child->title)
                    + QStringLiteral(" · ") + child->id.left(6);
                labels << label;
                ids << child->id;
                collect(child->id, prefix + (child->title.isEmpty() ? tr("未命名分组") : child->title)
                                      + QStringLiteral(" / "));
            }
        };
    collect(QString(), QString());
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, tr("移动笔记节点"), tr("目标分组"),
                                                 labels, 0, false, &ok);
    if (!ok)
        return;
    const int index = labels.indexOf(choice);
    if (index < 0)
        return;
    QString error;
    if (!m_session->moveTreeNode(nodeId, ids.at(index), &error))
        showStatus(error);
    refreshReadingData();
}

void ReaderWorkspace::deleteSelectedNoteNode()
{
    if (!m_session)
        return;
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    if (!node)
        return;
    QString error;
    if (node->type == NoteNodeType::Group) {
        if (QMessageBox::question(this, tr("删除分组"),
                                  tr("删除分组“%1”？直接子节点会上移到上一级。")
                                      .arg(node->title),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes)
            return;
        if (!m_session->deleteGroup(nodeId, true, &error))
            showStatus(error);
    } else if (const Note *note = m_session->note(node->noteId); note) {
        const Annotation *annotation = note->annotationId.isEmpty()
                                           ? nullptr
                                           : m_session->view()->annotations()->find(note->annotationId);
        const bool removePoint = annotation && annotation->type == AnnotationType::NotePoint;
        const QString message = removePoint
            ? tr("删除笔记“%1”会同时删除对应的笔记点。").arg(note->displayTitle())
            : tr("删除笔记“%1”？关联的标注会保留。").arg(note->displayTitle());
        if (QMessageBox::question(this, tr("删除笔记"), message,
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes)
            return;
        if (m_session->deleteNote(note->id, removePoint, &error)) {
            if (removePoint)
                m_view->selectAnnotation(QString());
        } else {
            showStatus(error);
        }
    }
    refreshReadingData();
}

void ReaderWorkspace::exportSelectedMarkdown()
{
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session ? m_session->noteTree().findNode(nodeId) : nullptr;
    if (!node || node->type != NoteNodeType::Note) {
        showStatus(tr("请先选择一条笔记。"));
        return;
    }
    const Note *note = m_session->note(node->noteId);
    if (!note)
        return;
    const QString noteId = note->id;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("导出 Markdown"), note->displayTitle() + QStringLiteral(".md"),
        tr("Markdown (*.md)"));
    if (path.isEmpty())
        return;
    QString error;
    exportNoteMarkdown(noteId, path, &error);
    if (!error.isEmpty())
        showStatus(error);
    else
        showStatus(tr("已导出笔记：%1").arg(path));
}

void ReaderWorkspace::chooseBookMarkdown()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("导出全部笔记"));
    if (dir.isEmpty())
        return;
    QString error;
    exportBookMarkdown(dir, &error);
    showStatus(error.isEmpty() ? tr("已导出全部笔记") : error);
}

void ReaderWorkspace::chooseBookJson()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("导出笔记数据"), QStringLiteral("notes.json"),
        tr("JSON (*.json)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty())
        return;
    QString error;
    exportBookJson(path, &error);
    showStatus(error.isEmpty() ? tr("已导出笔记数据") : error);
}

void ReaderWorkspace::linkSelectedNote()
{
    if (!m_session)
        return;
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    const Note *note = (node && node->type == NoteNodeType::Note)
        ? m_session->note(node->noteId) : nullptr;
    if (!note) {
        showStatus(tr("请先选择一条笔记。"));
        return;
    }
    QStringList labels;
    QStringList ids;
    for (const Annotation &annotation : m_session->view()->annotations()->annotations()) {
        if (m_session->hasLinkedNote(annotation.id))
            continue;
        const QString excerpt = annotation.text.simplified().left(28);
        labels << tr("%1. %2 · 第 %3 页%4")
                      .arg(ids.size() + 1)
                      .arg(annotationTypeDisplayName(annotation.type))
                      .arg(annotation.pageIndex + 1)
                      .arg(excerpt.isEmpty() ? QString() : QStringLiteral(" · %1").arg(excerpt));
        ids << annotation.id;
    }
    if (ids.isEmpty()) {
        showStatus(tr("没有可关联的未关联标注。"));
        return;
    }
    const QString noteId = note->id;
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, tr("关联到已有标注"), tr("标注"),
                                                 labels, 0, false, &ok);
    if (!ok)
        return;
    const int index = labels.indexOf(choice);
    if (index < 0 || index >= ids.size())
        return;
    QString error;
    if (!m_session->linkNoteToAnnotation(noteId, ids.at(index), &error))
        showStatus(error);
    refreshReadingData();
}

void ReaderWorkspace::unlinkSelectedNote()
{
    if (!m_session)
        return;
    const QString nodeId = selectedNoteNodeId();
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    const Note *note = (node && node->type == NoteNodeType::Note)
        ? m_session->note(node->noteId) : nullptr;
    if (!note || note->annotationId.isEmpty())
        return;
    const Annotation *linked = m_session->view()->annotations()->find(note->annotationId);
    QString error;
    if (linked && linked->type == AnnotationType::NotePoint) {
        if (QMessageBox::question(this, tr("解除关联"),
                tr("该笔记通过页面上的便签图钉关联。解除关联会删除这个图钉标注（笔记正文保留），是否继续？"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        if (!m_session->deleteAnnotationKeepingNote(linked->id, &error)) {
            showStatus(error);
        } else {
            m_view->selectAnnotation(QString());
        }
    } else if (!m_session->unlinkNote(note->id, &error)) {
        showStatus(error);
    }
    refreshReadingData();
}

void ReaderWorkspace::locateSelectedNote()
{
    const QString nodeId = selectedNoteNodeId();
    if (!m_session || nodeId.isEmpty())
        return;
    const NoteTreeNode *node = m_session->noteTree().findNode(nodeId);
    if (!node || node->type != NoteNodeType::Note)
        return;
    const Note *note = m_session->note(node->noteId);
    if (!note || note->annotationId.isEmpty())
        return;
    m_view->revealAnnotation(note->annotationId);
}

QSet<QString> ReaderWorkspace::draftAssets() const
{
    return m_noteDialog ? m_noteDialog->draftAssets() : QSet<QString>();
}

bool ReaderWorkspace::canRunNoteCommand(NoteCommand command) const
{
    if (!m_session->canEditReadingData())
        return false;
    const auto *node = m_session->noteTree().findNode(selectedNoteNodeId());
    const auto *note = node && node->type == NoteNodeType::Note ? m_session->note(node->noteId) : nullptr;
    using N = NoteCommand;
    switch (command) {
    case N::NewNote: case N::NewGroup: case N::Review: case N::ReviewBook: case N::ReportZip:
    case N::Browse: case N::Find: case N::Preview: case N::BookMarkdown: case N::Json:
        return true;
    case N::ReviewGroup:
        return node && node->type == NoteNodeType::Group;
    case N::Rename: case N::Move: case N::Delete:
        return node != nullptr;
    case N::Up: case N::Down: {
        if (!node)
            return false;
        const auto siblings = m_session->noteTree().childIds(node->parentId);
        const qsizetype index = siblings.indexOf(node->id);
        return index >= 0 && (command == N::Up ? index > 0 : index + 1 < siblings.size());
    }
    case N::Edit: case N::Markdown: case N::ReviewNote:
        return note != nullptr;
    case N::Link:
        if (!note || !note->annotationId.isEmpty())
            return false;
        for (const auto &annotation : m_view->annotations()->annotations()) {
            if (!m_session->hasLinkedNote(annotation.id))
                return true;
        }
        return false;
    case N::Unlink:
        return note && !note->annotationId.isEmpty();
    case N::Locate:
        return note && m_view->annotations()->find(note->annotationId);
    }
    return false;
}

void ReaderWorkspace::runNoteCommand(NoteCommand command)
{
    if (!canRunNoteCommand(command))
        return;
    using N = NoteCommand;
    const QString nodeId = selectedNoteNodeId();
    switch (command) {
    case N::NewNote: createIndependentNote(selectedParentGroupId()); break;
    case N::NewGroup:
        setSidebarVisible(false, true);
        m_rightTabs->setCurrentIndex(1);
        createGroupUnder(selectedParentGroupId());
        break;
    case N::Edit: openNoteEditor(m_session->noteTree().findNode(nodeId)->noteId); break;
    case N::Rename: renameSelectedNoteNode(); break;
    case N::Move: moveSelectedNoteNode(); break;
    case N::Delete: deleteSelectedNoteNode(); break;
    case N::Up: case N::Down: {
        QString error;
        const bool moved = command == N::Up ? m_session->moveTreeNodeUp(nodeId, &error)
                                            : m_session->moveTreeNodeDown(nodeId, &error);
        if (!moved)
            showStatus(error);
        refreshNoteTree();
        break;
    }
    case N::Link: linkSelectedNote(); break;
    case N::Unlink: unlinkSelectedNote(); break;
    case N::Locate: locateSelectedNote(); break;
    case N::Browse: case N::Find: case N::Preview:
        setSidebarVisible(false, true);
        m_rightTabs->setCurrentIndex(1);
        refreshAuxiliaryPanels(true);
        if (command == N::Find)
            m_noteFilterEdit->setFocus();
        else if (command == N::Preview)
            m_notePreview->setFocus();
        else
            m_noteTreeWidget->setFocus();
        break;
    case N::ReviewBook: openNoteReview(NoteDocumentRange()); break;
    case N::Review: case N::ReviewGroup: case N::ReviewNote: openNoteReview(); break;
    case N::ReportZip: chooseReportZip(); break;
    case N::Markdown: exportSelectedMarkdown(); break;
    case N::BookMarkdown: chooseBookMarkdown(); break;
    case N::Json: chooseBookJson(); break;
    }
}

void ReaderWorkspace::showNoteContextMenu(const QPoint &pos)
{
    m_noteTreeWidget->setCurrentItem(m_noteTreeWidget->itemAt(pos));
    QMenu menu(this);
    const auto add = [this, &menu](const QString &text, NoteCommand command) {
        QAction *action = menu.addAction(text, this, [this, command] { runNoteCommand(command); });
        action->setEnabled(canRunNoteCommand(command));
    };
    using N = NoteCommand;
    add(tr("打开阅读报告"), N::Review);
    menu.addSeparator();
    add(tr("新建笔记"), N::NewNote);
    add(tr("新建分组"), N::NewGroup);
    menu.addSeparator();
    add(tr("编辑"), N::Edit);
    add(tr("重命名"), N::Rename);
    add(tr("移动到…"), N::Move);
    add(tr("上移"), N::Up);
    add(tr("下移"), N::Down);
    add(tr("删除"), N::Delete);
    menu.addSeparator();
    add(tr("关联到已有标注"), N::Link);
    add(tr("解除关联"), N::Unlink);
    add(tr("定位原文"), N::Locate);
    menu.exec(m_noteTreeWidget->viewport()->mapToGlobal(pos));
}

bool ReaderWorkspace::isEditingNote() const
{
    return m_noteDialog && m_noteDialog->isVisible() && m_noteDialog->hasUnsavedChanges();
}

void ReaderWorkspace::beginNoteEdit()
{
    if (const Annotation *annotation = currentAnnotation()) {
        openNoteForAnnotation(annotation->id);
        return;
    }
    const QString nodeId = selectedNoteNodeId();
    if (!nodeId.isEmpty()) {
        if (const NoteTreeNode *node = m_session->noteTree().findNode(nodeId)) {
            if (node->type == NoteNodeType::Note) {
                openNoteEditor(node->noteId);
                return;
            }
            createIndependentNote(node->id);
            return;
        }
    }
    createIndependentNote(selectedParentGroupId());
}

void ReaderWorkspace::commitNoteEdit()
{
    QString error;
    if (!commitPendingNote(&error)) {
        if (!error.isEmpty())
            showStatus(error);
        return;
    }
    if (m_noteDialog && m_noteDialog->isVisible())
        m_noteDialog->accept();
    refreshReadingData();
}

bool ReaderWorkspace::commitPendingNote(QString *errorMessage)
{
    if (!m_noteDialog || !m_noteDialog->hasUnsavedChanges())
        return true;
    return m_noteDialog->commitIfDirty(errorMessage);
}

void ReaderWorkspace::cancelNoteEdit()
{
    if (m_noteDialog)
        m_noteDialog->reject();
    refreshReadingData();
}

void ReaderWorkspace::refreshReadingData()
{
    m_annotationsPending = m_notesPending = true;
    updateDetailPanel();
    refreshAuxiliaryPanels();
}

void ReaderWorkspace::onToolChanged(PdfView::Tool tool)
{
    flushPendingStyle();
    updateFloatingToolBars();
    if (tool != PdfView::Tool::Select && !m_view->selectedAnnotationId().isEmpty())
        m_view->selectAnnotation(QString());
    reloadToolPreset();
    emit commandStateChanged();
}

void ReaderWorkspace::buildQuickColorsWidget()
{
    m_quickColorsWidget = new QWidget(this);
    m_quickColorsWidget->setObjectName(QStringLiteral("ribbonQuickColors"));
    auto *grid = new QGridLayout(m_quickColorsWidget);
    grid->setContentsMargins(3, 0, 3, 0);
    grid->setSpacing(1);
    for (int slot = 0; slot < 7; ++slot) {
        auto *button = new QToolButton(m_quickColorsWidget);
        button->setObjectName(QStringLiteral("quickColorButton%1").arg(slot + 1));
        button->setIconSize(QSize(33, 21));
        button->setAutoRaise(true);
        button->setCheckable(true);
        grid->addWidget(button, slot / 4, slot % 4);
        m_quickColorButtons.append(button);
        connect(button, &QToolButton::clicked, this, [this, slot] {
            if (!hasQuickColors())
                return;
            flushPendingStyle();
            auto *presets = m_session->toolPresets();
            const QString id = presetIdFor(m_view->tool());
            AnnotationStyle style = presets->style(id);
            const QColor color(presets->quickColors(id).value(slot));
            if (id == QLatin1String("text_box") || id == QLatin1String("link"))
                style.textColor = color;
            else
                style.strokeColor = color;
            presets->setStyle(id, style);
            schedulePresetSave();
            reloadToolPreset();
        });
    }
    auto *edit = new QToolButton(m_quickColorsWidget);
    edit->setText(tr("编辑"));
    edit->setToolTip(tr("按槽位编辑快捷颜色"));
    grid->addWidget(edit, 1, 3);
    connect(edit, &QToolButton::clicked, this, &ReaderWorkspace::editQuickColors);
    m_currentColorButton = new QToolButton(m_quickColorsWidget);
    m_currentColorButton->setIconSize(QSize(33, 21));
    m_currentColorButton->setToolTip(tr("选择当前工具颜色"));
    grid->addWidget(m_currentColorButton, 2, 0);
    connect(m_currentColorButton, &QToolButton::clicked, this, &ReaderWorkspace::chooseStrokeColor);
    m_quickColorsWidget->hide();
}

void ReaderWorkspace::syncQuickColors()
{
    const PdfView::Tool tool = m_view->tool();
    const QString id = presetIdFor(tool);
    const auto *presets = m_session->toolPresets();
    const bool enabled = hasQuickColors();
    const auto colors = enabled ? presets->quickColors(id) : QStringList();
    const auto style = enabled ? presets->style(id) : AnnotationStyle{};
    const QColor current = !enabled ? QColor()
        : (tool == PdfView::Tool::TextBox || tool == PdfView::Tool::Link) ? style.textColor : style.strokeColor;
    m_quickColorsWidget->setEnabled(enabled);
    for (int slot = 0; slot < m_quickColorButtons.size(); ++slot) {
        const QColor color(colors.value(slot));
        auto *button = m_quickColorButtons.at(slot);
        button->setIcon(color.isValid() ? QIcon(quickColorPreview(tool, color)) : QIcon());
        button->setChecked(color.isValid() && color == current);
        button->setToolTip(color.isValid()
            ? tr("槽 %1 · %2").arg(slot + 1).arg(color.name(QColor::HexArgb))
            : tr("槽 %1").arg(slot + 1));
    }
    m_currentColorButton->setIcon(current.isValid()
        ? QIcon(quickColorPreview(tool, current)) : QIcon());
}

void ReaderWorkspace::editQuickColors()
{
    if (!hasQuickColors())
        return;
    auto *presets = m_session->toolPresets();
    const PdfView::Tool tool = m_view->tool();
    const QString id = presetIdFor(tool);

    QStringList colors = presets->quickColors(id);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("编辑快捷颜色"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *grid = new QGridLayout;
    for (int slot = 0; slot < colors.size(); ++slot) {
        auto *button = new QToolButton(&dialog);
        button->setIcon(QIcon(quickColorPreview(tool, QColor(colors.at(slot)))));
        button->setIconSize(QSize(48, 30));
        button->setText(tr("槽 %1").arg(slot + 1));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        connect(button, &QToolButton::clicked, &dialog, [this, &dialog, &colors, tool, slot, button] {
            const QColor picked = QColorDialog::getColor(
                QColor(colors.at(slot)), &dialog, tr("快捷颜色"), QColorDialog::ShowAlphaChannel);
            if (picked.isValid()) {
                colors[slot] = picked.name(QColor::HexArgb);
                button->setIcon(QIcon(quickColorPreview(tool, picked)));
            }
        });
        grid->addWidget(button, slot / 4, slot % 4);
    }
    layout->addLayout(grid);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        for (int slot = 0; slot < colors.size(); ++slot)
            presets->setQuickColor(id, slot, QColor(colors.at(slot)));
        schedulePresetSave();
        syncQuickColors();
    }
}

QString ReaderWorkspace::presetIdFor(PdfView::Tool tool) const
{
    switch (tool) {
    case PdfView::Tool::Select:
        return QStringLiteral("select");
    case PdfView::Tool::TextSelect:
        return QStringLiteral("text");
    case PdfView::Tool::Highlight:
        return QStringLiteral("text_highlight");
    case PdfView::Tool::RegionHighlight:
        return QStringLiteral("region_highlight");
    case PdfView::Tool::Underline:
        return QStringLiteral("underline");
    case PdfView::Tool::StrikeOut:
        return QStringLiteral("strikeout");
    case PdfView::Tool::Squiggly:
        return QStringLiteral("squiggly");
    case PdfView::Tool::Line:
        return QStringLiteral("line");
    case PdfView::Tool::ArrowSingle:
        return QStringLiteral("arrow_single");
    case PdfView::Tool::ArrowDouble:
        return QStringLiteral("arrow_double");
    case PdfView::Tool::Polyline:
        return QStringLiteral("polyline");
    case PdfView::Tool::Polygon:
        return QStringLiteral("polygon");
    case PdfView::Tool::Rectangle:
        return QStringLiteral("rectangle");
    case PdfView::Tool::Ellipse:
        return QStringLiteral("ellipse");
    case PdfView::Tool::Pencil:
        return QStringLiteral("pencil");
    case PdfView::Tool::Highlighter:
        return QStringLiteral("highlighter");
    case PdfView::Tool::Eraser:
        return QStringLiteral("eraser");
    case PdfView::Tool::Note:
        return QStringLiteral("note_point");
    case PdfView::Tool::TextBox:
        return QStringLiteral("text_box");
    case PdfView::Tool::Image:
        return QStringLiteral("image");
    case PdfView::Tool::Link:
        return QStringLiteral("link");
    case PdfView::Tool::Hand:
    case PdfView::Tool::RegionSelect:
        return QString();
    }
    return QString();
}

bool ReaderWorkspace::hasQuickColors() const
{
    return m_session->toolPresets() && ToolPresets::hasColor(presetIdFor(m_view->tool()));
}

bool ReaderWorkspace::hasToolStyle() const
{
    return m_session->toolPresets() && ToolPresets::hasStyle(presetIdFor(m_view->tool()));
}

void ReaderWorkspace::applyToolPreset(PdfView::Tool tool)
{
    const QString id = presetIdFor(tool);
    const auto *presets = m_session->toolPresets();
    if (presets && ToolPresets::hasStyle(id))
        m_view->setDefaultStyle(presets->style(id));
}

AnnotationStyle ReaderWorkspace::styleFromControls() const
{
    AnnotationStyle style = m_view->defaultStyle();
    const auto &base = m_displayedToolStyle;
    if (!m_colorWidget->isHidden()) {
        const QColor color = m_colorButton->property("panoColor").value<QColor>();
        if (m_view->tool() == PdfView::Tool::TextBox || m_view->tool() == PdfView::Tool::Link)
            style.textColor = color;
        else
            style.strokeColor = color;
    }
    if (!m_fillWidget->isHidden()) {
        style.fillColor = m_fillCheck->isChecked()
            ? m_fillButton->property("panoColor").value<QColor>() : QColor();
        const bool text = m_view->tool() == PdfView::Tool::TextBox || m_view->tool() == PdfView::Tool::Link;
        style.strokeEnabled = m_strokeCheck->isChecked() || (!text && !style.hasFill());
    }
    if (!m_widthWidget->isHidden() && m_widthSpin->value() != base.strokeWidthPt)
        style.strokeWidthPt = m_widthSpin->value();
    if (!m_opacityWidget->isHidden() && m_opacitySlider->value() / 100.0 != base.opacity)
        style.opacity = m_opacitySlider->value() / 100.0;
    if (!m_lineStyleWidget->isHidden())
        style.lineStyle = static_cast<LineStyle>(m_lineStyleCombo->currentData().toInt());
    if (!m_blendWidget->isHidden()) {
        style.blend = m_blendCombo->currentData().toString() == QStringLiteral("multiply")
            ? BlendMode::Multiply : BlendMode::Normal;
    }
    return style;
}

void ReaderWorkspace::setControlsFromStyle(const AnnotationStyle &style)
{
    m_syncingControls = true;
    if (m_colorButton) {
        const bool text = m_view->tool() == PdfView::Tool::TextBox || m_view->tool() == PdfView::Tool::Link;
        updateColorButton(m_colorButton, safeColor(text ? style.textColor : style.strokeColor,
                                                  QColor(0x47, 0x7E, 0xB8)));
    }
    if (m_fillCheck)
        m_fillCheck->setChecked(style.hasFill());
    if (m_fillButton)
        updateColorButton(m_fillButton,
                          safeColor(style.fillColor, QColor(0xFF, 0xE0, 0x66)));
    if (m_widthSpin)
        m_widthSpin->setValue(qBound(0.25, style.strokeWidthPt, 200.0));
    if (m_opacitySlider) {
        m_opacitySlider->setValue(qBound(5, qRound(style.opacity * 100.0), 100));
        if (m_opacityValue)
            m_opacityValue->setText(QStringLiteral("%1%").arg(m_opacitySlider->value()));
    }
    if (m_strokeCheck)
        m_strokeCheck->setChecked(style.strokeEnabled);
    if (m_lineStyleCombo) {
        const int index = m_lineStyleCombo->findData(static_cast<int>(style.lineStyle));
        if (index >= 0)
            m_lineStyleCombo->setCurrentIndex(index);
    }
    if (m_blendCombo)
        m_blendCombo->setCurrentIndex(style.blend == BlendMode::Multiply ? 1 : 0);
    m_displayedToolStyle.strokeWidthPt = m_widthSpin->value();
    m_displayedToolStyle.opacity = m_opacitySlider->value() / 100.0;
    m_syncingControls = false;
}

void ReaderWorkspace::updateColorButton(QPushButton *button, const QColor &color)
{
    if (!button)
        return;
    button->setProperty("panoColor", color);
    button->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1px solid palette(mid); "
        "border-radius: 3px; }")
                              .arg(color.name(QColor::HexArgb)));
}

void ReaderWorkspace::chooseStrokeColor()
{
    if (!hasQuickColors())
        return;
    const auto tool = m_view->tool();
    const auto style = m_view->defaultStyle();
    const QColor current = tool == PdfView::Tool::TextBox || tool == PdfView::Tool::Link
        ? style.textColor : style.strokeColor;
    const QColor picked = QColorDialog::getColor(current, this, tr("选择颜色"),
                                                 QColorDialog::ShowAlphaChannel);
    if (!picked.isValid() || m_view->tool() != tool)
        return;
    updateColorButton(m_colorButton, picked);
    scheduleStyleApply();
    flushPendingStyle();
}

void ReaderWorkspace::chooseFillColor()
{
    if (!hasQuickColors() || m_fillWidget->isHidden())
        return;
    const auto tool = m_view->tool();
    const QColor current = m_view->defaultStyle().fillColor;
    const QColor picked = QColorDialog::getColor(current.isValid() ? current : QColor(0xFF, 0xE0, 0x66),
                                                 this, tr("选择填充颜色"),
                                                 QColorDialog::ShowAlphaChannel);
    if (!picked.isValid() || m_view->tool() != tool)
        return;
    if (m_fillCheck)
        m_fillCheck->setChecked(true);
    updateColorButton(m_fillButton, picked);
    scheduleStyleApply();
    flushPendingStyle();
}

void ReaderWorkspace::scheduleStyleApply()
{
    if (m_syncingControls || !hasToolStyle() || m_view->tool() == PdfView::Tool::Eraser)
        return;
    m_styleTargetTool = presetIdFor(m_view->tool());
    m_styleSnapshot = styleFromControls();
    m_styleTimer->start();
}

void ReaderWorkspace::schedulePresetSave()
{
    m_presetTimer->start();
}

void ReaderWorkspace::saveToolPresets()
{
    m_presetTimer->stop();
    QString error;
    if (!m_session->saveToolPresets(&error))
        showStatus(error);
}

void ReaderWorkspace::leaveWorkspace()
{
    flushPendingStyle();
    if (m_presetTimer->isActive())
        saveToolPresets();
    if (m_panelSaveTimer->isActive()) {
        m_panelSaveTimer->stop();
        persistPanelState();
    }
    m_captureNoteId.clear();
    m_view->cancelTransientInteraction();
    m_view->clearTemporarySelections();
}

void ReaderWorkspace::flushPendingStyle()
{
    m_styleTimer->stop();
    const QString target = std::exchange(m_styleTargetTool, QString());
    auto *presets = m_session->toolPresets();
    if (!presets || !ToolPresets::hasStyle(target) || target == QLatin1String("eraser"))
        return;
    presets->setStyle(target, m_styleSnapshot);
    if (presetIdFor(m_view->tool()) == target) {
        m_view->setDefaultStyle(m_styleSnapshot);
        syncToolControls();
    }
    schedulePresetSave();
}

void ReaderWorkspace::syncToolControls()
{
    const auto tool = m_view->tool();
    const bool line = tool == PdfView::Tool::Line || tool == PdfView::Tool::ArrowSingle
        || tool == PdfView::Tool::ArrowDouble || tool == PdfView::Tool::Polyline;
    const bool shape = tool == PdfView::Tool::Rectangle || tool == PdfView::Tool::Ellipse
        || tool == PdfView::Tool::Polygon || tool == PdfView::Tool::TextBox || tool == PdfView::Tool::Link;
    const bool colored = hasQuickColors();
    const bool eraser = tool == PdfView::Tool::Eraser && hasToolStyle();
    setControlsFromStyle(m_view->defaultStyle());
    const QSignalBlocker eraserBlocker(m_eraserRadiusSpin);
    m_eraserRadiusSpin->setValue(m_view->eraserRadius());
    m_colorWidget->setVisible(colored);
    m_fillWidget->setVisible(shape);
    m_widthWidget->setVisible(colored && tool != PdfView::Tool::Highlight
                              && tool != PdfView::Tool::RegionHighlight && tool != PdfView::Tool::Note);
    m_opacityWidget->setVisible(colored || tool == PdfView::Tool::Image);
    m_lineStyleWidget->setVisible(line || shape);
    m_strokeCheck->setVisible(shape);
    m_toolTextStyle->setVisible(tool == PdfView::Tool::TextBox || tool == PdfView::Tool::Link);
    m_blendWidget->setVisible(line || (shape && tool != PdfView::Tool::TextBox && tool != PdfView::Tool::Link) || tool == PdfView::Tool::Highlight
        || tool == PdfView::Tool::Highlighter || tool == PdfView::Tool::Pencil);
    m_eraserWidget->setVisible(eraser);
    m_contextWidget->setEnabled(hasToolStyle());
    syncQuickColors();
}

void ReaderWorkspace::onPageChanged(int page)
{
    if (m_thumbnailList && page >= 0 && page < m_thumbnailList->count()) {
        const QSignalBlocker blocker(m_thumbnailList);
        m_thumbnailList->setCurrentRow(page);
        m_thumbnailList->scrollToItem(m_thumbnailList->item(page),
                                      QAbstractItemView::EnsureVisible);
    }
    requestNearbyThumbnails();
}

void ReaderWorkspace::onRotationChanged(int degrees)
{
    Q_UNUSED(degrees);
    m_thumbnailPending = true;
    requestNearbyThumbnails();
}

void ReaderWorkspace::showStatus(const QString &text)
{
    if (!text.isEmpty())
        emit statusMessage(text);
}

bool ReaderWorkspace::sidebarVisible(bool left) const
{
    const auto *dock = left ? m_leftDock : m_rightDock;
    return !dock->isHidden() && m_splitter->sizes().value(left ? 0 : 2) > 0;
}

void ReaderWorkspace::setSidebarVisible(bool left, bool visible)
{
    if (m_fullscreen || sidebarVisible(left) == visible)
        return;
    int page = 0;
    const QPointF anchor = m_view->viewportAnchor(&page);
    const int position = left ? 0 : 2;
    QList<int> sizes = m_splitter->sizes();
    (left ? m_leftDock : m_rightDock)->setVisible(visible);
    if (visible) {
        sizes[position] = left ? m_leftWidth : m_rightWidth;
        sizes[1] = qMax(1, sizes[1] - sizes[position]);
    } else {
        (left ? m_leftWidth : m_rightWidth) = sizes[position];
        sizes[1] += sizes[position];
        sizes[position] = 0;
    }
    m_splitter->setSizes(sizes);
    m_view->restoreViewportAnchor(page, anchor);
    if (left && !visible && m_leftTabs->currentWidget() == m_searchBar)
        resetSearch();
    if (visible)
        refreshAuxiliaryPanels(true);
    m_panelSaveTimer->start();
    emit commandStateChanged();
}

void ReaderWorkspace::showFormatPanel()
{
    setSidebarVisible(false, true);
    m_rightTabs->setCurrentIndex(2);
}

void ReaderWorkspace::persistPanelState()
{
    if (m_fullscreen || !m_session || !m_session->settings() || !m_splitter)
        return;
    const QList<int> sizes = m_splitter->sizes();
    if (sizes.size() == 3) {
        m_session->settings()->setReaderPanelState(
            sidebarVisible(true), sidebarVisible(false), m_leftWidth, m_rightWidth);
        m_session->settings()->save();
    }
}

void ReaderWorkspace::insertImageIntoNote()
{
    if (!m_session)
        return;
    if (!m_noteDialog || !m_noteDialog->isVisible() || m_noteDialog->currentNoteId().isEmpty())
        return;
    const QString path = QFileDialog::getOpenFileName(
        this, tr("插入图片"), QString(),
        tr("图片 (*.png *.jpg *.jpeg *.webp *.gif *.bmp);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const QFileInfo fileInfo(path);
    if (!fileInfo.isFile() || fileInfo.size() > 20 * 1024 * 1024) {
        showStatus(tr("图片必须小于 20 MiB"));
        return;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize declared = reader.size();
    if (!declared.isValid() || !MarkdownRenderer::isUsableImageSize(declared.width(), declared.height())) {
        showStatus(tr("图片尺寸或像素数超过限制（最长边 8000 像素，且不超过 4000 万像素）"));
        return;
    }
    const QImage image = reader.read();
    if (image.isNull()) {
        showStatus(tr("无法读取图片：%1").arg(reader.errorString()));
        return;
    }
    if (!MarkdownRenderer::isUsableImageSize(image.width(), image.height())) {
        showStatus(tr("图片尺寸或像素数超过限制（最长边 8000 像素，且不超过 4000 万像素）"));
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        showStatus(tr("图片必须小于 20 MiB"));
        return;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.size() > 20 * 1024 * 1024) {
        showStatus(tr("图片必须小于 20 MiB"));
        return;
    }
    const QString extension = QFileInfo(path).suffix().toLower();
    QString relative;
    QString error;
    if (!m_session->writeAsset(QStringLiteral("image"), extension, bytes, &relative, &error)) {
        showStatus(error);
        return;
    }
    if (m_noteDialog)
        m_noteDialog->insertAssetMarkdown(relative, QFileInfo(path).completeBaseName());
}

void ReaderWorkspace::startRegionCapture()
{
    m_captureNoteId.clear();
    if (m_view->hasRegionSelection()) {
        applyRegionAction(PdfView::RegionAction::Excerpt);
        return;
    }
    m_view->beginRegionCapture();
    showStatus(tr("在同一页拖拽选择截图区域，Esc 取消"));
}

void ReaderWorkspace::startEditorCapture()
{
    if (!m_noteDialog || m_noteDialog->currentNoteId().isEmpty())
        return;
    emit activationRequested();
    m_captureNoteId = m_noteDialog->currentNoteId();
    if (auto *mainWindow = window()) {
        mainWindow->raise();
        mainWindow->activateWindow();
    }
    m_view->beginRegionCapture();
    showStatus(tr("在同一页拖拽选择截图区域，Esc 取消"));
}

void ReaderWorkspace::finishCapture(int sourcePage, const QImage &image)
{
    const QString boundNote = std::exchange(m_captureNoteId, QString());
    if (boundNote.isEmpty())
        chooseRegionExcerptTarget(image, sourcePage);
    else
        insertRegionExcerpt(image, sourcePage, ExcerptTarget::Current, boundNote);
}

QWidget *ReaderWorkspace::buildSearchBar()
{
    auto *bar = new QWidget(this);
    auto *outer = new QVBoxLayout(bar);
    outer->setContentsMargins(8, 4, 8, 4);
    outer->setSpacing(4);

    auto *row = new QHBoxLayout;
    m_searchEdit = new QLineEdit(bar);
    m_searchEdit->setObjectName(QStringLiteral("readerSearchEdit"));
    m_searchEdit->setPlaceholderText(tr("在当前 PDF 中搜索文本…"));
    m_searchEdit->setClearButtonEnabled(true);
    row->addWidget(m_searchEdit, 1);
    outer->addLayout(row);

    auto *controls = new QHBoxLayout;
    m_searchCount = new QLabel(bar);
    controls->addWidget(m_searchCount, 1);
    auto *prev = new QToolButton(bar);
    prev->setText(QStringLiteral("↑"));
    prev->setToolTip(tr("上一个结果"));
    prev->setAutoRaise(true);
    controls->addWidget(prev);
    auto *next = new QToolButton(bar);
    next->setText(QStringLiteral("↓"));
    next->setToolTip(tr("下一个结果"));
    next->setAutoRaise(true);
    controls->addWidget(next);
    m_searchStop = new QToolButton(bar);
    m_searchStop->setObjectName(QStringLiteral("readerSearchStop"));
    m_searchStop->setText(tr("停止"));
    m_searchStop->setEnabled(false);
    controls->addWidget(m_searchStop);
    auto *close = new QToolButton(bar);
    close->setIcon(IconManager::instance()->icon(QStringLiteral("x")));
    close->setAutoRaise(true);
    close->setToolTip(tr("关闭搜索"));
    controls->addWidget(close);
    outer->addLayout(controls);

    m_searchResults = new QListWidget(bar);
    m_searchResults->setObjectName(QStringLiteral("readerSearchResults"));
    m_searchResults->setWordWrap(false);
    outer->addWidget(m_searchResults, 1);

    connect(m_searchEdit, &QLineEdit::textChanged, this, [this] {
        resetSearch();
        if (!m_searchEdit->text().trimmed().isEmpty()) {
            m_searchCount->setText(tr("等待搜索…"));
            m_searchStop->setEnabled(true);
            m_searchTimer->start();
        }
    });
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this] {
        const auto state = m_search->state();
        if (state == PdfSearchController::State::Idle || state == PdfSearchController::State::Stopped
            || state == PdfSearchController::State::Failed)
            runSearch();
        else
            nextSearchResult();
    });
    connect(m_searchStop, &QToolButton::clicked, this, [this] {
        if (m_searchTimer->isActive()) {
            m_searchTimer->stop();
            m_searchCount->setText(tr("已停止"));
            m_searchStop->setEnabled(false);
        } else {
            m_search->stop();
        }
    });
    connect(prev, &QToolButton::clicked, this, &ReaderWorkspace::previousSearchResult);
    connect(next, &QToolButton::clicked, this, &ReaderWorkspace::nextSearchResult);
    connect(close, &QToolButton::clicked, this, &ReaderWorkspace::toggleSearchBar);
    connect(m_searchResults, &QListWidget::itemActivated, this,
            &ReaderWorkspace::activateSearchResult);
    connect(m_searchResults, &QListWidget::itemClicked, this,
            &ReaderWorkspace::activateSearchResult);

    auto *nextResult = new QShortcut(QKeySequence(Qt::Key_F3), this);
    nextResult->setContext(Qt::WidgetWithChildrenShortcut);
    connect(nextResult, &QShortcut::activated, this, &ReaderWorkspace::nextSearchResult);
    auto *previousResult = new QShortcut(
        QKeySequence(Qt::SHIFT | Qt::Key_F3), this);
    previousResult->setContext(Qt::WidgetWithChildrenShortcut);
    connect(previousResult, &QShortcut::activated, this,
            &ReaderWorkspace::previousSearchResult);
    return bar;
}

QWidget *ReaderWorkspace::buildBookmarkTab()
{
    auto *page = new QWidget(m_leftTabs);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    m_bookmarkList = new QListWidget(page);
    m_bookmarkList->setObjectName(QStringLiteral("readerBookmarkList"));
    m_bookmarkList->setWordWrap(true);
    layout->addWidget(m_bookmarkList, 1);

    auto *buttons = new QHBoxLayout;
    m_bookmarkAddButton = new QPushButton(tr("添加"), page);
    m_bookmarkDeleteButton = new QPushButton(tr("删除"), page);
    auto *sortButton = new QPushButton(tr("按页排序"), page);
    buttons->addWidget(m_bookmarkAddButton);
    buttons->addWidget(m_bookmarkDeleteButton);
    buttons->addWidget(sortButton);
    layout->addLayout(buttons);
    connect(m_bookmarkAddButton, &QPushButton::clicked, this,
            &ReaderWorkspace::addBookmarkHere);
    connect(m_bookmarkDeleteButton, &QPushButton::clicked, this,
            &ReaderWorkspace::deleteSelectedBookmark);
    connect(sortButton, &QPushButton::clicked, this, [this] {
        if (m_session && m_session->bookmarks()->sortByPage()) {
            m_session->saveBookmarks();
            refreshBookmarks();
        }
    });
    connect(m_bookmarkList, &QListWidget::itemActivated, this,
            &ReaderWorkspace::activateBookmark);
    connect(m_bookmarkList, &QListWidget::itemClicked, this,
            &ReaderWorkspace::activateBookmark);
    m_bookmarkList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_bookmarkList, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                QListWidgetItem *item = m_bookmarkList->itemAt(pos);
                if (!item)
                    return;
                m_bookmarkList->setCurrentItem(item);
                const QString id = item->data(Qt::UserRole).toString();
                QMenu menu(this);
                menu.addAction(tr("跳转"), this, [this, id] {
                    if (const Bookmark *bookmark = m_session->bookmarks()->find(id))
                        m_view->navigateTo(bookmark->pageIndex, bookmark->position,
                                           PdfView::NavigationAlignment::Center,
                                           PdfView::NavigationReason::Bookmark);
                });
                menu.addAction(tr("重命名"), this, [this] {
                    renameSelectedBookmark();
                });
                menu.addSeparator();
                menu.addAction(tr("删除"), this, [this] {
                    deleteSelectedBookmark();
                });
                menu.exec(m_bookmarkList->viewport()->mapToGlobal(pos));
            });
    return page;
}

void ReaderWorkspace::toggleSearchBar()
{
    if (!m_searchBar || !m_leftTabs)
        return;
    const int searchIndex = m_leftTabs->indexOf(m_searchBar);
    if (searchIndex < 0)
        return;
    setSidebarVisible(true, true);

    if (m_leftTabs->currentIndex() == searchIndex) {
        resetSearch();
        m_leftTabs->setCurrentIndex(qBound(0, m_previousLeftTab, m_leftTabs->count() - 1));
        return;
    }
    m_previousLeftTab = m_leftTabs->currentIndex();
    m_leftTabs->setCurrentIndex(searchIndex);
    if (m_searchEdit) {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    }
}

void ReaderWorkspace::openSearchPanel()
{
    if (!m_searchBar || !m_leftTabs)
        return;
    if (m_fullscreen)
        emit fullscreenRequested();
    const int searchIndex = m_leftTabs->indexOf(m_searchBar);
    if (searchIndex < 0)
        return;
    setSidebarVisible(true, true);
    if (m_leftTabs->currentIndex() != searchIndex) {
        m_previousLeftTab = m_leftTabs->currentIndex();
        m_leftTabs->setCurrentIndex(searchIndex);
    }
    if (m_searchEdit) {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    }
}

void ReaderWorkspace::resetSearch()
{
    m_searchTimer->stop();
    m_search->clear();
    m_searchResults->clear();
    m_searchCount->clear();
    m_searchStop->setEnabled(false);
    m_searchPublished.clear();
    m_searchHighlightRects.clear();
    m_view->clearSearchHighlights();
}

void ReaderWorkspace::runSearch()
{
    m_searchTimer->stop();
    const QString query = m_searchEdit->text().trimmed();
    if (query.isEmpty() || m_leftTabs->currentWidget() != m_searchBar)
        return;
    resetSearch();
    m_search->setActive(isVisible());
    m_search->start(m_view->hasDocument() ? m_view->document()->pdf() : nullptr,
                    query, m_view->currentPage());
}

void ReaderWorkspace::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_search->setActive(true);
    refreshAuxiliaryPanels();
}

void ReaderWorkspace::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_search->setActive(false);
}

void ReaderWorkspace::refreshSearchResults(const QList<int> &pages)
{
    static const QRegularExpression controls(QStringLiteral("[\\x00-\\x1F\\x7F]"));
    constexpr int DisplayLimit = 4000;
    const auto identity = [](int page, qsizetype index) {
        return (quint64(page) << 32) | quint32(index);
    };
    const auto lowerBound = [this](quint64 key) {
        int first = 0;
        int last = m_searchResults->count();
        while (first < last) {
            const int middle = first + (last - first) / 2;
            if (m_searchResults->item(middle)->data(Qt::UserRole).toULongLong() < key)
                first = middle + 1;
            else
                last = middle;
        }
        return first;
    };
    const auto &matches = m_search->matches();
    const QString query = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    QSet<int> changed;
    for (int page : pages) {
        const auto entry = matches.constFind(page);
        if (entry == matches.cend())
            continue;
        const auto &links = entry.value();
        for (qsizetype index = m_searchPublished.value(page); index < links.size(); ++index) {
            const auto key = identity(page, index);
            const int row = lowerBound(key);
            if (row >= DisplayLimit)
                break;
            if (m_searchResults->count() == DisplayLimit) {
                int last = DisplayLimit - 1;
                if (m_searchResults->item(last) == m_searchResults->currentItem())
                    --last;
                if (row > last)
                    break;
                auto *old = m_searchResults->takeItem(last);
                changed.insert(old->data(Qt::UserRole + 1).toInt());
                delete old;
            }
            const auto &link = links.at(index);
            const auto cleanContext = [&](QString value) {
                value.replace(QChar::ObjectReplacementCharacter, QLatin1Char(' '));
                value.replace(QChar(0x23CE), QLatin1Char(' '));
                value.replace(controls, QStringLiteral(" "));
                return value.simplified();
            };
            const QString before = cleanContext(link.contextBefore());
            const QString after = cleanContext(link.contextAfter());
            // Prefer the text the PDF engine actually matched; the search box
            // may have been edited or cleared since this page was searched.
            QString shownQuery = cleanContext(link.toString()).simplified();
            if (shownQuery.isEmpty())
                shownQuery = query.simplified();
            if (shownQuery.size() > 46)
                shownQuery = shownQuery.left(45) + QStringLiteral("…");
            const int remaining = qMax(0, 90 - int(shownQuery.size()));
            const int beforeBudget = qMin(int(before.size()), qMin(30, remaining / 2));
            QString excerpt;
            if (!before.isEmpty() && beforeBudget > 0) {
                excerpt += beforeBudget < before.size()
                    ? QStringLiteral("…") + before.right(qMax(0, beforeBudget - 1))
                    : before;
            }
            excerpt += shownQuery;
            const int afterBudget = qMin(int(after.size()), remaining - (excerpt.size() - shownQuery.size()));
            if (!after.isEmpty() && afterBudget > 0) {
                excerpt += afterBudget < after.size()
                    ? after.left(qMax(0, afterBudget - 1)) + QStringLiteral("…")
                    : after;
            }
            auto *item = new QListWidgetItem(
                tr("第 %1 页  %2").arg(page + 1).arg(excerpt.left(90)));
            item->setData(Qt::UserRole, key);
            item->setData(Qt::UserRole + 1, page);
            item->setData(Qt::UserRole + 2, index);
            m_searchResults->insertItem(row, item);
            changed.insert(page);
        }
        m_searchPublished.insert(page, links.size());
    }
    for (int page : std::as_const(changed)) {
        QVector<QRectF> rectangles;
        for (int row = lowerBound(identity(page, 0)); row < m_searchResults->count(); ++row) {
            const auto *item = m_searchResults->item(row);
            if (item->data(Qt::UserRole + 1).toInt() != page)
                break;
            rectangles.append(matches.value(page).at(item->data(Qt::UserRole + 2).toLongLong()).rectangles());
        }
        if (rectangles.isEmpty())
            m_searchHighlightRects.remove(page);
        else
            m_searchHighlightRects.insert(page, std::move(rectangles));
    }
    using State = PdfSearchController::State;
    const State state = m_search->state();
    const auto count = m_search->matchCount();
    const auto shown = m_searchResults->count();
    const QString summary = shown < count ? tr("%1 / %2 处").arg(shown).arg(count) : tr("%1 处").arg(count);
    const QString progress = m_search->processedPages() > 0
        ? tr(" · %1/%2 页").arg(m_search->processedPages()).arg(m_search->totalPages()) : QString();
    m_searchStop->setEnabled(state == State::Searching);
    if (state == State::Searching)
        m_searchCount->setText(tr("搜索中 · %1%2").arg(summary, progress));
    else if (state == State::Stopped)
        m_searchCount->setText(tr("已停止 · %1%2").arg(summary, progress));
    else if (state == State::Failed)
        m_searchCount->setText(tr("搜索中断 · %1%2").arg(summary, progress));
    else if (state == State::Complete) {
        m_searchCount->setText(count > 0 ? summary : tr("无结果"));
        if (count == 0)
            showStatus(tr("未返回匹配，PDF 可能没有可搜索文字层"));
    }
    if (shown > 0 && !m_searchResults->currentItem()) {
        m_searchResults->setCurrentRow(0);
        PerformanceTrace::count("pdf_search_first_result");
    }
    if (!changed.isEmpty()) {
        const auto *selected = m_searchResults->currentItem();
        const int page = selected ? selected->data(Qt::UserRole + 1).toInt() : -1;
        const auto entry = matches.constFind(page);
        const QVector<QRectF> current = selected && entry != matches.cend()
            ? entry.value().at(selected->data(Qt::UserRole + 2).toLongLong()).rectangles() : QVector<QRectF>();
        m_view->setSearchHighlights(m_searchHighlightRects, page, current);
    }
}

void ReaderWorkspace::activateSearchResult(QListWidgetItem *item)
{
    if (!item)
        return;
    const int page = item->data(Qt::UserRole + 1).toInt();
    const qsizetype index = item->data(Qt::UserRole + 2).toLongLong();
    const auto &matches = m_search->matches();
    const auto entry = matches.constFind(page);
    if (entry == matches.cend() || index < 0 || index >= entry.value().size())
        return;
    const auto &link = entry.value().at(index);
    const auto rects = link.rectangles();
    const QPointF point = rects.isEmpty() ? link.location() : rects.first().center();
    m_view->setSearchHighlights(m_searchHighlightRects, page, rects);
    m_view->navigateTo(page, point, PdfView::NavigationAlignment::Center, PdfView::NavigationReason::Search);
    m_searchResults->setCurrentItem(item);
}

void ReaderWorkspace::nextSearchResult()
{
    if (!m_searchResults || m_searchResults->count() == 0)
        return;
    int row = m_searchResults->currentRow() + 1;
    if (row >= m_searchResults->count())
        row = 0;
    m_searchResults->setCurrentRow(row);
    activateSearchResult(m_searchResults->item(row));
}

void ReaderWorkspace::previousSearchResult()
{
    if (!m_searchResults || m_searchResults->count() == 0)
        return;
    int row = m_searchResults->currentRow() - 1;
    if (row < 0)
        row = m_searchResults->count() - 1;
    m_searchResults->setCurrentRow(row);
    activateSearchResult(m_searchResults->item(row));
}

void ReaderWorkspace::refreshBookmarks()
{
    if (!m_bookmarkList)
        return;
    m_bookmarksPending = false;
    m_bookmarkList->clear();
    if (!m_session || !m_session->bookmarks())
        return;
    m_bookmarkAddButton->setEnabled(m_session->bookmarks()->isLoaded());
    if (!m_session->bookmarkError().isEmpty()) {
        auto *message = new QListWidgetItem(m_session->bookmarkError(), m_bookmarkList);
        message->setFlags(Qt::NoItemFlags);
        m_bookmarkDeleteButton->setEnabled(false);
        return;
    }
    const QVector<Bookmark> &values = m_session->bookmarks()->bookmarks();
    for (const Bookmark &bookmark : values) {
        auto *item = new QListWidgetItem(
            tr("%1\n第 %2 页").arg(bookmark.title, QString::number(bookmark.pageIndex + 1)),
            m_bookmarkList);
        item->setData(Qt::UserRole, bookmark.id);
    }
    m_bookmarkDeleteButton->setEnabled(m_bookmarkList->count() > 0);
}

void ReaderWorkspace::activateBookmark(QListWidgetItem *item)
{
    if (!item || !m_session)
        return;
    const Bookmark *bookmark = m_session->bookmarks()->find(item->data(Qt::UserRole).toString());
    if (!bookmark)
        return;
    m_view->navigateTo(bookmark->pageIndex, bookmark->position,
                       PdfView::NavigationAlignment::Center,
                       PdfView::NavigationReason::Bookmark);
}

bool ReaderWorkspace::addBookmarkAt(int pageIndex, const QPointF &pagePoint)
{
    if (!m_session || pageIndex < 0)
        return false;
    if (!m_session->bookmarks()->isLoaded()) {
        showStatus(m_session->bookmarkError());
        return false;
    }
    if (m_session->bookmarks()->addBookmark({}, pageIndex, pagePoint).isEmpty()
        || !m_session->saveBookmarks())
        return false;
    refreshBookmarks();
    showStatus(tr("已添加书签"));
    return true;
}

void ReaderWorkspace::addBookmarkHere()
{
    if (!m_view || !m_view->hasDocument())
        return;
    int page = m_view->currentPage();
    QPointF anchor = m_view->viewportAnchor(&page);
    if (page < 0)
        page = m_view->currentPage();
    if (addBookmarkAt(page, anchor) && !m_fullscreen) {
        setSidebarVisible(true, true);
        m_leftTabs->setCurrentWidget(m_bookmarkList->parentWidget());
    }
}

void ReaderWorkspace::renameSelectedBookmark()
{
    if (!m_bookmarkList || !m_session)
        return;
    QListWidgetItem *item = m_bookmarkList->currentItem();
    if (!item)
        return;
    const QString id = item->data(Qt::UserRole).toString();
    const Bookmark *bookmark = m_session->bookmarks()->find(id);
    if (!bookmark)
        return;
    bool ok = false;
    const QString title = QInputDialog::getText(this, tr("重命名书签"), tr("名称"),
                                                QLineEdit::Normal, bookmark->title, &ok);
    if (!ok || title.trimmed().isEmpty())
        return;
    if (m_session->bookmarks()->renameBookmark(id, title.trimmed())) {
        m_session->saveBookmarks();
        refreshBookmarks();
    }
}

void ReaderWorkspace::deleteSelectedBookmark()
{
    if (!m_bookmarkList || !m_session)
        return;
    QListWidgetItem *item = m_bookmarkList->currentItem();
    if (!item)
        return;
    if (QMessageBox::question(this, tr("删除书签"), tr("确定删除这个书签吗？"))
        != QMessageBox::Yes)
        return;
    if (m_session->bookmarks()->removeBookmark(item->data(Qt::UserRole).toString())) {
        m_session->saveBookmarks();
        refreshBookmarks();
    }
}

void ReaderWorkspace::onAboutToNavigate(int fromPage, const QPointF &fromPoint,
                                         int targetPage, const QPointF &targetPoint,
                                         int reason)
{
    Q_UNUSED(targetPage)
    Q_UNUSED(targetPoint)
    const auto navReason = static_cast<PdfView::NavigationReason>(reason);
    m_pendingHistoryValid = false;
    if (navReason == PdfView::NavigationReason::History
        || navReason == PdfView::NavigationReason::Restore
        || navReason == PdfView::NavigationReason::Internal
        || navReason == PdfView::NavigationReason::Programmatic)
        return;
    m_pendingHistoryStart = {fromPage, fromPoint, QStringLiteral("当前位置")};
    m_pendingHistoryValid = true;
}

namespace {
QString navigationReasonLabel(PdfView::NavigationReason reason)
{
    switch (reason) {
    case PdfView::NavigationReason::PageInput: return QStringLiteral("页码跳转");
    case PdfView::NavigationReason::Outline: return QStringLiteral("目录跳转");
    case PdfView::NavigationReason::Thumbnail: return QStringLiteral("缩略图跳转");
    case PdfView::NavigationReason::Search: return QStringLiteral("搜索结果");
    case PdfView::NavigationReason::Bookmark: return QStringLiteral("书签");
    case PdfView::NavigationReason::Annotation: return QStringLiteral("批注定位");
    case PdfView::NavigationReason::History: return QStringLiteral("历史导航");
    case PdfView::NavigationReason::Restore: return QStringLiteral("恢复阅读位置");
    case PdfView::NavigationReason::Internal: return QStringLiteral("内部调整");
    case PdfView::NavigationReason::Programmatic: return QStringLiteral("程序跳转");
    }
    return QStringLiteral("跳转");
}
} // namespace

void ReaderWorkspace::onNavigated(int pageIndex, const QPointF &pagePoint, int reason)
{
    const auto navReason = static_cast<PdfView::NavigationReason>(reason);
    if (navReason == PdfView::NavigationReason::History
        || navReason == PdfView::NavigationReason::Restore
        || navReason == PdfView::NavigationReason::Internal
        || navReason == PdfView::NavigationReason::Programmatic) {
        m_pendingHistoryValid = false;
        return;
    }

    NavPoint target{pageIndex, pagePoint};
    target.label = navigationReasonLabel(navReason);
    if (m_pendingHistoryValid) {
        if (m_historyIndex < 0) {
            m_history.append(m_pendingHistoryStart);
            m_historyIndex = 0;
        } else if (m_history.at(m_historyIndex).page != m_pendingHistoryStart.page
                   || m_history.at(m_historyIndex).point != m_pendingHistoryStart.point) {
            // The user may have scrolled after the last explicit jump. Use the
            // real departure anchor so Back returns to where reading actually
            // happened, not to a stale history node.
            m_history[m_historyIndex] = m_pendingHistoryStart;
        }
    }
    m_pendingHistoryValid = false;

    if (m_historyIndex >= 0 && m_historyIndex + 1 < m_history.size())
        m_history.erase(m_history.begin() + m_historyIndex + 1, m_history.end());
    if (m_historyIndex >= 0) {
        const NavPoint &current = m_history.at(m_historyIndex);
        if (current.page == target.page && current.point == target.point) {
            updateHistoryActions();
            return;
        }
    }
    m_history.append(target);
    while (m_history.size() > 100)
        m_history.removeFirst();
    m_historyIndex = m_history.size() - 1;
    updateHistoryActions();
}

void ReaderWorkspace::navigateBack()
{
    if (m_historyIndex <= 0)
        return;
    --m_historyIndex;
    const NavPoint point = m_history.at(m_historyIndex);
    m_view->navigateTo(point.page, point.point, PdfView::NavigationAlignment::Center,
                       PdfView::NavigationReason::History);
    updateHistoryActions();
}

void ReaderWorkspace::navigateForward()
{
    if (m_historyIndex < 0 || m_historyIndex + 1 >= m_history.size())
        return;
    ++m_historyIndex;
    const NavPoint point = m_history.at(m_historyIndex);
    m_view->navigateTo(point.page, point.point, PdfView::NavigationAlignment::Center,
                       PdfView::NavigationReason::History);
    updateHistoryActions();
}

void ReaderWorkspace::clearNavigationHistory()
{
    m_history.clear();
    m_historyIndex = -1;
    m_pendingHistoryValid = false;
    if (m_view && m_view->hasDocument()) {
        int page = m_view->currentPage();
        const QPointF point = m_view->viewportAnchor(&page);
        m_history.append({page, point, QStringLiteral("当前位置")});
        m_historyIndex = 0;
    }
    updateHistoryActions();
}

void ReaderWorkspace::updateHistoryActions()
{
    emit commandStateChanged();
}

void ReaderWorkspace::setFullscreenMode(bool fullscreen)
{
    if (m_fullscreen == fullscreen)
        return;
    if (fullscreen) {
        if (m_panelSaveTimer->isActive()) {
            m_panelSaveTimer->stop();
            persistPanelState();
        }
        m_fullscreenAnchorPage = m_view->currentPage();
        m_fullscreenAnchorPoint = m_view->viewportAnchor(&m_fullscreenAnchorPage);
        m_fullscreenSplitterSizes = m_splitter->sizes();
        m_fullscreenLeftVisible = m_leftDock && m_leftDock->isVisible();
        m_fullscreenRightVisible = m_rightDock && m_rightDock->isVisible();
        if (m_leftDock)
            m_leftDock->hide();
        if (m_rightDock)
            m_rightDock->hide();
        if (m_exitFullscreenButton) {
            m_exitFullscreenButton->show();
            m_exitFullscreenButton->raise();
            positionFullscreenExit();
        }
        // Fullscreen resizes the viewport; restore the same page anchor after
        // the new layout has been computed instead of jumping to page top.
        QTimer::singleShot(0, this, [this]() {
            if (m_fullscreen && m_fullscreenAnchorPage >= 0)
                m_view->restoreViewportAnchor(m_fullscreenAnchorPage, m_fullscreenAnchorPoint);
        });
    } else {
        int page = 0;
        const QPointF anchor = m_view->viewportAnchor(&page);
        if (m_leftDock)
            m_leftDock->setVisible(m_fullscreenLeftVisible);
        if (m_rightDock)
            m_rightDock->setVisible(m_fullscreenRightVisible);
        m_splitter->setSizes(m_fullscreenSplitterSizes);
        if (m_exitFullscreenButton)
            m_exitFullscreenButton->hide();
        QTimer::singleShot(0, this, [this, page, anchor] {
            if (!m_fullscreen)
                m_view->restoreViewportAnchor(page, anchor);
        });
    }
    m_fullscreen = fullscreen;
    emit commandStateChanged();
}

void ReaderWorkspace::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    positionFullscreenExit();
}

bool ReaderWorkspace::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize && watched == m_thumbnailList->viewport())
        m_thumbRefreshTimer->start();
    return QWidget::eventFilter(watched, event);
}

void ReaderWorkspace::updateThumbnailLayout()
{
    if (!m_thumbnailList)
        return;
    const int available = qMax(176, m_thumbnailList->viewport()->width() - 12);
    const int columns = qMax(1, available / 176);
    const int cellWidth = columns == 1 ? available : available / columns;
    const QSize grid(cellWidth,
        m_thumbnailList->iconSize().height() + m_thumbnailList->fontMetrics().height() + 18);
    if (m_thumbnailList->gridSize() != grid)
        m_thumbnailList->setGridSize(grid);
}

void ReaderWorkspace::positionFullscreenExit()
{
    if (!m_exitFullscreenButton || !m_view)
        return;
    const QSize hint = m_exitFullscreenButton->sizeHint();
    const int x = qMax(8, m_view->width() - hint.width() - 16);
    m_exitFullscreenButton->move(x, 12);
    m_exitFullscreenButton->resize(hint);
    m_exitFullscreenButton->raise();
}


bool ReaderWorkspace::closeTransientUi()
{
    if (!m_view)
        return false;
    if (m_view->handleEscape())
        return true;
    if (m_searchBar && m_searchBar->isVisible()) {
        toggleSearchBar();
        return true;
    }
    return false;
}

} // namespace pano
