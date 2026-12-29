#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace pano {

struct MarkdownRenderOptions
{
    qreal fontPt = 11.0;
    QColor textColor = QColor(QStringLiteral("#20242b"));
    qreal availableWidth = 900.0;
    qreal dpr = 1.0;
};

struct MarkdownRenderResult
{
    QString html;
    QHash<QUrl, QImage> resources;
    QStringList warnings;
    int formulaCount = 0;
    int mathFailures = 0;
    int missingImages = 0;
};

// Converts note Markdown using MD4C (CommonMark + GFM tables/strikethrough and
// LaTeX math spans). Formulas are rendered locally with JKQTMathText and
// injected as QTextDocument image resources; only local images are loaded.
class MarkdownRenderer
{
public:
    static constexpr int MaxImageEdge = 8000;
    static constexpr qint64 MaxImagePixels = 40000000;
    // Single upper bound for note resources (bytes on disk).  Editor import,
    // preview, report export and archive diagnostics all use this value.
    static constexpr qint64 MaxImageBytes = 20LL * 1024 * 1024;
    static bool isUsableImageSize(int width, int height)
    {
        return width > 0 && height > 0 && width <= MaxImageEdge && height <= MaxImageEdge
               && qint64(width) * height <= MaxImagePixels;
    }
    // Decodes a note image only after its declared pixel dimensions passed
    // isUsableImageSize(), so a tiny compressed file cannot expand into a huge
    // allocation during decode.
    static bool loadUsableImage(const QString &absolutePath, QImage *image, QString *reason = nullptr);

    static MarkdownRenderResult render(const QString &markdown, const QString &baseDirectory,
                                       qreal fontPt = 11.0,
                                       const QColor &textColor = QColor(QStringLiteral("#20242b")));
    static MarkdownRenderResult render(const QString &markdown, const QString &baseDirectory,
                                       const MarkdownRenderOptions &options);

    static bool imageSources(const QString &markdown, QStringList *sources);
    static QString assetRelativePath(const QString &source);
    static bool resolveAsset(const QString &baseDirectory, const QString &source,
                             QString *absolutePath, QString *relativePath, QString *reason);
};

} // namespace pano
