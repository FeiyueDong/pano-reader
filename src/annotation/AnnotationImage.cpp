#include "AnnotationImage.h"

#include <QBuffer>
#include <QImageReader>

namespace pano::AnnotationImage {

bool validSize(const QSize &size)
{
    return !size.isEmpty() && size.width() <= 8192 && size.height() <= 8192
        && qint64(size.width()) * size.height() <= 24'000'000;
}

QImage decode(const QByteArray &bytes, int renderExtent)
{
    if (bytes.isEmpty() || bytes.size() > MaxBytes)
        return {};
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&buffer);
    const QByteArray format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "webp" && format != "bmp")
        return {};
    const QSize size = reader.size();
    if (!validSize(size))
        return {};
    reader.setAutoTransform(true);
    if (renderExtent > 0 && qMax(size.width(), size.height()) > renderExtent)
        reader.setScaledSize(size.scaled(renderExtent, renderExtent, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    return validSize(image.size()) ? image : QImage();
}

QByteArray png(const QImage &image)
{
    if (!validSize(image.size()))
        return {};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG") || bytes.size() > MaxBytes)
        return {};
    return bytes;
}

} // namespace pano::AnnotationImage
