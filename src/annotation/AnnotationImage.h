#pragma once

#include <QImage>

namespace pano::AnnotationImage {

constexpr qint64 MaxBytes = 20 * 1024 * 1024;
bool validSize(const QSize &size);
QImage decode(const QByteArray &bytes, int renderExtent = 0);
QByteArray png(const QImage &image);

} // namespace pano::AnnotationImage
