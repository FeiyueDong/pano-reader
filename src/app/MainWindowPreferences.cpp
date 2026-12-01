#include "app/MainWindow.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QJsonObject>
#include <QVBoxLayout>

#include "app/LibraryView.h"
#include "app/ReaderWorkspace.h"
#include "document/DocumentSession.h"
#include "reader/PdfView.h"
#include "settings/SettingsManager.h"

namespace pano {

void MainWindow::exportPreferences()
{
    if (m_libraryView->isBusy())
        return;
    if (auto *workspace = currentWorkspace())
        workspace->flushPendingStyle();
    QString path = QFileDialog::getSaveFileName(this, tr("导出软件偏好"), {},
        tr("PANO 软件偏好 (*.panoconfig)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".panoconfig"), Qt::CaseInsensitive))
        path += QStringLiteral(".panoconfig");
    QString error;
    if (!m_settings->exportPreferences(path, &error)) {
        showError(tr("无法导出软件偏好"), error);
        return;
    }
    setStatus(tr("软件偏好已导出到 %1。").arg(path));
}

void MainWindow::importPreferences()
{
    if (m_libraryView->isBusy())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("导入软件偏好"), {},
        tr("PANO 软件偏好 (*.panoconfig)"));
    if (path.isEmpty())
        return;
    QJsonObject bundle;
    QStringList categories;
    QString error;
    if (!SettingsManager::previewPreferences(path, &bundle, &categories, &error)) {
        showError(tr("无法读取软件偏好"), error);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("选择要导入的软件偏好"));
    auto *layout = new QVBoxLayout(&dialog);
    const QHash<QString, QString> labels{
        {QStringLiteral("appearance"), tr("主题、字体和图标尺寸")},
        {QStringLiteral("behavior"), tr("阅读、编辑、导入和自动保存偏好")},
        {QStringLiteral("tools"), tr("工具预设和七槽快捷颜色")}
    };
    QHash<QString, QCheckBox *> choices;
    for (const auto &category : categories) {
        auto *choice = new QCheckBox(labels.value(category), &dialog);
        layout->addWidget(choice);
        choices.insert(category, choice);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList selected;
    for (auto it = choices.cbegin(); it != choices.cend(); ++it) {
        if (it.value()->isChecked())
            selected.append(it.key());
    }
    if (selected.isEmpty())
        return;
    if (auto *workspace = currentWorkspace())
        workspace->flushPendingStyle();
    if (!m_settings->importPreferences(bundle, selected, &error)) {
        showError(tr("无法应用软件偏好"), error);
        return;
    }
    for (DocumentSession *session : std::as_const(m_sessions)) {
        session->setAutosaveSeconds(m_settings->settings().autosaveSeconds);
        session->view()->setWheelTurnsPage(m_settings->settings().wheelTurnsPage);
        session->workspace()->reloadToolPreset();
    }
    updateActions();
    setStatus(tr("已保存导入的软件偏好。"));
}

} // namespace pano
