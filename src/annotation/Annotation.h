#pragma once

#include <QColor>
#include <cmath>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QVector>

#include "common/TimeUtils.h"
#include <Qt>

namespace pano {

// Annotation types used by the Phase 0 demo. Text annotations carry PDF text
// indices and page-space polygons; geometric annotations carry page-space
// geometry only (points, not device pixels).
enum class AnnotationType {
    Highlight,
    Underline,
    StrikeOut,
    Squiggly,
    Line,
    Polyline,
    Polygon,
    Rectangle,
    Ellipse,
    Pencil,
    Highlighter,
    NotePoint,
    TextBox,
    Image,
    Link
};

enum class BlendMode {
    Normal,
    Multiply
};

enum class LineStyle {
    Solid,
    Dash,
    Dot,
    DashDot,
    DashDotDot
};

enum class LineEnding {
    None,
    OpenArrow,
    ClosedArrow
};

struct AnnotationStyle {
    QColor strokeColor = QColor(0xD9, 0x4F, 0x4F);
    qreal strokeWidthPt = 1.5;
    QColor fillColor; // invalid QColor == no fill
    qreal opacity = 1.0;
    BlendMode blend = BlendMode::Normal;
    LineStyle lineStyle = LineStyle::Solid;
    LineEnding startEnding = LineEnding::None;
    LineEnding endEnding = LineEnding::None;
    bool strokeEnabled = true;
    QString fontFamily;
    qreal fontSizePt = 12.0;
    QColor textColor = QColor(0x20, 0x30, 0x44);
    Qt::Alignment textAlignment = Qt::AlignLeft;

    bool hasFill() const { return fillColor.isValid(); }

    bool equals(const AnnotationStyle &other) const
    {
        return strokeColor == other.strokeColor
            && std::abs(strokeWidthPt - other.strokeWidthPt) < 1e-6
            && fillColor == other.fillColor
            && std::abs(opacity - other.opacity) < 1e-6
            && blend == other.blend
            && lineStyle == other.lineStyle
            && startEnding == other.startEnding
            && endEnding == other.endEnding
            && strokeEnabled == other.strokeEnabled
            && fontFamily == other.fontFamily
            && std::abs(fontSizePt - other.fontSizePt) < 1e-6
            && textColor == other.textColor && textAlignment == other.textAlignment;
    }
};

struct AnnotationContent {
    QString text;
    QString asset;
    QString targetType;
    QString target;
    QString label;
    bool operator==(const AnnotationContent &) const = default;
};

struct Annotation {
    QString id;
    int pageIndex = 0;
    AnnotationType type = AnnotationType::Rectangle;
    AnnotationStyle style;

    // Page-space geometry in PDF points, origin at the unrotated page's
    // top-left corner, X right, Y down.
    QRectF rect;              // shapes, text selection bounds, note anchor
    QPointF p1;               // line start / note anchor
    QPointF p2;               // line end
    QVector<QPointF> path;    // pencil / highlighter
    QList<QPolygonF> polygons; // text highlight polygons
    int textStart = -1;
    int textEnd = -1;
    QString text;
    AnnotationContent content;

    QString createdAt;
    QString modifiedAt;

    bool isTextType() const;
    bool isContentType() const;
    bool isPathType() const;
    bool isShapeType() const;
    bool isPolyline() const;
    bool isPolygon() const;
    bool isMovable() const;
    bool isResizable() const;

    QRectF bounds() const;
    void translate(const QPointF &delta);
    void setBounds(const QRectF &newBounds);

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject &object, Annotation *out, QString *error);
};

bool isSafeAnnotationAsset(const QString &path);
QString localAnnotationTargetError(const QString &path);
bool isValidAnnotationTarget(const QString &type, const QString &target);
QJsonObject annotationTextStyleToJson(const AnnotationStyle &style);
bool annotationTextStyleFromJson(const QJsonObject &object, AnnotationStyle &style);

bool isValidPathGeometry(AnnotationType type, const QVector<QPointF> &points,
                         QString *errorMessage = nullptr);
// True when the annotation's geometry (bounding rectangle of rect, line,
// path, polygons or note point) lies within the unrotated page, allowing a
// tiny tolerance for floating point round-trips.  Creation, editing, loading
// and archive validation all share this rule.
bool annotationFitsPage(const Annotation &annotation, const QSizeF &pageSize,
                        qreal tolerance = 0.01);

QString annotationTypeName(AnnotationType type);
QString annotationTypeDisplayName(AnnotationType type);
bool annotationTypeFromString(const QString &name, AnnotationType *type);

QString blendModeName(BlendMode mode);
bool blendModeFromString(const QString &name, BlendMode *mode);

QString lineStyleName(LineStyle style);
QString lineStyleDisplayName(LineStyle style);
bool lineStyleFromString(const QString &name, LineStyle *style);
Qt::PenStyle toPenStyle(LineStyle style);

QString lineEndingName(LineEnding ending);
QString lineEndingDisplayName(LineEnding ending);
bool lineEndingFromString(const QString &name, LineEnding *ending);

QString newAnnotationId();


} // namespace pano
