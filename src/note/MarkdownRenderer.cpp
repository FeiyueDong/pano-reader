#include "note/MarkdownRenderer.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <QTextDocument>
#include <QUrl>
#include <QUuid>

#include <md4c-html.h>

#include <algorithm>
#include <cmath>

#include <jkqtmathtext/jkqtmathtext.h>

namespace pano {
namespace {

void appendHtml(const MD_CHAR *text, MD_SIZE size, void *data)
{
    auto *target = static_cast<QByteArray *>(data);
    target->append(text, static_cast<int>(size));
}


QString markdownHtml(const QString &markdown, bool *ok)
{
    const QByteArray utf8 = markdown.toUtf8();
    QByteArray html;
    const unsigned flags = MD_DIALECT_GITHUB | MD_FLAG_LATEXMATHSPANS | MD_FLAG_NOHTML;
    *ok = md_html(utf8.constData(), static_cast<MD_SIZE>(utf8.size()), appendHtml, &html, flags, 0) == 0;
    return QString::fromUtf8(html);
}

const QRegularExpression &imageTag()
{
    static const QRegularExpression tag(QStringLiteral(R"md(<img\s+src="([^"]*)"[^>]*>)md"));
    return tag;
}

QString decodeHtmlEntities(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (int i = 0; i < value.size(); ++i) {
        if (value.at(i) != QLatin1Char('&')) {
            out.append(value.at(i));
            continue;
        }
        const int semi = value.indexOf(QLatin1Char(';'), i + 1);
        if (semi < 0 || semi - i > 12) {
            out.append(value.at(i));
            continue;
        }
        const QString entity = value.mid(i + 1, semi - i - 1);
        if (entity == QStringLiteral("amp")) out.append(QLatin1Char('&'));
        else if (entity == QStringLiteral("lt")) out.append(QLatin1Char('<'));
        else if (entity == QStringLiteral("gt")) out.append(QLatin1Char('>'));
        else if (entity == QStringLiteral("quot")) out.append(QLatin1Char('"'));
        else if (entity == QStringLiteral("apos")) out.append(QLatin1Char('\''));
        else if (entity.startsWith(QLatin1Char('#'))) {
            bool ok = false;
            const bool hex = entity.startsWith(QStringLiteral("#x"), Qt::CaseInsensitive);
            const int code = entity.mid(hex ? 2 : 1).toInt(&ok, hex ? 16 : 10);
            if (ok && code > 0 && code <= 0x10ffff) {
                const char32_t ch = static_cast<char32_t>(code);
                out.append(QString::fromUcs4(&ch, 1));
            } else {
                out.append(value.mid(i, semi - i + 1));
            }
        } else {
            out.append(value.mid(i, semi - i + 1));
        }
        i = semi;
    }
    return out;
}

struct MathImage
{
    QImage image;
    QSizeF logicalSize;
    QString error;
    bool ok() const { return !image.isNull() && error.isEmpty(); }
};

MathImage renderMath(const QString &latex, qreal fontPt, const QColor &color)
{
    MathImage result;
    JKQTMathText math;
    math.setFontSize(fontPt);
    math.setFontColor(color);
    const QString source = QStringLiteral("$") + latex + QStringLiteral("$");
    math.parse(source, JKQTMathText::LatexParser, JKQTMathText::DefaultParseOptions);
    const QStringList errors = math.getErrorList();
    if (!errors.isEmpty()) {
        result.error = errors.first();
        return result;
    }

    QImage measuring(1, 1, QImage::Format_ARGB32_Premultiplied);
    measuring.fill(Qt::transparent);
    QPainter measurePainter(&measuring);
    measurePainter.setRenderHint(QPainter::Antialiasing, true);
    double width = 0.0;
    double ascent = 0.0;
    double descent = 0.0;
    double strikeout = 0.0;
    math.getSizeDetail(measurePainter, width, ascent, descent, strikeout);
    measurePainter.end();
    if (!(width > 0.0) || !(ascent + descent > 0.0)) {
        result.error = QStringLiteral("公式尺寸无效");
        return result;
    }

    const qreal padding = 2.0;
    const QSizeF logical(width + 2 * padding, ascent + descent + 2 * padding);
    const qreal scale = 2.0;
    const int pixelWidth = std::max(1, static_cast<int>(std::ceil(logical.width() * scale)));
    const int pixelHeight = std::max(1, static_cast<int>(std::ceil(logical.height() * scale)));
    QImage image(pixelWidth, pixelHeight, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.scale(scale, scale);
    painter.translate(padding, padding);
    math.draw(painter, 0.0, ascent);
    painter.end();
    image.setDevicePixelRatio(1.0);

    result.image = image;
    result.logicalSize = logical;
    return result;
}

} // namespace

bool MarkdownRenderer::imageSources(const QString &markdown, QStringList *sources)
{
    bool ok = false;
    const QString html = markdownHtml(markdown, &ok);
    sources->clear();
    if (!ok)
        return false;

    auto matches = imageTag().globalMatch(html);
    while (matches.hasNext())
        sources->append(decodeHtmlEntities(matches.next().captured(1)));
    return true;
}

QString MarkdownRenderer::assetRelativePath(const QString &source)
{
    const QString decoded = QUrl::fromPercentEncoding(source.toUtf8());
    const QString relative = QDir::cleanPath(decoded);
    if (!relative.startsWith(QStringLiteral("assets/")) || decoded.startsWith(QLatin1Char('/'))
        || QDir::isAbsolutePath(decoded) || decoded.contains(QLatin1Char(':'))
        || decoded.contains(QLatin1Char('\\')) || decoded.contains(QChar(u'\0'))
        || decoded.split(QLatin1Char('/')).contains(QStringLiteral("..")))
        return {};
    return relative;
}

bool MarkdownRenderer::resolveAsset(const QString &baseDirectory, const QString &source,
                                    QString *absolutePath, QString *relativePath, QString *reason)
{
    const QString relative = assetRelativePath(source);
    if (relative.isEmpty()) {
        *reason = QStringLiteral("资源必须位于书籍 assets/ 内");
        return false;
    }

    const QString base = QFileInfo(baseDirectory).canonicalFilePath();
    if (base.isEmpty()) {
        *reason = QStringLiteral("书籍目录不存在");
        return false;
    }
    const QString candidate = QDir(base).filePath(relative);
    const QFileInfo info(candidate);
    if (!info.isFile() || info.isSymLink()) {
        *reason = QStringLiteral("图片缺失、不是普通文件或为符号链接");
        return false;
    }
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    if (info.canonicalFilePath().compare(candidate, pathCase) != 0) {
        *reason = QStringLiteral("图片路径包含符号链接");
        return false;
    }
    if (info.size() > MaxImageBytes) {
        *reason = QStringLiteral("文件超过 20 MiB");
        return false;
    }
    *absolutePath = candidate;
    if (relativePath)
        *relativePath = relative;
    return true;
}

bool MarkdownRenderer::loadUsableImage(const QString &absolutePath, QImage *image, QString *reason)
{
    QImageReader reader(absolutePath);
    reader.setAutoTransform(true);
    const QSize declared = reader.size();
    if (!declared.isValid() || !isUsableImageSize(declared.width(), declared.height())) {
        if (reason)
            *reason = QStringLiteral("图片无法读取或尺寸过大");
        return false;
    }
    const QImage decoded = reader.read();
    if (decoded.isNull() || !isUsableImageSize(decoded.width(), decoded.height())) {
        if (reason)
            *reason = QStringLiteral("图片无法解码或尺寸过大");
        return false;
    }
    if (image)
        *image = decoded;
    return true;
}

MarkdownRenderResult MarkdownRenderer::render(const QString &markdown,
                                              const QString &baseDirectory,
                                              qreal fontPt,
                                              const QColor &textColor)
{
    MarkdownRenderOptions options;
    options.fontPt = fontPt;
    options.textColor = textColor;
    return render(markdown, baseDirectory, options);
}

MarkdownRenderResult MarkdownRenderer::render(const QString &markdown,
                                              const QString &baseDirectory,
                                              const MarkdownRenderOptions &options)
{
    const qreal fontPt = options.fontPt;
    const QColor &textColor = options.textColor;
    const qreal contentWidth = qMax<qreal>(160.0, options.availableWidth - 24.0);
    MarkdownRenderResult result;
    int displayFenceCount = 0;
    QString codeFence;
    for (const QString &line : markdown.split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
            const QString marker = trimmed.startsWith(QStringLiteral("```")) ? QStringLiteral("```")
                                                                              : QStringLiteral("~~~");
            if (codeFence.isEmpty())
                codeFence = marker;
            else if (trimmed.startsWith(codeFence))
                codeFence.clear();
            continue;
        }
        if (codeFence.isEmpty() && trimmed == QStringLiteral("$$"))
            ++displayFenceCount;
    }
    if (displayFenceCount % 2 != 0) {
        ++result.mathFailures;
        result.warnings.append(QStringLiteral("存在未闭合的 $$ 显示公式，原始文本已保留"));
    }

    // The report builder emits stable HTML anchors.  MD4C runs with NOHTML so
    // user HTML stays inert; protect only the generated anchor lines and restore
    // them after parsing so QTextDocument can resolve TOC anchors.
    QString protectedMarkdown = markdown;
    QStringList generatedAnchors;
    // Fresh, unguessable prefix per render so note text that happens to contain
    // an old fixed placeholder cannot be turned into an injected anchor.
    const QString anchorTokenPrefix = QStringLiteral("PANOANCHORTOKEN")
        + QUuid::createUuid().toString(QUuid::Id128).toUpper() + QLatin1Char('_');
    static const QRegularExpression anchorLine(
        QStringLiteral(R"(^\s*<a name=\"(pano-[A-Za-z0-9_-]+)\"\s*></a>\s*$)"),
        QRegularExpression::MultilineOption);
    QRegularExpressionMatchIterator anchorIt = anchorLine.globalMatch(protectedMarkdown);
    QVector<QRegularExpressionMatch> anchorMatches;
    while (anchorIt.hasNext())
        anchorMatches.append(anchorIt.next());
    for (int i = anchorMatches.size() - 1; i >= 0; --i) {
        const auto match = anchorMatches.at(i);
        generatedAnchors.prepend(match.captured(1));
        protectedMarkdown.replace(match.capturedStart(), match.capturedLength(),
                                  anchorTokenPrefix + QString::number(i));
    }
    bool ok = false;
    QString html = markdownHtml(protectedMarkdown, &ok);
    if (!ok) {
        result.warnings.append(QStringLiteral("MD4C 解析失败"));
        result.html = QStringLiteral("<p>Markdown 解析失败。</p>");
        return result;
    }
    for (int i = 0; i < generatedAnchors.size(); ++i) {
        const QString token = anchorTokenPrefix + QString::number(i);
        html.replace(QStringLiteral("<p>%1</p>").arg(token),
                     QStringLiteral("<a name=\"%1\"></a>").arg(generatedAnchors.at(i)));
        html.replace(token, QStringLiteral("<a name=\"%1\"></a>").arg(generatedAnchors.at(i)));
    }

    auto mathImageTag = [&](const QString &latex, bool display) {
        ++result.formulaCount;
        const QString trimmed = latex.trimmed();
        const QString key = QString::number(result.formulaCount);
        const QUrl url(QStringLiteral("pano-math:///") + key);
        const MathImage rendered = renderMath(decodeHtmlEntities(trimmed), fontPt, textColor);
        if (!rendered.ok()) {
            ++result.mathFailures;
            result.warnings.append(QStringLiteral("公式 %1 失败：%2")
                                       .arg(result.formulaCount)
                                       .arg(rendered.error));
            const QString original = decodeHtmlEntities(trimmed).toHtmlEscaped();
            return QStringLiteral("<span class=\"math-error\">[公式渲染失败：%1] <code>%2</code></span>")
                .arg(rendered.error.toHtmlEscaped(), original);
        }
        result.resources.insert(url, rendered.image);
        const qreal maxWidth = qMin(contentWidth, display ? 760.0 : 520.0);
        qreal logicalWidth = rendered.logicalSize.width();
        qreal logicalHeight = rendered.logicalSize.height();
        if (logicalWidth > maxWidth) {
            const qreal factor = maxWidth / logicalWidth;
            logicalWidth = maxWidth;
            logicalHeight *= factor;
            result.warnings.append(QStringLiteral("公式 %1 过宽，已缩放显示")
                                       .arg(result.formulaCount));
        }
        const QString tag = QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\" alt=\"math\">")
                                .arg(url.toString())
                                .arg(static_cast<int>(std::ceil(logicalWidth)))
                                .arg(static_cast<int>(std::ceil(logicalHeight)));
        if (display)
            return QStringLiteral("<div align=\"center\">%1</div>").arg(tag);
        return tag;
    };

    {
        static const QRegularExpression displayRe(
            QStringLiteral("<x-equation type=\"display\">(.*?)</x-equation>"),
            QRegularExpression::DotMatchesEverythingOption);
        QString replaced;
        int last = 0;
        auto it = displayRe.globalMatch(html);
        while (it.hasNext()) {
            const auto match = it.next();
            replaced += html.mid(last, match.capturedStart() - last);
            replaced += mathImageTag(match.captured(1), true);
            last = match.capturedEnd();
        }
        replaced += html.mid(last);
        html = replaced;
    }
    {
        static const QRegularExpression inlineRe(
            QStringLiteral("<x-equation>(.*?)</x-equation>"),
            QRegularExpression::DotMatchesEverythingOption);
        QString replaced;
        int last = 0;
        auto it = inlineRe.globalMatch(html);
        while (it.hasNext()) {
            const auto match = it.next();
            replaced += html.mid(last, match.capturedStart() - last);
            replaced += mathImageTag(match.captured(1), false);
            last = match.capturedEnd();
        }
        replaced += html.mid(last);
        html = replaced;
    }
    html.replace(QStringLiteral("<del>"),
                 QStringLiteral("<span style=\"text-decoration: line-through;\">"));
    html.replace(QStringLiteral("</del>"), QStringLiteral("</span>"));

    {
        QString replaced;
        int last = 0;
        int imageIndex = 0;
        auto it = imageTag().globalMatch(html);
        while (it.hasNext()) {
            const auto match = it.next();
            replaced += html.mid(last, match.capturedStart() - last);
            const QString attribute = match.captured(1);
            const QString src = decodeHtmlEntities(attribute);
            if (src.startsWith(QStringLiteral("pano-math:///"))) {
                replaced += match.captured(0);
            } else if (src.contains(QStringLiteral("://")) || src.startsWith(QLatin1Char('/'))) {
                ++result.missingImages;
                result.warnings.append(QStringLiteral("已阻止外部/绝对图片：%1").arg(src));
                replaced += QStringLiteral("<span class=\"asset-missing\">[图片已阻止：%1]</span>")
                                .arg(src.toHtmlEscaped());
            } else {
                QString path;
                QString reason;
                if (!resolveAsset(baseDirectory, src, &path, nullptr, &reason)) {
                    ++result.missingImages;
                    result.warnings.append(QStringLiteral("图片不可用：%1（%2）").arg(src, reason));
                    replaced += QStringLiteral("<span class=\"asset-missing\">[图片不可用：%1]</span>")
                                    .arg(src.toHtmlEscaped());
                } else {
                    QImage image;
                    QString decodeError;
                    if (!loadUsableImage(path, &image, &decodeError)) {
                        ++result.missingImages;
                        result.warnings.append(QStringLiteral("%1：%2").arg(decodeError, src));
                        replaced += QStringLiteral("<span class=\"asset-missing\">[%1：%2]</span>")
                                        .arg(decodeError)
                                        .arg(src.toHtmlEscaped());
                    } else {
                        const QUrl url(QStringLiteral("pano-image:///") + QString::number(imageIndex++));
                        result.resources.insert(url, image);
                        QString tag = match.captured(0);
                        tag.replace(match.capturedStart(1) - match.capturedStart(),
                                    match.capturedLength(1), url.toString());
                        const int imageLimit = qMax(120, static_cast<int>(qMin<qreal>(720.0, contentWidth)));
                        if (image.width() > imageLimit) {
                            tag.insert(tag.size() - 1,
                                       QStringLiteral(" width=\"%1\" height=\"%2\"")
                                           .arg(imageLimit)
                                           .arg(image.height() * imageLimit / image.width()));
                        }
                        replaced += tag;
                    }
                }
            }
            last = match.capturedEnd();
        }
        replaced += html.mid(last);
        html = replaced;
    }

    result.html = html;
    return result;
}

} // namespace pano
