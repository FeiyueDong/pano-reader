#include "app/NoteEditDialog.h"

#include "app/IconManager.h"
#include "common/TimeUtils.h"

#include <QApplication>
#include <QBuffer>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QImage>
#include <QKeyEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

#include <QFile>
#include <QFileInfo>

#include "annotation/Annotation.h"
#include "document/DocumentSession.h"
#include "note/MarkdownPreview.h"
#include "note/MarkdownEscaping.h"
#include "note/MarkdownRenderer.h"
#include "reader/PdfView.h"

namespace pano {

namespace {

// QPlainTextEdit normally discards the rich-text flavour of a paste. Keep the
// Markdown source contract by converting pasted HTML through Qt's Markdown
// export instead of silently inserting flattened text.
class MarkdownPlainTextEdit : public QPlainTextEdit
{
public:
    explicit MarkdownPlainTextEdit(QWidget *parent = nullptr)
        : QPlainTextEdit(parent)
    {
    }

    std::function<void(const QImage &)> onImagePasted;

protected:
    void insertFromMimeData(const QMimeData *source) override
    {
        if (source && source->hasImage()) {
            const QImage image = qvariant_cast<QImage>(source->imageData());
            if (!image.isNull() && onImagePasted) {
                onImagePasted(image);
                return;
            }
        }
        if (source && source->hasHtml()) {
            QTextDocument document;
            document.setHtml(source->html());
            const QString markdown = document.toMarkdown(QTextDocument::MarkdownDialectGitHub).trimmed();
            if (!markdown.isEmpty()) {
                insertPlainText(markdown);
                return;
            }
        }
        QPlainTextEdit::insertFromMimeData(source);
    }
};

// Lightweight syntax hints only. The Markdown renderer remains the authority for
// structure; the highlighter must never drive persistence or preview.
class MarkdownHighlighter : public QSyntaxHighlighter
{
public:
    explicit MarkdownHighlighter(QTextDocument *document)
        : QSyntaxHighlighter(document)
    {
        QTextCharFormat heading;
        heading.setForeground(QColor(QStringLiteral("#2f6fed")));
        heading.setFontWeight(QFont::DemiBold);
        QTextCharFormat markup;
        markup.setForeground(QColor(QStringLiteral("#8b5e34")));
        QTextCharFormat code;
        code.setForeground(QColor(QStringLiteral("#a33a5a")));
        code.setFontFamilies({QStringLiteral("DejaVu Sans Mono")});
        QTextCharFormat math;
        math.setForeground(QColor(QStringLiteral("#246b55")));
        math.setFontWeight(QFont::DemiBold);

        m_rules.append({QRegularExpression(QStringLiteral("^#{1,6}\\s+.*$")), heading});
        m_rules.append({QRegularExpression(QStringLiteral("\\*\\*[^*]+\\*\\*")), markup});
        m_rules.append({QRegularExpression(QStringLiteral("(^|[^*])\\*[^*]+\\*")), markup});
        m_rules.append({QRegularExpression(QStringLiteral("`[^`]+`")), code});
        m_rules.append({QRegularExpression(QStringLiteral("\\$[^$]+\\$")), math});
        m_rules.append({QRegularExpression(QStringLiteral("^>.*$")), markup});
        m_rules.append({QRegularExpression(QStringLiteral("^[-*+]\\s+")), markup});
        m_rules.append({QRegularExpression(QStringLiteral("^\\d+\\.\\s+")), markup});
    }

protected:
    void highlightBlock(const QString &text) override
    {
        for (const Rule &rule : m_rules) {
            QRegularExpressionMatchIterator it = rule.pattern.globalMatch(text);
            while (it.hasNext()) {
                const QRegularExpressionMatch match = it.next();
                setFormat(match.capturedStart(), match.capturedLength(), rule.format);
            }
        }
    }

private:
    struct Rule { QRegularExpression pattern; QTextCharFormat format; };
    QList<Rule> m_rules;
};

} // namespace

NoteEditDialog::NoteEditDialog(DocumentSession *session, QWidget *parent)
    : QDialog(parent)
    , m_session(session)
{
    setWindowTitle(tr("编辑笔记[*]"));
    setModal(false);
    setMinimumSize(760, 520);
    resize(1040, 760);
    QSettings settings;
    const QByteArray geometry = settings.value(QStringLiteral("noteEditor/geometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);

    auto *layout = new QVBoxLayout(this);
    m_headerLabel = new QLabel(tr("新建笔记"), this);
    QFont headerFont = m_headerLabel->font();
    headerFont.setBold(true);
    m_headerLabel->setFont(headerFont);
    layout->addWidget(m_headerLabel);

    auto *linkRow = new QHBoxLayout;
    m_linkLabel = new QLabel(this);
    m_linkLabel->setWordWrap(true);
    m_linkLabel->setEnabled(false);
    m_locateButton = new QPushButton(tr("定位原文"), this);
    m_locateButton->setObjectName(QStringLiteral("noteLocateButton"));
    m_locateButton->setFocusPolicy(Qt::NoFocus);
    linkRow->addWidget(m_linkLabel, 1);
    linkRow->addWidget(m_locateButton);
    layout->addLayout(linkRow);
    connect(m_locateButton, &QPushButton::clicked, this, [this] {
        if (!m_note.annotationId.isEmpty() && m_session)
            m_session->view()->revealAnnotation(m_note.annotationId);
    });

    auto *form = new QFormLayout;
    m_titleEdit = new QLineEdit(this);
    m_titleEdit->setPlaceholderText(tr("笔记标题"));
    form->addRow(tr("标题"), m_titleEdit);
    layout->addLayout(form);

    auto *formatBar = new QToolBar(this);
    formatBar->setObjectName(QStringLiteral("noteFormatToolBar"));
    formatBar->setIconSize(QSize(18, 18));
    formatBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto addFormatButton = [&](const QString &text, const QString &iconName,
                               const QString &prefix, const QString &suffix) {
        QAction *action = formatBar->addAction(IconManager::instance()->icon(iconName), text);
        action->setToolTip(text);
        connect(action, &QAction::triggered, this, [this, prefix, suffix] {
            QTextCursor cursor = m_editor->textCursor();
            const QString selected = cursor.selectedText();
            cursor.insertText(prefix + (selected.isEmpty() ? QStringLiteral("文本") : selected) + suffix);
            m_editor->setTextCursor(cursor);
            m_editor->setFocus();
        });
    };
    addFormatButton(tr("标题"), QStringLiteral("heading-1"), QStringLiteral("## "), QString());
    addFormatButton(tr("加粗"), QStringLiteral("bold"), QStringLiteral("**"), QStringLiteral("**"));
    addFormatButton(tr("斜体"), QStringLiteral("italic"), QStringLiteral("*"), QStringLiteral("*"));
    addFormatButton(tr("列表"), QStringLiteral("list"), QStringLiteral("- "), QString());
    addFormatButton(tr("代码"), QStringLiteral("code"), QStringLiteral("`"), QStringLiteral("`"));
    formatBar->addSeparator();
    addFormatButton(tr("公式"), QStringLiteral("sigma"), QStringLiteral("$"), QStringLiteral("$"));
    auto *moreButton = new QToolButton(this);
    moreButton->setText(tr("更多"));
    moreButton->setPopupMode(QToolButton::InstantPopup);
    auto *moreMenu = new QMenu(moreButton);
    auto addMore = [&](const QString &text, const QString &prefix, const QString &suffix,
                       const QString &placeholder) {
        QAction *action = moreMenu->addAction(text);
        connect(action, &QAction::triggered, this, [this, prefix, suffix, placeholder] {
            QTextCursor cursor = m_editor->textCursor();
            const QString selected = cursor.selectedText();
            cursor.insertText(prefix + (selected.isEmpty() ? placeholder : selected) + suffix);
            m_editor->setTextCursor(cursor);
            m_editor->setFocus();
        });
    };
    addMore(tr("删除线"), QStringLiteral("~~"), QStringLiteral("~~"), tr("文本"));
    addMore(tr("有序列表"), QStringLiteral("1. "), QString(), tr("条目"));
    addMore(tr("引用"), QStringLiteral("> "), QString(), tr("引用内容"));
    addMore(tr("分隔线"), QStringLiteral("\n---\n"), QString(), QString());
    addMore(tr("链接"), QStringLiteral("["), QStringLiteral("](https://)"), tr("链接文字"));
    addMore(tr("表格"), QStringLiteral("\n| 列1 | 列2 |\n| --- | --- |\n| 内容 | 内容 |\n"),
            QString(), QString());
    addMore(tr("代码块"), QStringLiteral("```\n"), QStringLiteral("\n```"), tr("代码"));
    moreButton->setMenu(moreMenu);
    formatBar->addWidget(moreButton);
    auto *smallerButton = new QPushButton(QStringLiteral("A-"), this);
    auto *largerButton = new QPushButton(QStringLiteral("A+"), this);
    smallerButton->setFocusPolicy(Qt::NoFocus);
    largerButton->setFocusPolicy(Qt::NoFocus);
    smallerButton->setToolTip(tr("减小编辑与预览字号"));
    largerButton->setToolTip(tr("增大编辑与预览字号"));
    formatBar->addSeparator();
    formatBar->addWidget(smallerButton);
    formatBar->addWidget(largerButton);
    layout->addWidget(formatBar);

    auto *resourceBar = new QToolBar(this);
    resourceBar->setObjectName(QStringLiteral("noteResourceToolBar"));
    resourceBar->setIconSize(QSize(18, 18));
    auto *imageButton = new QToolButton(this);
    imageButton->setText(tr("插入图片"));
    imageButton->setIcon(IconManager::instance()->icon(QStringLiteral("image-plus")));
    imageButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    imageButton->setToolTip(tr("插入本地图片到笔记附件"));
    auto *captureButton = new QToolButton(this);
    captureButton->setText(tr("区域截图"));
    captureButton->setIcon(IconManager::instance()->icon(QStringLiteral("scan")));
    captureButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    captureButton->setToolTip(tr("截取 PDF 区域并插入"));
    resourceBar->addWidget(imageButton);
    resourceBar->addWidget(captureButton);
    resourceBar->addSeparator();
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("在预览中查找"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setMaximumWidth(220);
    m_searchEdit->setAccessibleName(tr("在笔记预览中查找"));
    resourceBar->addWidget(m_searchEdit);
    auto *findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, [this] {
        if (m_modeCombo && m_modeCombo->currentIndex() == 0)
            m_modeCombo->setCurrentIndex(1);
        m_searchEdit->setFocus(Qt::ShortcutFocusReason);
        m_searchEdit->selectAll();
    });
    m_modeCombo = new QComboBox(this);
    m_modeCombo->addItems({tr("仅编辑"), tr("分栏"), tr("仅预览")});
    m_modeCombo->setObjectName(QStringLiteral("noteModeCombo"));
    resourceBar->addWidget(m_modeCombo);
    layout->addWidget(resourceBar);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    auto *editor = new MarkdownPlainTextEdit(m_splitter);
    m_editor = editor;
    m_editor->setPlaceholderText(tr("Markdown 内容；可以留空。"));
    m_preview = new MarkdownPreview(m_splitter);
    m_preview->setMinimumWidth(260);
    m_splitter->addWidget(m_editor);
    m_splitter->addWidget(m_preview);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 2);
    {
        QSettings settings;
        const QByteArray splitterState = settings.value(QStringLiteral("noteEditor/splitter")).toByteArray();
        if (!splitterState.isEmpty())
            m_splitter->restoreState(splitterState);
        else
            m_splitter->setSizes({560, 420});
    }
    layout->addWidget(m_splitter, 1);
    m_highlighter = new MarkdownHighlighter(m_editor->document());
    editor->onImagePasted = [this](const QImage &image) { insertImageData(image); };
    applyFontRoles();

    m_renderStatus = new QLabel(this);
    m_renderStatus->setWordWrap(true);
    m_renderStatus->setEnabled(false);
    layout->addWidget(m_renderStatus);

    auto *buttons = new QHBoxLayout;
    m_saveButton = new QPushButton(tr("保存并继续"), this);
    m_okButton = new QPushButton(tr("确定"), this);
    auto *cancel = new QPushButton(tr("取消"), this);
    buttons->addStretch(1);
    buttons->addWidget(m_saveButton);
    buttons->addWidget(m_okButton);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(250);
    connect(m_previewTimer, &QTimer::timeout, this, &NoteEditDialog::refreshPreview);

    auto adjustFont = [this](int delta) {
        QFont font = m_editor->font();
        const int size = qBound(8, font.pointSize() + delta, 32);
        font.setPointSize(size);
        m_editor->setFont(font);
        if (m_preview)
            m_preview->setFont(font);
        QSettings settings;
        settings.setValue(QStringLiteral("noteEditor/fontSize"), size);
    };
    connect(smallerButton, &QPushButton::clicked, this, [adjustFont] { adjustFont(-1); });
    connect(largerButton, &QPushButton::clicked, this, [adjustFont] { adjustFont(1); });
    connect(imageButton, &QPushButton::clicked, this, &NoteEditDialog::imageRequested);
    connect(captureButton, &QPushButton::clicked, this, &NoteEditDialog::captureRequested);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (m_preview)
            m_preview->setSearchQuery(text);
    });
    connect(m_saveButton, &QPushButton::clicked, this, [this] {
        QString error;
        if (saveInternal(false, &error))
            setWindowTitle(tr("编辑笔记[*]"));
        else if (!error.isEmpty())
            QMessageBox::warning(this, tr("保存失败"), error);
    });
    connect(m_okButton, &QPushButton::clicked, this, [this] {
        QString error;
        if (saveInternal(true, &error))
            return;
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("保存失败"), error);
    });
    connect(cancel, &QPushButton::clicked, this, &NoteEditDialog::requestClose);
    auto *shortcut = new QShortcut(QKeySequence::Save, this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] {
        QString error;
        if (!saveInternal(false, &error) && !error.isEmpty())
            QMessageBox::warning(this, tr("保存失败"), error);
    });

    {
        QSettings settings;
        const int savedFont = settings.value(QStringLiteral("noteEditor/fontSize"), 0).toInt();
        if (savedFont >= 8 && savedFont <= 32) {
            QFont font = m_editor->font();
            font.setPointSize(savedFont);
            m_editor->setFont(font);
            m_preview->setFont(font);
        }
    }
    connect(m_modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &NoteEditDialog::applyMode);
    {
        QSettings settings;
        const int fallbackMode = qApp->property("panoDefaultEditorMode").toInt();
        const int mode = settings.value(QStringLiteral("noteEditor/mode"), fallbackMode).toInt();
        m_modeCombo->setCurrentIndex(qBound(0, mode, 2));
    }
    connect(m_titleEdit, &QLineEdit::textChanged, this, [this] { m_dirty = true; });
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this] {
        m_dirty = true;
        schedulePreview();
    });
}

bool NoteEditDialog::confirmSwitchTarget(const QString &targetNoteId)
{
    if (!isVisible() || !m_dirty || m_note.id.isEmpty() || m_note.id == targetNoteId)
        return true;
    const QMessageBox::StandardButton result = QMessageBox::question(
        this, tr("切换编辑目标"), tr("当前笔记有未保存的修改。保存后再切换吗？"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (result == QMessageBox::Cancel)
        return false;
    if (result == QMessageBox::Save) {
        QString error;
        if (!saveInternal(false, &error)) {
            if (!error.isEmpty())
                QMessageBox::warning(this, tr("保存失败"), error);
            return false;
        }
        return true;
    }
    m_dirty = false;
    m_createNotePoint = false;
    cleanupDraftAssets();
    return true;
}

bool NoteEditDialog::openNewNote(const QString &parentGroupId, const QString &annotationId)
{
    if (!confirmSwitchTarget(QString()))
        return false;
    m_closedEmitted = false;
    m_note = Note();
    m_note.id = newNoteId();
    m_note.title = QStringLiteral("未命名笔记");
    m_note.annotationId = annotationId;
    m_note.createdAt = nowIsoUtc();
    m_note.modifiedAt = m_note.createdAt;
    m_baselineTitle.clear();
    m_baselineMarkdown.clear();
    m_parentGroupId = parentGroupId;
    m_pendingPageIndex = -1;
    m_createNotePoint = false;
    m_isNew = true;
    m_dirty = true;
    if (m_session && !annotationId.isEmpty()) {
        if (const Annotation *annotation = m_session->view()->annotations()->find(annotationId)) {
            const QString excerpt = annotation->text.trimmed();
            if (!excerpt.isEmpty()) {
                m_note.markdown = MarkdownText::quoteBlock(excerpt) + QStringLiteral("\n\n");
            }
        }
    }
    loadEditorContent();
    updateHeader();
    refreshPreview();
    show();
    raise();
    activateWindow();
    m_titleEdit->selectAll();
    m_titleEdit->setFocus();
    return true;
}

void NoteEditDialog::openNewNoteAtPoint(const QString &parentGroupId, int pageIndex,
                                        const QPointF &pagePoint, const AnnotationStyle &style)
{
    if (!openNewNote(parentGroupId))
        return;
    m_createNotePoint = true;
    m_pendingPageIndex = pageIndex;
    m_pendingPagePoint = pagePoint;
    m_pendingPointStyle = style;
    updateHeader();
}

bool NoteEditDialog::openExistingNote(const QString &noteId)
{
    if (isVisible() && m_note.id == noteId) {
        show();
        raise();
        activateWindow();
        return true;
    }
    if (!confirmSwitchTarget(noteId))
        return false;
    // Saving the previous draft can republish NoteModel.  Resolve the target
    // only after that transaction, by stable ID, and copy it immediately.
    const Note *value = m_session ? m_session->note(noteId) : nullptr;
    if (!value) {
        QMessageBox::warning(this, tr("编辑笔记"), tr("笔记已不存在。"));
        return false;
    }
    m_closedEmitted = false;
    m_note = *value;
    m_baselineTitle = value->title;
    m_baselineMarkdown = value->markdown;
    m_parentGroupId.clear();
    m_pendingPageIndex = -1;
    m_createNotePoint = false;
    m_isNew = false;
    m_dirty = false;
    loadEditorContent();
    updateHeader();
    refreshPreview();
    show();
    raise();
    activateWindow();
    m_editor->setFocus();
    return true;
}

void NoteEditDialog::applyFontRoles()
{
    const int editorPt = qApp->property("panoEditorFontPt").toInt();
    if (m_editor) {
        QFont editorFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if (editorPt > 0)
            editorFont.setPointSize(editorPt);
        m_editor->setFont(editorFont);
    }
    const int readPt = qApp->property("panoReadFontPt").toInt();
    if (m_preview && readPt > 0) {
        QFont previewFont = m_preview->font();
        previewFont.setPointSize(readPt);
        m_preview->setFont(previewFont);
    }
}

void NoteEditDialog::updateHeader()
{
    m_headerLabel->setText(m_isNew ? tr("新建笔记") : tr("编辑笔记 · %1").arg(m_note.displayTitle()));
    m_titleEdit->blockSignals(true);
    m_titleEdit->setText(m_note.title);
    m_titleEdit->blockSignals(false);
    const Annotation *annotation = m_session && !m_note.annotationId.isEmpty()
                                       ? m_session->view()->annotations()->find(m_note.annotationId)
                                       : nullptr;
    if (annotation) {
        m_linkLabel->setText(tr("关联：%1 · 第 %2 页")
                                 .arg(annotationTypeDisplayName(annotation->type))
                                 .arg(annotation->pageIndex + 1));
        m_locateButton->setEnabled(true);
    } else if (!m_note.annotationId.isEmpty()) {
        m_linkLabel->setText(tr("关联的标注已不存在；保存时将解除关联。"));
        m_locateButton->setEnabled(false);
    } else {
        m_linkLabel->setText(tr("独立笔记（未关联标注）"));
        m_locateButton->setEnabled(false);
    }
    setWindowModified(m_dirty);
}

void NoteEditDialog::loadEditorContent()
{
    m_editor->blockSignals(true);
    m_editor->setPlainText(m_note.markdown);
    m_editor->blockSignals(false);
}

void NoteEditDialog::schedulePreview()
{
    // In "edit only" mode the preview is hidden; do not decode every image
    // and re-render the whole document on each editing pause. applyMode()
    // refreshes the preview as soon as it becomes visible again.
    if (m_previewTimer && m_preview && m_preview->isVisible())
        m_previewTimer->start();
}

void NoteEditDialog::refreshPreview()
{
    if (!m_preview || !m_session)
        return;
    const QString markdown = m_editor->toPlainText();
    const qreal base = m_preview ? m_preview->font().pointSizeF() : 11.0;
    const MarkdownRenderResult result = MarkdownRenderer::render(
        markdown, m_session->bookDirectory(),
        base > 0.0 ? base : 11.0, palette().color(QPalette::Text));
    QScrollBar *scroll = m_preview->verticalScrollBar();
    const int oldValue = scroll->value();
    const int oldMaximum = scroll->maximum();
    const qreal ratio = oldMaximum > 0 ? qreal(oldValue) / qreal(oldMaximum) : 0.0;
    m_preview->setRenderedMarkdown(result, markdown, m_session->bookDirectory());
    QTimer::singleShot(0, m_preview, [scroll, ratio] {
        scroll->setValue(qRound(ratio * scroll->maximum()));
    });
    m_preview->setSearchQuery(m_searchEdit ? m_searchEdit->text() : QString());

    QStringList status;
    if (result.mathFailures > 0)
        status.append(tr("公式失败 %1（已保留源文本）").arg(result.mathFailures));
    if (!result.warnings.isEmpty())
        status.append(result.warnings.first());
    m_renderStatus->setText(status.join(QStringLiteral(" · ")));
    m_renderStatus->setToolTip(result.warnings.join(QLatin1Char('\n')));
}

bool NoteEditDialog::saveInternal(bool closeAfter, QString *errorMessage)
{
    if (!m_session) {
        if (errorMessage)
            *errorMessage = QStringLiteral("会话不可用。");
        return false;
    }
    if (!m_dirty && !m_createNotePoint) {
        if (closeAfter)
            accept();
        return true;
    }
    NoteDraft draft;
    draft.noteId = m_note.id;
    draft.title = m_titleEdit->text().trimmed();
    if (draft.title.isEmpty())
        draft.title = QStringLiteral("未命名笔记");
    draft.markdown = m_editor->toPlainText();
    draft.parentGroupId = m_parentGroupId;
    draft.isNew = m_isNew;
    draft.hasBaseline = !m_isNew;
    draft.baselineTitle = m_baselineTitle;
    draft.baselineMarkdown = m_baselineMarkdown;
    draft.createNotePoint = m_createNotePoint;
    draft.pageIndex = m_pendingPageIndex;
    draft.pagePoint = m_pendingPagePoint;
    draft.notePointStyle = m_pendingPointStyle;
    // New notes carry the requested relation. Existing notes submit only the
    // edited title/body; DocumentSession reads the current formal link.
    if (m_isNew)
        draft.annotationId = m_note.annotationId;

    QString localError;
    QString committedId;
    if (!m_session->commitNoteDraft(draft, &committedId, &localError)) {
        if (errorMessage)
            *errorMessage = localError.isEmpty() ? QStringLiteral("保存笔记失败。") : localError;
        return false;
    }
    const bool wasNew = m_isNew;
    QString committedTitle = draft.title;
    QString committedMarkdown = draft.markdown;
    if (const Note *committed = m_session->note(committedId)) {
        committedTitle = committed->title;
        committedMarkdown = committed->markdown;
        m_note.title = committed->title;
        m_note.markdown = committed->markdown;
        m_note.annotationId = committed->annotationId;
        m_note.modifiedAt = committed->modifiedAt;
    } else {
        m_note.title = draft.title;
        m_note.markdown = draft.markdown;
        m_note.modifiedAt = nowIsoUtc();
    }
    m_note.id = committedId;
    m_baselineTitle = committedTitle;
    m_baselineMarkdown = committedMarkdown;
    if (m_editor->toPlainText() != committedMarkdown) {
        const int position = m_editor->textCursor().position();
        {
            const QSignalBlocker blocker(m_editor);
            m_editor->setPlainText(committedMarkdown);
        }
        QTextCursor cursor = m_editor->textCursor();
        cursor.setPosition(qBound(0, position, committedMarkdown.size()));
        m_editor->setTextCursor(cursor);
    }
    // The committed text may differ from what was typed (for example the
    // session normalises an untouched field); refresh the preview and status
    // so they never show stale pre-save content.
    refreshPreview();
    if (wasNew || m_titleEdit->text() != committedTitle)
        updateHeader();
    m_isNew = false;
    m_createNotePoint = false;
    m_pendingPageIndex = -1;
    m_dirty = false;
    m_committedAssets.unite(m_draftAssets);
    m_draftAssets.clear();
    setWindowModified(false);
    updateHeader();
    emit saved(m_note.id);
    if (closeAfter) {
        m_closing = true;
        accept();
        m_closing = false;
    }
    return true;
}

void NoteEditDialog::insertMarkdown(const QString &text)
{
    if (text.isEmpty())
        return;
    QTextCursor cursor = m_editor->textCursor();
    cursor.movePosition(QTextCursor::End);
    if (!m_editor->toPlainText().isEmpty() && !m_editor->toPlainText().endsWith(QLatin1Char('\n')))
        cursor.insertText(QStringLiteral("\n"));
    cursor.insertText(text);
    m_editor->setTextCursor(cursor);
    m_dirty = true;
    show();
    raise();
    activateWindow();
    schedulePreview();
}

bool NoteEditDialog::commitIfDirty(QString *errorMessage)
{
    if (!m_dirty && !m_createNotePoint)
        return true;
    return saveInternal(false, errorMessage);
}

bool NoteEditDialog::prepareToClose(QString *errorMessage, QWidget *promptParent)
{
    if (!m_dirty && !m_createNotePoint)
        return true;
    // A note dialog whose parent workspace is on a background tab is hidden
    // together with that workspace.  Prompt through a visible window so an
    // unsaved draft can never be discarded just because the dialog is hidden.
    QWidget *parent = promptParent && promptParent->isVisible() ? promptParent : this;
    QString prompt = tr("关闭前如何处理未保存的笔记修改？");
    if (parent != this) {
        const QString title = m_titleEdit ? m_titleEdit->text().trimmed() : m_note.displayTitle();
        prompt = tr("笔记“%1”有未保存的修改，关闭前如何处理？")
                     .arg(title.isEmpty() ? QStringLiteral("未命名笔记") : title);
    }
    const QMessageBox::StandardButton result = QMessageBox::question(
        parent, tr("未保存的笔记"), prompt,
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (result == QMessageBox::Cancel)
        return false;
    if (result == QMessageBox::Discard) {
        m_dirty = false;
        m_createNotePoint = false;
        cleanupDraftAssets();
        reject();
        return true;
    }
    if (!saveInternal(false, errorMessage))
        return false;
    accept();
    return true;
}

void NoteEditDialog::cleanupDraftAssets()
{
    if (!m_session || m_draftAssets.isEmpty())
        return;
    m_session->discardDraftAssets(QStringList(m_draftAssets.begin(), m_draftAssets.end()));
    m_draftAssets.clear();
}

void NoteEditDialog::requestClose()
{
    if (!m_dirty && !m_createNotePoint) {
        reject();
        return;
    }
    const QMessageBox::StandardButton result = QMessageBox::question(
        this, tr("未保存的笔记"), tr("笔记有未保存的修改。"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (result == QMessageBox::Cancel)
        return;
    if (result == QMessageBox::Save) {
        QString error;
        if (!saveInternal(false, &error)) {
            if (!error.isEmpty())
                QMessageBox::warning(this, tr("保存失败"), error);
            return;
        }
    } else {
        m_dirty = false;
        m_createNotePoint = false;
        cleanupDraftAssets();
    }
    reject();
}

void NoteEditDialog::keyPressEvent(QKeyEvent *event)
{
    if (event && event->key() == Qt::Key_Escape) {
        requestClose();
        return;
    }
    QDialog::keyPressEvent(event);
}

void NoteEditDialog::closeEvent(QCloseEvent *event)
{
    QSettings settings;
    settings.setValue(QStringLiteral("noteEditor/geometry"), saveGeometry());
    if (m_splitter)
        settings.setValue(QStringLiteral("noteEditor/splitter"), m_splitter->saveState());
    if (m_closing || (!m_dirty && !m_createNotePoint)) {
        QDialog::closeEvent(event);
        return;
    }
    event->ignore();
    requestClose();
}

void NoteEditDialog::applyMode(int mode)
{
    const bool showEditor = mode != 2;
    const bool showPreview = mode != 0;
    if (m_editor)
        m_editor->setVisible(showEditor);
    if (m_preview)
        m_preview->setVisible(showPreview);
    if (m_splitter && showEditor && showPreview && m_splitter->sizes().value(0) <= 0)
        m_splitter->setSizes({560, 420});
    QSettings settings;
    settings.setValue(QStringLiteral("noteEditor/mode"), mode);
    if (showPreview)
        refreshPreview();
    if (showEditor)
        m_editor->setFocus();
}

void NoteEditDialog::done(int result)
{
    QSettings settings;
    settings.setValue(QStringLiteral("noteEditor/geometry"), saveGeometry());
    if (m_splitter)
        settings.setValue(QStringLiteral("noteEditor/splitter"), m_splitter->saveState());
    if (!m_closedEmitted) {
        m_closedEmitted = true;
        if (result != QDialog::Accepted) {
            // Rejecting the dialog discards the draft; clear its dirty state so
            // a later workspace close does not ask about an already closed draft.
            m_dirty = false;
            m_createNotePoint = false;
            cleanupDraftAssets();
        }
        QDialog::done(result);
        emit closed();
        return;
    }
    QDialog::done(result);
}

NoteEditDialog::~NoteEditDialog()
{
    cleanupDraftAssets();
}

void NoteEditDialog::insertAssetMarkdown(const QString &relativePath, const QString &altText)
{
    if (relativePath.isEmpty())
        return;
    m_draftAssets.insert(relativePath);
    insertMarkdown(QStringLiteral("![%1](%2)\n").arg(MarkdownText::escapeInline(altText), relativePath));
}

void NoteEditDialog::insertImageData(const QImage &image)
{
    if (image.isNull() || !m_session)
        return;
    if (!MarkdownRenderer::isUsableImageSize(image.width(), image.height())) {
        QMessageBox::warning(this, tr("插入图片失败"),
                             tr("图片尺寸或像素数超过限制（最长边 8000 像素，且不超过 4000 万像素）"));
        return;
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG"))
        return;
    QString relative;
    QString error;
    if (!m_session->writeAsset(QStringLiteral("image"), QStringLiteral("png"), bytes, &relative,
                               &error)) {
        QMessageBox::warning(this, tr("插入图片失败"), error);
        return;
    }
    insertAssetMarkdown(relative, tr("剪贴板图片"));
}

} // namespace pano
