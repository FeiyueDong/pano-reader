#include "app/ReaderWorkspace.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QMimeDatabase>
#include <QPushButton>
#include <QUrl>

#include "annotation/AnnotationImage.h"
#include "document/DocumentSession.h"
#include "settings/ToolPresets.h"

namespace pano {
namespace {

QString localLinkError(const QString &path)
{
    const QFileInfo file(path);
    const QString suffix = file.suffix().toLower();
    static const QHash<QString, QString> types{
        {QStringLiteral("pdf"), QStringLiteral("application/pdf")},
        {QStringLiteral("txt"), QStringLiteral("text/plain")},
        {QStringLiteral("png"), QStringLiteral("image/png")},
        {QStringLiteral("jpg"), QStringLiteral("image/jpeg")},
        {QStringLiteral("jpeg"), QStringLiteral("image/jpeg")},
        {QStringLiteral("webp"), QStringLiteral("image/webp")},
        {QStringLiteral("bmp"), QStringLiteral("image/bmp")}
    };
    if (!file.isAbsolute() || !file.isFile() || file.isSymLink() || file.isExecutable()
        || !types.contains(suffix))
        return QObject::tr("请选择可用的 PDF、TXT、PNG、JPEG、WebP 或 BMP 普通文件。");
    const auto mime = QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchContent);
    return mime.name() == types.value(suffix)
        ? QString() : QObject::tr("文件内容与其扩展名不符。");
}

bool editLink(QWidget *parent, AnnotationContent &content)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("编辑链接"));
    auto *form = new QFormLayout(&dialog);
    auto *type = new QComboBox(&dialog);
    type->addItem(QObject::tr("网页（HTTP/HTTPS）"), QStringLiteral("url"));
    type->addItem(QObject::tr("本地文件（跨设备可能失效）"), QStringLiteral("file"));
    type->setCurrentIndex(content.targetType == QLatin1String("file") ? 1 : 0);
    auto *location = new QLineEdit(content.target, &dialog);
    location->setMaxLength(4096);
    auto *label = new QLineEdit(content.label, &dialog);
    label->setMaxLength(512);
    auto *choose = new QPushButton(QObject::tr("选择文件…"), &dialog);
    auto *target = new QWidget(&dialog);
    auto *row = new QHBoxLayout(target);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(location);
    row->addWidget(choose);
    form->addRow(QObject::tr("类型"), type);
    form->addRow(QObject::tr("目标"), target);
    form->addRow(QObject::tr("名称"), label);
    auto *hint = new QLabel(&dialog);
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    const auto refresh = [&] {
        const bool file = type->currentData() == QLatin1String("file");
        choose->setVisible(file);
        location->setPlaceholderText(file ? QObject::tr("绝对路径") : QStringLiteral("https://example.org"));
        const QString path = location->text().trimmed();
        const bool valid = isValidAnnotationTarget(type->currentData().toString(), path);
        const QString error = file && valid ? localLinkError(path) : QString();
        hint->setText(error);
        hint->setVisible(!error.isEmpty());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(valid && error.isEmpty());
    };
    QObject::connect(location, &QLineEdit::textChanged, &dialog, refresh);
    QObject::connect(type, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(choose, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, QObject::tr("选择链接文件"), {},
            QObject::tr("PDF、文本和图片 (*.pdf *.txt *.png *.jpg *.jpeg *.webp *.bmp)"));
        if (!path.isEmpty())
            location->setText(QDir::fromNativeSeparators(path));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return false;
    content.targetType = type->currentData().toString();
    content.target = location->text().trimmed();
    content.label = label->text().trimmed();
    if (content.label.isEmpty()) {
        content.label = content.targetType == QLatin1String("file")
            ? QFileInfo(content.target).fileName().left(512) : QUrl(content.target).host().left(512);
    }
    return true;
}

bool editTextStyle(QWidget *parent, AnnotationStyle &style)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("文字样式"));
    auto *form = new QFormLayout(&dialog);
    auto *font = new QFontComboBox(&dialog);
    font->setCurrentFont(style.fontFamily.isEmpty() ? parent->font() : QFont(style.fontFamily));
    auto *size = new QDoubleSpinBox(&dialog);
    size->setRange(4, 144);
    size->setSuffix(QStringLiteral(" pt"));
    size->setValue(style.fontSizePt);
    auto *alignment = new QComboBox(&dialog);
    alignment->addItem(QObject::tr("左对齐"), int(Qt::AlignLeft));
    alignment->addItem(QObject::tr("居中"), int(Qt::AlignHCenter));
    alignment->addItem(QObject::tr("右对齐"), int(Qt::AlignRight));
    alignment->setCurrentIndex(qMax(0, alignment->findData(int(style.textAlignment))));
    auto *color = new QPushButton(style.textColor.name(QColor::HexArgb), &dialog);
    QColor selected = style.textColor;
    QObject::connect(color, &QPushButton::clicked, &dialog, [&] {
        const QColor next = QColorDialog::getColor(selected, &dialog, QObject::tr("文字颜色"),
                                                    QColorDialog::ShowAlphaChannel);
        if (next.isValid()) {
            selected = next;
            color->setText(selected.name(QColor::HexArgb));
        }
    });
    form->addRow(QObject::tr("字体"), font);
    form->addRow(QObject::tr("字号"), size);
    form->addRow(QObject::tr("对齐"), alignment);
    form->addRow(QObject::tr("文字颜色"), color);
    QColor borderColor = style.strokeColor;
    auto *border = new QPushButton(borderColor.name(QColor::HexArgb), &dialog);
    form->addRow(QObject::tr("边框颜色"), border);
    QObject::connect(border, &QPushButton::clicked, &dialog, [&] {
        const QColor next = QColorDialog::getColor(borderColor, &dialog, QObject::tr("边框颜色"));
        if (next.isValid()) {
            borderColor = next;
            border->setText(next.name(QColor::HexArgb));
        }
    });
    const QString initialFont = font->currentFont().family();
    const double initialSize = size->value();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    if (font->currentFont().family() != initialFont)
        style.fontFamily = font->currentFont().family();
    if (size->value() != initialSize)
        style.fontSizePt = size->value();
    style.textAlignment = Qt::Alignment(alignment->currentData().toInt());
    style.textColor = selected;
    style.strokeColor = borderColor;
    return true;
}

} // namespace

void ReaderWorkspace::editContentById(const QString &id)
{
    if (const auto *annotation = m_view->annotations()->find(id))
        editContentAnnotation(*annotation);
}

void ReaderWorkspace::editContentAnnotation(Annotation annotation)
{
    if (!m_session->canEditReadingData())
        return;
    QString imported;
    QString error;
    switch (annotation.type) {
    case AnnotationType::TextBox: {
        bool ok = false;
        annotation.content.text = QInputDialog::getMultiLineText(this, tr("文本框"),
            tr("输入纯文本。正文超过框时，页面显示会裁剪，正文仍完整保存。"),
            annotation.content.text, &ok);
        if (!ok || annotation.content.text.trimmed().isEmpty())
            return;
        break;
    }
    case AnnotationType::Link:
        if (!editLink(this, annotation.content))
            return;
        break;
    case AnnotationType::Image: {
        const QString path = QFileDialog::getOpenFileName(this, tr("导入页面图片"), {},
            tr("图片 (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > AnnotationImage::MaxBytes) {
            showStatus(tr("无法读取图片，或文件超过 20 MiB"));
            return;
        }
        QSize imageSize;
        imported = m_session->importAnnotationImage(file.read(AnnotationImage::MaxBytes + 1), &imageSize, &error);
        if (imported.isEmpty()) {
            showStatus(error);
            return;
        }
        annotation.content.asset = imported;
        if (annotation.id.isEmpty()) {
            const QSizeF paper = m_view->layout().pageSizePt(annotation.pageIndex);
            const QSizeF available(qMin(240.0, paper.width() * 0.55), qMin(200.0, paper.height() * 0.55));
            const QSizeF placed = QSizeF(imageSize).scaled(available, Qt::KeepAspectRatio);
            annotation.rect = QRectF(
                QPointF(qBound(0.0, annotation.rect.x(), qMax(0.0, paper.width() - placed.width())),
                        qBound(0.0, annotation.rect.y(), qMax(0.0, paper.height() - placed.height()))),
                placed);
        }
        break;
    }
    default:
        return;
    }
    if (!m_view->submitContentAnnotation(annotation, &error)) {
        if (!imported.isEmpty())
            m_session->discardUnpublishedAnnotationImage(imported);
        showStatus(error);
    }
}

void ReaderWorkspace::openContentLink(const QString &id)
{
    const auto *annotation = m_view->annotations()->find(id);
    if (!annotation || annotation->type != AnnotationType::Link)
        return;
    const auto content = annotation->content;
    if (!isValidAnnotationTarget(content.targetType, content.target)) {
        showStatus(tr("链接目标无效"));
        return;
    }
    QUrl url(content.target, QUrl::StrictMode);
    if (content.targetType == QLatin1String("file")) {
        const QString error = localLinkError(content.target);
        if (!error.isEmpty()) {
            showStatus(error);
            return;
        }
        url = QUrl::fromLocalFile(content.target);
    }
    if (!QDesktopServices::openUrl(url))
        showStatus(tr("系统无法打开此链接"));
}

void ReaderWorkspace::editObjectTextStyle()
{
    const auto *selected = currentAnnotation();
    if (!selected || (selected->type != AnnotationType::TextBox && selected->type != AnnotationType::Link))
        return;
    const auto id = selected->id;
    auto style = selected->style;
    if (editTextStyle(this, style))
        m_view->applyStyleToAnnotation(id, style);
}

void ReaderWorkspace::editPresetTextStyle()
{
    const auto tool = m_view->tool();
    if ((tool != PdfView::Tool::TextBox && tool != PdfView::Tool::Link) || !hasToolStyle())
        return;
    flushPendingStyle();
    auto style = m_view->defaultStyle();
    if (editTextStyle(this, style) && m_view->tool() == tool) {
        m_session->toolPresets()->setStyle(presetIdFor(tool), style);
        schedulePresetSave();
        reloadToolPreset();
    }
}

} // namespace pano
