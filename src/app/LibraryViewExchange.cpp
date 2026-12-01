#include "app/LibraryView.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScopeGuard>

#include "common/JsonUtils.h"
#include "exchange/DataExchange.h"
#include "library/LibraryManager.h"
#include "storage/LibraryStore.h"

namespace pano {

namespace {

QString uniquePackageName(const QDir &directory, QString title)
{
    title = title.simplified().left(75);
    title.replace(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]")), QStringLiteral("-"));
    while (title.endsWith(QLatin1Char('.')) || title.endsWith(QLatin1Char(' ')))
        title.chop(1);
    if (title.isEmpty() || !PackageArchive::safeMember(title))
        title = QStringLiteral("book");
    QString name = title + QStringLiteral(".panobook");
    int suffix = 2;
    while (QFileInfo(directory.filePath(name)).exists() || QFileInfo(directory.filePath(name)).isSymLink())
        name = QStringLiteral("%1-%2.panobook").arg(title).arg(suffix++);
    return directory.filePath(name);
}

bool confirmWarnings(QWidget *parent, const QStringList &warnings)
{
    QMessageBox box(QMessageBox::Warning, QObject::tr("归档包含数据警告"),
        QObject::tr("发现 %1 个需要留意的问题。是否保留可安全收集的原始数据并继续？").arg(warnings.size()),
        QMessageBox::Yes | QMessageBox::No, parent);
    box.setTextFormat(Qt::PlainText);
    box.setDetailedText(warnings.join(QLatin1Char('\n')));
    box.setDefaultButton(QMessageBox::No);
    return box.exec() == QMessageBox::Yes;
}

} // namespace

bool LibraryView::chooseExchangeMode(const QString &title, ExchangeMode *mode)
{
    const QStringList choices{tr("完整（包含经过校验的 PDF）"), tr("轻量（保留阅读成果，之后补回 PDF）")};
    bool accepted = false;
    const QString choice = QInputDialog::getItem(this, title, tr("归档范围"), choices, 0, false, &accepted);
    if (accepted)
        *mode = choice == choices.first() ? ExchangeMode::Full : ExchangeMode::Light;
    return accepted;
}

bool LibraryView::makeSnapshot(const QStringList &ids, ExchangeSnapshot *snapshot, QString *error)
{
    if (!m_manager->checkExchangeReady(error))
        return false;
    if (m_prepareSnapshot && !m_prepareSnapshot(ids, &snapshot->draftAssets, error))
        return false;
    snapshot->root = m_manager->rootPath();
    snapshot->libraryId = m_manager->libraryId();
    snapshot->indexFingerprint = sha256File(QDir(snapshot->root).filePath(QStringLiteral("library.json")));
    if (snapshot->indexFingerprint.isEmpty()) {
        if (error)
            *error = tr("无法读取正式书库索引。");
        return false;
    }
    if (ids.isEmpty()) {
        snapshot->books = m_manager->books(true, false);
    } else {
        for (const QString &id : ids)
            snapshot->books.append(m_manager->bookInfo(id, false));
    }
    return m_manager->checkExchangeReady(error);
}

void LibraryView::exportBookPackages()
{
    const QStringList ids = selectedBookIds();
    if (ids.isEmpty())
        return;
    ExchangeMode mode;
    if (!chooseExchangeMode(tr("导出书籍包"), &mode))
        return;
    QString target;
    const bool batch = ids.size() > 1;
    if (batch) {
        target = QFileDialog::getExistingDirectory(this, tr("选择多个书籍包的目标目录"));
    } else {
        target = QFileDialog::getSaveFileName(this, tr("保存书籍包"), {}, tr("PANO 书籍包 (*.panobook)"),
                                               nullptr, QFileDialog::DontConfirmOverwrite);
        if (!target.isEmpty() && !target.endsWith(QStringLiteral(".panobook"), Qt::CaseInsensitive))
            target += QStringLiteral(".panobook");
    }
    if (target.isEmpty())
        return;
    ExchangeSnapshot snapshot;
    QString error;
    if (!makeSnapshot(ids, &snapshot, &error)) {
        QMessageBox::warning(this, tr("无法准备书籍包"), error);
        return;
    }

    const auto results = runBatch(tr("导出书籍包"), ids, [&](const QString &id, const LibraryIo &io) {
        const BookInfo book = m_manager->bookInfo(id, false);
        const QString output = batch ? uniquePackageName(QDir(target), book.title) : target;
        BatchResult result{book.title, BatchOutcome::Failed, {}, id};
        QStringList warnings;
        bool success = false;
        auto *store = m_manager->store();
        store->setSnapshotReadOnly(true);
        const auto unlock = qScopeGuard([store] { store->setSnapshotReadOnly(false); });
        const auto exportTo = [&](bool allowWarnings) {
            io.run([&] {
                success = DataExchange::exportBook(snapshot, id, mode, output, false, allowWarnings,
                    &warnings, ArchiveControl{io.cancelled, io.progress, {}}, &result.detail);
            });
        };
        exportTo(false);
        if (!success && !warnings.isEmpty() && !io.isCancelled()
            && result.detail == QStringLiteral("书籍包包含数据警告，需要确认后导出。")) {
            if (confirmWarnings(this, warnings))
                exportTo(true);
            else
                result.outcome = BatchOutcome::Cancelled;
        }
        if (success) {
            result.outcome = BatchOutcome::Succeeded;
            result.detail = warnings.isEmpty() ? output : output + QLatin1Char('\n') + warnings.join(QLatin1Char('\n'));
        } else if (io.isCancelled()) {
            result.outcome = BatchOutcome::Cancelled;
        } else if (sha256File(QDir(snapshot.root).filePath(QStringLiteral("library.json"))) != snapshot.indexFingerprint) {
            result.stop = true;
        }
        return result;
    });
    showBatchResults(tr("导出书籍包"), results);
}

void LibraryView::importBookPackages()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("选择书籍包"), {}, tr("PANO 书籍包 (*.panobook)"));
    if (paths.isEmpty())
        return;
    const auto results = runBatch(tr("导入书籍包"), paths, [&](const QString &path, const LibraryIo &io) {
        BatchResult result{path, BatchOutcome::Failed, {}, {}};
        if (!m_manager->checkExchangeReady(&result.detail)) {
            result.stop = true;
            return result;
        }
        const QString root = m_manager->rootPath();
        BookPackage package;
        bool prepared = false;
        io.run([&] {
            prepared = DataExchange::prepareBook(path, root, &package,
                ArchiveControl{io.cancelled, io.progress, {}}, &result.detail);
        });
        if (io.isCancelled()) {
            result.outcome = BatchOutcome::Cancelled;
            return result;
        }
        if (!prepared)
            return result;
        if (const auto *existing = m_manager->data().book(package.document.id)) {
            bool identical = false;
            const QString destination = QDir(root).filePath(existing->directory);
            io.run([&] { identical = DataExchange::sameBook(package, destination); });
            const QString message = identical
                ? tr("目标书库已有相同书籍。是否使用新 ID 导入独立副本？")
                : tr("目标书库已有相同 ID，书籍内容不同或无法确认一致。是否使用新 ID 导入独立副本？");
            if (io.isCancelled() || QMessageBox::question(this, tr("书籍身份冲突"), message,
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                result.outcome = io.isCancelled() ? BatchOutcome::Cancelled : BatchOutcome::Skipped;
                return result;
            }
            if (!DataExchange::remapBook(&package, newStableId(), &result.detail))
                return result;
        }
        if (!package.warnings.isEmpty() && !confirmWarnings(this, package.warnings)) {
            result.outcome = BatchOutcome::Cancelled;
            return result;
        }
        const bool samePdf = !m_manager->findBookBySha256(package.document.sha256).isEmpty();
        QString notice;
        if (!m_manager->publishBookPackage(package, &notice, &result.detail)) {
            result.stop = !m_manager->checkExchangeReady(nullptr);
            return result;
        }
        result.bookId = package.document.id;
        result.outcome = BatchOutcome::Succeeded;
        result.detail = notice;
        if (samePdf)
            result.detail += tr("\n保留为独立书籍，源 PDF 与库中已有书籍相同。");
        if (!notice.isEmpty())
            result.stop = !m_manager->checkExchangeReady(nullptr);
        return result;
    });
    showBatchResults(tr("导入书籍包"), results);
    for (const BatchResult &result : results) {
        if (result.outcome == BatchOutcome::Succeeded) {
            selectBook(result.bookId);
            break;
        }
    }
}

} // namespace pano
