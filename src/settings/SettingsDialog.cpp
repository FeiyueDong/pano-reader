#include "settings/SettingsDialog.h"

#include "reader/PageLayout.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QGroupBox>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "settings/SettingsManager.h"
#include "settings/ThemeManager.h"

namespace pano {

SettingsDialog::SettingsDialog(SettingsManager *settings, ThemeManager *themes, QWidget *parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_themes(themes)
{
    setWindowTitle(tr("设置"));
    resize(620, 520);

    auto *layout = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildAppearanceTab(), tr("界面"));
    m_tabs->addTab(buildDataTab(), tr("数据与存储"));
    m_tabs->addTab(buildReadingTab(), tr("阅读"));
    m_tabs->addTab(buildAnnotationTab(), tr("标注"));
    m_tabs->addTab(buildNoteTab(), tr("笔记"));
    m_tabs->addTab(buildShortcutsTab(), tr("快捷键"));
    layout->addWidget(m_tabs, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply,
                                         this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        commitSettings();
        const ToolPresets previousPresets = *m_settings->toolPresets();
        if (!flushPresetEdits())
            return;
        QString error;
        if (!m_settings->save(&error)) {
            QString rollbackError;
            if (!m_settings->saveToolPresets(previousPresets, &rollbackError) && !rollbackError.isEmpty())
                error += QStringLiteral("\n") + rollbackError;
            QMessageBox::warning(this, tr("保存设置失败"), error);
            return;
        }
        m_appliedSettings = m_settings->settings();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::rejectSettings);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this]() {
        commitSettings();
        const ToolPresets previousPresets = *m_settings->toolPresets();
        if (!flushPresetEdits())
            return;
        QString error;
        if (!m_settings->save(&error)) {
            QString rollbackError;
            if (!m_settings->saveToolPresets(previousPresets, &rollbackError) && !rollbackError.isEmpty())
                error += QStringLiteral("\n") + rollbackError;
            QMessageBox::warning(this, tr("保存设置失败"), error);
        } else {
            m_appliedSettings = m_settings->settings();
        }
    });
    layout->addWidget(buttons);

    m_loading = true;
    loadValues();
    m_loading = false;
    if (m_settings)
        m_appliedSettings = m_settings->settings();
}

QWidget *SettingsDialog::buildAppearanceTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *box = new QGroupBox(tr("外观"), widget);
    auto *form = new QFormLayout(box);

    m_themeCombo = new QComboBox(box);
    for (const ThemeInfo &theme : ThemeManager::themes())
        m_themeCombo->addItem(theme.name, theme.key);
    connect(m_themeCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("主题"), m_themeCombo);

    m_fontSpin = new QSpinBox(box);
    m_fontSpin->setRange(ThemeManager::MinUiFontSize, ThemeManager::MaxUiFontSize);
    m_fontSpin->setSuffix(tr(" pt"));
    connect(m_fontSpin, &QSpinBox::valueChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("界面字号"), m_fontSpin);

    m_editorFontSpin = new QSpinBox(box);
    m_editorFontSpin->setRange(8, 24);
    m_editorFontSpin->setSuffix(tr(" pt"));
    connect(m_editorFontSpin, &QSpinBox::valueChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("编辑器字号"), m_editorFontSpin);

    m_readFontSpin = new QSpinBox(box);
    m_readFontSpin->setRange(8, 28);
    m_readFontSpin->setSuffix(tr(" pt"));
    connect(m_readFontSpin, &QSpinBox::valueChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("阅读字号"), m_readFontSpin);

    m_iconSizeCombo = new QComboBox(box);
    m_iconSizeCombo->addItem(tr("小 (16 px)"), 16);
    m_iconSizeCombo->addItem(tr("中 (20 px)"), 20);
    m_iconSizeCombo->addItem(tr("大 (24 px)"), 24);
    connect(m_iconSizeCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("工具栏图标大小"), m_iconSizeCombo);

    layout->addWidget(box);
    auto *note = new QLabel(tr("主题和字号会立即应用到所有已打开的阅读标签；PDF 页面和已有标注颜色不受影响。"),
                            widget);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    return widget;
}

QWidget *SettingsDialog::buildDataTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *box = new QGroupBox(tr("书库"), widget);
    auto *form = new QFormLayout(box);
    m_startupMode = new QComboBox(box);
    m_startupMode->addItem(tr("上次使用的书库"), int(LibraryStartup::Last));
    m_startupMode->addItem(tr("指定默认书库"), int(LibraryStartup::Default));
    m_startupMode->addItem(tr("书库选择页"), int(LibraryStartup::Choose));
    form->addRow(tr("启动时打开"), m_startupMode);
    auto *defaultName = new QLabel(box);
    defaultName->setTextFormat(Qt::PlainText);
    defaultName->setWordWrap(true);
    const auto showDefault = [this, defaultName] {
        const auto *entry = m_settings ? m_settings->libraryEntry(m_settings->defaultLibraryId()) : nullptr;
        defaultName->setText(entry ? entry->name : tr("尚未设置"));
        defaultName->setToolTip(entry ? entry->path : QString());
    };
    connect(m_settings, &SettingsManager::libraryEntriesChanged, defaultName, showDefault);
    showDefault();
    form->addRow(tr("默认书库"), defaultName);
    auto *manage = new QPushButton(tr("管理我的书库…"), box);
    connect(manage, &QPushButton::clicked, this, &SettingsDialog::manageLibrariesRequested);
    form->addRow(QString(), manage);
    m_restoreTabs = new QCheckBox(tr("恢复上次打开的阅读标签"), box);
    form->addRow(m_restoreTabs);

    m_importModeCombo = new QComboBox(box);
    m_importModeCombo->addItem(tr("复制到书库"), static_cast<int>(ImportMode::Copy));
    m_importModeCombo->addItem(tr("引用原文件（不复制）"), static_cast<int>(ImportMode::Reference));
    form->addRow(tr("默认导入方式"), m_importModeCombo);
    layout->addWidget(box);

    auto *note = new QLabel(
        tr("书库中的 library.json、书籍目录、书架和阅读状态是正式数据；缓存与日志不写入书库。\n"
           "切换书库请使用“文件 → 打开书库”。"),
        widget);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    return widget;
}

QWidget *SettingsDialog::buildReadingTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *box = new QGroupBox(tr("启动与保存"), widget);
    auto *form = new QFormLayout(box);

    m_autosaveSpin = new QSpinBox(box);
    m_autosaveSpin->setRange(1, 30);
    m_autosaveSpin->setSuffix(tr(" 秒"));
    form->addRow(tr("标注自动保存延迟"), m_autosaveSpin);

    m_layoutCombo = new QComboBox(box);
    m_layoutCombo->addItem(tr("单页"), static_cast<int>(PageLayoutMode::SinglePage));
    m_layoutCombo->addItem(tr("连续单页"), static_cast<int>(PageLayoutMode::ContinuousSingle));
    m_layoutCombo->addItem(tr("双页"), static_cast<int>(PageLayoutMode::FacingPages));
    m_layoutCombo->addItem(tr("连续双页"), static_cast<int>(PageLayoutMode::ContinuousFacing));
    form->addRow(tr("默认页面布局"), m_layoutCombo);
    m_defaultZoomCombo = new QComboBox(box);
    m_defaultZoomCombo->addItem(tr("适合页面"), static_cast<int>(ZoomMode::FitPage));
    m_defaultZoomCombo->addItem(tr("适合宽度"), static_cast<int>(ZoomMode::FitWidth));
    m_defaultZoomCombo->addItem(tr("固定比例"), static_cast<int>(ZoomMode::Fixed));
    form->addRow(tr("默认缩放模式"), m_defaultZoomCombo);
    m_firstPageCheck = new QCheckBox(tr("双页布局首页单独显示"), box);
    form->addRow(m_firstPageCheck);
    m_pageGapSpin = new QSpinBox(box);
    m_pageGapSpin->setRange(8, 64);
    m_pageGapSpin->setSuffix(tr(" px"));
    form->addRow(tr("页面间距"), m_pageGapSpin);
    m_wheelTurnsCheck = new QCheckBox(tr("滚动到页边界后滚轮翻页"), box);
    form->addRow(m_wheelTurnsCheck);

    layout->addWidget(box);
    auto *note = new QLabel(tr("自动保存最长等待 30 秒；切换标签、关闭窗口和切换书库时会立即保存。"), widget);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    return widget;
}

QWidget *SettingsDialog::buildAnnotationTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *box = new QGroupBox(tr("工具预设"), widget);
    auto *form = m_presetForm = new QFormLayout(box);

    m_presetToolCombo = new QComboBox(box);
    for (const QString &toolId : ToolPresets::toolIds()) {
        if (toolId == QStringLiteral("select") || toolId == QStringLiteral("text")
            || toolId == QStringLiteral("eraser"))
            continue;
        m_presetToolCombo->addItem(ToolPresets::displayName(toolId), toolId);
    }
    connect(m_presetToolCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (m_loading || index < 0)
            return;
        storePresetEditor();
        loadPresetEditor(m_presetToolCombo->itemData(index).toString());
    });
    form->addRow(tr("工具"), m_presetToolCombo);

    m_strokeButton = new QPushButton(tr("选择颜色"), box);
    connect(m_strokeButton, &QPushButton::clicked, this, [this]() {
        const bool text = m_currentPresetTool == QLatin1String("text_box") || m_currentPresetTool == QLatin1String("link");
        const QColor initial = text ? m_style.textColor : m_style.strokeColor;
        const QColor color = QColorDialog::getColor(initial, this, tr("工具预设颜色"),
                                                    QColorDialog::ShowAlphaChannel);
        if (!color.isValid())
            return;
        if (text)
            m_style.textColor = color;
        else
            m_style.strokeColor = color;
        m_strokeButton->setText(color.name(QColor::HexArgb));
        m_strokeButton->setStyleSheet(
            QStringLiteral("background:%1; color:%2;")
                .arg(QColor(color.red(), color.green(), color.blue()).name(),
                     color.lightness() > 150 ? QStringLiteral("#20242b") : QStringLiteral("#ffffff")));
    });
    form->addRow(tr("描边"), m_strokeButton);

    m_presetBorderButton = new QPushButton(box);
    form->addRow(tr("边框颜色"), m_presetBorderButton);
    connect(m_presetBorderButton, &QPushButton::clicked, this, [this] {
        const QColor color = QColorDialog::getColor(m_style.strokeColor, this, tr("边框颜色"));
        if (color.isValid()) {
            m_style.strokeColor = color;
            m_presetBorderButton->setText(color.name(QColor::HexArgb));
        }
    });

    m_presetStrokeCheck = new QCheckBox(tr("显示描边"), box);
    m_presetStrokeCheck->setChecked(true);
    form->addRow(QString(), m_presetStrokeCheck);

    m_widthSpin = new QDoubleSpinBox(box);
    m_widthSpin->setRange(0.25, 200.0);
    m_widthSpin->setSingleStep(0.25);
    m_widthSpin->setSuffix(tr(" pt"));
    form->addRow(tr("线宽"), m_widthSpin);

    m_presetLineStyleCombo = new QComboBox(box);
    for (LineStyle style : {LineStyle::Solid, LineStyle::Dash, LineStyle::Dot,
                            LineStyle::DashDot, LineStyle::DashDotDot})
        m_presetLineStyleCombo->addItem(lineStyleDisplayName(style), static_cast<int>(style));
    form->addRow(tr("线型"), m_presetLineStyleCombo);

    auto *fillRow = new QWidget(box);
    auto *fillLayout = new QHBoxLayout(fillRow);
    fillLayout->setContentsMargins(0, 0, 0, 0);
    m_presetFillCheck = new QCheckBox(tr("填充"), fillRow);
    m_presetFillButton = new QPushButton(fillRow);
    m_presetFillButton->setFixedSize(40, 22);
    fillLayout->addWidget(m_presetFillCheck);
    fillLayout->addWidget(m_presetFillButton);
    connect(m_presetFillCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_currentPresetTool.isEmpty()) {
            m_style.fillColor = checked ? m_style.fillColor : QColor();
            storePresetEditor();
        }
    });
    connect(m_presetFillButton, &QPushButton::clicked, this, [this]() {
        QColor initial = m_style.fillColor.isValid() ? m_style.fillColor : QColor(QStringLiteral("#FFE066"));
        const QColor color = QColorDialog::getColor(initial, this, tr("选择填充颜色"),
                                                    QColorDialog::ShowAlphaChannel);
        if (!color.isValid())
            return;
        m_style.fillColor = color;
        m_presetFillCheck->setChecked(true);
        storePresetEditor();
        loadPresetEditor(m_currentPresetTool);
    });
    form->addRow(tr("填充"), fillRow);

    m_opacitySpin = new QSpinBox(box);
    m_opacitySpin->setRange(5, 100);
    m_opacitySpin->setSuffix(QStringLiteral("%"));
    form->addRow(tr("不透明度"), m_opacitySpin);

    m_blendCombo = new QComboBox(box);
    m_blendCombo->addItem(tr("正常"), static_cast<int>(BlendMode::Normal));
    m_blendCombo->addItem(tr("正片叠底"), static_cast<int>(BlendMode::Multiply));
    form->addRow(tr("混合模式"), m_blendCombo);

    m_presetResetButton = new QPushButton(tr("恢复该工具默认值"), box);
    connect(m_presetResetButton, &QPushButton::clicked, this, [this]() {
        const QString toolId = m_presetToolCombo->currentData().toString();
        if (toolId.isEmpty())
            return;
        m_presetEdits[toolId] = ToolPresets::defaultStyle(toolId);
        loadPresetEditor(toolId);
    });
    form->addRow(QString(), m_presetResetButton);

    layout->addWidget(box);
    auto *note = new QLabel(tr("预设按工具独立保存，新标注使用当前工具预设；已有标注不会被改写。"
                               "阅读器属性栏修改会写回同一份预设。"),
                            widget);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    return widget;
}

QWidget *SettingsDialog::buildNoteTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *box = new QGroupBox(tr("笔记编辑器"), widget);
    auto *form = new QFormLayout(box);
    m_editorModeCombo = new QComboBox(box);
    m_editorModeCombo->addItem(tr("仅编辑"), 0);
    m_editorModeCombo->addItem(tr("分栏"), 1);
    m_editorModeCombo->addItem(tr("仅预览"), 2);
    connect(m_editorModeCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::applyLiveSettings);
    form->addRow(tr("新笔记默认视图"), m_editorModeCombo);
    layout->addWidget(box);
    auto *note = new QLabel(tr("编辑器字号与阅读字号在“界面”页设置；窗口和分栏尺寸会按书籍记忆。"), widget);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch(1);
    return widget;
}

QWidget *SettingsDialog::buildShortcutsTab()
{
    auto *widget = new QWidget(this);
    auto *layout = new QVBoxLayout(widget);
    auto *table = new QTableWidget(widget);
    table->setColumnCount(2);
    table->setHorizontalHeaderLabels({tr("操作"), tr("快捷键")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);

    const QList<QPair<QString, QString>> shortcuts{
        {tr("选择 / 抓手 / 框选 / 选择文字"), QStringLiteral("V / G / B / T")},
        {tr("文本高亮 / 下划线 / 删除线"), QStringLiteral("H / U / S")},
        {tr("直线 / 矩形 / 椭圆"), QStringLiteral("L / R / O")},
        {tr("铅笔 / 荧光笔"), QStringLiteral("P / M")},
        {tr("橡皮 / 便签"), QStringLiteral("E / N")},
        {tr("撤销 / 重做"), tr("%1 / %2")
             .arg(QKeySequence(QKeySequence::Undo).toString(),
                  QKeySequence(QKeySequence::Redo).toString())},
        {tr("删除选中标注"), QStringLiteral("Delete")},
        {tr("复制选区或标注 / 粘贴标注"), QStringLiteral("Ctrl+C / Ctrl+V")},
        {tr("搜索或查找（按当前界面）"), QStringLiteral("Ctrl+F")},
        {tr("放大 / 缩小"), QStringLiteral("Ctrl++ / Ctrl+-")},
        {tr("适合宽度 / 适合页面"), QStringLiteral("Ctrl+1 / Ctrl+2")},
        {tr("顺时针旋转"), QStringLiteral("Ctrl+R")},
        {tr("全屏（阅读时）"), QStringLiteral("F11")},
        {tr("保存标注"), QStringLiteral("Ctrl+S")},
    };
    table->setRowCount(shortcuts.size());
    for (int row = 0; row < shortcuts.size(); ++row) {
        table->setItem(row, 0, new QTableWidgetItem(shortcuts.at(row).first));
        table->setItem(row, 1, new QTableWidgetItem(shortcuts.at(row).second));
    }
    table->resizeColumnsToContents();
    layout->addWidget(table);
    return widget;
}

void SettingsDialog::loadValues()
{
    if (!m_settings)
        return;
    const AppSettings &settings = m_settings->settings();
    m_originalSettings = settings;
    m_originalThemeKey = settings.themeKey;
    m_originalFontSize = settings.uiFontSize;
    const int themeIndex = m_themeCombo->findData(settings.themeKey);
    if (themeIndex >= 0)
        m_themeCombo->setCurrentIndex(themeIndex);
    m_fontSpin->setValue(settings.uiFontSize);
    if (m_editorFontSpin)
        m_editorFontSpin->setValue(settings.editorFontSize);
    if (m_readFontSpin)
        m_readFontSpin->setValue(settings.readFontSize);
    if (m_iconSizeCombo) {
        const int idx = m_iconSizeCombo->findData(settings.iconSize);
        if (idx >= 0) {
            m_iconSizeCombo->setCurrentIndex(idx);
        } else {
            // The data layer accepts 14..32 px while the usual presets are
            // 16/20/24.  Keep an imported or hand-edited value selectable so
            // simply confirming the dialog does not silently rewrite it to 20.
            m_iconSizeCombo->addItem(tr("自定义 (%1 px)").arg(settings.iconSize), settings.iconSize);
            m_iconSizeCombo->setCurrentIndex(m_iconSizeCombo->count() - 1);
        }
    }
    if (m_editorModeCombo) {
        const int idx = m_editorModeCombo->findData(settings.defaultEditorMode);
        m_editorModeCombo->setCurrentIndex(idx >= 0 ? idx : 1);
    }
    m_startupMode->setCurrentIndex(m_startupMode->findData(int(settings.libraryStartup)));
    m_restoreTabs->setChecked(settings.restoreOpenTabs);
    m_autosaveSpin->setValue(settings.autosaveSeconds);
    if (m_layoutCombo) {
        PageLayoutMode layoutMode = PageLayoutMode::ContinuousSingle;
        pageLayoutModeFromString(settings.defaultLayoutMode, &layoutMode);
        const int index = m_layoutCombo->findData(static_cast<int>(layoutMode));
        if (index >= 0)
            m_layoutCombo->setCurrentIndex(index);
        const int zoomIndex = m_defaultZoomCombo->findData(static_cast<int>(settings.defaultZoomMode));
        if (zoomIndex >= 0)
            m_defaultZoomCombo->setCurrentIndex(zoomIndex);
        m_firstPageCheck->setChecked(settings.firstPageAlone);
        m_pageGapSpin->setValue(settings.pageGap);
        m_wheelTurnsCheck->setChecked(settings.wheelTurnsPage);
    }
    if (m_importModeCombo) {
        const int index = m_importModeCombo->findData(static_cast<int>(settings.defaultImportMode));
        if (index >= 0)
            m_importModeCombo->setCurrentIndex(index);
    }

    m_presetEdits.clear();
    if (m_settings) {
        for (const QString &toolId : ToolPresets::toolIds())
            m_presetEdits.insert(toolId, m_settings->toolPresets()->style(toolId));
    }
    if (m_presetToolCombo && m_presetToolCombo->count() > 0) {
        m_presetToolCombo->setCurrentIndex(0);
        loadPresetEditor(m_presetToolCombo->itemData(0).toString());
    }
}

void SettingsDialog::storePresetEditor()
{
    if (m_currentPresetTool.isEmpty() || !m_widthSpin)
        return;
    AnnotationStyle style = m_style;
    style.opacity = m_opacitySpin->value() / 100.0;
    if (m_currentPresetTool == QStringLiteral("region_highlight")
        || m_currentPresetTool == QStringLiteral("image")) {
        m_presetEdits.insert(m_currentPresetTool, style);
        return;
    }
    style.strokeWidthPt = m_widthSpin->value();
    style.blend = static_cast<BlendMode>(m_blendCombo->currentData().toInt());
    if (m_presetStrokeCheck)
        style.strokeEnabled = m_presetStrokeCheck->isChecked();
    if (m_presetLineStyleCombo)
        style.lineStyle = static_cast<LineStyle>(m_presetLineStyleCombo->currentData().toInt());
    if (m_presetFillCheck && !m_presetFillCheck->isChecked())
        style.fillColor = QColor();
    m_presetEdits.insert(m_currentPresetTool, style);
}

void SettingsDialog::loadPresetEditor(const QString &toolId)
{
    if (toolId.isEmpty())
        return;
    const bool region = toolId == QStringLiteral("region_highlight");
    const bool image = toolId == QLatin1String("image");
    const bool text = toolId == QLatin1String("text_box") || toolId == QLatin1String("link");
    m_presetForm->setRowVisible(m_strokeButton, ToolPresets::hasColor(toolId));
    if (auto *label = qobject_cast<QLabel *>(m_presetForm->labelForField(m_strokeButton)))
        label->setText(region ? tr("高亮颜色") : text ? tr("文字颜色") : tr("描边"));
    for (QWidget *field : QList<QWidget *>{m_widthSpin, m_presetStrokeCheck,
                          m_presetLineStyleCombo, m_presetFillCheck->parentWidget(), m_blendCombo})
        m_presetForm->setRowVisible(field, !region && !image);
    const QSignalBlocker fillBlocker(m_presetFillCheck);
    m_currentPresetTool = toolId;
    const AnnotationStyle style = m_presetEdits.value(toolId, ToolPresets::defaultStyle(toolId));
    m_style = style;
    m_presetForm->setRowVisible(m_presetBorderButton, text);
    m_presetBorderButton->setText(style.strokeColor.name(QColor::HexArgb));
    m_widthSpin->setValue(style.strokeWidthPt);
    if (m_presetStrokeCheck)
        m_presetStrokeCheck->setChecked(style.strokeEnabled);
    if (m_presetLineStyleCombo) {
        const int lineIndex = m_presetLineStyleCombo->findData(static_cast<int>(style.lineStyle));
        if (lineIndex >= 0)
            m_presetLineStyleCombo->setCurrentIndex(lineIndex);
    }
    if (m_presetFillCheck) {
        m_presetFillCheck->setChecked(style.fillColor.isValid());
        m_presetFillButton->setText(style.fillColor.isValid()
                                        ? style.fillColor.name(QColor::HexArgb)
                                        : tr("无填充"));
    }
    m_opacitySpin->setValue(qRound(style.opacity * 100.0));
    const int blendIndex = m_blendCombo->findData(static_cast<int>(style.blend));
    if (blendIndex >= 0)
        m_blendCombo->setCurrentIndex(blendIndex);
    const QColor color = text ? style.textColor : style.strokeColor;
    if (color.isValid()) {
        m_strokeButton->setText(color.name(QColor::HexArgb));
        m_strokeButton->setStyleSheet(
            QStringLiteral("background:%1; color:%2;")
                .arg(QColor(color.red(), color.green(), color.blue()).name(),
                     color.lightness() > 150 ? QStringLiteral("#20242b") : QStringLiteral("#ffffff")));
    }
}

bool SettingsDialog::flushPresetEdits()
{
    if (!m_settings)
        return true;
    storePresetEditor();
    ToolPresets presets = *m_settings->toolPresets();
    for (auto it = m_presetEdits.constBegin(); it != m_presetEdits.constEnd(); ++it)
        presets.setStyle(it.key(), it.value());
    QString error;
    if (!m_settings->saveToolPresets(presets, &error)) {
        QMessageBox::warning(this, tr("保存工具预设失败"), error);
        return false;
    }
    return true;
}

AppSettings SettingsDialog::settingsFromControls() const
{
    AppSettings next = m_settings->settings();
    if (m_themeCombo)
        next.themeKey = m_themeCombo->currentData().toString();
    if (m_fontSpin)
        next.uiFontSize = m_fontSpin->value();
    if (m_editorFontSpin)
        next.editorFontSize = m_editorFontSpin->value();
    if (m_readFontSpin)
        next.readFontSize = m_readFontSpin->value();
    if (m_iconSizeCombo)
        next.iconSize = m_iconSizeCombo->currentData().toInt();
    if (m_editorModeCombo)
        next.defaultEditorMode = m_editorModeCombo->currentData().toInt();
    if (m_startupMode)
        next.libraryStartup = static_cast<LibraryStartup>(m_startupMode->currentData().toInt());
    if (m_restoreTabs)
        next.restoreOpenTabs = m_restoreTabs->isChecked();
    if (m_autosaveSpin)
        next.autosaveSeconds = m_autosaveSpin->value();
    if (m_layoutCombo) {
        next.defaultLayoutMode = pageLayoutModeToString(
            static_cast<PageLayoutMode>(m_layoutCombo->currentData().toInt()));
        next.defaultZoomMode = static_cast<ZoomMode>(m_defaultZoomCombo->currentData().toInt());
        next.firstPageAlone = m_firstPageCheck->isChecked();
        next.pageGap = m_pageGapSpin->value();
        next.wheelTurnsPage = m_wheelTurnsCheck->isChecked();
    }
    if (m_importModeCombo)
        next.defaultImportMode = static_cast<ImportMode>(m_importModeCombo->currentData().toInt());
    return next;
}

void SettingsDialog::applyLiveSettings()
{
    if (!m_settings || !m_themes || m_loading)
        return;
    // Live preview only affects appearance and note fonts.  Values edited on
    // other tabs are committed as one snapshot when the dialog is accepted, so
    // a single control change emits one combined notification instead of
    // rebuilding the theme once per field.
    AppSettings next = m_settings->settings();
    if (m_themeCombo)
        next.themeKey = m_themeCombo->currentData().toString();
    if (m_fontSpin)
        next.uiFontSize = m_fontSpin->value();
    if (m_editorFontSpin)
        next.editorFontSize = m_editorFontSpin->value();
    if (m_readFontSpin)
        next.readFontSize = m_readFontSpin->value();
    if (m_iconSizeCombo)
        next.iconSize = m_iconSizeCombo->currentData().toInt();
    if (m_editorModeCombo)
        next.defaultEditorMode = m_editorModeCombo->currentData().toInt();
    m_settings->applySettings(next);
    syncPreviewAppearance();
}

void SettingsDialog::commitSettings()
{
    if (!m_settings || m_loading)
        return;
    m_settings->applySettings(settingsFromControls());
    syncPreviewAppearance();
}

void SettingsDialog::syncPreviewAppearance()
{
    if (!m_themes || !m_settings)
        return;
    const auto &settings = m_settings->settings();
    ThemeId theme = ThemeId::ModernLight;
    ThemeManager::fromKey(settings.themeKey, &theme);
    const int points = settings.uiFontSize;
    if (m_themes->currentTheme() != theme || qApp->font().pointSize() != points)
        m_themes->applyAppearance(theme, points, qApp);
}

void SettingsDialog::reject()
{
    restoreAppliedSettings();
    QDialog::reject();
}

void SettingsDialog::rejectSettings()
{
    reject();
}

void SettingsDialog::restoreAppliedSettings()
{
    if (m_settings) {
        AppSettings next = m_settings->settings();
        next.themeKey = m_appliedSettings.themeKey;
        next.uiFontSize = m_appliedSettings.uiFontSize;
        next.editorFontSize = m_appliedSettings.editorFontSize;
        next.readFontSize = m_appliedSettings.readFontSize;
        next.iconSize = m_appliedSettings.iconSize;
        next.defaultEditorMode = m_appliedSettings.defaultEditorMode;
        next.libraryStartup = m_appliedSettings.libraryStartup;
        next.restoreOpenTabs = m_appliedSettings.restoreOpenTabs;
        next.autosaveSeconds = m_appliedSettings.autosaveSeconds;
        next.defaultImportMode = m_appliedSettings.defaultImportMode;
        next.defaultLayoutMode = m_appliedSettings.defaultLayoutMode;
        next.defaultZoomMode = m_appliedSettings.defaultZoomMode;
        next.firstPageAlone = m_appliedSettings.firstPageAlone;
        next.pageGap = m_appliedSettings.pageGap;
        next.wheelTurnsPage = m_appliedSettings.wheelTurnsPage;
        m_settings->applySettings(next);
    }
    syncPreviewAppearance();
}

AnnotationStyle SettingsDialog::annotationStyle() const
{
    AnnotationStyle style = m_style;
    style.strokeWidthPt = m_widthSpin->value();
    style.opacity = m_opacitySpin->value() / 100.0;
    style.blend = static_cast<BlendMode>(m_blendCombo->currentData().toInt());
    return style;
}

void SettingsDialog::setAnnotationStyle(const AnnotationStyle &style)
{
    m_style = style;
    if (m_widthSpin) {
        m_widthSpin->setValue(style.strokeWidthPt);
        m_opacitySpin->setValue(qRound(style.opacity * 100.0));
        const int blendIndex = m_blendCombo->findData(static_cast<int>(style.blend));
        if (blendIndex >= 0)
            m_blendCombo->setCurrentIndex(blendIndex);
    }
}

} // namespace pano
