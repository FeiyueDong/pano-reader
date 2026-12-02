#include "pdf/PdfDocument.h"

#include "common/PerformanceTrace.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QThread>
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

VerifiedPdfSource VerifiedPdfSource::prepare(const QString &path, const QString &expectedSha256,
    QString *error, const std::function<bool()> &cancelled,
    const std::function<void(qint64, qint64)> &progress)
{
    const auto fail = [error](const QString &message) -> VerifiedPdfSource {
        if (error)
            *error = message;
        return {};
    };
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return fail(QObject::tr("文件不存在：%1").arg(path));
    const QString canonical = info.canonicalFilePath();
    const QDateTime modified = info.lastModified();
    const qint64 size = info.size();
    auto file = std::make_unique<QFile>(info.absoluteFilePath());
    if (!file->open(QIODevice::ReadOnly))
        return fail(QObject::tr("无法读取文件：%1").arg(file->errorString()));

    QElapsedTimer timer;
    timer.start();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    qint64 bytes = 0;
    qint64 lastProgress = -100;
    while (true) {
        if (cancelled && cancelled())
            return fail(QObject::tr("已取消文件校验。"));
        const qint64 got = file->read(buffer.data(), buffer.size());
        if (got < 0)
            return fail(QObject::tr("读取文件用于校验时失败。"));
        if (got == 0)
            break;
        hash.addData(QByteArrayView(buffer.constData(), got));
        bytes += got;
        const qint64 now = timer.elapsed();
        if (progress && now - lastProgress >= 75) {
            lastProgress = now;
            progress(bytes, size);
        }
    }
    const QFileInfo latest(path);
    if (canonical.isEmpty() || latest.canonicalFilePath() != canonical
        || latest.lastModified() != modified || latest.size() != size || file->size() != size
        || bytes != size || !file->seek(0))
        return fail(QObject::tr("校验期间源文件发生变化或无法复位。"));
    const QString sha256 = QString::fromLatin1(hash.result().toHex());
    if (!expectedSha256.isEmpty() && sha256.compare(expectedSha256, Qt::CaseInsensitive) != 0)
        return fail(QObject::tr("源文件内容已变化（SHA-256 不匹配）。为避免错误绑定，本次不打开。"));
    if (progress)
        progress(bytes, size);
    return {std::move(file), sha256, bytes, timer.nsecsElapsed()};
}

bool PdfDocument::load(const QString &filePath, QString *errorMessage,
                       const QString &expectedSha256)
{
    close();
    QString error;
    auto source = VerifiedPdfSource::prepare(filePath, expectedSha256, &error);
    if (!source.device) {
        m_lastError = error;
        if (errorMessage)
            *errorMessage = error;
        return false;
    }
    if (auto *trace = PerformanceTrace::current())
        trace->duration("source_hash", source.verificationNs);
    return loadVerified(std::move(source), errorMessage);
}

bool PdfDocument::loadVerified(VerifiedPdfSource source, QString *errorMessage)
{
    close();
    const auto fail = [this, errorMessage](const QString &message) {
        close();
        m_lastError = message;
        if (errorMessage)
            *errorMessage = message;
        return false;
    };
    if (!source.device || source.device->thread() != QThread::currentThread()
        || !source.device->isOpen() || !source.device->seek(0))
        return fail(tr("已校验的源文件设备不可用。"));

    m_source = std::move(source.device);
    PerformanceTimer loadTimer("pdf_load");
    m_pdf.load(m_source.get());
    if (m_pdf.error() != QPdfDocument::Error::None)
        return fail(pdfErrorText(m_pdf.error()));
    if (m_pdf.pageCount() <= 0)
        return fail(tr("PDF 中没有可显示的页面。"));

    loadTimer.finish();
    m_sha256 = source.sha256;
    m_fileSize = source.bytes;
    m_filePath = m_source->fileName();
    m_lastError.clear();
    emit documentChanged();
    return true;
}

void PdfDocument::close()
{
    if (m_pdf.status() != QPdfDocument::Status::Null)
        m_pdf.close();
    m_source.reset();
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
