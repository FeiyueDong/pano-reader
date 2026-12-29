#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>

#include "annotation/Annotation.h"

namespace pano {

// Stable, tool-id based presets.  These are deliberately independent from the
// annotation type: an existing annotation never changes when a preset changes.
class ToolPresets
{
public:
    ToolPresets();
    ~ToolPresets();

    static QStringList toolIds();
    static QString displayName(const QString &toolId);
    static AnnotationStyle defaultStyle(const QString &toolId);
    static bool isValidToolId(const QString &toolId);
    static QStringList defaultQuickColors();
    static bool hasStyle(const QString &toolId);
    static bool hasColor(const QString &toolId);

    AnnotationStyle style(const QString &toolId) const;
    void setStyle(const QString &toolId, const AnnotationStyle &style);
    void reset(const QString &toolId);
    void resetAll();
    QStringList quickColors(const QString &toolId) const;
    void setQuickColor(const QString &toolId, int index, const QColor &color);
    void resetQuickColors(const QString &toolId);

    int eraserRadius() const { return m_eraserRadius; }
    void setEraserRadius(int radius);

    QJsonObject toJson() const;
    bool loadExchangeJson(const QJsonObject &root, QString *error);
    static QString filePath();

private:
    friend class SettingsManager;
    bool load(QString *warningMessage, QByteArray *digest);
    bool save(QString *errorMessage, QByteArray *digest) const;

    QHash<QString, AnnotationStyle> m_styles;
    QHash<QString, QStringList> m_quickColors;
    int m_eraserRadius = 12;
    // Raw object loaded from tools.json; save() merges known fields into it so
    // unknown tools, unknown style fields and extra quick-color slots written
    // by a newer version survive a save from this version.
    QJsonObject m_loadedRoot;
};

} // namespace pano
