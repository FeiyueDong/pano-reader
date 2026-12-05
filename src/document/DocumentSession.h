#pragma once

#include <QCache>
#include <QImage>
#include <QSet>

#include <QByteArray>
#include <functional>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>

#include "annotation/Annotation.h"
#include "common/LibraryTypes.h"
#include "document/BookmarkStore.h"
#include "note/NoteModel.h"
#include "note/NoteTree.h"

class QTimer;

namespace pano {

class LibraryManager;
class PdfView;
struct VerifiedPdfSource;
class SettingsManager;
class ToolPresets;
class ReaderWorkspace;

// A note editor draft. It is deliberately separate from the formal NoteModel:
// nothing here is published until the whole reading-data file has been written
// successfully.
struct NoteDraft
{
    QString noteId;
    QString title;
    QString markdown;
    QString annotationId;
    QString parentGroupId;
    bool isNew = false;
    bool createNotePoint = false;
    // Field-level optimistic concurrency for an existing note.  A field the
    // user did not touch must not overwrite a formal change made meanwhile.
    bool hasBaseline = false;
    QString baselineTitle;
    QString baselineMarkdown;
    int pageIndex = -1;
    QPointF pagePoint;
    AnnotationStyle notePointStyle;
};

// One open book: owns the reader widget, the annotation document and the
// debounced persistence policy. A session exists once per book and is flushed
// before its tab is destroyed or the library is switched.
class DocumentSession : public QObject
{
    Q_OBJECT

public:
    DocumentSession(LibraryManager *manager, const BookInfo &book, SettingsManager *settings,
                    QObject *parent = nullptr);
    ~DocumentSession() override;

    bool load(QString *errorMessage);
    bool loadVerified(VerifiedPdfSource source, QString *errorMessage);
    bool saveNow(QString *errorMessage = nullptr);
    void setUpgradeConfirmation(std::function<bool()> confirm) { m_confirmUpgrade = std::move(confirm); }
    QImage annotationImage(const QString &relativePath);
    qsizetype annotationImageCacheEntries() const { return m_annotationImages.size(); }
    qsizetype annotationImageCacheKiB() const { return m_annotationImages.totalCost(); }
    qsizetype annotationImageCacheLimitKiB() const { return m_annotationImages.maxCost(); }
    QByteArray annotationImageBytes(const QString &relativePath) const;
    QString importAnnotationImage(const QByteArray &bytes, QSize *size, QString *error);
    void discardUnpublishedAnnotationImage(const QString &relativePath);
    void flush();

    bool isDirty() const { return m_dirty || m_bookmarkStore.isDirty(); }
    bool canEditReadingData() const { return m_readingProtection.isEmpty(); }
    QString readingProtection() const { return m_readingProtection; }
    void invalidateAnnotationImage(const QString &relativePath = {});
    bool isLoaded() const { return m_loaded; }
    QString bookId() const { return m_book.id; }
    QString title() const { return m_book.title; }
    BookInfo book() const { return m_book; }
    PdfView *view() const;
    ReaderWorkspace *workspace() const { return m_workspace; }
    SettingsManager *settings() const { return m_settings; }
    ToolPresets *toolPresets() const;
    BookmarkStore *bookmarks() { return &m_bookmarkStore; }
    const QString &bookmarkError() const { return m_bookmarkError; }
    bool saveBookmarks(QString *errorMessage = nullptr);

    NoteModel *notes() { return &m_notes; }
    const NoteModel *notes() const { return &m_notes; }
    NoteTree &noteTree() { return m_noteTree; }
    const NoteTree &noteTree() const { return m_noteTree; }
    const Note *noteForAnnotation(const QString &annotationId) const;
    const Annotation *annotationForNote(const QString &noteId) const;
    bool hasLinkedNote(const QString &annotationId) const;
    const Note *note(const QString &noteId) const;

    bool commitNoteDraft(const NoteDraft &draft, QString *noteId, QString *errorMessage);
    bool deleteAnnotationAndNote(const QString &annotationId, QString *errorMessage);
    bool createNote(Note note, const QString &parentGroupId, QString *noteId,
                    QString *errorMessage);
    bool updateNote(const Note &note, QString *errorMessage);
    bool deleteNote(const QString &noteId, bool removeNotePoint, QString *errorMessage);
    bool deleteAnnotationKeepingNote(const QString &annotationId, QString *errorMessage);
    bool linkNoteToAnnotation(const QString &noteId, const QString &annotationId,
                              QString *errorMessage);
    bool unlinkNote(const QString &noteId, QString *errorMessage);
    bool createGroup(const QString &parentGroupId, const QString &title, QString *groupId,
                     QString *errorMessage);
    bool renameGroup(const QString &groupId, const QString &title, QString *errorMessage);
    bool moveTreeNode(const QString &nodeId, const QString &newParentId, QString *errorMessage);
    bool moveTreeNodeUp(const QString &nodeId, QString *errorMessage);
    bool moveTreeNodeDown(const QString &nodeId, QString *errorMessage);
    bool deleteGroup(const QString &groupId, bool promoteChildren, QString *errorMessage);
    void restoreReadingSnapshot(const QVector<Annotation> &annotations,
                                const QVector<Note> &notes, const NoteTree &tree);
    void notifyReadingDataChanged();
    QString assetsDirectory() const;
    QString libraryDirectory() const;
    QString bookDirectory() const;

    bool writeAsset(const QString &prefix, const QString &extension, const QByteArray &bytes,
                    QString *relativePath, QString *errorMessage);
    void discardDraftAssets(const QStringList &relativePaths);

    ReadingState readingState() const;
    const QString &readingPositionSaveError() const { return m_readingPositionSaveError; }
    QStringList readingSaveWarnings() const;
    void setZoomMode(ZoomMode mode);
    void setAutosaveSeconds(int seconds);
    ZoomMode zoomMode() const { return m_zoomMode; }
    void noteActivity();

signals:
    void dirtyChanged(bool dirty);
    void titleChanged(const QString &title);
    void statusMessage(const QString &message);
    void saveFailed(const QString &message);
    void readingSaveWarningsChanged();
    void readingDataChanged();

private slots:
    void markDirty();
    void scheduleAutosave();
    void autosave();
    void onPageChanged(int pageIndex);
    void onZoomChanged(qreal zoom);
    void onRotationChanged(int degrees);
    void scheduleReadingSave();

private:
    bool loadImpl(VerifiedPdfSource source, QString *errorMessage);
    bool loadReadingModels(QString *error);
    bool checkReadingWrite(QString *error) const;
    bool prepareReadingEdit(QString *error);
    bool commitReadingEdit(const QString &undoText, const std::function<bool(QString *)> &mutation, QString *errorMessage);
    bool validateReadingModels(const QVector<Annotation> &annotations, const NoteModel &notes,
                               const NoteTree &tree, QString *errorMessage) const;
    void restoreReadingModels(const QVector<Annotation> &annotations, const QVector<Note> &notes,
                              const NoteTree &tree);
    void saveReadingState();
    QByteArray annotationsFingerprint() const;
    bool saveReadingData(const QJsonArray &annotations, const QJsonArray &notes,
                         const QJsonArray &tree, QString *error);
    bool safeAnnotationAsset(const QString &relativePath) const;
    bool validateContentGeometry(const Annotation &annotation, QString *error) const;

    QString m_readingProtection;
    QString m_readingPositionSaveError;
    QString m_historySaveError;
    int m_annotationSchema = 0;
    QString m_schemaBackup;
    std::function<bool()> m_confirmUpgrade;
    QCache<QString, QImage> m_annotationImages{32768}; // KiB
    QSet<QString> m_annotationAssets;


    LibraryManager *m_manager = nullptr;
    SettingsManager *m_settings = nullptr;
    BookInfo m_book;
    ReaderWorkspace *m_workspace = nullptr;
    QTimer *m_autosaveTimer = nullptr;
    QTimer *m_maxTimer = nullptr;
    QTimer *m_readingTimer = nullptr;
    bool m_loaded = false;
    bool m_dirty = false;
    bool m_loading = false;
    bool m_autosaveActive = false;
    ZoomMode m_zoomMode = ZoomMode::Fixed;
    int m_autosaveDelayMs = 2000;
    QByteArray m_annotationsFingerprint;
    BookmarkStore m_bookmarkStore;
    QString m_bookmarkError;
    NoteModel m_notes;
    NoteTree m_noteTree;
    bool m_restoringReadingData = false;
};

} // namespace pano
