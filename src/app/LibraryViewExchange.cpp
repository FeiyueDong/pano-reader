#include "app/LibraryView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QPushButton>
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

bool LibraryView::chooseExchangeMode(const QString &title, ExchangeMode *mode, bool *includeHistory)
{
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    auto *form = new QFormLayout(&dialog);
    auto *choice = new QComboBox(&dialog);
    choice->addItems({tr("完整（包含经过校验的 PDF）"), tr("轻量（保留阅读成果，之后补回 PDF）")});
    form->addRow(tr("归档范围"), choice);
    QCheckBox *historical = nullptr;
    if (includeHistory) {
        historical = new QCheckBox(tr("包含旧协议的原始备份"), &dialog);
        form->addRow(historical);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    *mode = choice->currentIndex() == 0 ? ExchangeMode::Full : ExchangeMode::Light;
    if (historical)
        *includeHistory = historical->isChecked();
    return true;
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
    bool history = false;
    if (!chooseExchangeMode(tr("导出书籍包"), &mode, &history))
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

    const auto results = [&] {
        auto *store = m_manager->store();
        store->setSnapshotReadOnly(true);
        const auto unlock = qScopeGuard([store] { store->setSnapshotReadOnly(false); });
        return runBatch(tr("导出书籍包"), ids, [&](const QString &id, const LibraryIo &io) {
            const BookInfo book = m_manager->bookInfo(id, false);
            const QString output = batch ? uniquePackageName(QDir(target), book.title) : target;
            BatchResult result{book.title, BatchOutcome::Failed, {}, id};
            QStringList warnings;
            bool success = false;
            const auto exportTo = [&](bool allowWarnings) {
                io.run([&] {
                    success = DataExchange::exportBook(snapshot, id, mode, output, history, allowWarnings,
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
    }();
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

void LibraryView::backupLibrary()
{
    ExchangeMode mode;
    if (!chooseExchangeMode(tr("备份书库"), &mode))
        return;
    QString target = QFileDialog::getSaveFileName(this, tr("保存书库备份"), {}, tr("PANO 书库备份 (*.panolib)"),
                                                   nullptr, QFileDialog::DontConfirmOverwrite);
    if (target.isEmpty())
        return;
    if (!target.endsWith(QStringLiteral(".panolib"), Qt::CaseInsensitive))
        target += QStringLiteral(".panolib");

    ExchangeSnapshot snapshot;
    QString error;
    if (!makeSnapshot({}, &snapshot, &error)) {
        QMessageBox::warning(this, tr("无法准备书库备份"), error);
        return;
    }
    QStringList warnings;
    bool success = false;
    bool cancelled = false;
    withTask(tr("备份书库"), [&](const LibraryIo &io) {
        auto *store = m_manager->store();
        store->setSnapshotReadOnly(true);
        const auto unlock = qScopeGuard([store] { store->setSnapshotReadOnly(false); });
        const auto create = [&](bool allowWarnings) {
            io.run([&] {
                success = DataExchange::backupLibrary(snapshot, mode, target, allowWarnings, &warnings,
                    ArchiveControl{io.cancelled, io.progress, {}}, &error);
            });
        };
        create(false);
        if (!success && !io.isCancelled() && !warnings.isEmpty()
            && error == QStringLiteral("书库备份包含数据警告，需要确认后导出。")) {
            if (confirmWarnings(this, warnings))
                create(true);
            else
                cancelled = true;
        }
        cancelled |= io.isCancelled();
    });
    if (!success) {
        if (!cancelled)
            QMessageBox::warning(this, tr("书库备份失败"), error);
        return;
    }

    QMessageBox done(QMessageBox::Information, tr("书库备份已保存"),
        tr("%1\n%2 本书籍 · %3 · %4 MiB")
            .arg(target).arg(snapshot.books.size())
            .arg(mode == ExchangeMode::Full ? tr("完整") : tr("轻量"))
            .arg(QFileInfo(target).size() / (1024.0 * 1024.0), 0, 'f', 2),
        QMessageBox::Ok, this);
    done.setTextFormat(Qt::PlainText);
    if (!warnings.isEmpty())
        done.setDetailedText(warnings.join(QLatin1Char('\n')));
    done.exec();
}

void LibraryView::restoreLibraryBackup()
{
    const QString archive = QFileDialog::getOpenFileName(this, tr("选择书库备份"), {}, tr("PANO 书库备份 (*.panolib)"));
    if (archive.isEmpty())
        return;
    QString error;
    QJsonObject manifest;
    bool inspected = false;
    bool inspectCancelled = false;
    withTask(tr("读取备份清单"), [&](const LibraryIo &io) {
        io.run([&] { inspected = PackageArchive::inspect(archive, &manifest, &error); });
        inspectCancelled = io.isCancelled();
    });
    if (inspectCancelled)
        return;
    if (!inspected || manifest.value(QStringLiteral("format")) != QLatin1String("pano-library-backup")) {
        QMessageBox::warning(this, tr("无法读取书库备份"), error.isEmpty() ? tr("请选择有效的书库备份。") : error);
        return;
    }

    const QString libraryId = manifest.value(QStringLiteral("library_id")).toString();
    const QString kind = manifest.value(QStringLiteral("mode")) == QLatin1String("full")
        ? tr("完整（恢复为自包含 PDF 副本）") : tr("轻量（需要重新定位 PDF）");
    qint64 bytes = 0;
    for (const auto &file : manifest.value(QStringLiteral("files")).toArray())
        bytes += file.toObject().value(QStringLiteral("size_bytes")).toInteger();
    QJsonObject local;
    const QString localPath = QDir(appConfigDirectory()).filePath(QStringLiteral("sources.json"));
    const QFileInfo localInfo(localPath);
    const bool hasLocalOverrides = localInfo.isFile() && localInfo.size() < 4 * 1024 * 1024
        && readJsonObject(localPath, &local, nullptr)
        && local.value(QStringLiteral("libraries")).toObject().contains(libraryId);
    const bool alreadyKnown = m_manager->libraryId() == libraryId || hasLocalOverrides;
    const QString summary = tr("%1\n%2 本书籍 · 约 %3 MiB\n备份时间 %4%5")
        .arg(kind).arg(manifest.value(QStringLiteral("books")).toArray().size())
        .arg(bytes / (1024.0 * 1024.0), 0, 'f', 2)
        .arg(manifest.value(QStringLiteral("created_at")).toString(),
            alreadyKnown ? tr("\n本机已有这个书库身份，长期并存请选择独立副本。") : QString());
    const QStringList identities{tr("保留原书库身份（迁移或灾难恢复）"), tr("创建独立书库（新身份）")};
    bool accepted = false;
    const QString identity = QInputDialog::getItem(this, tr("恢复书库"), summary, identities,
                                                   alreadyKnown ? 1 : 0, false, &accepted);
    if (!accepted)
        return;
    const QString parent = QFileDialog::getExistingDirectory(this, tr("选择新书库的上级目录"));
    if (parent.isEmpty())
        return;
    const QString name = QInputDialog::getText(this, tr("新书库目录"), tr("请输入尚未使用的目录名"),
                                               QLineEdit::Normal, tr("PANO 恢复书库"), &accepted).trimmed();
    if (!accepted)
        return;
    if (!PackageArchive::safeMember(name) || name.contains(QLatin1Char('/'))) {
        QMessageBox::warning(this, tr("目录名无效"), tr("请选择可移植且尚未使用的单级目录名。"));
        return;
    }
    const QString target = QDir(parent).filePath(name);
    QStringList warnings;
    bool success = false;
    bool cancelled = false;
    withTask(tr("恢复书库"), [&](const LibraryIo &io) {
        const auto restore = [&](bool allowWarnings) {
            io.run([&] {
                success = DataExchange::restoreLibrary(archive, target, identity == identities.last(),
                    allowWarnings, &warnings, ArchiveControl{io.cancelled, io.progress, {}}, &error, manifest);
            });
        };
        restore(false);
        if (!success && !io.isCancelled() && !warnings.isEmpty()
            && error == QStringLiteral("书库备份含诊断警告，请确认后恢复。")) {
            if (confirmWarnings(this, warnings))
                restore(true);
            else
                cancelled = true;
        }
        cancelled |= io.isCancelled();
    });
    if (!success) {
        if (!cancelled)
            QMessageBox::warning(this, tr("书库恢复失败"), error);
        return;
    }
    QMessageBox done(QMessageBox::Information, tr("新书库已恢复"), target, QMessageBox::Close, this);
    done.setTextFormat(Qt::PlainText);
    auto *open = done.addButton(tr("打开恢复书库"), QMessageBox::AcceptRole);
    if (!warnings.isEmpty())
        done.setDetailedText(warnings.join(QLatin1Char('\n')));
    done.exec();
    if (done.clickedButton() == open)
        emit restoredLibraryOpenRequested(target);
}

void LibraryView::migrationGuide()
{
    QMessageBox guide(QMessageBox::Information, tr("迁移或创建独立副本"),
        tr("同机迁移时，关闭书库后可复制原目录并打开新位置。\n"
           "跨设备可使用完整备份；已经携带原 PDF 时，可用轻量备份并批量重新定位。\n"
           "恢复时选择新书库身份，即可长期独立使用副本。原书库和外部 PDF 保留。"),
        QMessageBox::Close, this);
    QPushButton *backup = nullptr;
    if (m_manager->isOpen())
        backup = guide.addButton(tr("创建备份…"), QMessageBox::ActionRole);
    auto *restore = guide.addButton(tr("从备份恢复…"), QMessageBox::ActionRole);
    guide.exec();
    if (guide.clickedButton() == backup && backup)
        backupLibrary();
    else if (guide.clickedButton() == restore)
        restoreLibraryBackup();
}

} // namespace pano
