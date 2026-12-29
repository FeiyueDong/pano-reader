#include "app/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "app/LibraryView.h"
#include "library/LibraryManager.h"
#include "settings/SettingsManager.h"
#include "storage/LibraryStore.h"

namespace pano {
namespace {

bool readLibraryIdentity(const QString &path, LibraryData *data, QString *error)
{
    const QFileInfo manifest(QDir(path).filePath(QStringLiteral("library.json")));
    if (!manifest.isFile() || manifest.isSymLink()) {
        *error = QObject::tr("找不到可用的书库清单：%1").arg(manifest.absoluteFilePath());
        return false;
    }
    return LibraryStore::loadLibraryFile(manifest.absoluteFilePath(), data, error);
}

QString libraryEntryLabel(const LibraryWorkspace &entry, const QString &defaultId, const QString &activeId)
{
    QString label = entry.name;
    if (entry.id == defaultId)
        label += QObject::tr("（默认）");
    if (entry.id == activeId)
        label += QObject::tr("（已打开）");
    if (!QFileInfo(QDir(entry.path).filePath(QStringLiteral("library.json"))).isFile())
        label += QObject::tr("（离线或缺少清单）");
    return label;
}

QVector<LibraryWorkspace> sortedEntries(const SettingsManager *settings)
{
    auto entries = settings->libraries();
    const QString defaultId = settings->defaultLibraryId();
    std::stable_sort(entries.begin(), entries.end(), [&](const auto &left, const auto &right) {
        if ((left.id == defaultId) != (right.id == defaultId))
            return left.id == defaultId;
        return left.lastUsed > right.lastUsed;
    });
    return entries;
}

} // namespace

void MainWindow::newLibrary()
{
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString directory = QFileDialog::getExistingDirectory(
        this, tr("选择新书库目录"), documents.isEmpty() ? QDir::homePath() : documents,
        QFileDialog::ShowDirsOnly);
    if (!directory.isEmpty())
        openLibraryPath(directory, true);
}

void MainWindow::openLibrary()
{
    const auto *last = m_settings->libraryEntry(m_settings->lastLibraryId());
    const QString directory = QFileDialog::getExistingDirectory(
        this, tr("打开书库"), last ? last->path : QString(), QFileDialog::ShowDirsOnly);
    if (!directory.isEmpty())
        openLibraryPath(directory);
}

bool MainWindow::openLibraryPath(const QString &path, bool createIfMissing)
{
    const auto *entry = m_settings->libraryForPath(path);
    return switchLibrary(path, createIfMissing, entry ? entry->libraryId : QString());
}

void MainWindow::openLibraryEntry(const QString &id)
{
    if (const auto *entry = m_settings->libraryEntry(id))
        switchLibrary(entry->path, false, entry->libraryId);
}

void MainWindow::restoreStartup(const QString &path)
{
    const QStringList diagnostics = m_settings->diagnostics();
    if (!diagnostics.isEmpty()) {
        m_workspaceDiagnostic->setText(diagnostics.join(QLatin1Char('\n')));
        m_workspaceDiagnostic->show();
    }
    if (!path.isEmpty()) {
        openLibraryPath(path);
        return;
    }
    const QString startupId = m_settings->startupLibraryId();
    if (!startupId.isEmpty()) {
        const auto *entry = m_settings->libraryEntry(startupId);
        QString error;
        LibraryData candidate;
        if (!entry || !QFileInfo(QDir(entry->path).filePath(QStringLiteral("library.json"))).isFile()
            || !readLibraryIdentity(entry->path, &candidate, &error)) {
            // A moved/deleted library must not turn every launch into the same
            // modal error.  Stay on the selection page and surface the reason.
            setStatus(tr("上次使用的书库不可用，请从“我的书库”重新定位或选择其他书库。"));
            m_workspaceDiagnostic->setText(error.isEmpty()
                ? tr("上次使用的书库目录已不可用。") : error);
            m_workspaceDiagnostic->show();
        } else if (entry->libraryId.isEmpty() || candidate.id != entry->libraryId) {
            setStatus(tr("已记录的书库入口身份不符，请从“我的书库”重新定位：%1").arg(entry->path));
            m_workspaceDiagnostic->setText(tr("该目录中的书库身份与本机记录不一致，未自动打开。"));
            m_workspaceDiagnostic->show();
        } else {
            openLibraryEntry(startupId);
        }
    } else if (m_settings->settings().libraryStartup == LibraryStartup::Default)
        setStatus(tr("尚未设置默认书库，可在“我的书库”中选择。"));
}

bool MainWindow::switchLibrary(const QString &path, bool createIfMissing, const QString &expectedId)
{
    if (m_changingLibrary || m_libraryView->isBusy()) {
        setStatus(tr("书库正在处理任务，请完成后再切换。"));
        return false;
    }
    const QScopedValueRollback switching(m_changingLibrary, true);
    const QString target = SettingsManager::libraryPath(path);
    const QString previousPath = m_manager->isOpen() ? m_manager->rootPath() : QString();
    const QString previousId = m_manager->libraryId();
    const QString expected = expectedId;
    if (target.isEmpty()) {
        showError(tr("打开书库失败"), tr("书库路径为空。"));
        return false;
    }
    const auto *known = m_settings->libraryForPath(target);
    if (!createIfMissing && !previousPath.isEmpty() && known && known->id == m_activeLibraryEntry
        && (expected.isEmpty() || expected == previousId)) {
        m_tabs->setCurrentIndex(0);
        persistWorkspace();
        return true;
    }

    QString error;
    LibraryData candidate;
    if (createIfMissing) {
        const QFileInfo info(target);
        if (known || (info.exists() && (!info.isDir() || !QDir(target).isEmpty(
                QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System)))) {
            showError(tr("新建书库失败"), tr("请选择未登记的空目录或不存在的目录。"));
            return false;
        }
    } else {
        if (!readLibraryIdentity(target, &candidate, &error)) {
            showError(tr("打开书库失败"), error);
            return false;
        }
        if (!expected.isEmpty() && candidate.id != expected) {
            showError(tr("打开书库失败"), tr("目录中的书库身份与已记录入口不同：%1").arg(target));
            return false;
        }
        // A live switch keeps the current write lock until the old sessions have saved.
        const QFileInfo lockFile(QDir(target).filePath(QStringLiteral(".pano.lock")));
        if (!previousPath.isEmpty() && (lockFile.exists() || lockFile.isSymLink())) {
            QLockFile lock(lockFile.absoluteFilePath());
            qint64 pid = 0;
            QString host;
            QString application;
            lock.getLockInfo(&pid, &host, &application);
            showError(tr("打开书库失败"), tr("目标书库存在锁：%1（%2，PID %3）。")
                          .arg(lockFile.absoluteFilePath(), host).arg(pid));
            return false;
        }
    }

    if (!closeAllSessions(true, true))
        return false;
    const bool ok = createIfMissing ? m_manager->createLibrary(target, &error)
                                    : m_manager->openLibrary(target, &error, candidate.id);
    if (!ok) {
        if (!previousPath.isEmpty()) {
            QString reopenError;
            if (m_manager->openLibrary(previousPath, &reopenError, previousId)) {
                restoreLastSession(true);
            } else {
                m_activeLibraryEntry.clear();
                m_manager->closeLibrary();
                emit activeLibraryChanged();
                error += tr("\n重新打开原书库也失败：%1").arg(reopenError);
            }
        }
        showError(createIfMissing ? tr("新建书库失败") : tr("打开书库失败"), error);
        return false;
    }

    const QString directory = m_manager->rootPath();
    const QString name = QDir(directory).dirName();
    m_activeLibraryEntry = m_settings->rememberLibrary(directory, m_manager->libraryId(),
                                                       name.isEmpty() ? directory : name);
    updateWindowTitle();
    emit activeLibraryChanged();
    updateActions();
    const auto diagnostics = m_manager->diagnostics();
    setStatus(diagnostics.isEmpty() ? tr("书库已打开：%1").arg(directory)
                                    : tr("书库已打开，有 %1 项诊断信息可查看。").arg(diagnostics.size()));
    restoreLastSession();
    persistWorkspace();
    return true;
}

bool MainWindow::closeLibrary()
{
    if (!m_manager->isOpen() || m_changingLibrary || m_libraryView->isBusy())
        return false;
    const QScopedValueRollback switching(m_changingLibrary, true);
    if (!closeAllSessions(true, true))
        return false;
    m_activeLibraryEntry.clear();
    m_manager->closeLibrary();
    emit activeLibraryChanged();
    return true;
}

bool MainWindow::persistWorkspace()
{
    QString error;
    const bool saved = m_settings->saveWorkspace(&error);
    if (!saved && error != m_workspaceSaveError)
        setStatus(tr("无法保存本机工作区：%1").arg(error));
    m_workspaceSaveError = error;
    return saved;
}

void MainWindow::populateLibraryMenu()
{
    m_openLibraryMenu->clear();
    for (const auto &entry : sortedEntries(m_settings)) {
        auto *action = m_openLibraryMenu->addAction(
            libraryEntryLabel(entry, m_settings->defaultLibraryId(), m_activeLibraryEntry),
            this, [this, id = entry.id] { openLibraryEntry(id); });
        action->setToolTip(entry.path);
    }
    if (!m_openLibraryMenu->isEmpty())
        m_openLibraryMenu->addSeparator();
    m_openLibraryMenu->addAction(tr("浏览其他目录…"), this, &MainWindow::openLibrary);
    m_openLibraryMenu->addAction(tr("管理我的书库…"), this, &MainWindow::manageLibraries);
}

QWidget *MainWindow::buildLibraryEntries(QWidget *parent)
{
    auto *box = new QGroupBox(tr("我的书库"), parent);
    auto *layout = new QVBoxLayout(box);
    auto *list = new QListWidget(box);
    list->setObjectName(QStringLiteral("libraryEntries"));
    list->setWordWrap(true);
    layout->addWidget(list);
    auto *empty = new QLabel(tr("打开或新建书库后，这里会显示它的入口。"), box);
    empty->setWordWrap(true);
    layout->addWidget(empty);
    auto *buttons = new QHBoxLayout;
    auto *open = new QPushButton(tr("打开"), box);
    auto *manage = new QToolButton(box);
    manage->setText(tr("管理"));
    manage->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(manage);
    manage->setMenu(menu);
    buttons->addWidget(open);
    buttons->addWidget(manage);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    const auto selected = [list] {
        return list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString();
    };
    const auto refresh = [this, list, empty, selected] {
        const QString id = selected();
        list->clear();
        for (const auto &entry : sortedEntries(m_settings)) {
            auto *item = new QListWidgetItem(
                libraryEntryLabel(entry, m_settings->defaultLibraryId(), m_activeLibraryEntry)
                    + QLatin1Char('\n') + QDir::toNativeSeparators(entry.path), list);
            item->setData(Qt::UserRole, entry.id);
            item->setToolTip(entry.path);
            if (entry.id == id)
                list->setCurrentItem(item);
        }
        if (!list->currentItem() && list->count())
            list->setCurrentRow(0);
        empty->setVisible(list->count() == 0);
    };
    connect(m_settings, &SettingsManager::libraryEntriesChanged, box, refresh);
    connect(this, &MainWindow::activeLibraryChanged, box, refresh);
    connect(list, &QListWidget::currentItemChanged, box, [open, manage](QListWidgetItem *item) {
        open->setEnabled(item);
        manage->setEnabled(item);
    });
    const auto openSelected = [this, selected] { openLibraryEntry(selected()); };
    connect(open, &QPushButton::clicked, box, openSelected);
    connect(list, &QListWidget::itemActivated, box, openSelected);
    connect(menu, &QMenu::aboutToShow, box, [this, menu, selected, box] {
        menu->clear();
        const QString id = selected();
        const auto *entry = m_settings->libraryEntry(id);
        if (!entry)
            return;
        const bool isDefault = id == m_settings->defaultLibraryId();
        menu->addAction(isDefault ? tr("取消默认") : tr("设为默认"), this, [this, id, isDefault] {
            m_settings->setDefaultLibrary(isDefault ? QString() : id);
            persistWorkspace();
        });
        menu->addAction(tr("修改显示名称…"), this, [this, id, name = entry->name, box] {
            bool accepted = false;
            const QString label = QInputDialog::getText(box, tr("修改显示名称"), tr("本机显示名称"),
                                                       QLineEdit::Normal, name, &accepted);
            if (accepted && !label.trimmed().isEmpty()) {
                m_settings->renameLibrary(id, label);
                persistWorkspace();
                updateWindowTitle();
            }
        });
        auto *relocate = menu->addAction(tr("重新定位…"), this, [this, id] { relocateLibraryEntry(id); });
        relocate->setEnabled(id != m_activeLibraryEntry && !entry->libraryId.isEmpty());
        menu->addAction(tr("从列表移除…"), this, [this, id] { removeLibraryEntry(id); });
    });
    open->setEnabled(false);
    manage->setEnabled(false);
    refresh();
    return box;
}

void MainWindow::manageLibraries()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("管理我的书库"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(buildLibraryEntries(&dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(640, 360);
    dialog.exec();
}

void MainWindow::relocateLibraryEntry(const QString &id)
{
    const auto *entry = m_settings->libraryEntry(id);
    if (!entry || id == m_activeLibraryEntry || entry->libraryId.isEmpty())
        return;
    const QString selected = QFileDialog::getExistingDirectory(this, tr("重新定位书库"), entry->path);
    if (selected.isEmpty())
        return;
    const QString target = SettingsManager::libraryPath(selected);
    LibraryData candidate;
    QString error;
    if (!readLibraryIdentity(target, &candidate, &error)) {
        showError(tr("重新定位失败"), error);
        return;
    }
    if (!m_settings->relocateLibrary(id, target, candidate.id)) {
        showError(tr("重新定位失败"), tr("该目录的书库身份不匹配或已在列表中。可通过打开书库另行添加。"));
        return;
    }
    persistWorkspace();
}

void MainWindow::removeLibraryEntry(const QString &id)
{
    const auto *entry = m_settings->libraryEntry(id);
    if (!entry)
        return;
    if (QMessageBox::question(this, tr("移除书库入口"),
            tr("从本机列表移除“%1”及其标签记录？书库目录中的文件会保留。").arg(entry->name)) != QMessageBox::Yes)
        return;
    if (id == m_activeLibraryEntry && !closeLibrary())
        return;
    QString error;
    if (!m_settings->removeLibrary(id, &error))
        showError(tr("移除失败"), error);
}

} // namespace pano
