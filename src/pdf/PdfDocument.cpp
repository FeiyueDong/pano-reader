#include "pdf/PdfDocument.h"

#include "common/PerformanceTrace.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

namespace pano {

QString pdfErrorText(QPdfDocument::Error error)
{
    switch (error) {
    case QPdfDocument::Error::None:
        return QString();
    case QPdfDocument::Error::FileNotFound:
        return QObject::tr("文件不存在或无法读取。");
    case QPdfDocument::Error::InvalidFileFormat:
        return QObject::tr("不是有效的 PDF 文件。");
    case QPdfDocument::Error::IncorrectPassword:
        return QObject::tr("PDF 已加密，当前版本不支持需要密码的文件。");
    case QPdfDocument::Error::UnsupportedSecurityScheme:
        return QObject::tr("PDF 使用了不支持的加密方式。");
    case QPdfDocument::Error::DataNotYetAvailable:
        return QObject::tr("PDF 数据尚未就绪。");
    case QPdfDocument::Error::Unknown:
        break;
    }
    return QObject::tr("PDF 打开失败（未知错误）。");
}

PdfDocument::PdfDocument(QObject *parent)
    : QObject(parent)
{
}

bool PdfDocument::load(const QString &filePath, QString *errorMessage,
                       const QString &expectedSha256)
{
    close();

    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        m_lastError = tr("文件不存在：%1").arg(filePath);
        if (errorMessage)
            *errorMessage = m_lastError;
        return false;
    }

    const auto fail = [this, errorMessage](const QString &message) {
        close();
        m_lastError = message;
        if (errorMessage)
            *errorMessage = message;
        return false;
    };

    m_source.setFileName(info.absoluteFilePath());
    if (!m_source.open(QIODevice::ReadOnly))
        return fail(tr("无法读取文件：%1").arg(m_source.errorString()));

    PerformanceTimer sourceTimer("source_hash");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&m_source) || !m_source.seek(0))
        return fail(tr("读取文件用于校验时失败。"));

    const QString sha256 = QString::fromLatin1(hash.result().toHex());
    if (!expectedSha256.isEmpty() && sha256.compare(expectedSha256, Qt::CaseInsensitive) != 0)
        return fail(tr("源文件内容已变化（SHA-256 不匹配）。为避免错误绑定，本次不打开。"));

    sourceTimer.finish();

    // Load the file handle used for validation, so a replacement at the same
    // path cannot be opened between validation and parsing.
    PerformanceTimer loadTimer("pdf_load");
    m_pdf.load(&m_source);
    if (m_pdf.error() != QPdfDocument::Error::None)
        return fail(pdfErrorText(m_pdf.error()));
    if (m_pdf.pageCount() <= 0)
        return fail(tr("PDF 中没有可显示的页面。"));

    loadTimer.finish();
    m_sha256 = sha256;
    m_fileSize = m_source.size();
    m_filePath = info.absoluteFilePath();
    m_lastError.clear();
    emit documentChanged();
    return true;
}

void PdfDocument::close()
{
    if (m_pdf.status() != QPdfDocument::Status::Null)
        m_pdf.close();
    m_source.close();
    const bool had = !m_filePath.isEmpty();
    m_filePath.clear();
    m_sha256.clear();
    m_fileSize = 0;
    m_lastError.clear();
    if (had)
        emit documentChanged();
}

bool PdfDocument::isLoaded() const
{
    return m_pdf.status() == QPdfDocument::Status::Ready && !m_filePath.isEmpty();
}

QString PdfDocument::filePath() const { return m_filePath; }
QString PdfDocument::sha256() const { return m_sha256; }
qint64 PdfDocument::fileSize() const { return m_fileSize; }

QString PdfDocument::fileName() const
{
    return m_filePath.isEmpty() ? QString() : QFileInfo(m_filePath).fileName();
}

QString PdfDocument::title() const
{
    const QVariant value = m_pdf.metaData(QPdfDocument::MetaDataField::Title);
    const QString title = value.toString().trimmed();
    return title.isEmpty() ? fileName() : title;
}

int PdfDocument::pageCount() const
{
    return isLoaded() ? m_pdf.pageCount() : 0;
}

QSizeF PdfDocument::pagePointSize(int pageIndex) const
{
    if (!isLoaded() || pageIndex < 0 || pageIndex >= m_pdf.pageCount())
        return QSizeF();
    return m_pdf.pagePointSize(pageIndex);
}

QPdfDocument *PdfDocument::pdf() const
{
    return const_cast<QPdfDocument *>(&m_pdf);
}

QString PdfDocument::lastError() const { return m_lastError; }

} // namespace pano
