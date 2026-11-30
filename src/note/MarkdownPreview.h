#pragma once

#include <QTextBrowser>
#include <QTimer>

#include "note/MarkdownRenderer.h"

namespace pano {

// Read-only rich-text preview of a Markdown note. Math is rendered locally and
// local images are embedded as document resources; the preview never edits the
// Markdown source.
class MarkdownPreview : public QTextBrowser
{
    Q_OBJECT

public:
    explicit MarkdownPreview(QWidget *parent = nullptr);

    void setNoteMarkdown(const QString &markdown, const QString &baseDirectory);
    void setRenderedMarkdown(const MarkdownRenderResult &rendered, const QString &markdown,
                             const QString &baseDirectory);
    void setSearchQuery(const QString &query);
    QString searchQuery() const { return m_searchQuery; }
    int searchMatchCount() const;
    bool findNextSearchMatch(bool forward = true);
    QString baseDirectory() const { return m_baseDirectory; }

protected:
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyDocumentStyle();
    void applySearchHighlight();

    QString m_baseDirectory;
    QString m_lastMarkdown;
    QString m_searchQuery;
    QTimer *m_reflowTimer = nullptr;
    int m_lastReflowWidth = 0;
};

} // namespace pano
