#include "app/LibraryView.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

#include "exchange/DataExchange.h"
#include "library/LibraryManager.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

QString severityText(DataSeverity severity)
{
    switch (severity) {
    case DataSeverity::Information: return QObject::tr("信息");
    case DataSeverity::Warning: return QObject::tr("警告");
    case DataSeverity::Error: return QObject::tr("错误");
    case DataSeverity::Blocking: return QObject::tr("阻断");
    }
    return {};
}

QString nextAction(const DataIssue &issue)
{
    if (issue.code == QLatin1String("source.hash_mismatch")
        || issue.code == QLatin1String("source.read_failed"))
        return QObject::tr("核对源文件内容；内部 PDF 损坏的拷贝书籍不能通过重新定位覆盖，可从已校验的备份恢复");
    if (issue.code.startsWith(QStringLiteral("source.")) || issue.code == QLatin1String("document.source_unavailable"))
        return QObject::tr("重新定位并验证源文件");
    if (issue.code == QLatin1String("document.metadata_invalid"))
        return QObject::tr("可在书籍信息中编辑此字段");
    if (issue.affected.contains(DataOperation::EditReading) || issue.code.startsWith(QStringLiteral("bookmarks.")))
        return QObject::tr("保留原件，检查文件或从可信备份恢复");
    if (issue.severity == DataSeverity::Blocking)
        return QObject::tr("检查原文件及其目录，必要时恢复到新目录");
    return QObject::tr("查看对应文件");
}

QString storageText(const LibraryStorage &values)
{
    const auto size = [](qint64 bytes) { return QString::number(bytes / (1024.0 * 1024.0), 'f', 2); };
    return QObject::tr("书籍 %1 本，其中回收站 %2 本\n"
        "内部 PDF %3 MiB，索引与阅读 JSON %4 MiB，资源 %5 MiB，封面 %6 MiB\n"
        "协议备份 %7 MiB，派生报告 %8 MiB，临时数据 %9 MiB，其他书籍文件 %10 MiB\n"
        "映射外部 PDF 逻辑大小 %11 MiB，单独统计%12")
        .arg(values.books).arg(values.trashed)
        .arg(size(values.pdf), size(values.reading), size(values.assets), size(values.covers),
             size(values.protocolBackups), size(values.reports), size(values.temporary), size(values.other),
             size(values.mappedLogical), values.incomplete ? QObject::tr("。统计范围不完整。") : QString());
}

} // namespace

void LibraryView::showDataCheck(bool selected, bool storageOnly)
{
    ExchangeSnapshot snapshot;
    snapshot.root = m_manager->rootPath();
    snapshot.libraryId = m_manager->libraryId();
    snapshot.books = selected ? selectedBooks() : m_manager->books(true, false);
    bool full = false;
    if (!storageOnly) {
        bool accepted = false;
        const QStringList options{tr("快速检查"), tr("完整检查（包含 PDF 哈希和资源）")};
        const QString choice = QInputDialog::getItem(this, tr("数据检查"), tr("检查范围"), options,
                                                       0, false, &accepted);
        if (!accepted)
            return;
        full = choice == options.last();
    }

    DataCheck result;
    const bool calculateStorage = full || storageOnly;
    withTask(storageOnly ? tr("统计书库文件") : tr("检查书库数据"), [&](const LibraryIo &io) {
        io.run([&] {
            result = DataExchange::check(snapshot, full, calculateStorage, !selected,
                                         ArchiveControl{io.cancelled, io.progress, {}});
        });
    });
    if (!storageOnly && !result.cancelled) {
        for (const auto &checked : std::as_const(snapshot.books)) {
            const auto index = m_bookIndexes.value(checked.id, -1);
            if (index < 0)
                continue;
            const auto &cached = m_bookCache.at(index);
            if (checked.fingerprint != cached.fingerprint || checked.coverPath != cached.coverPath
                || checked.sourceStatus != cached.sourceStatus || checked.pdfPath != cached.pdfPath)
                m_pendingBookChanges[checked.id].insert(BookChange::Source);
        }
        applyPendingChanges();
    }
    for (const DataIssue &issue : m_manager->store()->issues()) {
        if (std::none_of(result.issues.cbegin(), result.issues.cend(),
                         [&](const DataIssue &listed) { return listed.path == issue.path; }))
            result.issues.append(issue);
    }

    QDialog dialog(this);
    dialog.setWindowTitle(storageOnly ? tr("书库存储统计") : tr("数据检查结果"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(tr("已检查 %1 / %2 本，%3 条记录%4").arg(result.checked)
        .arg(snapshot.books.size()).arg(result.issues.size()).arg(result.cancelled ? tr("，操作已取消") : QString()), &dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    if (calculateStorage) {
        auto *stats = new QLabel(storageText(result.storage), &dialog);
        stats->setWordWrap(true);
        layout->addWidget(stats);
    }

    auto *severity = new QComboBox(&dialog);
    severity->addItem(tr("所有级别"), -1);
    for (const auto value : {DataSeverity::Information, DataSeverity::Warning, DataSeverity::Error, DataSeverity::Blocking})
        severity->addItem(severityText(value), int(value));
    layout->addWidget(severity);
    auto *search = new QLineEdit(&dialog);
    search->setPlaceholderText(tr("筛选书名、书籍 ID、数据路径或原因"));
    layout->addWidget(search);
    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(5);
    table->setHorizontalHeaderLabels({tr("级别"), tr("书籍"), tr("文件或字段"), tr("原因"), tr("处理方式")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    layout->addWidget(table);

    QHash<QString, QString> titles;
    for (const auto &book : snapshot.books)
        titles.insert(book.id, book.title);
    const auto refresh = [&] {
        table->setRowCount(0);
        const QString query = search->text().trimmed();
        for (const auto &issue : std::as_const(result.issues)) {
            const QString title = titles.value(issue.bookId, issue.bookId);
            if ((severity->currentData().toInt() >= 0 && severity->currentData().toInt() != int(issue.severity))
                || (!query.isEmpty() && !title.contains(query, Qt::CaseInsensitive)
                    && !issue.bookId.contains(query, Qt::CaseInsensitive)
                    && !issue.path.contains(query, Qt::CaseInsensitive) && !issue.message.contains(query, Qt::CaseInsensitive)))
                continue;
            const int row = table->rowCount();
            table->insertRow(row);
            const QStringList cells{severityText(issue.severity), title, issue.path, issue.message, nextAction(issue)};
            for (int column = 0; column < cells.size(); ++column) {
                auto *cell = new QTableWidgetItem(cells.at(column));
                cell->setToolTip(column == 1 ? issue.bookId : cells.at(column));
                table->setItem(row, column, cell);
            }
        }
    };
    connect(severity, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(search, &QLineEdit::textChanged, &dialog, refresh);
    refresh();
    table->setColumnWidth(0, 75);
    table->setColumnWidth(2, 245);
    table->setColumnWidth(3, 300);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (!storageOnly && !selected && !result.cancelled) {
        const auto pending = m_manager->pendingBookImports();
        for (const auto &record : pending) {
            if (!record.recoverable())
                result.issues.append({QStringLiteral("library.pending_import_invalid"), DataSeverity::Blocking,
                    snapshot.libraryId, record.bookId, QStringLiteral(".pending-import"), record.detail, {}});
        }
        refresh();
        QVector<PendingBookImport> recoverable;
        for (const auto &record : pending) {
            if (record.recoverable())
                recoverable.append(record);
        }
        if (!recoverable.isEmpty()) {
            auto *resolve = buttons->addButton(tr("处理导入事务…"), QDialogButtonBox::ActionRole);
            connect(resolve, &QPushButton::clicked, &dialog, [&dialog, this, recoverable] {
                QStringList choices;
                for (const auto &record : recoverable)
                    choices.append(QStringLiteral("%1 · %2").arg(record.title, record.bookId));
                bool accepted = false;
                const QString choice = QInputDialog::getItem(&dialog, tr("处理导入事务"), tr("已发布书籍"),
                    choices, 0, false, &accepted);
                if (!accepted)
                    return;
                const auto &record = recoverable.at(choices.indexOf(choice));
                QMessageBox confirm(QMessageBox::Question, tr("处理导入事务"), record.title,
                    QMessageBox::Cancel, &dialog);
                confirm.setTextFormat(Qt::PlainText);
                confirm.setInformativeText(record.detail + QLatin1Char('\n') + tr(
                    "重试会保留较新的阅读位置与历史。也可结束待处理事项并归档原记录，保留当前阅读数据。"));
                auto *retry = confirm.addButton(tr("核对并重试"), QMessageBox::AcceptRole);
                auto *discard = confirm.addButton(tr("确认结束待处理事项"), QMessageBox::DestructiveRole);
                confirm.setDefaultButton(QMessageBox::Cancel);
                confirm.exec();
                if (confirm.clickedButton() != retry && confirm.clickedButton() != discard)
                    return;
                QString error;
                if (!m_manager->resolvePendingBookImport(record, confirm.clickedButton() == discard, &error)) {
                    QMessageBox::warning(&dialog, tr("导入事务仍待处理"),
                        error.isEmpty() ? tr("书库已变化，请重新检查。") : error);
                    return;
                }
                QMessageBox::information(&dialog, tr("导入事务已结束"),
                    tr("书籍主体已保留，原事务记录已归档。可再次执行数据检查。"));
                dialog.accept();
            });
        }
        summary->setText(tr("已检查 %1 / %2 本，%3 条记录").arg(result.checked)
            .arg(snapshot.books.size()).arg(result.issues.size()));
    }
    layout->addWidget(buttons);
    dialog.resize(980, 515);
    dialog.exec();
}

} // namespace pano
