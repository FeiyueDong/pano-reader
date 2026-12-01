#include "settings/ToolPresets.h"

#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "common/JsonUtils.h"

namespace pano {

namespace {

QColor colorFromName(const QString &name, const QColor &fallback)
{
    const QColor color(name);
    return color.isValid() ? color : fallback;
}

AnnotationStyle styleFor(const QString &id)
{
    AnnotationStyle style;
    style.opacity = 1.0;
    style.blend = BlendMode::Normal;
    style.strokeWidthPt = 1.5;
    if (id == QStringLiteral("text_highlight")) {
        style.strokeColor = QColor(QStringLiteral("#FFE066"));
        style.strokeWidthPt = 1.0;
        style.opacity = 0.70;
        style.blend = BlendMode::Multiply;
    } else if (id == QStringLiteral("region_highlight")) {
        style.strokeColor = QColor(QStringLiteral("#FFE066"));
        style.opacity = 0.45;
        style.blend = BlendMode::Multiply;
        style.strokeEnabled = false;
    } else if (id == QStringLiteral("underline")) {
        style.strokeColor = QColor(QStringLiteral("#477EB8"));
        style.strokeWidthPt = 1.0;
    } else if (id == QStringLiteral("strikeout")) {
        style.strokeColor = QColor(QStringLiteral("#D94F4F"));
        style.strokeWidthPt = 1.0;
    } else if (id == QStringLiteral("squiggly")) {
        style.strokeColor = QColor(QStringLiteral("#D94F4F"));
        style.strokeWidthPt = 1.0;
    } else if (id == QStringLiteral("arrow_single")) {
        style.strokeColor = QColor(QStringLiteral("#D94F4F"));
        style.strokeWidthPt = 1.5;
        style.endEnding = LineEnding::OpenArrow;
    } else if (id == QStringLiteral("arrow_double")) {
        style.strokeColor = QColor(QStringLiteral("#D94F4F"));
        style.strokeWidthPt = 1.5;
        style.startEnding = LineEnding::OpenArrow;
        style.endEnding = LineEnding::OpenArrow;
    } else if (id == QStringLiteral("polyline") || id == QStringLiteral("polygon")
               || id == QStringLiteral("line") || id == QStringLiteral("rectangle")
               || id == QStringLiteral("ellipse")) {
        style.strokeColor = QColor(QStringLiteral("#D94F4F"));
        style.strokeWidthPt = 1.5;
        if (id == QStringLiteral("polygon"))
            style.fillColor = QColor(217, 79, 79, 40);
    } else if (id == QStringLiteral("pencil")) {
        style.strokeColor = QColor(QStringLiteral("#344054"));
        style.strokeWidthPt = 1.5;
    } else if (id == QStringLiteral("highlighter")) {
        style.strokeColor = QColor(QStringLiteral("#45B9E6"));
        style.strokeWidthPt = 12.0;
        style.opacity = 0.80;
        style.blend = BlendMode::Multiply;
    } else if (id == QStringLiteral("text_box") || id == QStringLiteral("link")) {
        style.strokeColor = QColor(QStringLiteral("#55738F"));
        style.fillColor = QColor(Qt::white);
        style.textColor = id == QLatin1String("link") ? QColor(QStringLiteral("#205DA0"))
                                                     : QColor(QStringLiteral("#203044"));
        style.strokeWidthPt = 1.0;
    } else if (id == QStringLiteral("note_point")) {
        style.strokeColor = QColor(QStringLiteral("#F59E0B"));
        style.strokeWidthPt = 1.5;
    }
    return style;
}

QStringList defaultsForQuickColors()
{
    return {QStringLiteral("#D94F4F"), QStringLiteral("#B46ABF"),
            QStringLiteral("#5965BB"), QStringLiteral("#477EB8"),
            QStringLiteral("#6AAA65"), QStringLiteral("#FFE066"),
            QStringLiteral("#252525")};
}

QJsonObject styleToJson(const AnnotationStyle &style, bool withText)
{
    QJsonObject object;
    object.insert(QStringLiteral("stroke_color"), style.strokeColor.name(QColor::HexArgb));
    object.insert(QStringLiteral("stroke_width_pt"), style.strokeWidthPt);
    object.insert(QStringLiteral("fill_color"),
                  style.hasFill() ? QJsonValue(style.fillColor.name(QColor::HexArgb)) : QJsonValue());
    object.insert(QStringLiteral("opacity"), style.opacity);
    object.insert(QStringLiteral("blend_mode"), blendModeName(style.blend));
    object.insert(QStringLiteral("line_style"), lineStyleName(style.lineStyle));
    object.insert(QStringLiteral("stroke_enabled"), style.strokeEnabled);
    if (style.startEnding != LineEnding::None)
        object.insert(QStringLiteral("start_ending"), lineEndingName(style.startEnding));
    if (style.endEnding != LineEnding::None)
        object.insert(QStringLiteral("end_ending"), lineEndingName(style.endEnding));
    if (withText) {
        const auto textStyle = annotationTextStyleToJson(style);
        for (auto it = textStyle.begin(); it != textStyle.end(); ++it)
            object.insert(it.key(), it.value());
    }
    return object;
}

bool styleFromJson(const QJsonObject &object, AnnotationStyle *style)
{
    if (!style)
        return false;
    AnnotationStyle result;
    if (object.contains(QStringLiteral("stroke_color")))
        result.strokeColor = colorFromName(object.value(QStringLiteral("stroke_color")).toString(),
                                           QColor(QStringLiteral("#D94F4F")));
    result.strokeWidthPt = qBound(0.25, object.value(QStringLiteral("stroke_width_pt")).toDouble(1.5), 200.0);
    if (object.value(QStringLiteral("fill_color")).isString())
        result.fillColor = QColor(object.value(QStringLiteral("fill_color")).toString());
    result.opacity = qBound(0.05, object.value(QStringLiteral("opacity")).toDouble(1.0), 1.0);
    BlendMode blend = BlendMode::Normal;
    blendModeFromString(object.value(QStringLiteral("blend_mode")).toString(), &blend);
    result.blend = blend;
    LineStyle lineStyle = LineStyle::Solid;
    if (lineStyleFromString(object.value(QStringLiteral("line_style")).toString(), &lineStyle))
        result.lineStyle = lineStyle;
    result.strokeEnabled = object.value(QStringLiteral("stroke_enabled")).toBool(true);
    LineEnding start = LineEnding::None;
    if (lineEndingFromString(object.value(QStringLiteral("start_ending")).toString(), &start))
        result.startEnding = start;
    LineEnding end = LineEnding::None;
    if (lineEndingFromString(object.value(QStringLiteral("end_ending")).toString(), &end))
        result.endEnding = end;
    if (!annotationTextStyleFromJson(object, result))
        return false;
    *style = result;
    return true;
}

} // namespace

ToolPresets::ToolPresets()
{
    resetAll();
}

ToolPresets::~ToolPresets() = default;

QStringList ToolPresets::toolIds()
{
    return {QStringLiteral("select"),        QStringLiteral("text"),
            QStringLiteral("text_highlight"), QStringLiteral("region_highlight"),
            QStringLiteral("underline"),
            QStringLiteral("strikeout"),     QStringLiteral("squiggly"),
            QStringLiteral("line"),          QStringLiteral("arrow_single"),
            QStringLiteral("arrow_double"),  QStringLiteral("polyline"),
            QStringLiteral("polygon"),       QStringLiteral("rectangle"),
            QStringLiteral("ellipse"),
            QStringLiteral("pencil"),        QStringLiteral("highlighter"),
            QStringLiteral("eraser"),        QStringLiteral("note_point"),
            QStringLiteral("text_box"),      QStringLiteral("image"), QStringLiteral("link")};
}

QString ToolPresets::displayName(const QString &toolId)
{
    if (toolId == QStringLiteral("select")) return QStringLiteral("选择");
    if (toolId == QStringLiteral("text")) return QStringLiteral("文本选择");
    if (toolId == QStringLiteral("text_highlight")) return QStringLiteral("文本高亮");
    if (toolId == QStringLiteral("region_highlight")) return QStringLiteral("区域高亮");
    if (toolId == QStringLiteral("underline")) return QStringLiteral("下划线");
    if (toolId == QStringLiteral("strikeout")) return QStringLiteral("删除线");
    if (toolId == QStringLiteral("squiggly")) return QStringLiteral("波浪线");
    if (toolId == QStringLiteral("line")) return QStringLiteral("直线");
    if (toolId == QStringLiteral("arrow_single")) return QStringLiteral("单向箭头");
    if (toolId == QStringLiteral("arrow_double")) return QStringLiteral("双向箭头");
    if (toolId == QStringLiteral("polyline")) return QStringLiteral("折线");
    if (toolId == QStringLiteral("polygon")) return QStringLiteral("多边形");
    if (toolId == QStringLiteral("rectangle")) return QStringLiteral("矩形");
    if (toolId == QStringLiteral("ellipse")) return QStringLiteral("椭圆");
    if (toolId == QStringLiteral("pencil")) return QStringLiteral("铅笔");
    if (toolId == QStringLiteral("highlighter")) return QStringLiteral("荧光笔");
    if (toolId == QStringLiteral("eraser")) return QStringLiteral("橡皮");
    if (toolId == QStringLiteral("note_point")) return QStringLiteral("便签");
    if (toolId == QStringLiteral("text_box")) return QStringLiteral("文本框");
    if (toolId == QStringLiteral("image")) return QStringLiteral("图片");
    if (toolId == QStringLiteral("link")) return QStringLiteral("链接");
    return QStringLiteral("标注");
}

bool ToolPresets::hasStyle(const QString &toolId)
{
    return isValidToolId(toolId) && toolId != QLatin1String("select") && toolId != QLatin1String("text");
}

bool ToolPresets::hasColor(const QString &toolId)
{
    return hasStyle(toolId) && toolId != QLatin1String("eraser") && toolId != QLatin1String("image");
}

QStringList ToolPresets::defaultQuickColors()
{
    return defaultsForQuickColors();
}

bool ToolPresets::isValidToolId(const QString &toolId)
{
    return toolIds().contains(toolId);
}

AnnotationStyle ToolPresets::defaultStyle(const QString &toolId)
{
    return styleFor(toolId);
}

AnnotationStyle ToolPresets::style(const QString &toolId) const
{
    return m_styles.value(toolId, styleFor(toolId));
}

void ToolPresets::setStyle(const QString &toolId, const AnnotationStyle &style)
{
    if (!isValidToolId(toolId))
        return;
    m_styles.insert(toolId, style);
}

void ToolPresets::reset(const QString &toolId)
{
    if (!isValidToolId(toolId))
        return;
    m_styles.insert(toolId, styleFor(toolId));
}

void ToolPresets::resetAll()
{
    m_styles.clear();
    for (const QString &id : toolIds()) {
        m_styles.insert(id, styleFor(id));
        m_quickColors.insert(id, defaultsForQuickColors());
    }
}

QStringList ToolPresets::quickColors(const QString &toolId) const
{
    QStringList colors = m_quickColors.value(toolId);
    const QStringList defaults = defaultsForQuickColors();
    while (colors.size() < defaults.size())
        colors.append(defaults.at(colors.size()));
    if (colors.size() > defaults.size())
        colors = colors.mid(0, defaults.size());
    return colors;
}

void ToolPresets::setQuickColor(const QString &toolId, int index, const QColor &color)
{
    if (!isValidToolId(toolId) || !color.isValid() || index < 0 || index >= 7)
        return;
    QStringList colors = quickColors(toolId);
    colors[index] = color.name(QColor::HexArgb);
    m_quickColors.insert(toolId, colors);
}

void ToolPresets::resetQuickColors(const QString &toolId)
{
    if (!isValidToolId(toolId))
        return;
    m_quickColors.insert(toolId, defaultsForQuickColors());
}

QString ToolPresets::filePath()
{
    return QDir(appConfigDirectory()).filePath(QStringLiteral("tools.json"));
}

bool ToolPresets::load(QString *warningMessage)
{
    resetAll();
    const QFileInfo info(filePath());
    if (!info.exists())
        return true;
    QJsonObject object;
    QString error;
    if (!readJsonObject(filePath(), &object, &error)) {
        if (warningMessage)
            *warningMessage = QStringLiteral("工具预设文件无法读取，已使用内置默认值：%1").arg(error);
        return false;
    }
    if (object.value(QStringLiteral("format")).toString() != QStringLiteral("pano-tool-presets")
        || object.value(QStringLiteral("schema_version")).toInt() != 1) {
        if (warningMessage)
            *warningMessage = QStringLiteral("工具预设文件格式或版本不受支持，已保留原文件并使用内置默认值。");
        return false;
    }
    m_eraserRadius = qBound(4, object.value(QStringLiteral("eraser_radius")).toInt(12), 25);
    const QJsonObject presets = object.value(QStringLiteral("presets")).toObject();
    for (auto it = presets.begin(); it != presets.end(); ++it) {
        if (!isValidToolId(it.key()) || !it.value().isObject())
            continue;
        AnnotationStyle style;
        if (styleFromJson(it.value().toObject(), &style))
            m_styles.insert(it.key(), style);
    }
    const QJsonObject quick = object.value(QStringLiteral("quick_colors")).toObject();
    for (auto it = quick.begin(); it != quick.end(); ++it) {
        if (!isValidToolId(it.key()) || !it.value().isArray())
            continue;
        QStringList colors = defaultsForQuickColors();
        const QJsonArray array = it.value().toArray();
        for (int i = 0; i < colors.size() && i < array.size(); ++i) {
            const QColor color(array.at(i).toString());
            if (color.isValid())
                colors[i] = color.name(QColor::HexArgb);
        }
        m_quickColors.insert(it.key(), colors);
    }
    return true;
}

bool ToolPresets::save(QString *errorMessage) const
{
    QJsonObject presets;
    for (auto it = m_styles.begin(); it != m_styles.end(); ++it)
        presets.insert(it.key(), styleToJson(it.value(), it.key() == QLatin1String("text_box")
                                                      || it.key() == QLatin1String("link")));
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("pano-tool-presets"));
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("eraser_radius"), m_eraserRadius);
    root.insert(QStringLiteral("presets"), presets);
    QJsonObject quick;
    for (auto it = m_quickColors.begin(); it != m_quickColors.end(); ++it) {
        QJsonArray colors;
        for (const QString &color : it.value())
            colors.append(color);
        quick.insert(it.key(), colors);
    }
    root.insert(QStringLiteral("quick_colors"), quick);
    const QString path = filePath();
    if (!ensureDirectory(QFileInfo(path).absolutePath(), errorMessage))
        return false;
    if (!writeJsonObjectAtomic(path, root, errorMessage))
        return false;
    return true;
}

void ToolPresets::setEraserRadius(int radius)
{
    m_eraserRadius = qBound(4, radius, 25);
}

} // namespace pano
