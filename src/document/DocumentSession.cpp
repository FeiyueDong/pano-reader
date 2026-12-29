#include "document/DocumentSession.h"

#include "common/PerformanceTrace.h"

#include <QFile>
#include <QDir>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <QtGlobal>
#include <QFileInfo>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QDebug>
#include "annotation/AnnotationImage.h"
#include <QTimer>
#include <QUndoStack>

#include "app/ReaderWorkspace.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"
#include "settings/ToolPresets.h"
#include "reader/PageLayout.h"
#include "reader/PdfView.h"
#include "common/JsonUtils.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

// Canonical serialized form shared by the commit paths and the no-op check.
QJsonArray serializedAnnotations(const QVector<Annotation> &values)
{
    QJsonArray annotations;
    for (int index = 0; index < values.size(); ++index) {
        QJsonObject object = values.at(index).toJson();
        object.insert(QStringLiteral("z_order"), index);
        annotations.append(object);
    }
    return annotations;
}

QJsonArray serializedNotes(const QVector<Note> &values)
{
    QJsonArray notes;
    for (const Note &note : values)
        notes.append(note.toJson());
    return notes;
}

} // namespace

class ReadingSnapshotCommand : public QUndoCommand
{
public:
    ReadingSnapshotCommand(DocumentSession *session, const QString &text,
                           QVector<Annotation> beforeAnnotations,
                           QVector<Note> beforeNotes, NoteTree beforeTree,
                           QVector<Annotation> afterAnnotations,
                           QVector<Note> afterNotes, NoteTree afterTree)
        : QUndoCommand(text)
        , m_session(session)
        , m_beforeAnnotations(std::move(beforeAnnotations))
        , m_beforeNotes(std::move(beforeNotes))
        , m_beforeTree(std::move(beforeTree))
        , m_afterAnnotations(std::move(afterAnnotations))
        , m_afterNotes(std::move(afterNotes))
        , m_afterTree(std::move(afterTree))
    {
    }

    void undo() override
    {
        if (m_session)
            m_session->restoreReadingSnapshot(m_beforeAnnotations, m_beforeNotes, m_beforeTree);
    }

    void redo() override
    {
        if (m_session)
            m_session->restoreReadingSnapshot(m_afterAnnotations, m_afterNotes, m_afterTree);
    }

private:
    DocumentSession *m_session = nullptr;
    QVector<Annotation> m_beforeAnnotations;
    QVector<Note> m_beforeNotes;
    NoteTree m_beforeTree;
    QVector<Annotation> m_afterAnnotations;
    QVector<Note> m_afterNotes;
    NoteTree m_afterTree;
};

DocumentSession::DocumentSession(LibraryManager *manager, const BookInfo &book,
                                 SettingsManager *settings, QObject *parent)
    : QObject(parent)
    , m_manager(manager)
    , m_settings(settings)
    , m_book(book)
{
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setSingleShot(true);
    connect(m_autosaveTimer, &QTimer::timeout, this, &DocumentSession::autosave);

    m_maxTimer = new QTimer(this);
    m_maxTimer->setSingleShot(true);
    connect(m_maxTimer, &QTimer::timeout, this, &DocumentSession::autosave);

    m_readingTimer = new QTimer(this);
    m_readingTimer->setSingleShot(true);
    m_readingTimer->setInterval(1200);
    connect(m_readingTimer, &QTimer::timeout, this, &DocumentSession::saveReadingState);
    connect(&m_bookmarkStore, &BookmarkStore::dirtyChanged, this, [this] { emit dirtyChanged(isDirty()); });

    m_workspace = new ReaderWorkspace(this);
    view()->setAnnotationImageHandlers(
        [this](const QString &path) { return annotationImage(path); },
        [this](const QString &path) { return annotationImageBytes(path); },
        [this](const QByteArray &bytes, QSize *size, QString *error) {
            return importAnnotationImage(bytes, size, error);
        },
        [this](const QString &path) { discardUnpublishedAnnotationImage(path); },
        [this] {
            const QString id = QStringLiteral("image");
            const auto *presets = toolPresets();
            return presets ? presets->style(id) : ToolPresets::defaultStyle(id);
        });
    view()->setAnnotationEditGuard([this](QString *error) { return checkReadingWrite(error); });
    connect(view(), &PdfView::annotationsChanged, this, &DocumentSession::markDirty);
    connect(view()->annotations(), &AnnotationModel::structureChanged,
            this, &DocumentSession::markDirty);
    connect(view()->annotations(), &AnnotationModel::annotationUpdated,
            this, &DocumentSession::markDirty);
    connect(view()->annotations(), &AnnotationModel::annotationsReset,
            this, &DocumentSession::markDirty);
    connect(view(), &PdfView::pageChanged, this, &DocumentSession::onPageChanged);
    connect(view(), &PdfView::zoomChanged, this, &DocumentSession::onZoomChanged);
    connect(view(), &PdfView::rotationChanged, this, &DocumentSession::onRotationChanged);
    connect(view(), &PdfView::zoomModeChanged, this, [this](ZoomMode mode) {
        m_zoomMode = mode;
        scheduleReadingSave();
    });
    connect(view(), &PdfView::layoutModeChanged, this, [this](PageLayoutMode) {
        scheduleReadingSave();
    });
    connect(view(), &PdfView::firstPageAloneChanged, this, [this](bool) {
        scheduleReadingSave();
    });
    connect(view(), &PdfView::readingAnchorChanged, this, &DocumentSession::scheduleReadingSave);
}

DocumentSession::~DocumentSession()
{
    flush();
    if (m_workspace) {
        m_workspace->setParent(nullptr);
        delete m_workspace;
        m_workspace = nullptr;
    }
}

ToolPresets *DocumentSession::toolPresets() const
{
    return m_settings ? m_settings->toolPresets() : nullptr;
}

bool DocumentSession::saveToolPresets(QString *error)
{
    return !m_settings || m_settings->saveToolPresets(*m_settings->toolPresets(), error);
}

PdfView *DocumentSession::view() const
{
    return m_workspace ? m_workspace->view() : nullptr;
}

QString DocumentSession::libraryDirectory() const
{
    return m_manager ? m_manager->rootPath() : QString();
}

QString DocumentSession::bookDirectory() const
{
    return m_manager && m_manager->store() ? m_manager->store()->absoluteBookDirectory(m_book.directory)
                                           : QString();
}

QString DocumentSession::assetsDirectory() const
{
    return QDir(bookDirectory()).filePath(QStringLiteral("assets"));
}

bool DocumentSession::load(QString *errorMessage)
{
    return loadImpl({}, errorMessage);
}

bool DocumentSession::loadVerified(VerifiedPdfSource source, QString *errorMessage)
{
    Q_ASSERT(source.device);
    return loadImpl(std::move(source), errorMessage);
}

bool DocumentSession::loadImpl(VerifiedPdfSource source, QString *errorMessage)
{
    if (!m_manager || !m_manager->isOpen()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书库尚未打开。");
        return false;
    }
    m_book = m_manager->bookInfo(m_book.id, false);
    if (m_book.id.isEmpty() || m_book.deleted) {
        if (errorMessage)
            *errorMessage = QStringLiteral("书籍记录不存在。");
        return false;
    }
    if (!m_book.sourceAvailable) {
        if (errorMessage) {
            *errorMessage = m_book.sourceError.isEmpty() ? QStringLiteral("源 PDF 不可用。")
                                                         : m_book.sourceError;
        }
        return false;
    }
    const bool timing = qEnvironmentVariableIsSet("PANO_OPEN_TIMING");
    QElapsedTimer timer;
    if (timing)
        timer.start();
    PdfView::InitialViewState initial;
    if (m_settings)
        initial.gap = m_settings->settings().pageGap;
    const ReadingState state = m_manager->readingState(m_book.id);
    if (state.valid) {
        pageLayoutModeFromString(state.layoutMode, &initial.layout);
        initial.firstPageAlone = state.firstPageAlone;
        initial.page = state.pageIndex;
        initial.point = state.pagePoint;
        initial.rotation = state.rotation;
        initial.zoomMode = state.zoomMode;
        initial.zoom = state.zoom;
    } else if (m_settings) {
        const auto &settings = m_settings->settings();
        pageLayoutModeFromString(settings.defaultLayoutMode, &initial.layout);
        initial.firstPageAlone = settings.firstPageAlone;
        initial.zoomMode = settings.defaultZoomMode;
    }
    m_loading = true;
    if (source.device && (source.device->fileName() != m_book.pdfPath
        || source.sha256.compare(m_book.sha256, Qt::CaseInsensitive) != 0)) {
        if (errorMessage)
            *errorMessage = tr("源文件绑定已变化，请重新打开书籍。");
        m_loading = false;
        return false;
    }
    const bool opened = source.device ? view()->openVerified(std::move(source), errorMessage, initial)
        : view()->openFile(m_book.pdfPath, errorMessage, m_book.sha256, initial);
    if (!opened) {
        m_loading = false;
        return false;
    }
    if (timing)
        qInfo().noquote() << QStringLiteral("[PANO_TIMING] pdf verified and opened ms=%1 pages=%2")
                                 .arg(timer.elapsed()).arg(view()->pageCount());

    PerformanceTimer reading("reading_load");
    QString protection;
    if (!loadReadingModels(&protection))
        m_readingProtection = protection.isEmpty() ? tr("阅读数据无法验证。") : protection;
    else
        m_readingProtection.clear();
    view()->setAnnotationsReadOnly(!canEditReadingData());

    m_bookmarkError.clear();
    {
        QVector<QSizeF> pageSizes;
        pageSizes.reserve(view()->pageCount());
        const PageLayout &layout = view()->layout();
        for (int page = 0; page < view()->pageCount(); ++page)
            pageSizes.append(layout.pageSizePt(page));
        m_bookmarkStore.load(bookDirectory(), m_book.id, &m_bookmarkError, &pageSizes);
    }

    reading.finish();
    if (m_settings)
        view()->setWheelTurnsPage(m_settings->settings().wheelTurnsPage);

    if (timing)
        qInfo().noquote() << QStringLiteral("[PANO_TIMING] session data loaded ms=%1")
                                 .arg(timer.elapsed());
    m_zoomMode = view()->zoomMode();

    m_loaded = true;
    m_loading = false;
    m_dirty = false;
    emit dirtyChanged(false);
    // Formal reading data is now fully loaded.  This is a notification only:
    // rebuilding the note tree must never mark the freshly opened session dirty
    // or write back to annotations.json.
    emit readingDataChanged();
    m_historySaveError.clear();
    if (!m_manager->recordHistory(m_book.id, &m_historySaveError)
        && m_historySaveError.isEmpty())
        m_historySaveError = tr("无法更新书库文件。");
    emit statusMessage(canEditReadingData() ? tr("已打开：%1").arg(m_book.title)
        : tr("原文阅读可用，标注与笔记受保护：%1").arg(m_readingProtection));
    return true;
}

bool DocumentSession::loadReadingModels(QString *errorMessage)
{
    const QByteArray fingerprint = annotationsFingerprint();
    QJsonArray annotations;
    QJsonArray noteObjects;
    QJsonArray treeObjects;
    if (!m_manager->store()->readReadingData(m_book.directory, m_book.id, &annotations,
                                               &noteObjects, &treeObjects, errorMessage))
        return false;

    if (annotationsFingerprint() != fingerprint) {
        if (errorMessage)
            *errorMessage = tr("阅读数据在加载期间发生变化。");
        return false;
    }
    m_annotationsFingerprint = fingerprint;
    PerformanceTimer validate("reading_model_parse_validate");
    PerformanceTrace::observe("reading_annotations", annotations.size());
    PerformanceTrace::observe("reading_notes", noteObjects.size());

    QVector<Annotation> parsed;
    parsed.reserve(annotations.size());
    for (const QJsonValue &value : annotations) {
        if (!value.isObject()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("annotations.json 包含非对象标注。");

            return false;
        }
        Annotation annotation;
        QString annotationError;
        if (!Annotation::fromJson(value.toObject(), &annotation, &annotationError)) {
            if (errorMessage)
                *errorMessage = annotationError;

            return false;
        }
        if (annotation.pageIndex >= view()->pageCount()) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("标注 %1 指向不存在的页面 %2。")
                                    .arg(annotation.id)
                                    .arg(annotation.pageIndex + 1);
            }

            return false;
        }
        if (!validateContentGeometry(annotation, errorMessage)) {

            return false;
        }
        parsed.append(annotation);
    }

    NoteModel parsedNotes;
    for (const QJsonValue &value : noteObjects) {
        if (!value.isObject()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("annotations.json 的 notes 包含非对象笔记。");

            return false;
        }
        Note noteValue;
        QString noteError;
        if (!Note::fromJson(value.toObject(), &noteValue, &noteError)
            || !parsedNotes.insert(noteValue, &noteError)) {
            if (errorMessage)
                *errorMessage = noteError;

            return false;
        }
        if (!noteValue.annotationId.isEmpty()) {
            const bool annotationExists = std::any_of(parsed.cbegin(), parsed.cend(),
                                                      [&](const Annotation &annotation) {
                                                          return annotation.id == noteValue.annotationId;
                                                      });
            if (!annotationExists) {
                if (errorMessage)
                    *errorMessage = QStringLiteral("笔记 %1 关联了不存在的标注 %2。")
                                        .arg(noteValue.id, noteValue.annotationId);

                return false;
            }
        }
    }

    NoteTree parsedTree;
    QString treeError;
    if (!NoteTree::fromJson(treeObjects, &parsedTree, &treeError)) {
        if (errorMessage)
            *errorMessage = treeError;

        return false;
    }
    QSet<QString> noteIds;
    for (const Note &noteValue : parsedNotes.notes())
        noteIds.insert(noteValue.id);
    if (!parsedTree.validate(noteIds, &treeError)) {
        if (errorMessage)
            *errorMessage = treeError;

        return false;
    }

    validate.finish();
    PerformanceTimer publish("reading_model_publish");
    view()->annotations()->setAnnotations(parsed);
    m_notes.setNotes(parsedNotes.notes());
    m_noteTree = parsedTree;
    view()->undoStack()->clear();
    return true;
}

bool DocumentSession::checkReadingWrite(QString *error) const
{
    if (!canEditReadingData()) {
        if (error)
            *error = tr("标注和笔记受保护：%1").arg(m_readingProtection);
        return false;
    }
    return m_manager && m_manager->store()->checkLibraryWrite(error);
}

bool DocumentSession::saveNow(QString *errorMessage)
{
    if (!m_loaded || !m_manager || !m_manager->isOpen())
        return true;
    if (m_manager->store()->snapshotReadOnly()) {
        if (errorMessage)
            *errorMessage = tr("数据快照期间暂停保存。");
        return false;
    }
    // R01: saving formal reading data must never submit, close or reload a note
    // editor draft. The editor owns that lifecycle (NoteEditDialog Ctrl+S).
    if (m_workspace)
        m_workspace->flushPendingStyle();
    if (!m_dirty) {
        saveReadingState();
        if (m_bookmarkStore.isDirty()) {
            QString bookmarkError;
            if (!m_bookmarkStore.save(&bookmarkError)) {
                if (errorMessage)
                    *errorMessage = bookmarkError;
                emit saveFailed(bookmarkError);
                return false;
            }
        }
        return true;
    }

    if (!validateReadingModels(view()->annotations()->annotations(), m_notes, m_noteTree, errorMessage))
        return false;

    QJsonArray annotations;
    const QVector<Annotation> &values = view()->annotations()->annotations();
    for (int index = 0; index < values.size(); ++index) {
        QJsonObject object = values.at(index).toJson();
        object.insert(QStringLiteral("z_order"), index);
        annotations.append(object);
    }
    QJsonArray notes;
    for (const Note &note : m_notes.notes())
        notes.append(note.toJson());
    if (!saveReadingData(annotations, notes, m_noteTree.toJson(), errorMessage)) {
        if (errorMessage)
            emit saveFailed(*errorMessage);
        return false;
    }

    saveReadingState();
    if (m_bookmarkStore.isDirty()) {
        QString bookmarkError;
        if (!m_bookmarkStore.save(&bookmarkError)) {
            if (errorMessage)
                *errorMessage = bookmarkError;
            emit saveFailed(bookmarkError);
            return false;
        }
    }
    m_dirty = false;
    m_autosaveActive = false;
    m_autosaveTimer->stop();
    m_maxTimer->stop();
    emit dirtyChanged(false);
    emit statusMessage(QStringLiteral("标注已保存"));
    return true;
}

void DocumentSession::flush()
{
    if (!m_loaded || !m_manager || !m_manager->isOpen())
        return;
    QString error;
    if (m_dirty && !saveNow(&error) && !error.isEmpty())
        emit saveFailed(error);
    else
        saveReadingState();
    if (m_bookmarkStore.isDirty()) {
        QString bookmarkError;
        if (!m_bookmarkStore.save(&bookmarkError))
            emit saveFailed(bookmarkError);
    }
    m_autosaveTimer->stop();
    m_maxTimer->stop();
}

void DocumentSession::markDirty()
{
    if (auto *pdf = view()) {
        for (const auto &annotation : pdf->annotations()->annotations()) {
            if (annotation.type == AnnotationType::Image)
                m_annotationAssets.insert(annotation.content.asset);
        }
    }
    if (m_loading || !m_loaded || m_restoringReadingData || !canEditReadingData())
        return;
    if (!m_dirty) {
        m_dirty = true;
        emit dirtyChanged(true);
    }
    scheduleAutosave();
}

void DocumentSession::scheduleAutosave()
{
    if (!m_loaded || !canEditReadingData())
        return;
    m_autosaveTimer->start(m_autosaveDelayMs);
    if (!m_autosaveActive) {
        m_autosaveActive = true;
        m_maxTimer->start(30000);
    }
}

void DocumentSession::autosave()
{
    if (m_manager && m_manager->store()->snapshotReadOnly()) {
        scheduleAutosave();
        return;
    }
    if (!m_dirty || !canEditReadingData())
        return;
    QString error;
    if (!saveNow(&error) && !error.isEmpty())
        emit saveFailed(error);
}

void DocumentSession::onPageChanged(int)
{
    scheduleReadingSave();
}

void DocumentSession::onZoomChanged(qreal)
{
    scheduleReadingSave();
}

void DocumentSession::onRotationChanged(int)
{
    scheduleReadingSave();
}

void DocumentSession::scheduleReadingSave()
{
    if (m_loaded && m_readingTimer)
        m_readingTimer->start();
}

bool DocumentSession::saveBookmarks(QString *errorMessage)
{
    QString error;
    if (m_manager && m_manager->store()->snapshotReadOnly())
        error = tr("数据快照期间暂停保存书签。");
    else if (m_bookmarkStore.save(&error))
        return true;
    if (errorMessage)
        *errorMessage = error;
    emit saveFailed(error);
    return false;
}

ReadingState DocumentSession::readingState() const
{
    ReadingState state;
    if (!view() || !view()->hasDocument())
        return state;
    state.valid = true;
    state.pageIndex = view()->currentPage();
    state.zoom = view()->zoom();
    state.rotation = view()->rotation();
    state.zoomMode = view()->zoomMode();
    state.layoutMode = pageLayoutModeToString(view()->layoutMode());
    state.firstPageAlone = view()->firstPageAlone();
    int anchorPage = 0;
    state.pagePoint = view()->viewportAnchor(&anchorPage);
    if (anchorPage >= 0)
        state.pageIndex = anchorPage;
    return state;
}

QStringList DocumentSession::readingSaveWarnings() const
{
    QStringList warnings;
    if (!m_readingPositionSaveError.isEmpty())
        warnings.append(tr("阅读位置保存失败：%1").arg(m_readingPositionSaveError));
    if (!m_historySaveError.isEmpty())
        warnings.append(tr("最近阅读记录保存失败：%1").arg(m_historySaveError));
    return warnings;
}

void DocumentSession::saveReadingState()
{
    if (m_manager && m_manager->store()->snapshotReadOnly()) {
        m_readingTimer->start();
        return;
    }
    if (!m_manager || !m_manager->isOpen())
        return;
    const ReadingState state = readingState();
    if (!state.valid)
        return;
    QString error;
    if (!m_manager->updateReadingState(m_book.id, state, &error) && error.isEmpty())
        error = tr("无法更新书库文件。");
    if (error != m_readingPositionSaveError) {
        m_readingPositionSaveError = error;
        emit readingSaveWarningsChanged();
    }
}

void DocumentSession::setZoomMode(ZoomMode mode)
{
    m_zoomMode = mode;
}

void DocumentSession::setAutosaveSeconds(int seconds)
{
    m_autosaveDelayMs = qBound(1, seconds, 30) * 1000;
    if (m_autosaveActive && m_autosaveTimer->isActive())
        m_autosaveTimer->start(m_autosaveDelayMs);
}

void DocumentSession::noteActivity()
{
    if (!m_loaded || !canEditReadingData())
        return;
    if (!m_dirty) {
        m_dirty = true;
        emit dirtyChanged(true);
    }
    scheduleAutosave();
}

const Note *DocumentSession::note(const QString &noteId) const
{
    return m_notes.find(noteId);
}

const Note *DocumentSession::noteForAnnotation(const QString &annotationId) const
{
    return m_notes.forAnnotation(annotationId);
}

const Annotation *DocumentSession::annotationForNote(const QString &noteId) const
{
    const Note *noteValue = m_notes.find(noteId);
    if (!noteValue || noteValue->annotationId.isEmpty() || !view())
        return nullptr;
    return view()->annotations()->find(noteValue->annotationId);
}

bool DocumentSession::hasLinkedNote(const QString &annotationId) const
{
    return m_notes.forAnnotation(annotationId) != nullptr;
}

bool DocumentSession::commitReadingEdit(const QString &undoText,
                                         const std::function<bool(QString *)> &mutation,
                                         QString *errorMessage)
{
    if (!view()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("阅读会话未就绪。");
        return false;
    }
    if (!checkReadingWrite(errorMessage))
        return false;
    const QVector<Annotation> beforeAnnotations = view()->annotations()->annotations();
    const QVector<Note> beforeNotes = m_notes.notes();
    const NoteTree beforeTree = m_noteTree;
    const QJsonArray beforeAnnotationJson = serializedAnnotations(beforeAnnotations);
    const QJsonArray beforeNoteJson = serializedNotes(beforeNotes);
    const QJsonArray beforeTreeJson = beforeTree.toJson();

    QString localError;
    if (!mutation(&localError)) {
        restoreReadingModels(beforeAnnotations, beforeNotes, beforeTree);
        if (errorMessage)
            *errorMessage = localError.isEmpty() ? tr("操作未完成。") : localError;
        return false;
    }

    const QVector<Annotation> afterAnnotations = view()->annotations()->annotations();
    const QVector<Note> afterNotes = m_notes.notes();
    const NoteTree afterTree = m_noteTree;
    if (!validateReadingModels(afterAnnotations, m_notes, afterTree, &localError)) {
        restoreReadingModels(beforeAnnotations, beforeNotes, beforeTree);
        if (errorMessage)
            *errorMessage = localError.isEmpty() ? tr("操作后的数据未通过校验。") : localError;
        return false;
    }

    const QJsonArray annotationJson = serializedAnnotations(afterAnnotations);
    const QJsonArray noteJson = serializedNotes(afterNotes);
    const QJsonArray treeJson = afterTree.toJson();
    if (annotationJson == beforeAnnotationJson && noteJson == beforeNoteJson
        && treeJson == beforeTreeJson) {
        // Nothing actually changed (for example renaming to the same title or
        // moving to the same parent).  Do not rewrite the file and do not push
        // a no-op undo entry holding six full snapshots.
        return true;
    }

    // Write the candidate first; memory and the undo stack are published only
    // after the file is safely on disk.  On failure the formal models are
    // restored without touching the dirty flag.
    if (!saveReadingData(annotationJson, noteJson, treeJson, &localError)) {
        restoreReadingModels(beforeAnnotations, beforeNotes, beforeTree);
        if (errorMessage)
            *errorMessage = localError.isEmpty() ? tr("无法写入阅读数据。") : localError;
        return false;
    }

    // QUndoStack::push() invokes redo() synchronously; that re-applies the
    // already committed snapshot, so suppress dirty marking for that internal
    // redo and clear the flag explicitly below (the file is already current).
    m_restoringReadingData = true;
    if (auto *stack = view()->undoStack()) {
        stack->push(new ReadingSnapshotCommand(this, undoText, beforeAnnotations, beforeNotes,
                                               beforeTree, afterAnnotations, afterNotes, afterTree));
    }
    m_restoringReadingData = false;
    m_dirty = false;
    m_autosaveActive = false;
    if (m_autosaveTimer)
        m_autosaveTimer->stop();
    if (m_maxTimer)
        m_maxTimer->stop();
    emit dirtyChanged(isDirty());
    emit readingDataChanged();
    return true;
}

bool DocumentSession::undoReadingEdit(QString *errorMessage)
{
    if (!view())
        return false;
    if (!checkReadingWrite(errorMessage))
        return false;
    QUndoStack *stack = view()->undoStack();
    if (!stack || !stack->canUndo()) {
        if (errorMessage)
            *errorMessage = tr("没有可撤销的操作。");
        return false;
    }
    stack->undo();
    return true;
}

bool DocumentSession::redoReadingEdit(QString *errorMessage)
{
    if (!view())
        return false;
    if (!checkReadingWrite(errorMessage))
        return false;
    QUndoStack *stack = view()->undoStack();
    if (!stack || !stack->canRedo()) {
        if (errorMessage)
            *errorMessage = tr("没有可重做的操作。");
        return false;
    }
    stack->redo();
    return true;
}

void DocumentSession::restoreReadingSnapshot(const QVector<Annotation> &annotations,
                                             const QVector<Note> &notes, const NoteTree &tree)
{
    if (!view() || !canEditReadingData())
        return;
    const bool previousRestoring = m_restoringReadingData;
    m_restoringReadingData = true;
    view()->annotations()->setAnnotations(annotations);
    m_notes.setNotes(notes);
    m_noteTree = tree;
    m_restoringReadingData = previousRestoring;
    emit readingDataChanged();
    markDirty();
}

void DocumentSession::notifyReadingDataChanged()
{
    emit readingDataChanged();
    markDirty();
}

bool DocumentSession::validateReadingModels(const QVector<Annotation> &annotations,
                                             const NoteModel &notes, const NoteTree &tree,
                                             QString *errorMessage) const
{
    QSet<QString> annotationIds;
    for (const Annotation &annotation : annotations) {
        if (annotation.id.isEmpty() || annotationIds.contains(annotation.id)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("标注数据包含重复或空 ID。");
            return false;
        }
        annotationIds.insert(annotation.id);
        if (!validateContentGeometry(annotation, errorMessage))
            return false;
        if (annotation.pageIndex < 0 || annotation.pageIndex >= view()->pageCount()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("标注页码超出当前文档范围。");
            return false;
        }
    }
    QSet<QString> noteIds;
    for (const Note &note : notes.notes()) {
        if (note.id.isEmpty() || noteIds.contains(note.id)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("笔记数据包含重复或空 ID。");
            return false;
        }
        noteIds.insert(note.id);
        if (!note.annotationId.isEmpty() && !annotationIds.contains(note.annotationId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("笔记关联的标注不存在。");
            return false;
        }
    }
    QString treeError;
    if (!tree.validate(noteIds, &treeError)) {
        if (errorMessage)
            *errorMessage = treeError.isEmpty() ? QStringLiteral("笔记树结构无效。") : treeError;
        return false;
    }
    return true;
}

void DocumentSession::restoreReadingModels(const QVector<Annotation> &annotations,
                                           const QVector<Note> &notes, const NoteTree &tree)
{
    if (!view())
        return;
    const bool previousRestoring = m_restoringReadingData;
    m_restoringReadingData = true;
    view()->annotations()->setAnnotations(annotations);
    m_notes.setNotes(notes);
    m_noteTree = tree;
    m_restoringReadingData = previousRestoring;
    emit readingDataChanged();
}

bool DocumentSession::commitNoteDraft(const NoteDraft &draft, QString *noteId,
                                      QString *errorMessage)
{
    if (!m_loaded || !m_manager || !m_manager->isOpen() || !view() || !view()->hasDocument()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("阅读会话未就绪。");
        return false;
    }
    if (!checkReadingWrite(errorMessage))
        return false;
    if (draft.noteId.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记草稿缺少稳定 ID。");
        return false;
    }
    if (!draft.isNew && !m_notes.find(draft.noteId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记已被删除或撤销，无法保存。");
        return false;
    }
    if (draft.isNew && m_notes.find(draft.noteId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记 ID 已被占用，请重新创建草稿。");
        return false;
    }

    const QVector<Annotation> beforeAnnotations = view()->annotations()->annotations();
    const QVector<Note> beforeNotes = m_notes.notes();
    const NoteTree beforeTree = m_noteTree;

    QVector<Annotation> candidateAnnotations = beforeAnnotations;
    NoteModel candidateNotes = m_notes;
    NoteTree candidateTree = m_noteTree;
    Note candidate = draft.isNew ? Note() : *m_notes.find(draft.noteId);
    candidate.id = draft.noteId;
    candidate.title = draft.title.trimmed().isEmpty() ? QStringLiteral("未命名笔记")
                                                       : draft.title.trimmed();
    candidate.markdown = draft.markdown;
    if (!draft.isNew && draft.hasBaseline) {
        const Note *formal = m_notes.find(draft.noteId);
        if (!formal) {
            if (errorMessage)
                *errorMessage = QStringLiteral("笔记已被删除或撤销，无法保存。");
            return false;
        }
        const bool titleEdited = draft.title != draft.baselineTitle;
        const bool bodyEdited = draft.markdown != draft.baselineMarkdown;
        if (titleEdited && formal->title != draft.baselineTitle
            && formal->title != draft.title) {
            if (errorMessage)
                *errorMessage = QStringLiteral("标题已在其他位置被修改。请先处理冲突，当前草稿未覆盖新标题。");
            return false;
        }
        if (bodyEdited && formal->markdown != draft.baselineMarkdown
            && formal->markdown != draft.markdown) {
            if (errorMessage)
                *errorMessage = QStringLiteral("正文已在其他位置被修改。请先处理冲突，当前草稿未覆盖新正文。");
            return false;
        }
        if (!titleEdited)
            candidate.title = formal->title;
        if (!bodyEdited)
            candidate.markdown = formal->markdown;
    }
    if (draft.isNew) {
        candidate.createdAt = nowIsoUtc();
        candidate.annotationId = draft.annotationId;
    }
    // Existing note: only the edited title/body are submitted. Read the current
    // link, never revive an old annotation relation captured by the dialog.
    candidate.modifiedAt = nowIsoUtc();

    QString committedAnnotationId = candidate.annotationId;
    if (draft.createNotePoint) {
        if (draft.pageIndex < 0 || draft.pageIndex >= view()->pageCount()
            || !std::isfinite(draft.pagePoint.x()) || !std::isfinite(draft.pagePoint.y())) {
            if (errorMessage)
                *errorMessage = QStringLiteral("定位笔记的页面或坐标无效。");
            return false;
        }
        Annotation point;
        point.id = newAnnotationId();
        point.pageIndex = draft.pageIndex;
        point.type = AnnotationType::NotePoint;
        point.p1 = draft.pagePoint;
        point.rect = QRectF(draft.pagePoint, QSizeF(0.0, 0.0));
        point.style = draft.notePointStyle;
        point.createdAt = nowIsoUtc();
        point.modifiedAt = point.createdAt;
        candidateAnnotations.append(point);
        committedAnnotationId = point.id;
    }
    candidate.annotationId = committedAnnotationId;

    if (!candidate.annotationId.isEmpty()) {
        const auto found = std::find_if(candidateAnnotations.cbegin(), candidateAnnotations.cend(),
            [&](const Annotation &annotation) { return annotation.id == candidate.annotationId; });
        if (found == candidateAnnotations.cend()) {
            if (errorMessage)
                *errorMessage = QStringLiteral("关联的标注已不存在，请重新选择或转为独立笔记。");
            return false;
        }
        const Note *other = candidateNotes.forAnnotation(candidate.annotationId);
        if (other && other->id != candidate.id) {
            if (errorMessage)
                *errorMessage = QStringLiteral("该标注已经关联了其他笔记，不能隐式覆盖。");
            return false;
        }
    }

    QString mutationError;
    if (draft.isNew) {
        if (!candidateNotes.insert(candidate, &mutationError)
            || !candidateTree.addNote(draft.parentGroupId, candidate.id, &mutationError)) {
            if (errorMessage)
                *errorMessage = mutationError;
            return false;
        }
    } else {
        const bool sameTitle = candidate.title == m_notes.find(candidate.id)->title;
        const bool sameBody = candidate.markdown == m_notes.find(candidate.id)->markdown;
        if (sameTitle && sameBody) {
            if (noteId)
                *noteId = candidate.id;
            return true;
        }
        if (!candidateNotes.replace(candidate.id, candidate, &mutationError)) {
            if (errorMessage)
                *errorMessage = mutationError;
            return false;
        }
    }

    if (!validateReadingModels(candidateAnnotations, candidateNotes, candidateTree, errorMessage))
        return false;

    QJsonArray annotations;
    for (int index = 0; index < candidateAnnotations.size(); ++index) {
        QJsonObject object = candidateAnnotations.at(index).toJson();
        object.insert(QStringLiteral("z_order"), index);
        annotations.append(object);
    }
    QJsonArray notes;
    for (const Note &value : candidateNotes.notes())
        notes.append(value.toJson());
    QString writeError;
    if (!saveReadingData(annotations, notes, candidateTree.toJson(), &writeError)) {
        if (errorMessage)
            *errorMessage = writeError.isEmpty() ? QStringLiteral("无法写入笔记文件。") : writeError;
        return false;
    }

    // The file is the commit point. Publish the candidate models only now.
    m_restoringReadingData = true;
    view()->annotations()->setAnnotations(candidateAnnotations);
    m_notes.setNotes(candidateNotes.notes());
    m_noteTree = candidateTree;
    m_restoringReadingData = false;
    if (auto *stack = view()->undoStack()) {
        stack->push(new ReadingSnapshotCommand(this, draft.isNew ? QStringLiteral("新建笔记")
                                                                 : QStringLiteral("修改笔记"),
                                               beforeAnnotations, beforeNotes, beforeTree,
                                               candidateAnnotations, candidateNotes.notes(),
                                               candidateTree));
    }
    m_dirty = false;
    m_autosaveActive = false;
    if (m_autosaveTimer)
        m_autosaveTimer->stop();
    if (m_maxTimer)
        m_maxTimer->stop();
    emit dirtyChanged(isDirty());
    emit readingDataChanged();
    emit statusMessage(QStringLiteral("笔记已保存"));
    // A bookmark failure is independent (R02 partial-failure rule): the note is
    // already on disk and must not be recreated or rolled back.
    if (m_bookmarkStore.isDirty()) {
        QString bookmarkError;
        if (!m_bookmarkStore.save(&bookmarkError))
            emit saveFailed(bookmarkError);
    }
    if (noteId)
        *noteId = candidate.id;
    return true;
}

bool DocumentSession::deleteAnnotationAndNote(const QString &annotationId,
                                              QString *errorMessage)
{
    const Note *linked = m_notes.forAnnotation(annotationId);
    const QString noteId = linked ? linked->id : QString();
    return commitReadingEdit(QStringLiteral("删除标注和笔记"), [&](QString *error) {
        if (!noteId.isEmpty()) {
            if (!m_notes.remove(noteId))
                return false;
            if (!m_noteTree.removeNode(noteId, false, error))
                return false;
        }
        if (!view()->annotations()->removeById(annotationId))
            return false;
        return true;
    }, errorMessage);
}

bool DocumentSession::createNote(Note noteValue, const QString &parentGroupId, QString *noteId,
                                  QString *errorMessage)
{
    if (!view() || !view()->hasDocument()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("请先打开书籍。");
        return false;
    }
    if (noteValue.id.isEmpty())
        noteValue.id = newNoteId();
    if (noteValue.title.trimmed().isEmpty())
        noteValue.title = QStringLiteral("未命名笔记");
    noteValue.createdAt = noteValue.createdAt.isEmpty() ? nowIsoUtc() : noteValue.createdAt;
    noteValue.modifiedAt = nowIsoUtc();
    if (!parentGroupId.isEmpty() && !m_noteTree.isGroup(parentGroupId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("目标分组成员无效，请重新选择分组。");
        return false;
    }
    if (!noteValue.annotationId.isEmpty()) {
        if (!view()->annotations()->find(noteValue.annotationId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("关联的标注不存在。");
            return false;
        }
        if (m_notes.forAnnotation(noteValue.annotationId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("该标注已经有关联笔记。");
            return false;
        }
    }
    const QString newId = noteValue.id;
    if (!commitReadingEdit(QStringLiteral("新建笔记"), [&](QString *error) {
            if (!m_notes.insert(noteValue, error))
                return false;
            if (!m_noteTree.addNote(parentGroupId, noteValue.id, error)) {
                m_notes.remove(noteValue.id);
                return false;
            }
            return true;
        }, errorMessage)) {
        return false;
    }
    if (noteId)
        *noteId = newId;
    return true;
}

bool DocumentSession::updateNote(const Note &noteValue, QString *errorMessage)
{
    const Note *existing = m_notes.find(noteValue.id);
    if (!existing) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记不存在。");
        return false;
    }
    if (!noteValue.annotationId.isEmpty()) {
        if (!view() || !view()->annotations()->find(noteValue.annotationId)) {
            if (errorMessage)
                *errorMessage = QStringLiteral("关联的标注不存在。");
            return false;
        }
        const Note *other = m_notes.forAnnotation(noteValue.annotationId);
        if (other && other->id != noteValue.id) {
            if (errorMessage)
                *errorMessage = QStringLiteral("该标注已经有关联笔记。");
            return false;
        }
    }
    Note updated = noteValue;
    if (updated.title.trimmed().isEmpty())
        updated.title = QStringLiteral("未命名笔记");
    updated.createdAt = existing->createdAt;
    updated.modifiedAt = nowIsoUtc();
    return commitReadingEdit(QStringLiteral("修改笔记"), [&](QString *error) {
        return m_notes.replace(updated.id, updated, error);
    }, errorMessage);
}

bool DocumentSession::deleteNote(const QString &noteId, bool removeNotePoint, QString *errorMessage)
{
    const Note *existing = m_notes.find(noteId);
    if (!existing) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记不存在。");
        return false;
    }
    const QString annotationId = existing->annotationId;
    return commitReadingEdit(QStringLiteral("删除笔记"), [&](QString *error) {
        if (!m_notes.remove(noteId))
            return false;
        if (!m_noteTree.removeNode(noteId, false, error))
            return false;
        if (removeNotePoint && !annotationId.isEmpty()) {
            const Annotation *annotation = view()->annotations()->find(annotationId);
            if (annotation && annotation->type == AnnotationType::NotePoint
                && !view()->annotations()->removeById(annotationId)) {
                if (error)
                    *error = QStringLiteral("无法删除定位点。");
                return false;
            }
        }
        return true;
    }, errorMessage);
}

bool DocumentSession::deleteAnnotationKeepingNote(const QString &annotationId,
                                                   QString *errorMessage)
{
    const Annotation *annotation = view() ? view()->annotations()->find(annotationId) : nullptr;
    if (!annotation) {
        if (errorMessage)
            *errorMessage = QStringLiteral("标注不存在。");
        return false;
    }
    Note *linked = nullptr;
    if (Note *noteValue = m_notes.forAnnotation(annotationId))
        linked = noteValue;
    Note updated;
    const bool hasLinked = linked != nullptr;
    if (hasLinked) {
        updated = *linked;
        updated.annotationId.clear();
        updated.modifiedAt = nowIsoUtc();
    }
    return commitReadingEdit(QStringLiteral("删除标注"), [&](QString *error) {
        if (hasLinked && !m_notes.replace(updated.id, updated, error))
            return false;
        return view()->annotations()->removeById(annotationId);
    }, errorMessage);
}

bool DocumentSession::linkNoteToAnnotation(const QString &noteId, const QString &annotationId,
                                           QString *errorMessage)
{
    const Note *existing = m_notes.find(noteId);
    if (!existing) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记不存在。");
        return false;
    }
    if (!view() || !view()->annotations()->find(annotationId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("关联的标注不存在。");
        return false;
    }
    const Note *other = m_notes.forAnnotation(annotationId);
    if (other && other->id != noteId) {
        if (errorMessage)
            *errorMessage = QStringLiteral("该标注已经有关联笔记，不能隐式覆盖。");
        return false;
    }
    Note updated = *existing;
    updated.annotationId = annotationId;
    updated.modifiedAt = nowIsoUtc();
    return commitReadingEdit(QStringLiteral("关联笔记"), [&](QString *error) {
        return m_notes.replace(noteId, updated, error);
    }, errorMessage);
}

bool DocumentSession::unlinkNote(const QString &noteId, QString *errorMessage)
{
    const Note *existing = m_notes.find(noteId);
    if (!existing) {
        if (errorMessage)
            *errorMessage = QStringLiteral("笔记不存在。");
        return false;
    }
    const QString annotationId = existing->annotationId;
    Note updated = *existing;
    updated.annotationId.clear();
    updated.modifiedAt = nowIsoUtc();
    return commitReadingEdit(QStringLiteral("取消笔记关联"), [&](QString *error) {
        if (!m_notes.replace(noteId, updated, error))
            return false;
        if (!annotationId.isEmpty()) {
            const Annotation *annotation = view()->annotations()->find(annotationId);
            if (annotation && annotation->type == AnnotationType::NotePoint)
                view()->annotations()->removeById(annotationId);
        }
        return true;
    }, errorMessage);
}

bool DocumentSession::createGroup(const QString &parentGroupId, const QString &title,
                                  QString *groupId, QString *errorMessage)
{
    if (!parentGroupId.isEmpty() && !m_noteTree.isGroup(parentGroupId)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("目标分组成员无效，请重新选择分组。");
        return false;
    }
    QString newId;
    if (!commitReadingEdit(QStringLiteral("新建分组"), [&](QString *error) {
            return m_noteTree.addGroup(parentGroupId, title, &newId, error);
        }, errorMessage)) {
        return false;
    }
    if (groupId)
        *groupId = newId;
    return true;
}

bool DocumentSession::renameGroup(const QString &groupId, const QString &title, QString *errorMessage)
{
    return commitReadingEdit(QStringLiteral("重命名分组"), [&](QString *error) {
        return m_noteTree.renameNode(groupId, title, error);
    }, errorMessage);
}

bool DocumentSession::moveTreeNode(const QString &nodeId, const QString &newParentId,
                                   QString *errorMessage)
{
    return commitReadingEdit(QStringLiteral("移动笔记"), [&](QString *error) {
        return m_noteTree.moveNode(nodeId, newParentId, error);
    }, errorMessage);
}

bool DocumentSession::moveTreeNodeUp(const QString &nodeId, QString *errorMessage)
{
    return commitReadingEdit(QStringLiteral("上移笔记"), [&](QString *error) {
        return m_noteTree.moveUp(nodeId, error);
    }, errorMessage);
}

bool DocumentSession::moveTreeNodeDown(const QString &nodeId, QString *errorMessage)
{
    return commitReadingEdit(QStringLiteral("下移笔记"), [&](QString *error) {
        return m_noteTree.moveDown(nodeId, error);
    }, errorMessage);
}

bool DocumentSession::deleteGroup(const QString &groupId, bool promoteChildren, QString *errorMessage)
{
    return commitReadingEdit(QStringLiteral("删除分组"), [&](QString *error) {
        return m_noteTree.removeNode(groupId, promoteChildren, error);
    }, errorMessage);
}

bool DocumentSession::writeAsset(const QString &prefix, const QString &extension,
                                 const QByteArray &bytes, QString *relativePath,
                                 QString *errorMessage)
{
    if (!checkReadingWrite(errorMessage))
        return false;
    const QString directory = assetsDirectory();
    static const QRegularExpression token(QStringLiteral("^[a-z0-9_][a-z0-9_-]{0,39}$"));
    const QString suffix = extension.trimmed().toLower();
    const QString fileName = QStringLiteral("%1-%2.%3").arg(prefix, newStableId(), suffix);
    const QString relative = QStringLiteral("assets/") + fileName;
    const QString absolute = QDir(directory).filePath(fileName);
    if (!token.match(prefix).hasMatch() || !token.match(suffix).hasMatch()
        || bytes.isEmpty() || bytes.size() > AnnotationImage::MaxBytes
        || !safeAnnotationAsset(relative) || QFileInfo::exists(absolute)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("附件名、路径或大小无效，或目标已存在。");
        return false;
    }
    if (!ensureDirectory(directory, errorMessage))
        return false;
    QSaveFile file(absolute);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(bytes) != bytes.size()
        || !file.commit()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("无法写入附件：%1").arg(absolute);
        return false;
    }
    if (relativePath)
        *relativePath = relative;
    return true;
}

void DocumentSession::discardDraftAssets(const QStringList &relativePaths)
{
    if (!canEditReadingData())
        return;
    if (relativePaths.isEmpty() || !m_manager)
        return;
    // Only files created for an uncommitted draft are candidates. Before
    // deleting, re-check the current formal notes so an asset already used by
    // another note (or by an earlier successful save) is never removed.
    const QString assetsRoot = QDir(assetsDirectory()).absolutePath();
    for (const QString &relative : relativePaths) {
        if (!safeAnnotationAsset(relative) || m_annotationAssets.contains(relative)
            || relative.startsWith(QLatin1String("assets/annotation-image-")))
            continue;
        bool referenced = false;
        for (const Note &note : m_notes.notes()) {
            if (note.markdown.contains(relative)) {
                referenced = true;
                break;
            }
        }
        if (referenced)
            continue;
        const QString absolute = QDir(bookDirectory()).absoluteFilePath(relative);
        const QFileInfo info(absolute);
        if (!info.exists() || !info.isFile())
            continue;
        if (!isPathInside(info.absoluteFilePath(), assetsRoot))
            continue;
        QFile::remove(info.absoluteFilePath());
    }
}

bool DocumentSession::saveReadingData(const QJsonArray &annotations, const QJsonArray &notes,
                                      const QJsonArray &tree, QString *error)
{
    if (!checkReadingWrite(error))
        return false;
    if (!m_manager->store()->writeReadingData(m_book.directory, m_book.id, annotations, notes, tree,
                                              error, m_annotationsFingerprint))
        return false;
    m_annotationsFingerprint = annotationsFingerprint();
    return true;
}

bool DocumentSession::safeAnnotationAsset(const QString &relativePath) const
{
    if (!m_manager || !isSafeAnnotationAsset(relativePath) || !QFileInfo(bookDirectory()).isDir()
        || QFileInfo(bookDirectory()).isSymLink()
        || QFileInfo(QDir(m_manager->rootPath()).filePath(QStringLiteral("books"))).isSymLink()
        || !m_manager->store()->isManagedBookDirectory(bookDirectory()))
        return false;
    QString path = bookDirectory();
    const auto parts = relativePath.split(QLatin1Char('/'));
    for (const auto &part : parts) {
        path = QDir(path).filePath(part);
        if (QFileInfo(path).isSymLink())
            return false;
    }
    const QFileInfo file(path);
    return !file.exists() || (file.isFile() && isPathInside(path, bookDirectory()));
}

bool DocumentSession::validateContentGeometry(const Annotation &annotation, QString *error) const
{
    const QSizeF page = view()->layout().pageSizePt(annotation.pageIndex);
    if (page.isEmpty() || !annotationFitsPage(annotation, page)) {
        if (error)
            *error = annotation.isContentType()
                ? tr("内容标注超出页面，或图片资源路径不安全。")
                : tr("标注超出页面边界：%1").arg(annotation.id);
        return false;
    }
    if (!annotation.isContentType())
        return true;
    if (annotation.type == AnnotationType::Image && !safeAnnotationAsset(annotation.content.asset)) {
        if (error)
            *error = tr("内容标注超出页面，或图片资源路径不安全。");
        return false;
    }
    Annotation validated;
    return Annotation::fromJson(annotation.toJson(), &validated, error);
}

QByteArray DocumentSession::annotationImageBytes(const QString &relativePath) const
{
    if (!safeAnnotationAsset(relativePath))
        return {};
    QFile file(QDir(bookDirectory()).filePath(relativePath));
    if (!file.open(QIODevice::ReadOnly) || file.size() > AnnotationImage::MaxBytes)
        return {};
    return file.read(AnnotationImage::MaxBytes + 1);
}

QImage DocumentSession::annotationImage(const QString &relativePath)
{
    if (const auto *cached = m_annotationImages.object(relativePath)) {
        PerformanceTrace::count("annotation_image_hits");
        return *cached;
    }
    PerformanceTrace::count("annotation_image_misses");
    PerformanceTimer decode("annotation_image_read_decode");
    const QByteArray bytes = annotationImageBytes(relativePath);
    auto image = AnnotationImage::decode(bytes, 2048);
    decode.finish();
    if (image.isNull())
        qWarning().noquote() << tr("图片资源缺失或损坏") << m_book.id << relativePath;
    m_annotationImages.insert(relativePath, new QImage(image), qMax(1, int(image.sizeInBytes() / 1024)));
    if (PerformanceTrace::current()) {
        PerformanceTrace::observe("annotation_image_input_bytes", bytes.size());
        PerformanceTrace::observe("annotation_image_decoded_width_px", image.width());
        PerformanceTrace::observe("annotation_image_decoded_height_px", image.height());
        PerformanceTrace::observe("annotation_image_cache_entries", m_annotationImages.size());
        PerformanceTrace::observe("annotation_image_cache_kib", m_annotationImages.totalCost());
        PerformanceTrace::observe("annotation_image_cache_limit_kib", m_annotationImages.maxCost());
    }
    return image;
}

QString DocumentSession::importAnnotationImage(const QByteArray &bytes, QSize *size, QString *error)
{
    if (!checkReadingWrite(error))
        return {};
    const QImage image = AnnotationImage::decode(bytes);
    const QByteArray png = AnnotationImage::png(image);
    if (png.isEmpty()) {
        if (error)
            *error = tr("图片无效或超出尺寸、像素数或 20 MiB 限制。");
        return {};
    }
    QString relative;
    if (!writeAsset(QStringLiteral("annotation-image"), QStringLiteral("png"), png, &relative, error))
        return {};
    if (size)
        *size = image.size();
    return relative;
}

void DocumentSession::discardUnpublishedAnnotationImage(const QString &relativePath)
{
    if (relativePath.startsWith(QLatin1String("assets/annotation-image-"))
        && !m_annotationAssets.contains(relativePath) && safeAnnotationAsset(relativePath)) {
        m_annotationImages.remove(relativePath);
        QFile::remove(QDir(bookDirectory()).filePath(relativePath));
    }
}

void DocumentSession::invalidateAnnotationImage(const QString &relativePath)
{
    if (relativePath.isEmpty())
        m_annotationImages.clear();
    else
        m_annotationImages.remove(relativePath);
    if (view())
        view()->viewport()->update();
}

QByteArray DocumentSession::annotationsFingerprint() const
{
    PerformanceTimer hash("reading_fingerprint");
    const QString path = QDir(bookDirectory()).filePath(QStringLiteral("annotations.json"));
    return QFileInfo(path).isSymLink() ? QByteArray() : sha256File(path);
}

} // namespace pano
