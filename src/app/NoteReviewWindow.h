#pragma once

#include <QMainWindow>

#include "note/NoteDocumentBuilder.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QSplitter;
class QToolButton;

namespace pano {

class DocumentSession;
class MarkdownPreview;

// Read-only generated report viewer.  The Markdown source of every note stays
// authoritative; this window only displays a derived document and never writes
// generated text back into notes.
class NoteReviewWindow : public QMainWindow
{
    Q_OBJECT

public:
    NoteReviewWindow(DocumentSession *session, const NoteDocumentRange &range,
                     const QString &rangeName, QWidget *parent = nullptr);
    ~NoteReviewWindow() override;

    NoteDocumentRange range() const { return m_range; }
    QString rangeName() const { return m_rangeName; }
    bool isStale() const { return m_stale; }
    bool setRange(const NoteDocumentRange &range, const QString &rangeName);
    void markStale();
    bool refreshReport(bool userInitiated = true);
    static bool writeReportZip(DocumentSession *session, const NoteDocumentRange &range,
                               const QString &name, const QString &target, QString *error);
    static QString chooseReportZip(QWidget *parent, DocumentSession *session,
                                   const NoteDocumentRange &range, const QString &name);

signals:
    void statusMessage(const QString &message);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void buildUi();
    void populateToc(const NoteDocumentResult &result);
    void applySearch();
    void stepSearch(bool forward);
    void changeFontSize(int delta);
    void exportZip();
    void scrollToTocItem(class QListWidgetItem *item);
    void cleanupTemporaryReport();
    void updateStatus(const QString &extra = QString());

    DocumentSession *m_session = nullptr;
    NoteDocumentRange m_range;
    QString m_rangeName;
    MarkdownPreview *m_preview = nullptr;
    QListWidget *m_toc = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_searchLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QToolButton *m_tocButton = nullptr;
    QWidget *m_tocPanel = nullptr;
    QSplitter *m_splitter = nullptr;
    QString m_reportDirectory;
    QString m_temporaryDirectory;
    QString m_markdown;
    NoteDocumentResult m_result;
    int m_fontSize = 11;
    bool m_stale = false;
    bool m_refreshing = false;
};

} // namespace pano
