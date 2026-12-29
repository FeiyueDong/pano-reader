#include "AnnotationRenderer.h"

#include "TextSelectionGeometry.h"

#include <QImage>
#include <QLineF>
#include <QPainterPathStroker>
#include <QtMath>
#include <numbers>

namespace pano {
namespace AnnotationRenderer {
namespace {

QPainterPath pathFromPoints(const QVector<QPointF> &points)
{
    QPainterPath path;
    if (points.isEmpty())
        return path;
    path.moveTo(points.first());
    for (int i = 1; i < points.size(); ++i)
        path.lineTo(points.at(i));
    return path;
}

QVector<QPolygonF> effectivePolygons(const Annotation &annotation)
{
    if (annotation.type == AnnotationType::Highlight
        || annotation.type == AnnotationType::Underline
        || annotation.type == AnnotationType::StrikeOut
        || annotation.type == AnnotationType::Squiggly) {
        return TextSelectionGeometry::normalize(annotation.polygons);
    }
    return annotation.polygons;
}

QPainterPath polygonPath(const Annotation &annotation)
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (const QPolygonF &polygon : effectivePolygons(annotation))
        path.addPolygon(polygon);
    return path;
}

QPainterPath strokedPath(const QPainterPath &path, qreal width)
{
    QPainterPathStroker stroker;
    stroker.setWidth(qMax<qreal>(0.5, width));
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);
    return stroker.createStroke(path);
}

QPainter::CompositionMode compositionMode(BlendMode mode)
{
    return mode == BlendMode::Multiply ? QPainter::CompositionMode_Multiply
                                       : QPainter::CompositionMode_SourceOver;
}

void paintHighlighter(QPainter &painter, const Annotation &annotation,
                      const QTransform &pageToView, const QRectF &pageRectInView,
                      qreal devicePixelRatio)
{
    QPainterPath path = pathFromPoints(annotation.path);
    if (path.elementCount() == 0)
        return;

    const qreal penWidth = qMax(1.0, annotation.style.strokeWidthPt);
    const qreal padding = penWidth / 2.0 + 2.0;
    QRectF strokeBounds = path.boundingRect().adjusted(-padding, -padding, padding, padding);
    if (annotation.path.size() == 1) {
        strokeBounds = QRectF(annotation.path.first(), QSizeF(0.0, 0.0))
                           .adjusted(-padding, -padding, padding, padding);
    }

    // Only rasterize the stroke's actual influence area. The mask is still
    // composited once for the whole stroke, so self-overlap does not build up.
    QRectF maskRect = pageToView.mapRect(strokeBounds).intersected(pageRectInView);
    if (maskRect.isEmpty())
        return;
    maskRect = maskRect.adjusted(-1.0, -1.0, 1.0, 1.0).intersected(pageRectInView);
    if (maskRect.isEmpty())
        return;

    const QSize maskSize(qMax(1, qCeil(maskRect.width() * devicePixelRatio)),
                         qMax(1, qCeil(maskRect.height() * devicePixelRatio)));
    // 4M pixels keeps one highlighter mask at ~16 MiB ARGB32 even at high DPI;
    // larger strokes use the vector fallback below.
    constexpr qint64 MaxMaskPixels = 4LL * 1024 * 1024;
    if (qint64(maskSize.width()) * maskSize.height() > MaxMaskPixels) {
        // Extremely zoomed or high-DPI viewports: fall back to a direct vector
        // stroke instead of allocating a viewport-sized mask for every repaint.
        painter.save();
        painter.setClipRect(pageRectInView);
        painter.setOpacity(qBound<qreal>(0.0, annotation.style.opacity, 1.0));
        painter.setCompositionMode(compositionMode(annotation.style.blend));
        painter.setWorldTransform(pageToView);
        QPen fallback(annotation.style.strokeColor, penWidth);
        fallback.setCapStyle(Qt::RoundCap);
        fallback.setJoinStyle(Qt::RoundJoin);
        if (annotation.path.size() == 1) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(annotation.style.strokeColor);
            painter.drawEllipse(annotation.path.first(), penWidth / 2.0, penWidth / 2.0);
        } else {
            painter.setPen(fallback);
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(path);
        }
        painter.restore();
        return;
    }
    QImage mask(maskSize, QImage::Format_ARGB32_Premultiplied);
    mask.setDevicePixelRatio(devicePixelRatio);
    mask.fill(Qt::transparent);

    {
        QPainter maskPainter(&mask);
        maskPainter.setRenderHint(QPainter::Antialiasing, true);
        maskPainter.setWorldTransform(pageToView
                                      * QTransform::fromTranslate(-maskRect.x(), -maskRect.y()));
        QPen pen(annotation.style.strokeColor, penWidth);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        maskPainter.setPen(pen);
        maskPainter.setBrush(Qt::NoBrush);
        if (annotation.path.size() == 1) {
            const qreal radius = pen.widthF() / 2.0;
            maskPainter.setBrush(annotation.style.strokeColor);
            maskPainter.setPen(Qt::NoPen);
            maskPainter.drawEllipse(annotation.path.first(), radius, radius);
        } else {
            maskPainter.drawPath(path);
        }
    }

    painter.save();
    painter.setClipRect(pageRectInView);
    painter.setOpacity(qBound<qreal>(0.0, annotation.style.opacity, 1.0));
    painter.setCompositionMode(compositionMode(annotation.style.blend));
    painter.drawImage(maskRect, mask);
    painter.restore();
}

} // namespace

QPainterPath geometryPath(const Annotation &annotation)
{
    switch (annotation.type) {
    case AnnotationType::Line:
        return pathFromPoints({annotation.p1, annotation.p2});
    case AnnotationType::Polyline:
        return pathFromPoints(annotation.path);
    case AnnotationType::Polygon: {
        QPainterPath path = pathFromPoints(annotation.path);
        if (annotation.path.size() >= 2)
            path.closeSubpath();
        return path;
    }
    case AnnotationType::Pencil:
    case AnnotationType::Highlighter:
        return pathFromPoints(annotation.path);
    case AnnotationType::TextBox:
    case AnnotationType::Image:
    case AnnotationType::Link:
    case AnnotationType::Rectangle: {
        QPainterPath path;
        path.addRect(annotation.rect.normalized());
        return path;
    }
    case AnnotationType::Ellipse: {
        QPainterPath path;
        path.addEllipse(annotation.rect.normalized());
        return path;
    }
    case AnnotationType::Highlight:
    case AnnotationType::Underline:
    case AnnotationType::StrikeOut:
    case AnnotationType::Squiggly:
        return polygonPath(annotation);
    case AnnotationType::NotePoint:
        return QPainterPath();
    }
    return QPainterPath();
}

QPainterPath hitPath(const Annotation &annotation, qreal tolerancePt)
{
    const qreal tolerance = qMax<qreal>(0.0, tolerancePt);
    const qreal strokeWidth = qMax<qreal>(1.0, annotation.style.strokeWidthPt);

    switch (annotation.type) {
    case AnnotationType::TextBox:
    case AnnotationType::Image:
    case AnnotationType::Link:
        return geometryPath(annotation);
    case AnnotationType::Rectangle:
    case AnnotationType::Ellipse: {
        QPainterPath path = geometryPath(annotation);
        QPainterPath result = strokedPath(path, strokeWidth + tolerance * 2.0);
        if (annotation.style.hasFill())
            result.addPath(path);
        return result;
    }
    case AnnotationType::Line:
        return strokedPath(geometryPath(annotation), strokeWidth + tolerance * 2.0);
    case AnnotationType::Polyline:
        return strokedPath(geometryPath(annotation), strokeWidth + tolerance * 2.0);
    case AnnotationType::Polygon: {
        QPainterPath path = geometryPath(annotation);
        QPainterPath result = strokedPath(path, strokeWidth + tolerance * 2.0);
        if (annotation.style.hasFill())
            result.addPath(path);
        return result;
    }
    case AnnotationType::Pencil:
        return strokedPath(geometryPath(annotation), strokeWidth + tolerance * 2.0);
    case AnnotationType::Highlighter:
        return strokedPath(geometryPath(annotation),
                           qMax(strokeWidth, 8.0) + tolerance * 2.0);
    case AnnotationType::Highlight:
    case AnnotationType::Underline:
    case AnnotationType::StrikeOut:
    case AnnotationType::Squiggly: {
        QPainterPath path = polygonPath(annotation);
        QPainterPath result = path;
        for (const QPolygonF &polygon : effectivePolygons(annotation)) {
            QPainterPath polygonPath;
            polygonPath.addPolygon(polygon);
            result.addPath(strokedPath(polygonPath, tolerance * 2.0));
        }
        return result;
    }
    case AnnotationType::NotePoint:
        return QPainterPath();
    }
    return QPainterPath();
}

bool hitTest(const Annotation &annotation, const QPointF &pagePoint, qreal tolerancePt)
{
    if (annotation.type == AnnotationType::NotePoint) {
        const qreal radius = qMax<qreal>(tolerancePt, 7.0);
        return QLineF(annotation.rect.topLeft(), pagePoint).length() <= radius;
    }

    const QPainterPath hit = hitPath(annotation, tolerancePt);
    if (hit.isEmpty())
        return false;
    return hit.contains(pagePoint);
}

void paintArrowHead(QPainter &painter, const QPointF &tip, const QPointF &toward,
                    LineEnding ending, const QPen &pen)
{
    if (ending == LineEnding::None || !pen.style())
        return;
    QLineF axis(toward, tip);
    if (axis.length() < 0.01)
        return;
    const qreal size = qBound<qreal>(3.0, pen.widthF() * 3.2, 12.0);
    const qreal angle = std::atan2(-axis.dy(), axis.dx());
    const QPointF back(tip.x() - std::cos(angle) * size,
                       tip.y() + std::sin(angle) * size);
    const qreal spread = size * 0.55;
    const QPointF left(back.x() - std::sin(angle) * spread,
                       back.y() - std::cos(angle) * spread);
    const QPointF right(back.x() + std::sin(angle) * spread,
                        back.y() + std::cos(angle) * spread);
    QPolygonF head;
    head << tip << left << right;
    if (ending == LineEnding::ClosedArrow) {
        painter.setPen(QPen(pen.color(), 1.0));
        painter.setBrush(pen.color());
        painter.drawPolygon(head);
    } else {
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(tip, left);
        painter.drawLine(tip, right);
    }
}

void paintSquiggly(QPainter &painter, const Annotation &annotation)
{
    QPen pen(annotation.style.strokeColor);
    pen.setWidthF(qMax<qreal>(0.5, annotation.style.strokeWidthPt));
    pen.setCapStyle(Qt::RoundCap);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    for (const QPolygonF &polygon : effectivePolygons(annotation)) {
        const QRectF box = polygon.boundingRect();
        if (box.width() < 1.0)
            continue;
        const qreal amplitude = qBound<qreal>(0.8, box.height() * 0.10, 2.0);
        const qreal baseY = box.bottom() - amplitude - 0.5;
        const qreal wavelength = qMax<qreal>(3.0, box.height() * 0.55);
        QPainterPath wave;
        wave.moveTo(box.left(), baseY);
        for (qreal x = box.left(); x <= box.right(); x += 0.75) {
            const qreal y = baseY + std::sin((x - box.left()) / wavelength
                                             * 2.0 * std::numbers::pi) * amplitude;
            wave.lineTo(x, y);
        }
        painter.drawPath(wave);
    }
}

void paint(QPainter &painter, const Annotation &annotation, const QTransform &pageToView,
           const QRectF &pageRectInView, qreal devicePixelRatio, const QImage &image)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setClipRect(pageRectInView);

    if (annotation.type == AnnotationType::Highlighter) {
        paintHighlighter(painter, annotation, pageToView, pageRectInView, devicePixelRatio);
        painter.restore();
        return;
    }

    if (annotation.type == AnnotationType::NotePoint) {
        const QPointF center = pageToView.map(annotation.rect.topLeft());
        const qreal radius = 6.0;
        painter.setOpacity(qBound<qreal>(0.0, annotation.style.opacity, 1.0));
        painter.setPen(QPen(QColor(255, 255, 255, 230), 1.5));
        painter.setBrush(annotation.style.strokeColor.isValid() ? annotation.style.strokeColor
                                                               : QColor(0xF5, 0x9E, 0x0B));
        painter.drawEllipse(center, radius, radius);
        painter.setPen(QPen(QColor(0x7A, 0x4A, 0x00), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(center, radius, radius);
        painter.restore();
        return;
    }

    painter.setOpacity(qBound<qreal>(0.0, annotation.style.opacity, 1.0));
    painter.setCompositionMode(compositionMode(annotation.style.blend));
    painter.setWorldTransform(pageToView);

    QPen pen(annotation.style.strokeColor);
    pen.setWidthF(qMax<qreal>(0.25, annotation.style.strokeWidthPt));
    pen.setStyle(toPenStyle(annotation.style.lineStyle));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(annotation.style.strokeEnabled ? pen : QPen(Qt::NoPen));
    painter.setBrush(Qt::NoBrush);

    switch (annotation.type) {
    case AnnotationType::Image:
        if (image.isNull()) {
            painter.fillRect(annotation.rect, QColor(235, 235, 235));
            painter.setPen(QColor(142, 41, 36));
            painter.setClipRect(annotation.rect, Qt::IntersectClip);
            painter.drawText(annotation.rect, Qt::AlignCenter | Qt::TextWordWrap,
                             QObject::tr("图片缺失或损坏"));
        } else {
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const QSizeF fit = QSizeF(image.size()).scaled(annotation.rect.size(), Qt::KeepAspectRatio);
            const QRectF target(annotation.rect.center() - QPointF(fit.width() / 2, fit.height() / 2), fit);
            painter.drawImage(target, image);
        }
        break;
    case AnnotationType::TextBox:
    case AnnotationType::Link: {
        const QRectF rect = annotation.rect;
        if (annotation.style.hasFill())
            painter.fillRect(rect, annotation.style.fillColor);
        if (annotation.style.strokeEnabled)
            painter.drawRect(rect);
        const QRectF textRect = rect.adjusted(3, 2, -3, -2);
        if (textRect.isEmpty())
            break;
        painter.setClipRect(textRect, Qt::IntersectClip);
        QFont font = painter.font();
        if (!annotation.style.fontFamily.isEmpty())
            font.setFamily(annotation.style.fontFamily);
        font.setPointSizeF(annotation.style.fontSizePt * 72 / painter.device()->logicalDpiY());
        painter.setFont(font);
        painter.setPen(annotation.style.textColor);
        if (annotation.type == AnnotationType::Link) {
            const QString label = painter.fontMetrics().elidedText(
                QStringLiteral("↗ ") + annotation.content.label, Qt::ElideRight, qFloor(textRect.width()));
            painter.drawText(textRect, annotation.style.textAlignment | Qt::AlignVCenter, label);
        } else {
            painter.drawText(textRect, annotation.style.textAlignment | Qt::AlignTop
                             | Qt::TextWordWrap | Qt::TextWrapAnywhere, annotation.content.text);
        }
        break;
    }
    case AnnotationType::Rectangle:
    case AnnotationType::Ellipse: {
        QPainterPath path = geometryPath(annotation);
        if (annotation.style.hasFill())
            painter.fillPath(path, annotation.style.fillColor);
        if (annotation.style.strokeEnabled)
            painter.drawPath(path);
        break;
    }
    case AnnotationType::Line:
        if (annotation.style.strokeEnabled) {
            painter.drawLine(annotation.p1, annotation.p2);
            paintArrowHead(painter, annotation.p2, annotation.p1,
                           annotation.style.endEnding, pen);
            paintArrowHead(painter, annotation.p1, annotation.p2,
                           annotation.style.startEnding, pen);
        }
        break;
    case AnnotationType::Polyline: {
        if (annotation.style.strokeEnabled) {
            painter.drawPath(geometryPath(annotation));
            if (annotation.path.size() >= 2) {
                const QPointF &first = annotation.path.first();
                const QPointF &last = annotation.path.last();
                paintArrowHead(painter, last, annotation.path.at(annotation.path.size() - 2),
                               annotation.style.endEnding, pen);
                paintArrowHead(painter, first, annotation.path.at(1),
                               annotation.style.startEnding, pen);
            }
        }
        break;
    }
    case AnnotationType::Polygon: {
        QPainterPath path = geometryPath(annotation);
        if (annotation.style.hasFill())
            painter.fillPath(path, annotation.style.fillColor);
        if (annotation.style.strokeEnabled)
            painter.drawPath(path);
        break;
    }
    case AnnotationType::Pencil: {
        if (annotation.path.size() == 1) {
            painter.setBrush(annotation.style.strokeColor);
            painter.setPen(Qt::NoPen);
            const qreal radius = pen.widthF() / 2.0;
            painter.drawEllipse(annotation.path.first(), radius, radius);
        } else {
            painter.drawPath(geometryPath(annotation));
        }
        break;
    }
    case AnnotationType::Highlight: {
        QPainterPath path = polygonPath(annotation);
        painter.fillPath(path, annotation.style.strokeColor);
        break;
    }
    case AnnotationType::Squiggly:
        if (annotation.style.strokeEnabled)
            paintSquiggly(painter, annotation);
        break;
    case AnnotationType::Underline:
    case AnnotationType::StrikeOut: {
        const qreal width = qMax<qreal>(0.25, annotation.style.strokeWidthPt);
        for (const QPolygonF &polygon : effectivePolygons(annotation)) {
            const QRectF box = polygon.boundingRect();
            qreal y = 0.0;
            if (annotation.type == AnnotationType::Underline)
                y = box.bottom() - width * 0.5 - 0.5;
            else
                y = box.center().y();
            painter.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
        }
        break;
    }
    case AnnotationType::Highlighter:
    case AnnotationType::NotePoint:
        break;
    }

    painter.restore();
}

} // namespace AnnotationRenderer
} // namespace pano
