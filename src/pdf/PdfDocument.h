#pragma once

#include <QFile>
#include <QObject>
#include <QPdfDocument>
#include <QSizeF>
#include <QString>

#include <functional>
#include <memory>

namespace pano {

struct VerifiedPdfSource {
    std::unique_ptr<QFile> device;
    QString sha256;
    qint64 bytes = 0;
    qint64 verificationNs = 0;

    static VerifiedPdfSource prepare(const QString &path, const QString &expectedSha256,
        QString *error, const std::function<bool()> &cancelled = {},
        const std::function<void(qint64, qint64)> &progress = {});
};

// Thin, non-owning-by-Qt wrapper around QPdfDocument with file identity info.
// The wrapped document is only ever read; PANO never writes to the source PDF.
class PdfDocument : public QObject
{
    Q_OBJECT

public:
    explicit PdfDocument(QObject *parent = nullptr);

    bool load(const QString &filePath, QString *errorMessage = nullptr,
              const QString &expectedSha256 = QString());
    bool loadVerified(VerifiedPdfSource source, QString *errorMessage = nullptr);
    void close();

    bool isLoaded() const;
    QString filePath() const;
    QString fileName() const;
    QString sha256() const;
    qint64 fileSize() const;
    QString title() const;

    int pageCount() const;
    QSizeF pagePointSize(int pageIndex) const;

    QPdfDocument *pdf() const;
    QString lastError() const;

signals:
    void documentChanged();

private:
    std::unique_ptr<QFile> m_source;
    QPdfDocument m_pdf;
    QString m_filePath;
    QString m_sha256;
    qint64 m_fileSize = 0;
    QString m_lastError;
};

QString pdfErrorText(QPdfDocument::Error error);

} // namespace pano
