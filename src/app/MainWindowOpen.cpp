#include "app/MainWindow.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>

#include "app/LibraryView.h"
#include "app/ReaderWorkspace.h"
#include "common/PerformanceTrace.h"
#include "document/DocumentSession.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"
#include "storage/LibraryStore.h"

namespace pano {

struct MainWindow::PendingOpen {
    QString id;
    BookInfo binding;
    quint64 libraryGeneration = 0;
    QWidget *tab = nullptr;
    QLabel *message = nullptr;
    QProgressBar *progress = nullptr;
    QPushButton *retry = nullptr;
    std::atomic_bool cancelled = false;
    bool restoring = false;
    bool failed = false;
    bool transferFailed = false;
    QString error;
    VerifiedPdfSource source;
    QElapsedTimer queued;
};

bool MainWindow::openBook(const QString &bookId, QString *errorMessage)
{
    for (DocumentSession *session : std::as_const(m_sessions)) {
        if (session->bookId() == bookId) {
            m_tabs->setCurrentWidget(session->workspace());
            return true;
        }
    }
    cancelPendingOpen(bookId);
    QString error;
    if (initializeBook(bookId, {}, nullptr, &error))
        return true;
    if (errorMessage)
        *errorMessage = error;
    else
        showError(tr("无法打开书籍"), error);
    return false;
}

bool MainWindow::initializeBook(const QString &bookId, VerifiedPdfSource source, QWidget *loadingTab,
                                QString *error)
{
    if (!m_manager->isOpen() || m_manager->store()->snapshotReadOnly()) {
        *error = tr("书库尚未打开或正在创建数据快照。");
        return false;
    }
    BookInfo book;
    book.id = bookId;
    PerformanceTimer setup("session_workspace_construct");
    auto *session = new DocumentSession(m_manager, book, m_settings, this);
    setup.finish();
    PerformanceTimer sessionLoad("session_load");
    const bool loaded = source.device ? session->loadVerified(std::move(source), error)
                                      : session->load(error);
    if (!loaded) {
        delete session;
        return false;
    }
    sessionLoad.finish();
    session->setUpgradeConfirmation([this, session] {
        return QMessageBox::question(this, tr("升级标注文件"),
            tr("编辑《%1》前需要升级标注协议。PANO 会先保留旧文件备份。"
               "旧版 PANO 将无法读取升级后的标注。是否继续？").arg(session->title()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
    });
    session->setAutosaveSeconds(m_settings->settings().autosaveSeconds);
    PerformanceTimer workspace("workspace_attach");
    attachSession(session, loadingTab);
    if (session == currentSession() && !session->canEditReadingData())
        setStatus(tr("原文阅读可用，标注与笔记受保护：%1").arg(session->readingProtection()));
    return true;
}

bool MainWindow::requestOpenBook(const QString &bookId)
{
    return queueOpenBook(bookId, true);
}

void MainWindow::requestOpenBooks(const QStringList &bookIds)
{
    if (bookIds.isEmpty())
        return;
    OpenBatch batch;
    batch.pending = QSet<QString>(bookIds.cbegin(), bookIds.cend());
    m_openBatches.append(std::move(batch));
    for (qsizetype index = 0; index < bookIds.size(); ++index)
        queueOpenBook(bookIds.at(index), index == bookIds.size() - 1);
}

bool MainWindow::queueOpenBook(const QString &bookId, bool activate, bool restoring)
{
    if (!m_manager->isOpen() || !m_manager->hasBook(bookId)) {
        const QString error = tr("书库未打开或书籍记录已不存在。");
        if (activate)
            setStatus(error);
        emit bookOpenFinished(bookId, OpenOutcome::Failed, error);
        return false;
    }
    for (DocumentSession *session : std::as_const(m_sessions)) {
        if (session->bookId() == bookId) {
            if (activate)
                m_tabs->setCurrentWidget(session->workspace());
            emit bookOpenFinished(bookId, OpenOutcome::Ready, {});
            return true;
        }
    }
    if (const auto existing = m_pendingOpens.value(bookId)) {
        if (activate) {
            m_tabs->setCurrentWidget(existing->tab);
            if (!restoring && m_openQueue.removeOne(bookId))
                m_openQueue.prepend(bookId);
        }
        if (existing->failed)
            existing->retry->click();
        return true;
    }

    auto request = std::make_shared<PendingOpen>();
    request->id = bookId;
    request->binding = m_manager->bookInfo(bookId, false);
    request->libraryGeneration = m_manager->generation();
    request->restoring = restoring;
    request->queued.start();
    request->tab = new QWidget(m_tabs);
    request->tab->setProperty("panoLoadingBookId", bookId);
    auto *layout = new QVBoxLayout(request->tab);
    layout->addStretch(1);
    auto *title = new QLabel(request->binding.title, request->tab);
    title->setTextFormat(Qt::PlainText);
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    request->message = new QLabel(tr("等待校验源文件…"), request->tab);
    request->message->setTextFormat(Qt::PlainText);
    request->message->setWordWrap(true);
    request->message->setAlignment(Qt::AlignCenter);
    layout->addWidget(request->message);
    request->progress = new QProgressBar(request->tab);
    request->progress->setRange(0, 0);
    request->progress->setFixedWidth(260);
    layout->addWidget(request->progress, 0, Qt::AlignCenter);
    auto *cancel = new QPushButton(tr("关闭"), request->tab);
    request->retry = new QPushButton(tr("重试"), request->tab);
    request->retry->hide();
    layout->addWidget(request->retry, 0, Qt::AlignCenter);
    layout->addWidget(cancel, 0, Qt::AlignCenter);
    layout->addStretch(1);
    connect(cancel, &QPushButton::clicked, this, [this, bookId] { cancelPendingOpen(bookId); });
    connect(request->retry, &QPushButton::clicked, this, [this, bookId] {
        const auto pending = m_pendingOpens.value(bookId);
        if (!pending || !pending->failed || pending->libraryGeneration != m_manager->generation())
            return;
        pending->binding = m_manager->bookInfo(bookId, false);
        pending->failed = false;
        pending->transferFailed = false;
        pending->error.clear();
        pending->retry->hide();
        pending->message->setText(tr("等待校验源文件…"));
        pending->progress->setRange(0, 0);
        pending->progress->show();
        pending->queued.restart();
        m_openQueue.prepend(bookId);
        m_openDispatch->start(0);
    });
    m_pendingOpens.insert(bookId, request);
    const auto titleText = request->binding.title.isEmpty() ? tr("书籍") : request->binding.title;
    const int tab = m_tabs->addTab(request->tab, titleText);
    if (activate)
        m_tabs->setCurrentIndex(tab);
    m_openQueue.append(bookId);
    m_openDispatch->start(0);
    return true;
}

void MainWindow::advanceOpenQueue()
{
    if (m_openWorker)
        return;
    if (m_changingLibrary) {
        m_openDispatch->start(50);
        return;
    }
    if (m_waitingOpen) {
        if (m_libraryView->isBusy() || m_manager->store()->snapshotReadOnly()) {
            m_openDispatch->start(50);
            return;
        }
        publishOpen(std::exchange(m_waitingOpen, {}));
    }
    if (m_openQueue.isEmpty())
        return;

    // New user requests precede pending background restoration. Each group
    // retains its order, except when explicitly reactivated by the user.
    const auto interactive = std::find_if(m_openQueue.cbegin(), m_openQueue.cend(), [this](const QString &id) {
        return !m_pendingOpens.value(id)->restoring;
    });
    const qsizetype next = interactive == m_openQueue.cend() ? 0 : interactive - m_openQueue.cbegin();
    const auto request = m_pendingOpens.value(m_openQueue.takeAt(next));
    if (!request->binding.sourceAvailable || request->binding.deleted) {
        failOpen(request, request->binding.sourceError.isEmpty()
            ? tr("源 PDF 不可用，请检查或重新定位源文件。") : request->binding.sourceError);
        m_openDispatch->start(0);
        return;
    }
    if (auto *trace = PerformanceTrace::current())
        trace->duration("book_open_queue", request->queued.nsecsElapsed());
    request->message->setText(tr("正在校验源文件…"));
    const QString path = request->binding.pdfPath;
    const QString expected = request->binding.sha256;
    QThread *const mainThread = thread();
    m_openWorker = QThread::create([this, request, path, expected, mainThread] {
        auto source = VerifiedPdfSource::prepare(path, expected, &request->error,
            [request] { return request->cancelled.load(); },
            [this, request](qint64 bytes, qint64 size) {
                QMetaObject::invokeMethod(this, [this, request, bytes, size] {
                    if (m_pendingOpens.value(request->id) != request || request->cancelled
                        || request->failed || size <= 0)
                        return;
                    request->progress->setRange(0, 1000);
                    request->progress->setValue(qBound(0, qRound(double(bytes) / double(size) * 1000), 1000));
                    request->message->setText(tr("正在校验源文件… %1 / %2 MiB")
                        .arg(double(bytes) / 1048576, 0, 'f', 1).arg(double(size) / 1048576, 0, 'f', 1));
                }, Qt::QueuedConnection);
            });
        if (source.device && !request->cancelled) {
            if (source.device->moveToThread(mainThread))
                request->source = std::move(source);
            else
                request->transferFailed = true;
        }
    });
    connect(m_openWorker, &QThread::finished, this, [this, request] { finishOpenWorker(request); },
            Qt::QueuedConnection);
    m_openWorker->start();
}

void MainWindow::finishOpenWorker(const std::shared_ptr<PendingOpen> &request)
{
    m_openWorker->wait();
    delete std::exchange(m_openWorker, nullptr);
    if (m_pendingOpens.value(request->id) != request || request->cancelled) {
        request->source = {};
    } else if (m_changingLibrary || m_libraryView->isBusy() || m_manager->store()->snapshotReadOnly()) {
        request->message->setText(tr("等待书库操作完成…"));
        m_waitingOpen = request;
    } else {
        publishOpen(request);
    }
    m_openDispatch->start(0);
}

void MainWindow::publishOpen(const std::shared_ptr<PendingOpen> &request)
{
    if (m_pendingOpens.value(request->id) != request || request->cancelled)
        return;
    if (request->libraryGeneration != m_manager->generation()) {
        failOpen(request, tr("书库已变化，请重新打开书籍。"));
        return;
    }
    if (!request->source.device && !request->transferFailed) {
        failOpen(request, request->error.isEmpty() ? tr("未能完成源文件校验。") : request->error);
        return;
    }
    const auto fresh = m_manager->bookInfo(request->id, false);
    const auto &prior = request->binding;
    if (!fresh.sourceAvailable || fresh.deleted || fresh.directory != prior.directory
        || fresh.mode != prior.mode || fresh.sourcePath != prior.sourcePath
        || fresh.pdfPath != prior.pdfPath || fresh.sha256 != prior.sha256
        || fresh.sourceModified != prior.sourceModified || fresh.sourceActualSize != prior.sourceActualSize) {
        failOpen(request, tr("源文件绑定或文件状态已变化，请重新打开书籍。"));
        return;
    }
    request->message->setText(tr("正在初始化阅读界面…"));
    if (request->source.device) {
        if (auto *trace = PerformanceTrace::current())
            trace->duration("source_hash_background", request->source.verificationNs);
    }
    if (request->transferFailed)
        PerformanceTrace::count("book_open_sync_fallbacks");
    m_pendingOpens.remove(request->id);
    QString error;
    if (!initializeBook(request->id, std::move(request->source), request->tab, &error)) {
        m_pendingOpens.insert(request->id, request);
        failOpen(request, error);
        return;
    }
    request->tab->deleteLater();
    emit bookOpenFinished(request->id, OpenOutcome::Ready, {});
}

void MainWindow::failOpen(const std::shared_ptr<PendingOpen> &request, const QString &error)
{
    request->source = {};
    request->failed = true;
    request->message->setText(error);
    request->progress->hide();
    request->retry->show();
    updateOpenTabs();
    emit bookOpenFinished(request->id, OpenOutcome::Failed, error);
}

bool MainWindow::cancelPendingOpen(const QString &bookId, bool saveWorkspace)
{
    const auto request = m_pendingOpens.take(bookId);
    if (!request)
        return false;
    request->cancelled = true;
    m_openQueue.removeAll(bookId);
    if (m_waitingOpen == request)
        m_waitingOpen.reset();
    const int index = m_tabs->indexOf(request->tab);
    if (index >= 0)
        m_tabs->removeTab(index);
    request->tab->deleteLater();
    if (!request->failed)
        emit bookOpenFinished(bookId, OpenOutcome::Cancelled, {});
    if (saveWorkspace && request->restoring && !request->failed) {
        if (const auto *entry = m_settings->libraryEntry(m_activeLibraryEntry)) {
            QStringList saved = entry->openBooks;
            saved.removeAll(bookId);
            m_settings->setLibraryTabs(m_activeLibraryEntry, saved, entry->lastBookId);
        }
        if (restoringBooks())
            persistWorkspace();
        else
            updateOpenTabs();
    }
    m_openDispatch->start(0);
    return true;
}

void MainWindow::cancelPendingOpens()
{
    for (const auto &id : m_pendingOpens.keys())
        cancelPendingOpen(id, false);
    m_openDispatch->stop();
}

void MainWindow::stopOpenWorker()
{
    m_openDispatch->stop();
    for (const auto &request : std::as_const(m_pendingOpens))
        request->cancelled = true;
    if (m_openWorker) {
        m_openWorker->wait();
        delete std::exchange(m_openWorker, nullptr);
    }
    m_waitingOpen.reset();
    m_pendingOpens.clear();
}

bool MainWindow::restoringBooks() const
{
    return std::any_of(m_pendingOpens.cbegin(), m_pendingOpens.cend(),
        [](const auto &request) { return request->restoring && !request->failed; });
}

void MainWindow::restoreLastSession(bool afterFailedSwitch)
{
    if (!m_manager->isOpen() || (!afterFailedSwitch && !m_settings->settings().restoreOpenTabs))
        return;
    const auto *entry = m_settings->libraryEntry(m_activeLibraryEntry);
    if (!entry || entry->libraryId != m_manager->libraryId() || !m_sessions.isEmpty() || !m_pendingOpens.isEmpty())
        return;
    const QString activeBook = entry->lastBookId;
    QStringList books = entry->openBooks;
    if (books.isEmpty() && !activeBook.isEmpty())
        books.append(activeBook);
    QString activate;
    for (const QString &bookId : std::as_const(books)) {
        if (m_manager->hasBook(bookId)) {
            queueOpenBook(bookId, false, true);
            if (activate.isEmpty() || bookId == activeBook)
                activate = bookId;
        }
    }
    if (const auto pending = m_pendingOpens.value(activate)) {
        m_tabs->setCurrentWidget(pending->tab);
    } else {
        for (DocumentSession *session : std::as_const(m_sessions)) {
            if (session->bookId() == activate) {
                m_tabs->setCurrentWidget(session->workspace());
                break;
            }
        }
    }
    if (m_openQueue.removeOne(activate))
        m_openQueue.prepend(activate);
}

} // namespace pano
