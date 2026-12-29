#include "Annotation.h"

#include <QFileInfo>
#include <QMimeDatabase>
#include <QObject>
#include "common/TimeUtils.h"
#include "AnnotationGeometry.h"
#include "common/JsonUtils.h"

#include <QDir>
#include <QRegularExpression>
#include <QUrl>
#include <limits>

#include <QDateTime>
#include <QJsonArray>
#include <QLineF>
#include <QJsonValue>
#include <QUuid>

#include <cmath>

namespace pano {
namespace {

bool readFinite(const QJsonValue &value, qreal *out)
{
    if (!value.isDouble())
        return false;
    const qreal number = value.toDouble();
    if (!std::isfinite(number))
        return false;
    *out = number;
    return true;
}

bool readPoint(const QJsonValue &value, QPointF *out)
{
    if (!value.isArray())
        return false;
    const QJsonArray array = value.toArray();
    if (array.size() != 2)
        return false;
    qreal x = 0.0;
    qreal y = 0.0;
    if (!readFinite(array.at(0), &x) || !readFinite(array.at(1), &y))
        return false;
    *out = QPointF(x, y);
    return true;
}

QJsonArray toPointArray(const QPointF &point)
{
    return QJsonArray{point.x(), point.y()};
}

QJsonArray toRectArray(const QRectF &rect)
{
    return QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()};
}

QString colorToString(const QColor &color)
{
    if (!color.isValid())
        return QString();
    return color.name(QColor::HexArgb);
}

bool colorFromString(const QString &text, QColor *out)
{
    if (text.isEmpty())
        return false;
    const QColor color(text);
    if (!color.isValid())
        return false;
    *out = color;
    return true;
}

} // namespace

bool Annotation::isTextType() const
{
    return type == AnnotationType::Highlight || type == AnnotationType::Underline
        || type == AnnotationType::StrikeOut || type == AnnotationType::Squiggly;
}

bool Annotation::isContentType() const
{
    return type == AnnotationType::TextBox || type == AnnotationType::Image || type == AnnotationType::Link;
}

bool isSafeAnnotationAsset(const QString &path)
{
    return path.startsWith(QLatin1String("assets/")) && path.size() > 7
        && isSafeLibraryRelativePath(path) && QDir::cleanPath(path) == path
        && !path.endsWith(QLatin1Char('/')) && !path.contains(QLatin1Char(':'));
}

QString localAnnotationTargetError(const QString &path)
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

bool isValidAnnotationTarget(const QString &type, const QString &target)
{
    if (target.isEmpty() || target.size() > 4096 || target.contains(QChar::Null)
        || target.contains(QLatin1Char('\n')) || target.contains(QLatin1Char('\r')))
        return false;
    if (type == QLatin1String("url")) {
        const QUrl url(target, QUrl::StrictMode);
        return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty()
            && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
    }
    if (type != QLatin1String("file") || target.startsWith(QLatin1String("//")))
        return false;
    static const QRegularExpression drivePath(QStringLiteral("^[A-Za-z]:/"));
    return !target.contains(QLatin1Char('\\'))
        && (target.startsWith(QLatin1Char('/')) || drivePath.match(target).hasMatch());
}

QJsonObject annotationTextStyleToJson(const AnnotationStyle &style)
{
    const auto alignment = style.textAlignment == Qt::AlignHCenter ? "center"
        : style.textAlignment == Qt::AlignRight ? "right" : "left";
    return {{QStringLiteral("font_family"), style.fontFamily},
            {QStringLiteral("font_size_pt"), style.fontSizePt},
            {QStringLiteral("text_color"), colorToString(style.textColor)},
            {QStringLiteral("text_alignment"), QString::fromLatin1(alignment)}};
}

bool annotationTextStyleFromJson(const QJsonObject &object, AnnotationStyle &style)
{
    const auto family = object.value(QStringLiteral("font_family"));
    const auto size = object.value(QStringLiteral("font_size_pt"));
    const auto color = object.value(QStringLiteral("text_color"));
    const auto alignment = object.value(QStringLiteral("text_alignment"));
    if (!family.isUndefined()) {
        if (!family.isString() || family.toString().size() > 256 || family.toString().contains(QChar::Null))
            return false;
        style.fontFamily = family.toString();
    }
    if (!size.isUndefined() && (!readFinite(size, &style.fontSizePt)
        || style.fontSizePt < 4 || style.fontSizePt > 144))
        return false;
    if (!color.isUndefined() && (!color.isString() || !colorFromString(color.toString(), &style.textColor)))
        return false;
    if (!alignment.isUndefined()) {
        if (alignment == QLatin1String("left"))
            style.textAlignment = Qt::AlignLeft;
        else if (alignment == QLatin1String("center"))
            style.textAlignment = Qt::AlignHCenter;
        else if (alignment == QLatin1String("right"))
            style.textAlignment = Qt::AlignRight;
        else
            return false;
    }
    return true;
}

bool Annotation::isPathType() const
{
    return type == AnnotationType::Pencil || type == AnnotationType::Highlighter
        || type == AnnotationType::Polyline || type == AnnotationType::Polygon;
}

bool Annotation::isShapeType() const
{
    return type == AnnotationType::Line || type == AnnotationType::Rectangle
        || type == AnnotationType::Ellipse;
}

bool Annotation::isPolyline() const { return type == AnnotationType::Polyline; }
bool Annotation::isPolygon() const { return type == AnnotationType::Polygon; }

bool Annotation::isMovable() const
{
    return !isTextType();
}

bool Annotation::isResizable() const
{
    return isShapeType() || isPathType() || isContentType();
}

QRectF Annotation::bounds() const
{
    switch (type) {
    case AnnotationType::Line:
        return QRectF(p1, p2).normalized();
    case AnnotationType::Pencil:
    case AnnotationType::Highlighter:
    case AnnotationType::Polyline:
    case AnnotationType::Polygon:
        return pathBounds(path);
    case AnnotationType::NotePoint:
        return QRectF(rect.topLeft(), QSizeF(0.0, 0.0));
    default:
        return rect.normalized();
    }
}

bool annotationFitsPage(const Annotation &annotation, const QSizeF &pageSize, qreal tolerance)
{
    if (!std::isfinite(pageSize.width()) || !std::isfinite(pageSize.height())
        || pageSize.width() <= 0.0 || pageSize.height() <= 0.0 || tolerance < 0.0)
        return false;
    const QRectF bounds = annotation.bounds().normalized();
    if (!std::isfinite(bounds.x()) || !std::isfinite(bounds.y())
        || !std::isfinite(bounds.width()) || !std::isfinite(bounds.height()))
        return false;
    return bounds.left() >= -tolerance && bounds.top() >= -tolerance
        && bounds.right() <= pageSize.width() + tolerance
        && bounds.bottom() <= pageSize.height() + tolerance;
}

void Annotation::translate(const QPointF &delta)
{
    rect.translate(delta);
    p1 += delta;
    p2 += delta;
    for (QPointF &point : path)
        point += delta;
    for (QPolygonF &polygon : polygons)
        polygon.translate(delta);
}

void Annotation::setBounds(const QRectF &newBounds)
{
    if (!isResizable())
        return;

    const QRectF oldBounds = bounds();
    if (oldBounds.isNull())
        return;

    if (type == AnnotationType::Line) {
        const QVector<QPointF> mapped = mapPointsToBounds({p1, p2}, oldBounds, newBounds);
        if (mapped.size() == 2) {
            p1 = mapped.at(0);
            p2 = mapped.at(1);
            rect = QRectF(p1, p2).normalized();
        }
    } else if (isPathType()) {
        path = mapPointsToBounds(path, oldBounds, newBounds);
        rect = pathBounds(path);
    } else {
        rect = newBounds.normalized();
    }
}

QJsonObject Annotation::toJson() const
{
    QJsonObject root;
    root.insert(QStringLiteral("id"), id);
    root.insert(QStringLiteral("page_index"), pageIndex);
    root.insert(QStringLiteral("type"), annotationTypeName(type));

    // Phase 1 stores exactly the geometry needed by each type. The rectangle
    // is derived on load; writing it for lines, paths and text would duplicate
    // coordinates and invite drift.
    QJsonObject geometry;
    if (isTextType()) {
        QJsonArray polygonArray;
        for (const QPolygonF &polygon : polygons) {
            QJsonArray points;
            for (const QPointF &point : polygon)
                points.append(toPointArray(point));
            polygonArray.append(points);
        }
        geometry.insert(QStringLiteral("polygons"), polygonArray);
        geometry.insert(QStringLiteral("text_start"), textStart);
        geometry.insert(QStringLiteral("text_end"), textEnd);
        geometry.insert(QStringLiteral("text"), text);
    } else if (type == AnnotationType::Line) {
        geometry.insert(QStringLiteral("start"), toPointArray(p1));
        geometry.insert(QStringLiteral("end"), toPointArray(p2));
    } else if (isPathType()) {
        QJsonArray points;
        for (const QPointF &point : path)
            points.append(toPointArray(point));
        geometry.insert(QStringLiteral("points"), points);
    } else if (type == AnnotationType::NotePoint) {
        geometry.insert(QStringLiteral("point"), toPointArray(rect.topLeft()));
    } else {
        geometry.insert(QStringLiteral("x"), rect.x());
        geometry.insert(QStringLiteral("y"), rect.y());
        geometry.insert(QStringLiteral("width"), rect.width());
        geometry.insert(QStringLiteral("height"), rect.height());
    }
    root.insert(QStringLiteral("geometry"), geometry);

    QJsonObject styleObject;
    styleObject.insert(QStringLiteral("stroke_color"), colorToString(style.strokeColor));
    styleObject.insert(QStringLiteral("stroke_width_pt"), style.strokeWidthPt);
    styleObject.insert(QStringLiteral("fill_color"),
                       style.hasFill() ? QJsonValue(colorToString(style.fillColor)) : QJsonValue(QJsonValue::Null));
    styleObject.insert(QStringLiteral("opacity"), style.opacity);
    styleObject.insert(QStringLiteral("blend_mode"), blendModeName(style.blend));
    styleObject.insert(QStringLiteral("line_style"), lineStyleName(style.lineStyle));
    if (!style.strokeEnabled)
        styleObject.insert(QStringLiteral("stroke_enabled"), false);
    if (type == AnnotationType::Line || type == AnnotationType::Polyline) {
        if (style.startEnding != LineEnding::None)
            styleObject.insert(QStringLiteral("start_ending"), lineEndingName(style.startEnding));
        if (style.endEnding != LineEnding::None)
            styleObject.insert(QStringLiteral("end_ending"), lineEndingName(style.endEnding));
    }
    if (type == AnnotationType::TextBox || type == AnnotationType::Link) {
        const auto textStyle = annotationTextStyleToJson(style);
        for (auto it = textStyle.constBegin(); it != textStyle.constEnd(); ++it)
            styleObject.insert(it.key(), it.value());
    }
    root.insert(QStringLiteral("style"), styleObject);
    if (isContentType()) {
        QJsonObject value;
        if (type == AnnotationType::TextBox)
            value.insert(QStringLiteral("text"), content.text);
        else if (type == AnnotationType::Image)
            value.insert(QStringLiteral("asset"), content.asset);
        else
            value = {{QStringLiteral("target_type"), content.targetType},
                     {QStringLiteral("target"), content.target},
                     {QStringLiteral("label"), content.label}};
        root.insert(QStringLiteral("content"), value);
    }

    root.insert(QStringLiteral("created_at"), createdAt);
    root.insert(QStringLiteral("modified_at"), modifiedAt);

    return root;
}

bool isValidPathGeometry(AnnotationType type, const QVector<QPointF> &points,
                         QString *errorMessage)
{
    const auto reject = [errorMessage](const QString &message) {
        if (errorMessage)
            *errorMessage = message;
        return false;
    };
    if (type != AnnotationType::Polyline && type != AnnotationType::Polygon)
        return true;
    if (points.size() < (type == AnnotationType::Polygon ? 3 : 2))
        return reject(type == AnnotationType::Polygon
                          ? QStringLiteral("多边形至少需要三个顶点。")
                          : QStringLiteral("折线至少需要两个顶点。"));
    for (const QPointF &point : points) {
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()))
            return reject(QStringLiteral("顶点坐标必须是有限数值。"));
    }
    for (int index = 1; index < points.size(); ++index) {
        if (QLineF(points.at(index - 1), points.at(index)).length() < 1e-4)
            return reject(QStringLiteral("相邻顶点不能重合。"));
    }
    if (type == AnnotationType::Polyline)
        return true;
    double area2 = 0.0;
    for (int index = 0; index < points.size(); ++index) {
        const QPointF &a = points.at(index);
        const QPointF &b = points.at((index + 1) % points.size());
        area2 += a.x() * b.y() - b.x() * a.y();
    }
    if (std::abs(area2) < 1.0)
        return reject(QStringLiteral("多边形顶点不能共线。"));
    return true;
}

bool Annotation::fromJson(const QJsonObject &object, Annotation *out, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };

    Annotation result;
    result.id = object.value(QStringLiteral("id")).toString();
    if (result.id.trimmed().isEmpty())
        return fail(QStringLiteral("标注缺少有效 id"));
    if (!object.value(QStringLiteral("page_index")).isDouble())
        return fail(QStringLiteral("标注 %1 缺少 page_index").arg(result.id));
    const qreal pageValue = object.value(QStringLiteral("page_index")).toDouble();
    if (!std::isfinite(pageValue) || pageValue < 0.0 || pageValue != std::floor(pageValue)
        || pageValue > std::numeric_limits<int>::max())
        return fail(QStringLiteral("标注 %1 的 page_index 无效").arg(result.id));
    result.pageIndex = static_cast<int>(pageValue);

    const QString typeName = object.value(QStringLiteral("type")).toString();
    if (!annotationTypeFromString(typeName, &result.type))
        return fail(QStringLiteral("标注 %1 的类型无效：%2").arg(result.id, typeName));

    const QJsonObject geometry = object.value(QStringLiteral("geometry")).toObject();
    const auto readRect = [&](QRectF *rect) {
        qreal x = 0.0;
        qreal y = 0.0;
        qreal width = 0.0;
        qreal height = 0.0;
        if (!readFinite(geometry.value(QStringLiteral("x")), &x)
            || !readFinite(geometry.value(QStringLiteral("y")), &y)
            || !readFinite(geometry.value(QStringLiteral("width")), &width)
            || !readFinite(geometry.value(QStringLiteral("height")), &height)) {
            return false;
        }
        if (width < 0.0 || height < 0.0)
            return false;
        *rect = QRectF(x, y, width, height);
        return true;
    };

    if (result.isTextType()) {
        if (!geometry.value(QStringLiteral("polygons")).isArray())
            return fail(QStringLiteral("标注 %1 缺少文字多边形").arg(result.id));
        const QJsonArray polygons = geometry.value(QStringLiteral("polygons")).toArray();
        if (polygons.isEmpty())
            return fail(QStringLiteral("标注 %1 的文字多边形为空").arg(result.id));
        QRectF bounds;
        bool hasBounds = false;
        for (const QJsonValue &polygonValue : polygons) {
            if (!polygonValue.isArray())
                return fail(QStringLiteral("标注 %1 的文字多边形无效").arg(result.id));
            QPolygonF polygon;
            for (const QJsonValue &pointValue : polygonValue.toArray()) {
                QPointF point;
                if (!readPoint(pointValue, &point))
                    return fail(QStringLiteral("标注 %1 的文字多边形顶点无效").arg(result.id));
                polygon.append(point);
            }
            if (polygon.size() < 3)
                return fail(QStringLiteral("标注 %1 的文字多边形顶点过少").arg(result.id));
            const QRectF polygonBounds = polygon.boundingRect();
            bounds = hasBounds ? bounds.united(polygonBounds) : polygonBounds;
            hasBounds = true;
            result.polygons.append(polygon);
        }
        result.rect = bounds;
        result.textStart = geometry.value(QStringLiteral("text_start")).toInt(-1);
        result.textEnd = geometry.value(QStringLiteral("text_end")).toInt(-1);
        result.text = geometry.value(QStringLiteral("text"))
                          .toString(geometry.value(QStringLiteral("excerpt")).toString());
    } else if (result.type == AnnotationType::Line) {
        const QJsonValue startValue = geometry.contains(QStringLiteral("start"))
                                          ? geometry.value(QStringLiteral("start"))
                                          : geometry.value(QStringLiteral("p1"));
        const QJsonValue endValue = geometry.contains(QStringLiteral("end"))
                                        ? geometry.value(QStringLiteral("end"))
                                        : geometry.value(QStringLiteral("p2"));
        if (!readPoint(startValue, &result.p1) || !readPoint(endValue, &result.p2)) {
            return fail(QStringLiteral("标注 %1 的直线端点无效").arg(result.id));
        }
        result.rect = QRectF(result.p1, result.p2).normalized();
    } else if (result.type == AnnotationType::NotePoint) {
        const QJsonValue pointValue = geometry.contains(QStringLiteral("point"))
                                          ? geometry.value(QStringLiteral("point"))
                                          : geometry.value(QStringLiteral("p1"));
        if (pointValue.isArray()) {
            if (!readPoint(pointValue, &result.p1))
                return fail(QStringLiteral("标注 %1 的笔记定位点无效").arg(result.id));
        } else if (!readRect(&result.rect)) {
            return fail(QStringLiteral("标注 %1 的笔记定位点无效").arg(result.id));
        } else {
            result.p1 = result.rect.topLeft();
        }
        result.rect = QRectF(result.p1, QSizeF(0.0, 0.0));
    } else if (result.isPathType()) {
        if (!geometry.value(QStringLiteral("points")).isArray())
            return fail(QStringLiteral("标注 %1 缺少路径点").arg(result.id));
        const QJsonArray points = geometry.value(QStringLiteral("points")).toArray();
        if (points.size() < 1)
            return fail(QStringLiteral("标注 %1 的路径为空").arg(result.id));
        for (const QJsonValue &pointValue : points) {
            QPointF point;
            if (!readPoint(pointValue, &point))
                return fail(QStringLiteral("标注 %1 的路径点无效").arg(result.id));
            result.path.append(point);
        }
        result.rect = pathBounds(result.path);
        if ((result.type == AnnotationType::Polyline
             || result.type == AnnotationType::Polygon)) {
            QString geometryError;
            if (!isValidPathGeometry(result.type, result.path, &geometryError))
                return fail(QStringLiteral("标注 %1：%2").arg(result.id, geometryError));
        }
    } else if (!readRect(&result.rect)) {
        return fail(QStringLiteral("标注 %1 的几何矩形无效").arg(result.id));
    }

    const QJsonObject styleObject = object.value(QStringLiteral("style")).toObject();
    QColor stroke = QColor(0xD9, 0x4F, 0x4F);
    if (styleObject.contains(QStringLiteral("stroke_color"))) {
        if (!colorFromString(styleObject.value(QStringLiteral("stroke_color")).toString(), &stroke))
            return fail(QStringLiteral("标注 %1 的描边颜色无效").arg(result.id));
    }
    result.style.strokeColor = stroke;

    qreal strokeWidth = 1.5;
    if (styleObject.contains(QStringLiteral("stroke_width_pt"))
        && !readFinite(styleObject.value(QStringLiteral("stroke_width_pt")), &strokeWidth)) {
        return fail(QStringLiteral("标注 %1 的线宽无效").arg(result.id));
    }
    if (strokeWidth <= 0.0 || strokeWidth > 200.0)
        return fail(QStringLiteral("标注 %1 的线宽超出范围").arg(result.id));
    result.style.strokeWidthPt = strokeWidth;

    const QJsonValue fillValue = styleObject.value(QStringLiteral("fill_color"));
    if (fillValue.isString()) {
        QColor fill;
        if (!colorFromString(fillValue.toString(), &fill))
            return fail(QStringLiteral("标注 %1 的填充颜色无效").arg(result.id));
        result.style.fillColor = fill;
    }

    qreal opacity = 1.0;
    if (styleObject.contains(QStringLiteral("opacity"))
        && !readFinite(styleObject.value(QStringLiteral("opacity")), &opacity)) {
        return fail(QStringLiteral("标注 %1 的不透明度无效").arg(result.id));
    }
    result.style.opacity = qBound(0.0, opacity, 1.0);

    const QString blend = styleObject.value(QStringLiteral("blend_mode")).toString();
    if (!blend.isEmpty() && !blendModeFromString(blend, &result.style.blend))
        return fail(QStringLiteral("标注 %1 的混合模式无效：%2").arg(result.id, blend));

    const QString lineStyleValue = styleObject.value(QStringLiteral("line_style")).toString();
    if (!lineStyleValue.isEmpty()
        && !lineStyleFromString(lineStyleValue, &result.style.lineStyle)) {
        return fail(QStringLiteral("标注 %1 的线型无效：%2").arg(result.id, lineStyleValue));
    }
    result.style.strokeEnabled =
        styleObject.value(QStringLiteral("stroke_enabled")).toBool(true);
    const QString startEnding = styleObject.value(QStringLiteral("start_ending")).toString();
    if (!startEnding.isEmpty()
        && !lineEndingFromString(startEnding, &result.style.startEnding))
        return fail(QStringLiteral("标注 %1 的起点样式无效：%2").arg(result.id, startEnding));
    const QString endEnding = styleObject.value(QStringLiteral("end_ending")).toString();
    if (!endEnding.isEmpty()
        && !lineEndingFromString(endEnding, &result.style.endEnding))
        return fail(QStringLiteral("标注 %1 的终点样式无效：%2").arg(result.id, endEnding));

    if (result.isContentType()) {
        if (!object.value(QStringLiteral("content")).isObject()
            || result.rect.width() <= 0 || result.rect.height() <= 0
            || result.rect.x() < 0 || result.rect.y() < 0
            || !std::isfinite(result.rect.right()) || !std::isfinite(result.rect.bottom())
            || opacity < 0 || opacity > 1)
            return fail(QStringLiteral("标注 %1 的内容、几何或透明度无效").arg(result.id));
        const auto content = object.value(QStringLiteral("content")).toObject();
        switch (result.type) {
        case AnnotationType::TextBox:
            result.content.text = content.value(QStringLiteral("text")).toString();
            if (result.content.text.trimmed().isEmpty() || result.content.text.size() > 65536
                || result.content.text.contains(QChar::Null))
                return fail(QStringLiteral("文本框正文为空、无效或超过 65536 字符"));
            break;
        case AnnotationType::Image:
            result.content.asset = content.value(QStringLiteral("asset")).toString();
            if (!isSafeAnnotationAsset(result.content.asset))
                return fail(QStringLiteral("图片标注引用了无效的书籍资源路径"));
            break;
        case AnnotationType::Link:
            result.content.targetType = content.value(QStringLiteral("target_type")).toString();
            result.content.target = content.value(QStringLiteral("target")).toString();
            result.content.label = content.value(QStringLiteral("label")).toString();
            if (!isValidAnnotationTarget(result.content.targetType, result.content.target)
                || result.content.label.trimmed().isEmpty() || result.content.label.size() > 512
                || result.content.label.contains(QChar::Null))
                return fail(QStringLiteral("链接类型、目标或名称无效"));
            break;
        default:
            break;
        }
        if (result.type != AnnotationType::Image && !annotationTextStyleFromJson(styleObject, result.style))
            return fail(QStringLiteral("标注 %1 的文字样式无效").arg(result.id));
    } else if (object.contains(QStringLiteral("content"))) {
        return fail(QStringLiteral("标注 %1 的类型不支持独立内容").arg(result.id));
    }

    result.createdAt = object.value(QStringLiteral("created_at")).toString();
    result.modifiedAt = object.value(QStringLiteral("modified_at")).toString();
    if (result.createdAt.isEmpty())
        result.createdAt = nowIsoUtc();
    if (result.modifiedAt.isEmpty())
        result.modifiedAt = result.createdAt;


    *out = result;
    return true;
}

QString annotationTypeName(AnnotationType type)
{
    switch (type) {
    case AnnotationType::Highlight:
        return QStringLiteral("text_highlight");
    case AnnotationType::Underline:
        return QStringLiteral("underline");
    case AnnotationType::StrikeOut:
        return QStringLiteral("strikeout");
    case AnnotationType::Squiggly:
        return QStringLiteral("squiggly");
    case AnnotationType::Line:
        return QStringLiteral("line");
    case AnnotationType::Polyline:
        return QStringLiteral("polyline");
    case AnnotationType::Polygon:
        return QStringLiteral("polygon");
    case AnnotationType::Rectangle:
        return QStringLiteral("rectangle");
    case AnnotationType::Ellipse:
        return QStringLiteral("ellipse");
    case AnnotationType::Pencil:
        return QStringLiteral("pencil");
    case AnnotationType::Highlighter:
        return QStringLiteral("highlighter");
    case AnnotationType::NotePoint:
        return QStringLiteral("note_point");
    case AnnotationType::TextBox:
        return QStringLiteral("text_box");
    case AnnotationType::Image:
        return QStringLiteral("image");
    case AnnotationType::Link:
        return QStringLiteral("link");
    }
    return QStringLiteral("rectangle");
}

QString annotationTypeDisplayName(AnnotationType type)
{
    switch (type) {
    case AnnotationType::Highlight:
        return QStringLiteral("高亮");
    case AnnotationType::Underline:
        return QStringLiteral("下划线");
    case AnnotationType::StrikeOut:
        return QStringLiteral("删除线");
    case AnnotationType::Squiggly:
        return QStringLiteral("波浪线");
    case AnnotationType::Line:
        return QStringLiteral("直线");
    case AnnotationType::Polyline:
        return QStringLiteral("折线");
    case AnnotationType::Polygon:
        return QStringLiteral("多边形");
    case AnnotationType::Rectangle:
        return QStringLiteral("矩形");
    case AnnotationType::Ellipse:
        return QStringLiteral("椭圆");
    case AnnotationType::Pencil:
        return QStringLiteral("铅笔");
    case AnnotationType::Highlighter:
        return QStringLiteral("荧光笔");
    case AnnotationType::NotePoint:
        return QStringLiteral("便签");
    case AnnotationType::TextBox:
        return QStringLiteral("文本框");
    case AnnotationType::Image:
        return QStringLiteral("图片");
    case AnnotationType::Link:
        return QStringLiteral("链接");
    }
    return QStringLiteral("标注");
}

bool annotationTypeFromString(const QString &name, AnnotationType *type)
{
    if (name == QLatin1String("text_highlight") || name == QLatin1String("highlight"))
        *type = AnnotationType::Highlight;
    else if (name == QLatin1String("text_underline") || name == QLatin1String("underline"))
        *type = AnnotationType::Underline;
    else if (name == QLatin1String("text_strikeout") || name == QLatin1String("strikeout")
             || name == QLatin1String("strike_out"))
        *type = AnnotationType::StrikeOut;
    else if (name == QLatin1String("squiggly"))
        *type = AnnotationType::Squiggly;
    else if (name == QLatin1String("line"))
        *type = AnnotationType::Line;
    else if (name == QLatin1String("polyline"))
        *type = AnnotationType::Polyline;
    else if (name == QLatin1String("polygon"))
        *type = AnnotationType::Polygon;
    else if (name == QLatin1String("rectangle") || name == QLatin1String("rect"))
        *type = AnnotationType::Rectangle;
    else if (name == QLatin1String("ellipse"))
        *type = AnnotationType::Ellipse;
    else if (name == QLatin1String("pencil"))
        *type = AnnotationType::Pencil;
    else if (name == QLatin1String("highlighter"))
        *type = AnnotationType::Highlighter;
    else if (name == QLatin1String("note_point") || name == QLatin1String("note"))
        *type = AnnotationType::NotePoint;
    else if (name == QLatin1String("text_box"))
        *type = AnnotationType::TextBox;
    else if (name == QLatin1String("image"))
        *type = AnnotationType::Image;
    else if (name == QLatin1String("link"))
        *type = AnnotationType::Link;
    else
        return false;
    return true;
}

QString blendModeName(BlendMode mode)
{
    return mode == BlendMode::Multiply ? QStringLiteral("multiply") : QStringLiteral("normal");
}

bool blendModeFromString(const QString &name, BlendMode *mode)
{
    if (name == QLatin1String("normal")) {
        *mode = BlendMode::Normal;
        return true;
    }
    if (name == QLatin1String("multiply")) {
        *mode = BlendMode::Multiply;
        return true;
    }
    return false;
}

QString lineStyleName(LineStyle style)
{
    switch (style) {
    case LineStyle::Dash:
        return QStringLiteral("dash");
    case LineStyle::Dot:
        return QStringLiteral("dot");
    case LineStyle::DashDot:
        return QStringLiteral("dash_dot");
    case LineStyle::DashDotDot:
        return QStringLiteral("dash_dot_dot");
    case LineStyle::Solid:
    default:
        return QStringLiteral("solid");
    }
}

QString lineStyleDisplayName(LineStyle style)
{
    switch (style) {
    case LineStyle::Dash:
        return QStringLiteral("虚线");
    case LineStyle::Dot:
        return QStringLiteral("点线");
    case LineStyle::DashDot:
        return QStringLiteral("点划线");
    case LineStyle::DashDotDot:
        return QStringLiteral("双点划线");
    case LineStyle::Solid:
    default:
        return QStringLiteral("实线");
    }
}

bool lineStyleFromString(const QString &name, LineStyle *style)
{
    LineStyle value = LineStyle::Solid;
    if (name == QLatin1String("solid"))
        value = LineStyle::Solid;
    else if (name == QLatin1String("dash"))
        value = LineStyle::Dash;
    else if (name == QLatin1String("dot"))
        value = LineStyle::Dot;
    else if (name == QLatin1String("dash_dot"))
        value = LineStyle::DashDot;
    else if (name == QLatin1String("dash_dot_dot"))
        value = LineStyle::DashDotDot;
    else
        return false;
    if (style)
        *style = value;
    return true;
}

Qt::PenStyle toPenStyle(LineStyle style)
{
    switch (style) {
    case LineStyle::Dash:
        return Qt::DashLine;
    case LineStyle::Dot:
        return Qt::DotLine;
    case LineStyle::DashDot:
        return Qt::DashDotLine;
    case LineStyle::DashDotDot:
        return Qt::DashDotDotLine;
    case LineStyle::Solid:
    default:
        return Qt::SolidLine;
    }
}

QString newAnnotationId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString lineEndingName(LineEnding ending)
{
    switch (ending) {
    case LineEnding::OpenArrow:
        return QStringLiteral("open_arrow");
    case LineEnding::ClosedArrow:
        return QStringLiteral("closed_arrow");
    case LineEnding::None:
        break;
    }
    return QStringLiteral("none");
}

QString lineEndingDisplayName(LineEnding ending)
{
    switch (ending) {
    case LineEnding::OpenArrow:
        return QStringLiteral("开放箭头");
    case LineEnding::ClosedArrow:
        return QStringLiteral("实心箭头");
    case LineEnding::None:
        break;
    }
    return QStringLiteral("无");
}

bool lineEndingFromString(const QString &name, LineEnding *ending)
{
    if (name == QLatin1String("none"))
        *ending = LineEnding::None;
    else if (name == QLatin1String("open_arrow"))
        *ending = LineEnding::OpenArrow;
    else if (name == QLatin1String("closed_arrow"))
        *ending = LineEnding::ClosedArrow;
    else
        return false;
    return true;
}


} // namespace pano
