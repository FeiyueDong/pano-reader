#include "app/NoteReviewWindow.h"

#include "app/IconManager.h"
#include "document/DocumentSession.h"
#include "note/MarkdownPreview.h"
#include "note/NoteDocumentExporter.h"

#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>

namespace pano {
namespace {
QString safeFileStem(QString name)
{
    name = name.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1F]")), QStringLiteral("_"));
    name.remove(QRegularExpression(QStringLiteral("[. ]+$")));
    if (name.isEmpty())
        name = QStringLiteral("阅读笔记");
    return name.left(80);
}

NoteDocumentResult buildReport(DocumentSession *session, const NoteDocumentRange &range)
{
    if (!session || !session->canEditReadingData()) {
        NoteDocumentResult result;
        result.error = QObject::tr("当前会话无法读取完整的笔记数据。");
        return result;
    }
    QHash<QString, int> pages;
    for (const Note &note : session->notes()->notes()) {
        if (const auto *annotation = session->annotationForNote(note.id))
            pages.insert(note.id, annotation->pageIndex);
    }
    return NoteDocumentBuilder::build(session->noteTree(), *session->notes(), range,
                                      NoteDocumentOptions(), session->title(), pages);
}
} // namespace

NoteReviewWindow::NoteReviewWindow(DocumentSession *session, const NoteDocumentRange &range,
                                   const QString &rangeName, QWidget *parent)
    : QMainWindow(parent), m_session(session), m_range(range), m_rangeName(rangeName)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("阅读报告 · %1").arg(rangeName));
    resize(900, 760);
    buildUi();
    if (m_session) {
        connect(m_session, &DocumentSession::readingDataChanged, this, &NoteReviewWindow::markStale);
        connect(m_session, &QObject::destroyed, this, &QWidget::close);
    }
    refreshReport(false);
}

NoteReviewWindow::~NoteReviewWindow()
{
    cleanupTemporaryReport();
}

void NoteReviewWindow::buildUi()
{
    auto *toolbar = addToolBar(tr("阅读报告"));
    toolbar->setMovable(false);
    toolbar->setFloatable(false);

    m_tocButton = new QToolButton(toolbar);
    m_tocButton->setObjectName(QStringLiteral("reviewTocButton"));
    m_tocButton->setCheckable(true);
    m_tocButton->setIcon(IconManager::instance()->icon(QStringLiteral("list-tree")));
    m_tocButton->setToolTip(tr("显示/隐藏目录"));
    toolbar->addWidget(m_tocButton);
    toolbar->addSeparator();

    auto *searchIcon = new QLabel(toolbar);
    searchIcon->setPixmap(IconManager::instance()->icon(QStringLiteral("search")).pixmap(16, 16));
    toolbar->addWidget(searchIcon);
    m_searchEdit = new QLineEdit(toolbar);
    m_searchEdit->setObjectName(QStringLiteral("reviewSearchEdit"));
    m_searchEdit->setPlaceholderText(tr("在报告中查找"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setMaximumWidth(220);
    toolbar->addWidget(m_searchEdit);
    m_searchLabel = new QLabel(QStringLiteral("0 / 0"), toolbar);
    toolbar->addWidget(m_searchLabel);
    auto *prev = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("chevron-right"), QColor(), 16),
                                    tr("上一处"));
    prev->setToolTip(tr("上一处匹配 (Shift+F3)"));
    auto *next = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("chevron-right"), QColor(), 16),
                                    tr("下一处"));
    next->setToolTip(tr("下一处匹配 (F3)"));
    connect(prev, &QAction::triggered, this, [this] { stepSearch(false); });
    connect(next, &QAction::triggered, this, [this] { stepSearch(true); });
    toolbar->addSeparator();

    auto *fontOut = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("zoom-out")), tr("缩小字号"));
    auto *fontIn = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("zoom-in")), tr("放大字号"));
    connect(fontOut, &QAction::triggered, this, [this] { changeFontSize(-1); });
    connect(fontIn, &QAction::triggered, this, [this] { changeFontSize(1); });
    toolbar->addSeparator();
    auto *refresh = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("refresh-cw")), tr("刷新"));
    refresh->setToolTip(tr("按当前正式笔记重新生成报告"));
    connect(refresh, &QAction::triggered, this, [this] { refreshReport(true); });
    auto *exportAction = toolbar->addAction(IconManager::instance()->icon(QStringLiteral("download")),
                                            tr("导出 ZIP"));
    connect(exportAction, &QAction::triggered, this, &NoteReviewWindow::exportZip);

    m_tocPanel = new QWidget(this);
    auto *tocLayout = new QVBoxLayout(m_tocPanel);
    tocLayout->setContentsMargins(0, 0, 0, 0);
    auto *tocTitle = new QLabel(tr("目录"), m_tocPanel);
    tocTitle->setContentsMargins(8, 6, 8, 4);
    tocLayout->addWidget(tocTitle);
    m_toc = new QListWidget(m_tocPanel);
    m_toc->setFrameShape(QFrame::NoFrame);
    m_toc->setMinimumWidth(180);
    m_toc->setMaximumWidth(300);
    tocLayout->addWidget(m_toc, 1);
    m_tocPanel->setVisible(false);

    m_preview = new MarkdownPreview(this);
    m_preview->setObjectName(QStringLiteral("reviewPreview"));
    m_preview->setOpenExternalLinks(false);
    m_preview->setOpenLinks(false);
    m_preview->setFrameShape(QFrame::NoFrame);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->addWidget(m_tocPanel);
    m_splitter->addWidget(m_preview);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    setCentralWidget(m_splitter);

    m_statusLabel = new QLabel(this);
    statusBar()->addWidget(m_statusLabel, 1);

    connect(m_tocButton, &QToolButton::toggled, this, [this](bool on) {
        m_tocPanel->setVisible(on);
        if (on && m_splitter->sizes().value(0) < 180)
            m_splitter->setSizes({230, qMax(300, m_splitter->width() - 230)});
    });
    connect(m_toc, &QListWidget::itemClicked, this, &NoteReviewWindow::scrollToTocItem);
    connect(m_toc, &QListWidget::itemActivated, this, &NoteReviewWindow::scrollToTocItem);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &NoteReviewWindow::applySearch);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this] { stepSearch(true); });
}

void NoteReviewWindow::populateToc(const NoteDocumentResult &result)
{
    m_toc->clear();
    for (const NoteDocumentEntry &entry : result.entries) {
        auto *item = new QListWidgetItem((entry.group ? QStringLiteral("▸ ") : QString()) + entry.title);
        item->setData(Qt::UserRole, entry.anchor);
        item->setData(Qt::UserRole + 1, entry.level);
        if (entry.level > 1)
            item->setText(QString(entry.level * 2 - 2, QLatin1Char(' ')) + item->text());
        m_toc->addItem(item);
    }
}

bool NoteReviewWindow::setRange(const NoteDocumentRange &range, const QString &rangeName)
{
    if (!m_session)
        return false;
    if (range.kind == m_range.kind && range.id == m_range.id) {
        show();
        raise();
        activateWindow();
        return true;
    }
    const NoteDocumentResult candidate = buildReport(m_session, range);
    if (!candidate.ok) {
        QMessageBox::warning(this, tr("阅读报告"), candidate.error);
        return false;
    }
    QString directory;
    QString temporary;
    QString error;
    if (range.kind == NoteDocumentRangeKind::Book) {
        if (!NoteDocumentExporter::publishReport(m_session->bookDirectory(), candidate.markdown,
                                                 &directory, &error)) {
            QMessageBox::warning(this, tr("阅读报告"), error);
            return false;
        }
    } else {
        if (!NoteDocumentExporter::createTemporaryReport(m_session->bookDirectory(),
                                                         candidate.markdown, &temporary, &error)) {
            QMessageBox::warning(this, tr("阅读报告"), error);
            return false;
        }
        directory = temporary;
    }
    cleanupTemporaryReport();
    m_range = range;
    m_rangeName = rangeName;
    m_result = candidate;
    m_reportDirectory = directory;
    m_temporaryDirectory = temporary;
    m_markdown = candidate.markdown;
    m_stale = false;
    m_preview->setNoteMarkdown(m_markdown, m_reportDirectory);
    populateToc(m_result);
    setWindowTitle(tr("阅读报告 · %1%2").arg(m_rangeName,
                                             m_temporaryDirectory.isEmpty() ? QString()
                                                                            : tr("（临时）")));
    m_preview->verticalScrollBar()->setValue(0);
    updateStatus();
    show();
    raise();
    activateWindow();
    return true;
}

bool NoteReviewWindow::refreshReport(bool userInitiated)
{
    if (!m_session || m_refreshing)
        return false;
    m_refreshing = true;
    const int oldScroll = m_preview->verticalScrollBar()->value();
    const int oldScrollMax = qMax(1, m_preview->verticalScrollBar()->maximum());
    const QString oldAnchor = m_toc && m_toc->currentItem()
                                  ? m_toc->currentItem()->data(Qt::UserRole).toString()
                                  : QString();

    const NoteDocumentResult candidate = buildReport(m_session, m_range);
    if (!candidate.ok) {
        m_refreshing = false;
        m_stale = true;
        updateStatus(tr("生成失败：%1").arg(candidate.error));
        if (userInitiated)
            QMessageBox::warning(this, tr("阅读报告"), candidate.error);
        return false;
    }

    QString directory;
    QString temporary;
    QString error;
    if (m_range.kind == NoteDocumentRangeKind::Book) {
        if (!NoteDocumentExporter::publishReport(m_session->bookDirectory(), candidate.markdown,
                                                 &directory, &error)) {
            m_refreshing = false;
            m_stale = true;
            updateStatus(tr("发布失败：%1").arg(error));
            if (userInitiated)
                QMessageBox::warning(this, tr("阅读报告"), error);
            return false;
        }
    } else {
        if (!NoteDocumentExporter::createTemporaryReport(m_session->bookDirectory(),
                                                         candidate.markdown, &temporary, &error)) {
            m_refreshing = false;
            m_stale = true;
            updateStatus(tr("生成临时报告失败：%1").arg(error));
            if (userInitiated)
                QMessageBox::warning(this, tr("阅读报告"), error);
            return false;
        }
        directory = temporary;
    }

    const QString previousTemporary = m_temporaryDirectory;
    m_result = candidate;
    m_reportDirectory = directory;
    m_temporaryDirectory = temporary;
    m_markdown = candidate.markdown;
    QFont font = m_preview->font();
    font.setPointSize(m_fontSize);
    m_preview->setFont(font);
    m_preview->setNoteMarkdown(m_markdown, m_reportDirectory);
    populateToc(m_result);
    m_stale = false;
    m_refreshing = false;
    setWindowTitle(tr("阅读报告 · %1%2").arg(m_rangeName,
                                             m_temporaryDirectory.isEmpty() ? QString()
                                                                            : tr("（临时）")));
    if (!oldAnchor.isEmpty())
        m_preview->scrollToAnchor(oldAnchor);
    else
        m_preview->verticalScrollBar()->setValue(
            qRound(double(oldScroll) / oldScrollMax * m_preview->verticalScrollBar()->maximum()));
    updateStatus();
    if (!previousTemporary.isEmpty() && previousTemporary != m_temporaryDirectory) {
        QString cleanupError;
        pano::NoteDocumentExporter::removeTemporaryReport(m_session->bookDirectory(),
                                                          previousTemporary, &cleanupError);
        if (!cleanupError.isEmpty())
            emit statusMessage(cleanupError);
    }
    return true;
}

void NoteReviewWindow::markStale()
{
    if (m_stale)
        return;
    m_stale = true;
    setWindowTitle(tr("阅读报告 · %1 *").arg(m_rangeName));
    updateStatus(tr("笔记已变化，报告需刷新"));
}

void NoteReviewWindow::updateStatus(const QString &extra)
{
    QString text = extra;
    if (text.isEmpty()) {
        text = tr("%1 · %2 个分组 · %3 篇笔记").arg(m_rangeName).arg(m_result.groupCount).arg(m_result.noteCount);
        if (m_stale)
            text += tr(" · 内容已过期");
        if (m_result.warnings.size())
            text += tr(" · %1 条提示").arg(m_result.warnings.size());
    }
    m_statusLabel->setText(text);
}

void NoteReviewWindow::applySearch()
{
    const QString query = m_searchEdit->text();
    m_preview->setSearchQuery(query);
    const int count = m_preview->searchMatchCount();
    m_searchLabel->setText(tr("%1 / %2").arg(count ? 1 : 0).arg(count));
    if (!query.isEmpty() && count)
        m_preview->findNextSearchMatch(true);
}

void NoteReviewWindow::stepSearch(bool forward)
{
    if (!m_preview->findNextSearchMatch(forward))
        return;
    m_searchLabel->setText(tr("%1 / %2").arg(qMax(1, 1)).arg(m_preview->searchMatchCount()));
}

void NoteReviewWindow::changeFontSize(int delta)
{
    const int size = qBound(9, m_fontSize + delta, 28);
    if (size == m_fontSize)
        return;
    m_fontSize = size;
    if (!m_result.ok)
        return;
    QFont font = m_preview->font();
    font.setPointSize(m_fontSize);
    m_preview->setFont(font);
    const int value = m_preview->verticalScrollBar()->value();
    m_preview->setNoteMarkdown(m_markdown, m_reportDirectory);
    m_preview->setSearchQuery(m_searchEdit->text());
    m_preview->verticalScrollBar()->setValue(value);
}

void NoteReviewWindow::scrollToTocItem(QListWidgetItem *item)
{
    if (!item)
        return;
    const QString anchor = item->data(Qt::UserRole).toString();
    if (!anchor.isEmpty())
        m_preview->scrollToAnchor(anchor);
}

void NoteReviewWindow::exportZip()
{
    const QString target = chooseReportZip(this, m_session, m_range, m_rangeName);
    if (!target.isEmpty()) {
        emit statusMessage(tr("已导出阅读报告：%1").arg(target));
        if (!m_stale)
            updateStatus(tr("已导出 %1").arg(QFileInfo(target).fileName()));
    }
}

bool NoteReviewWindow::writeReportZip(DocumentSession *session, const NoteDocumentRange &range,
                                      const QString &name, const QString &target, QString *error)
{
    const auto report = buildReport(session, range);
    if (!report.ok) {
        if (error)
            *error = report.error;
        return false;
    }
    const QString bookDirectory = session->bookDirectory();
    QString temporary;
    if (!NoteDocumentExporter::createTemporaryReport(bookDirectory, report.markdown, &temporary, error))
        return false;
    const bool written = NoteDocumentExporter::writeZip(temporary, target, safeFileStem(name), error);
    QString cleanupError;
    if (!NoteDocumentExporter::removeTemporaryReport(bookDirectory, temporary, &cleanupError))
        qWarning().noquote() << cleanupError;
    return written;
}

QString NoteReviewWindow::chooseReportZip(QWidget *parent, DocumentSession *session,
                                          const NoteDocumentRange &range, const QString &name)
{
    const QPointer<DocumentSession> source(session);
    if (!source || !source->canEditReadingData())
        return {};
    const QString defaultName = safeFileStem(name) + QStringLiteral("_阅读报告.zip");
    QString target = QFileDialog::getSaveFileName(parent, tr("导出阅读报告 ZIP"),
                                                  QDir(QStandardPaths::writableLocation(
                                                           QStandardPaths::DocumentsLocation))
                                                      .filePath(defaultName),
                                                  tr("ZIP 压缩包 (*.zip)"), nullptr,
                                                  QFileDialog::DontConfirmOverwrite);
    if (target.isEmpty() || !source)
        return {};
    if (!target.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
        target += QStringLiteral(".zip");
    QString error;
    if (!writeReportZip(source, range, name, target, &error)) {
        QMessageBox::warning(parent, tr("导出阅读报告"), error);
        return {};
    }
    return target;
}

void NoteReviewWindow::cleanupTemporaryReport()
{
    if (m_temporaryDirectory.isEmpty())
        return;
    if (m_session) {
        QString error;
        NoteDocumentExporter::removeTemporaryReport(m_session->bookDirectory(),
                                                    m_temporaryDirectory, &error);
        if (!error.isEmpty())
            emit statusMessage(error);
    }
    m_temporaryDirectory.clear();
}

void NoteReviewWindow::closeEvent(QCloseEvent *event)
{
    cleanupTemporaryReport();
    QMainWindow::closeEvent(event);
}

} // namespace pano
