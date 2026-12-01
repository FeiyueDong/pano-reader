#include "app/LibraryView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>

#include "library/LibraryManager.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

QString outcomeLabel(BatchOutcome outcome)
{
    switch (outcome) {
    case BatchOutcome::Succeeded: return QObject::tr("成功");
    case BatchOutcome::Skipped: return QObject::tr("跳过");
    case BatchOutcome::Failed: return QObject::tr("失败");
    case BatchOutcome::Cancelled: return QObject::tr("已取消");
    case BatchOutcome::Unprocessed: return QObject::tr("未处理");
    }
    return {};
}

QString matchLabel(SourceMatchStatus status)
{
    switch (status) {
    case SourceMatchStatus::Unique: return QObject::tr("唯一匹配");
    case SourceMatchStatus::Ambiguous: return QObject::tr("多个匹配");
    case SourceMatchStatus::Missing: return QObject::tr("未找到");
    case SourceMatchStatus::Mismatch: return QObject::tr("内容不符");
    case SourceMatchStatus::ReadError: return QObject::tr("读取失败");
    }
    return {};
}

} // namespace

class LibraryView::Task final : public QDialog
{
public:
    Task(LibraryView &view, const QString &title, int count)
        : QDialog(&view)
        , m_view(view)
        , m_library(view.m_manager->libraryId())
    {
        setWindowTitle(title);
        setWindowModality(Qt::ApplicationModal);
        setMinimumWidth(420);
        auto *layout = new QVBoxLayout(this);
        m_target = new QLabel(title, this);
        m_target->setTextFormat(Qt::PlainText);
        m_target->setWordWrap(true);
        layout->addWidget(m_target);
        m_progress = new QProgressBar(this);
        m_count = count;
        m_progress->setRange(0, count);
        layout->addWidget(m_progress);
        m_cancel = new QPushButton(tr("取消"), this);
        connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
        layout->addWidget(m_cancel, 0, Qt::AlignRight);

        // Only the active item's input and owned temporary file reach the worker.
        // The modal task owns cancellation and waits for this worker before
        // returning to the GUI thread to publish any formal data.
        io.dispatch = [this](const std::function<void()> &work) {
            QEventLoop loop;
            QThread *worker = QThread::create(work);
            connect(worker, &QThread::finished, &loop, &QEventLoop::quit, Qt::QueuedConnection);
            worker->start();
            loop.exec();
            worker->wait();
            delete worker;
        };
        io.cancelled = [this] { return m_cancelled.load(); };
        m_elapsed.start();
        io.progress = [this](const QString &name, qint64 current, qint64 total) {
            const qint64 now = m_elapsed.elapsed();
            const qint64 last = m_lastUpdate.load(std::memory_order_relaxed);
            if (now - last < 90 && (current != total || !total))
                return;
            m_lastUpdate.store(now, std::memory_order_relaxed);
            QMetaObject::invokeMethod(this, [this, name, current, total] {
                if (m_cancelled.load())
                    return;
                m_target->setText(total > 0 ? tr("%1\n%2 / %3 MiB").arg(name)
                    .arg(current / (1024 * 1024)).arg(total / (1024 * 1024)) : name);
                m_progress->setRange(0, total > 0 ? 1000 : 0);
                m_progress->setValue(total > 0 ? int(std::clamp<qint64>(current * 1000 / total, 0, 1000)) : 0);
            }, Qt::QueuedConnection);
        };
        m_view.m_busy = true;
        emit m_view.commandStateChanged();
        show();
    }

    ~Task() override
    {
        hide();
        m_view.m_busy = false;
        m_view.refresh();
    }

    void next(int index, const QString &label)
    {
        m_target->setText(label);
        m_progress->setRange(0, m_count);
        m_progress->setValue(index);
        QEventLoop loop;
        QTimer::singleShot(0, &loop, &QEventLoop::quit);
        loop.exec();
    }

    bool invalidLibrary() const
    {
        return m_library.isEmpty() || m_view.m_manager->libraryId() != m_library;
    }

    void reject() override
    {
        m_cancelled.store(true);
        m_cancel->setEnabled(false);
        m_target->setText(tr("正在停止当前操作…"));
    }

    LibraryIo io;

private:
    LibraryView &m_view;
    QString m_library;
    std::atomic_bool m_cancelled = false;
    std::atomic<qint64> m_lastUpdate{-100};
    QElapsedTimer m_elapsed;
    int m_count = 0;
    QLabel *m_target = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_cancel = nullptr;
};

void LibraryView::withTask(const QString &title, const std::function<void(const LibraryIo &)> &operation)
{
    if (m_busy)
        return;
    Task task(*this, title, 0);
    operation(task.io);
}

QVector<BatchResult> LibraryView::runBatch(const QString &action, const QStringList &targets,
    const std::function<BatchResult(const QString &, const LibraryIo &)> &operation)
{
    QVector<BatchResult> results;
    if (m_busy || !m_manager->isOpen() || targets.isEmpty())
        return results;
    Task task(*this, action, targets.size());
    bool stopped = false;
    for (const QString &id : targets) {
        const BookRecord *book = m_manager->data().book(id);
        const QString target = book ? m_manager->bookInfo(id, false).title : id;
        if (!stopped && !task.io.isCancelled())
            task.next(results.size(), target);
        if (stopped || task.invalidLibrary() || task.io.isCancelled()) {
            results.append({target, BatchOutcome::Unprocessed, tr("操作已停止。"), id});
            continue;
        }
        BatchResult result = operation(id, task.io);
        stopped = result.stop;
        results.append(std::move(result));
    }
    return results;
}

void LibraryView::showBatchResults(const QString &action, const QVector<BatchResult> &results)
{
    if (results.isEmpty())
        return;
    QHash<BatchOutcome, int> counts;
    QStringList details;
    for (const BatchResult &result : results) {
        ++counts[result.outcome];
        details.append(tr("%1  %2%3").arg(outcomeLabel(result.outcome), result.target,
            result.detail.isEmpty() ? QString() : tr(" · %1").arg(result.detail)));
    }
    QStringList parts;
    for (auto outcome : {BatchOutcome::Succeeded, BatchOutcome::Skipped, BatchOutcome::Failed,
                         BatchOutcome::Cancelled, BatchOutcome::Unprocessed}) {
        if (counts.contains(outcome))
            parts.append(tr("%1 %2").arg(outcomeLabel(outcome)).arg(counts.value(outcome)));
    }
    const QString summary = parts.join(QStringLiteral(" · "));
    setStatus(tr("%1 · %2").arg(action, summary));
    if (results.size() == 1 && results.first().outcome == BatchOutcome::Succeeded
        && results.first().detail.isEmpty())
        return;
    QMessageBox box(counts.contains(BatchOutcome::Failed) ? QMessageBox::Warning : QMessageBox::Information,
                    action, summary, QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.setDetailedText(details.join(QLatin1Char('\n')));
    if (results.size() == 1 && !results.first().detail.isEmpty())
        box.setInformativeText(results.first().detail.toHtmlEscaped());
    box.exec();
}

bool LibraryView::confirmBooks(const QString &title, const QString &message, const QStringList &ids)
{
    QStringList titles;
    for (const QString &id : ids) {
        const BookInfo book = m_manager->bookInfo(id, false);
        titles.append(tr("%1  [%2]").arg(book.title, book.directory));
    }
    QMessageBox box(QMessageBox::Warning, title, tr("%1 本书籍\n\n%2").arg(ids.size()).arg(message),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::No);
    box.setDetailedText(titles.join(QLatin1Char('\n')));
    if (ids.size() == 1)
        box.setInformativeText(titles.first().toHtmlEscaped());
    return box.exec() == QMessageBox::Yes;
}

void LibraryView::applyToBooks(const QString &action, const QStringList &ids,
                               const BookOperation &operation, bool closeSessions, bool writes)
{
    const auto results = runBatch(action, ids, [&](const QString &id, const LibraryIo &io) {
        const BookInfo book = m_manager->bookInfo(id, false);
        BatchResult result{book.title, BatchOutcome::Failed, {}, id};
        if (book.id.isEmpty()) {
            result.target = id;
            result.detail = tr("书籍已不可用。");
            return result;
        }
        if (writes && !m_manager->store()->checkLibraryWrite(&result.detail)) {
            result.stop = true;
            return result;
        }
        if (closeSessions && m_beforeBookChange && !m_beforeBookChange(id)) {
            result.outcome = BatchOutcome::Cancelled;
            result.detail = tr("书籍会话没有关闭。");
            return result;
        }
        if (io.isCancelled()) {
            result.outcome = BatchOutcome::Cancelled;
            return result;
        }
        QString notice;
        if (operation(book, io, &result.detail, &notice)) {
            result.outcome = BatchOutcome::Succeeded;
            result.detail = notice;
        } else if (io.isCancelled()) {
            result.outcome = BatchOutcome::Cancelled;
        } else {
            result.stop = writes && (!m_manager->store()->checkLibraryWrite(nullptr)
                || result.detail.contains(tr("磁盘空间不足"))
                || result.detail.contains(QStringLiteral("sources.json 被锁定"))
                || result.detail.contains(QStringLiteral("shelves.json")));
        }
        return result;
    });
    showBatchResults(action, results);
}

void LibraryView::importFiles(const QStringList &candidatePaths)
{
    if (m_busy || !m_manager->isOpen())
        return;
    QStringList paths;
    for (const QString &path : candidatePaths) {
        if (path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
            paths.append(QFileInfo(path).absoluteFilePath());
    }
    paths.removeDuplicates();
    ImportMode mode = ImportMode::Copy;
    if (paths.isEmpty() || !askImportMode(&mode))
        return;
    QSet<QString> hashes = m_manager->importedHashes();
    auto results = runBatch(tr("导入 PDF"), paths, [&](const QString &path, const LibraryIo &io) {
        return m_manager->importBook(path, mode, false, hashes, io);
    });
    QStringList duplicates;
    bool stopped = false;
    for (const BatchResult &result : std::as_const(results)) {
        if (result.outcome == BatchOutcome::Skipped)
            duplicates.append(result.target);
        stopped |= result.stop || result.outcome == BatchOutcome::Cancelled
            || result.outcome == BatchOutcome::Unprocessed;
    }
    showBatchResults(tr("导入 PDF"), results);
    if (!stopped && !duplicates.isEmpty() && QMessageBox::question(this, tr("导入独立副本"),
            tr("是否将跳过的 %1 个重复 PDF 作为独立书籍导入？").arg(duplicates.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
        auto additional = runBatch(tr("导入独立副本"), duplicates,
            [&](const QString &path, const LibraryIo &io) {
                return m_manager->importBook(path, mode, true, hashes, io);
            });
        showBatchResults(tr("导入独立副本"), additional);
        results += additional;
    }
    for (const BatchResult &result : std::as_const(results)) {
        if (result.outcome == BatchOutcome::Succeeded) {
            selectBook(result.bookId);
            break;
        }
    }
}

void LibraryView::openSelected()
{
    const QStringList ids = selectedBookIds();
    if (ids.isEmpty())
        return;
    if (ids.size() == 1) {
        emit bookOpenRequested(ids.first());
        return;
    }
    if (!confirmBooks(tr("阅读所选书籍"), tr("为每本书打开或激活一个阅读标签。"), ids))
        return;
    applyToBooks(tr("阅读所选书籍"), ids,
        [this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return m_openBook && m_openBook(book.id, error);
        }, false, false);
}

void LibraryView::setFavorite(bool favorite)
{
    applyToBooks(favorite ? tr("收藏") : tr("取消收藏"), selectedBookIds(),
        [this, favorite](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return m_manager->setFavorite(book.id, favorite, error);
        });
}

void LibraryView::moveToTrash()
{
    const QStringList ids = selectedBookIds();
    if (ids.isEmpty() || !confirmBooks(tr("移入回收站"), tr("书籍可随时恢复，原 PDF 会保留。"), ids))
        return;
    applyToBooks(tr("移入回收站"), ids,
        [this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return m_manager->moveToTrash(book.id, error);
        }, true);
}

void LibraryView::restoreBook()
{
    applyToBooks(tr("恢复书籍"), selectedBookIds(),
        [this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return m_manager->restoreBook(book.id, error);
        });
}

void LibraryView::deletePermanently()
{
    const QStringList ids = selectedBookIds();
    if (ids.isEmpty() || !confirmBooks(tr("永久删除"),
        tr("将永久删除这些书籍的标注、笔记及书库内部副本。此操作不可撤销。"), ids))
        return;
    applyToBooks(tr("永久删除"), ids,
        [this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return m_manager->deletePermanently(book.id, error);
        }, true);
}

bool LibraryView::confirmUpgrades(const QVector<BookInfo> &books, bool *approved)
{
    QStringList legacy;
    for (const BookInfo &book : books) {
        if (book.schemaVersion == 1)
            legacy.append(book.id);
    }
    *approved = !legacy.isEmpty();
    return legacy.isEmpty() || confirmBooks(tr("升级书籍清单"),
        tr("这些书籍的清单将升级至 schema 2，并逐本保留原始清单副本。"), legacy);
}

void LibraryView::editTags(bool remove)
{
    const auto books = selectedBooks();
    if (books.isEmpty())
        return;
    QStringList choices;
    if (remove) {
        for (const BookInfo &book : books)
            choices += book.tags;
    } else {
        for (const BookInfo &book : std::as_const(m_bookCache)) {
            if (!book.deleted)
                choices += book.tags;
        }
    }
    choices = normalizedBookTags(choices);
    choices.sort(Qt::CaseInsensitive);

    const QString action = remove ? tr("删除标签") : tr("添加标签");
    QInputDialog dialog(this);
    dialog.setWindowTitle(action);
    dialog.setLabelText(tr("标签名称（%1 本书籍）").arg(books.size()));
    dialog.setComboBoxItems(choices);
    dialog.setComboBoxEditable(true);
    dialog.setTextValue({});
    if (auto *combo = dialog.findChild<QComboBox *>()) {
        if (combo->completer())
            combo->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    }
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString tag = dialog.textValue().trimmed();
    if (tag.isEmpty())
        return;

    QHash<QString, BookInfo> changing;
    QVector<BookInfo> upgrades;
    for (const BookInfo &book : books) {
        const bool contains = std::any_of(book.tags.cbegin(), book.tags.cend(), [&](const QString &item) {
            return item.toCaseFolded() == tag.toCaseFolded();
        });
        if (contains == remove) {
            changing.insert(book.id, book);
            upgrades.append(book);
        }
    }
    bool upgrade;
    if (!confirmUpgrades(upgrades, &upgrade))
        return;
    applyToBooks(action, selectedBookIds(),
        [&, this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            if (!changing.contains(book.id))
                return true;
            const BookInfo base = changing.value(book.id);
            BookMetadata metadata = base;
            if (remove) {
                metadata.tags.removeIf([&](const QString &item) {
                    return item.toCaseFolded() == tag.toCaseFolded();
                });
            } else {
                metadata.tags.append(tag);
            }
            return m_manager->updateMetadata(book.id, metadata, base.fingerprint,
                                              upgrade && base.schemaVersion == 1, error);
        });
}

void LibraryView::setReadingStatus()
{
    const auto books = selectedBooks();
    if (books.isEmpty())
        return;
    const auto statuses = {ReadingStatus::Unread, ReadingStatus::Reading, ReadingStatus::Finished};
    QStringList options;
    for (auto status : statuses)
        options.append(readingStatusLabel(status));
    bool accepted = false;
    const QString choice = QInputDialog::getItem(this, tr("设置阅读状态"),
        tr("为 %1 本书设置状态").arg(books.size()), options, 0, false, &accepted);
    if (!accepted || !options.contains(choice))
        return;
    const ReadingStatus status = ReadingStatus(options.indexOf(choice));
    QHash<QString, BookInfo> changing;
    QVector<BookInfo> upgrades;
    for (const BookInfo &book : books) {
        if (book.readingStatus != status || !book.schemaVersion) {
            changing.insert(book.id, book);
            upgrades.append(book);
        }
    }
    bool upgrade;
    if (!confirmUpgrades(upgrades, &upgrade))
        return;
    applyToBooks(tr("设置阅读状态"), selectedBookIds(),
        [&, this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            if (!changing.contains(book.id))
                return true;
            const BookInfo base = changing.value(book.id);
            BookMetadata metadata = base;
            metadata.readingStatus = status;
            return m_manager->updateMetadata(book.id, metadata, base.fingerprint,
                                              upgrade && base.schemaVersion == 1, error);
        });
}

void LibraryView::changeShelfMembership(bool remove)
{
    const QStringList ids = selectedBookIds();
    const auto shelves = m_manager->data().shelves;
    if (ids.isEmpty() || shelves.isEmpty())
        return;
    const QString action = remove ? tr("移出书架") : tr("加入书架");
    QDialog dialog(this);
    dialog.setWindowTitle(action);
    auto *layout = new QVBoxLayout(&dialog);
    auto *choice = new QComboBox(&dialog);
    for (const ShelfRecord &shelf : shelves)
        choice->addItem(shelfPath(shelf.id), shelf.id);
    layout->addWidget(new QLabel(tr("选择书架（%1 本书籍）").arg(ids.size()), &dialog));
    layout->addWidget(choice);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString shelf = choice->currentData().toString();
    applyToBooks(action, ids,
        [=, this](const BookInfo &book, const LibraryIo &, QString *error, QString *) {
            return remove ? m_manager->removeBookFromShelf(shelf, book.id, error)
                          : m_manager->addBookToShelf(shelf, book.id, error);
        });
}

void LibraryView::changeCover(bool restore)
{
    const QString id = selectedBookId();
    if (id.isEmpty())
        return;
    const QString image = restore ? QString() : QFileDialog::getOpenFileName(
        this, tr("选择封面图片"), {}, tr("图片 (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (!restore && image.isEmpty())
        return;
    applyToBooks(restore ? tr("恢复 PDF 首页封面") : tr("更换封面"), {id},
        [&, this](const BookInfo &book, const LibraryIo &io, QString *error, QString *) {
            return m_manager->changeCover(book.id, image, error, io);
        });
}

bool LibraryView::extractBookMetadata(const QString &bookId, BookMetadata *metadata, QString *error)
{
    Task task(*this, tr("验证 PDF 并读取元信息"), 0);
    if (m_manager->extractPdfMetadata(bookId, metadata, error, task.io))
        return !task.invalidLibrary();
    if (task.io.isCancelled() && error)
        error->clear();
    return false;
}

void LibraryView::verifySelectedSources()
{
    applyToBooks(tr("检查源文件"), selectedBookIds(),
        [this](const BookInfo &book, const LibraryIo &io, QString *error, QString *) {
            return m_manager->verifySource(book.id, error, io);
        }, false, false);
}

QHash<QString, QString> LibraryView::previewSourceMatches(const QVector<BookInfo> &books)
{
    if (books.isEmpty())
        return {};
    QString oldRoot;
    bool recursive = false;
    if (books.size() == 1) {
        const QString file = QFileDialog::getOpenFileName(this, tr("选择内容一致的 PDF"),
                                                           {}, tr("PDF 文件 (*.pdf)"));
        if (file.isEmpty())
            return {};
        return {{books.first().id, file}};
    }
    const QStringList methods{tr("扫描当前目录"), tr("扫描目录及其子目录"), tr("替换根目录")};
    bool accepted = false;
    const QString method = QInputDialog::getItem(this, tr("查找源文件"), tr("匹配方式"),
                                                  methods, 0, false, &accepted);
    if (!accepted)
        return {};
    if (method == methods.last()) {
        oldRoot = QInputDialog::getText(this, tr("替换根目录"),
            tr("原根目录（可输入 Windows 或 Linux 路径）"), QLineEdit::Normal, {}, &accepted).trimmed();
        if (!accepted || !isPortableAbsolutePath(oldRoot)) {
            if (accepted)
                QMessageBox::warning(this, tr("源路径无效"), tr("原根目录必须是绝对路径。"));
            return {};
        }
    } else {
        recursive = method == methods.at(1);
    }
    const QString directory = QFileDialog::getExistingDirectory(this,
        oldRoot.isEmpty() ? tr("选择扫描范围") : tr("选择新的根目录"));
    if (directory.isEmpty())
        return {};
    QVector<SourceMatch> matches;
    {
        Task task(*this, tr("匹配 PDF 内容"), 0);
        matches = m_manager->matchSources(books, directory, oldRoot, recursive, task.io);
        if (task.io.isCancelled() || task.invalidLibrary())
            return {};
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("源文件匹配预览"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(matches.size(), 4, &dialog);
    table->setHorizontalHeaderLabels({tr("书籍"), tr("当前路径"), tr("结果"), tr("候选文件")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    QVector<QComboBox *> choices;
    for (qsizetype i = 0; i < matches.size(); ++i) {
        const auto &match = matches.at(i);
        const auto &book = books.at(i);
        auto *title = new QTableWidgetItem(book.title);
        title->setToolTip(book.directory);
        table->setItem(i, 0, title);
        auto *path = new QTableWidgetItem(tr("%1：%2").arg(book.mode == ImportMode::Copy
            ? tr("书库内路径") : book.sourceOverride ? tr("本机覆盖") : tr("清单路径"),
            book.resolvedSourcePath));
        path->setToolTip(book.resolvedSourcePath);
        table->setItem(i, 1, path);
        auto *status = new QTableWidgetItem(matchLabel(match.status));
        status->setToolTip(match.detail);
        table->setItem(i, 2, status);
        auto *choice = new QComboBox(table);
        choice->addItem(tr("跳过"), QString());
        for (const QString &candidate : match.paths) {
            choice->addItem(candidate, candidate);
            choice->setItemData(choice->count() - 1, candidate, Qt::ToolTipRole);
        }
        if (match.status == SourceMatchStatus::Unique)
            choice->setCurrentIndex(1);
        table->setCellWidget(i, 3, choice);
        choices.append(choice);
    }
    table->setColumnWidth(0, 170);
    table->setColumnWidth(1, 215);
    table->setColumnWidth(3, 300);
    layout->addWidget(table);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, &dialog);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(845, 410);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    QHash<QString, QString> bindings;
    for (qsizetype i = 0; i < matches.size(); ++i) {
        const QString path = choices.at(i)->currentData().toString();
        if (!path.isEmpty())
            bindings.insert(matches.at(i).bookId, path);
    }
    return bindings;
}

void LibraryView::changeSource()
{
    const auto selected = selectedBooks();
    QVector<BookInfo> eligible;
    QHash<QString, QByteArray> fingerprints;
    for (const BookInfo &book : selected) {
        if (book.schemaVersion && !book.deleted && (book.mode == ImportMode::Reference
                                                   || book.sourceStatus == SourceStatus::Missing)) {
            eligible.append(book);
            fingerprints.insert(book.id, book.fingerprint);
        }
    }
    if (eligible.isEmpty()) {
        QMessageBox::information(this, tr("重新定位"), tr("请选择映射书籍或内部 PDF 缺失的拷贝书籍。"));
        return;
    }
    const auto mappings = previewSourceMatches(eligible);
    if (mappings.isEmpty())
        return;
    QStringList ids;
    for (const BookInfo &book : eligible) {
        if (mappings.contains(book.id))
            ids.append(book.id);
    }
    applyToBooks(tr("重新定位源文件"), ids,
        [&, this](const BookInfo &book, const LibraryIo &io, QString *error, QString *) {
            return m_manager->relocateSource(book.id, mappings.value(book.id), error, io,
                                             fingerprints.value(book.id));
        }, true);
}

void LibraryView::convertSelectedSources()
{
    const auto selected = selectedBooks();
    if (selected.isEmpty())
        return;
    bool accepted = false;
    const QStringList options{tr("转为拷贝模式"), tr("转为映射模式")};
    const QString choice = QInputDialog::getItem(this, tr("转换存储模式"),
        tr("目标模式"), options, selected.first().mode == ImportMode::Copy ? 1 : 0, false, &accepted);
    if (!accepted)
        return;
    const bool copy = choice == options.first();
    QVector<BookInfo> eligible;
    for (const BookInfo &book : selected) {
        if (book.schemaVersion && !book.deleted && book.mode != (copy ? ImportMode::Copy : ImportMode::Reference))
            eligible.append(book);
    }
    if (eligible.isEmpty()) {
        QMessageBox::information(this, tr("转换存储模式"), tr("选中书籍中没有适用的清单。"));
        return;
    }
    const auto mappings = copy ? QHash<QString, QString>() : previewSourceMatches(eligible);
    QVector<BookInfo> targets;
    QStringList ids;
    QHash<QString, BookInfo> snapshots;
    for (const BookInfo &book : eligible) {
        if (copy || mappings.contains(book.id)) {
            targets.append(book);
            ids.append(book.id);
            snapshots.insert(book.id, book);
        }
    }
    if (ids.isEmpty())
        return;
    bool upgrade;
    if (!confirmUpgrades(targets, &upgrade))
        return;

    QStringList reuseApproved;
    bool remove = false;
    if (copy) {
        if (!confirmBooks(tr("转为拷贝模式"), tr("校验外部 PDF 后在书籍目录中保存内部副本。"), ids))
            return;
        QStringList existing;
        for (const BookInfo &book : targets) {
            const QString dir = m_manager->store()->absoluteBookDirectory(book.directory);
            if (QFileInfo::exists(dir + QStringLiteral("/source.pdf")))
                existing.append(book.id);
        }
        if (!existing.isEmpty()
            && confirmBooks(tr("复用内部 PDF"), tr("允许复用内容完全一致的已有内部副本？"), existing))
            reuseApproved = existing;
    } else {
        QDialog dialog(this);
        dialog.setWindowTitle(tr("转为映射模式"));
        auto *layout = new QVBoxLayout(&dialog);
        auto *label = new QLabel(tr("将 %1 本书绑定到书库外的 PDF。").arg(ids.size()), &dialog);
        layout->addWidget(label);
        auto *cleanup = new QCheckBox(tr("转换并验证成功后清理原内部副本"), &dialog);
        layout->addWidget(cleanup);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        if (dialog.exec() != QDialog::Accepted)
            return;
        remove = cleanup->isChecked();
    }
    applyToBooks(tr("转换存储模式"), ids,
        [&, this](const BookInfo &book, const LibraryIo &io, QString *error, QString *notice) {
            const BookInfo base = snapshots.value(book.id);
            return m_manager->convertSource(book.id, copy ? ImportMode::Copy : ImportMode::Reference,
                mappings.value(book.id), upgrade && base.schemaVersion == 1, reuseApproved.contains(book.id), remove,
                error, notice, io, base.fingerprint);
        }, true);
}

} // namespace pano
