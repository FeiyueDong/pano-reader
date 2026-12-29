#include "note/NoteDocumentExporter.h"

#include "common/DataCompatibility.h"
#include "common/JsonUtils.h"
#include "note/MarkdownEscaping.h"
#include "note/MarkdownRenderer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>
#include <functional>

#include "miniz.h"

namespace pano {

namespace {

constexpr qint64 kMaxAssetBytes = 32LL * 1024 * 1024;
constexpr qint64 kMaxTotalAssetBytes = 512LL * 1024 * 1024;
constexpr int kMaxAssetCount = 4000;

bool isSafeRelative(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char(':')))
        return false;
    // Backslashes are separators in some extractors; an entry such as
    // "..\\evil" would otherwise escape the single top-level directory.
    if (path.contains(QLatin1Char('\\')) || path.contains(QChar(u'\0')))
        return false;
    if (path == QStringLiteral("..") || path.startsWith(QStringLiteral("../"))
        || path.contains(QStringLiteral("/../")))
        return false;
    return true;
}

bool isInside(const QString &root, const QString &candidate)
{
    const QString cleanRoot = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString cleanCandidate = QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());
    return cleanCandidate == cleanRoot
           || cleanCandidate.startsWith(cleanRoot + QLatin1Char('/'));
}

QString canonicalForExisting(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}

bool isExternalImage(const QString &source)
{
    return source.isEmpty() || source.startsWith(QStringLiteral("http:"), Qt::CaseInsensitive)
           || source.startsWith(QStringLiteral("https:"), Qt::CaseInsensitive)
           || source.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive)
           || source.startsWith(QLatin1Char('#'));
}

bool writeFile(const QString &path, const QByteArray &bytes, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("无法写入：%1").arg(path);
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        if (error) *error = QStringLiteral("写入失败：%1").arg(path);
        return false;
    }
    return true;
}

bool publishPrepared(const QString &prepared, const QString &target, QString *error)
{
    const QFileInfo targetInfo(target);
    const QString backup = target + QStringLiteral(".old-")
                           + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadTarget = targetInfo.exists();
    if (hadTarget && !QDir().rename(target, backup)) {
        if (error) *error = QStringLiteral("无法备份旧报告，已保留原报告。");
        return false;
    }
    if (!QDir().rename(prepared, target)) {
        if (hadTarget) {
            if (!QDir().rename(backup, target)) {
                if (error) {
                    *error = QStringLiteral(
                        "无法发布新报告，且旧报告恢复失败。旧报告备份保留在：%1").arg(backup);
                }
                return false;
            }
            if (error) *error = QStringLiteral("无法发布新报告，已恢复旧报告。");
        } else if (error) {
            *error = QStringLiteral("无法发布新报告。");
        }
        return false;
    }
    if (hadTarget && !QDir(backup).removeRecursively()) {
        // The new report is published; keep the backup rather than deleting
        // user data on a failed cleanup.
        if (error)
            *error = QStringLiteral("新报告已发布，但旧报告备份未能清理：%1").arg(backup);
        return true;
    }
    return true;
}

constexpr const char *kReportMarkerName = ".pano-report";

bool writeReportMarker(const QString &directory, const QString &kind, QString *error)
{
    QJsonObject marker;
    writeHeader(marker, QStringLiteral("pano-report"));
    marker.insert(QStringLiteral("kind"), kind);
    return writeJsonObjectAtomic(QDir(directory).filePath(QString::fromLatin1(kReportMarkerName)),
                                 marker, error);
}

bool validReportMarker(const QString &directory, QString *kind, QString *error)
{
    const QFileInfo dirInfo(directory);
    if (!dirInfo.isDir() || dirInfo.isSymLink())
        return false;
    const QString path = QDir(directory).filePath(QString::fromLatin1(kReportMarkerName));
    const QFileInfo info(path);
    constexpr qint64 maximumSize = 4096;
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() > maximumSize || !file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = file.read(maximumSize + 1);
    const QJsonDocument document = QJsonDocument::fromJson(bytes);
    if (bytes.size() > maximumSize || file.error() != QFileDevice::NoError || !document.isObject())
        return false;
    const QJsonObject marker = document.object();
    if (!checkHeader(marker, QStringLiteral("pano-report"), error, path))
        return false;
    const QString value = marker.value(QStringLiteral("kind")).toString();
    if (value != QStringLiteral("book") && value != QStringLiteral("review"))
        return false;
    if (kind)
        *kind = value;
    return true;
}

bool ensureExportRoot(const QString &bookDirectory, QString *exportRoot, QString *error)
{
    const QFileInfo bookInfo(bookDirectory);
    if (!bookInfo.isDir() || bookInfo.isSymLink()) {
        if (error) *error = QStringLiteral("书籍目录不可用。");
        return false;
    }
    const QString candidate = QDir(bookDirectory).filePath(QStringLiteral("export"));
    if (QFileInfo::exists(candidate)) {
        const QFileInfo info(candidate);
        if (!info.isDir() || info.isSymLink()) {
            if (error) *error = QStringLiteral("报告导出路径不可用。");
            return false;
        }
    }
    if (!QDir().mkpath(candidate)) {
        if (error) *error = QStringLiteral("无法创建报告目录。");
        return false;
    }
    const QString canonicalBook = canonicalForExisting(bookDirectory);
    const QString canonicalExport = canonicalForExisting(candidate);
    if (!isInside(canonicalBook, canonicalExport) || canonicalBook == canonicalExport) {
        if (error) *error = QStringLiteral("报告导出路径越界。");
        return false;
    }
    if (exportRoot) *exportRoot = candidate;
    return true;
}

QString safeRootName(QString value)
{
    value = value.trimmed();
    if (value.isEmpty())
        value = QStringLiteral("PANO_阅读笔记");
    value.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\r\\n]")), QStringLiteral("_"));
    while (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))
        value.chop(1);
    value = value.left(80);
    if (!value.endsWith(QStringLiteral("_阅读笔记")))
        value += QStringLiteral("_阅读笔记");
    return value;
}

} // namespace

QString NoteDocumentExporter::reportDirectory(const QString &bookDirectory)
{
    return QDir(bookDirectory).filePath(QStringLiteral("export/report"));
}

QStringList NoteDocumentExporter::referencedAssets(const QString &markdown)
{
    QStringList sources;
    MarkdownRenderer::imageSources(markdown, &sources);
    sources.removeDuplicates();
    return sources;
}

bool NoteDocumentExporter::copyReferencedAssets(const QString &bookDirectory,
                                                 const QStringList &documents,
                                                 const QString &targetDirectory, QString *error)
{
    const QDir target(targetDirectory);
    QSet<QString> copied;
    qint64 total = 0;
    for (const QString &markdown : documents) {
        QStringList sources;
        if (!MarkdownRenderer::imageSources(markdown, &sources)) {
            if (error) *error = QStringLiteral("无法解析 Markdown 图片引用。");
            return false;
        }
        sources.removeDuplicates();
        for (const QString &ref : sources) {
            if (isExternalImage(ref)) {
                if (error) *error = QStringLiteral("导出不支持外部、内嵌或空图片引用：%1").arg(ref);
                return false;
            }
            QString source;
            QString relative;
            QString reason;
            if (!MarkdownRenderer::resolveAsset(bookDirectory, ref, &source, &relative, &reason)) {
                if (error) *error = QStringLiteral("图片不可用：%1（%2）").arg(ref, reason);
                return false;
            }
#ifdef Q_OS_WIN
            const QString key = relative.toCaseFolded();
#else
            const QString &key = relative;
#endif
            if (copied.contains(key))
                continue;
            const QFileInfo sourceInfo(source);
            QImage decoded;
            QString decodeError;
            // Same gate as preview: declared dimensions are checked before any
            // pixel allocation, and the byte/size limits come from one place.
            if (!MarkdownRenderer::loadUsableImage(source, &decoded, &decodeError)) {
                if (error) *error = QStringLiteral("图片资源不可用于导出：%1（%2）").arg(ref, decodeError);
                return false;
            }
            total += sourceInfo.size();
            if (copied.size() >= kMaxAssetCount || total > kMaxTotalAssetBytes) {
                if (error) *error = QStringLiteral("导出资源数量或总大小超过限制。");
                return false;
            }
            const QString destination = target.filePath(relative);
            if (!QDir().mkpath(QFileInfo(destination).absolutePath())
                || !QFile::copy(source, destination)) {
                if (error) *error = QStringLiteral("无法复制资源：%1").arg(ref);
                return false;
            }
            copied.insert(key);
        }
    }
    return true;
}

bool NoteDocumentExporter::rewriteImagePaths(const QString &markdown, const QString &prefix,
                                              QString *result, QString *error)
{
    QStringList original;
    if (!MarkdownRenderer::imageSources(markdown, &original)) {
        if (error) *error = QStringLiteral("无法解析 Markdown 图片引用。");
        return false;
    }
    QStringList expected = original;
    bool hasLocalImages = false;
    const QString encodedPrefix = QString::fromLatin1(QUrl::toPercentEncoding(prefix, "/"));
    for (QString &ref : expected) {
        if (!isExternalImage(ref)) {
            hasLocalImages = true;
            ref.prepend(encodedPrefix);
        }
    }

    *result = markdown;
    if (!hasLocalImages || prefix.isEmpty())
        return true;

    // Mark possible destination starts and let MD4C identify which are image
    // destinations. This also handles destinations in reference definitions
    // without interpreting code spans, titles or escaped syntax here.
    static const QRegularExpression destination(QStringLiteral(R"(\](?:\(|:)[ \t\r\n]*<?)"));
    QVector<qsizetype> offsets;
    auto positions = destination.globalMatch(markdown);
    while (positions.hasNext())
        offsets.append(positions.next().capturedEnd());

    const QString tag = QStringLiteral("pano-asset-") + QUuid::createUuid().toString(QUuid::Id128);
    QString marked = markdown;
    for (qsizetype index = offsets.size(); index > 0; --index)
        marked.insert(offsets.at(index - 1), tag + QString::number(index - 1) + QLatin1Char('/'));

    QStringList markedSources;
    QSet<qsizetype> selected;
    const QSet<QString> originalSources(original.cbegin(), original.cend());
    const QRegularExpression marker(QRegularExpression::escape(tag) + QStringLiteral(R"((\d+)/)"));
    if (MarkdownRenderer::imageSources(marked, &markedSources)) {
        for (QString &ref : markedSources) {
            const auto match = marker.match(ref);
            const bool startsWithMarker = match.hasMatch() && match.capturedStart() == 0;
            ref.remove(marker);
            if (startsWithMarker && originalSources.contains(ref) && !isExternalImage(ref))
                selected.insert(match.captured(1).toLongLong());
        }
    }

    for (qsizetype index = offsets.size(); index > 0; --index) {
        if (selected.contains(index - 1))
            result->insert(offsets.at(index - 1), encodedPrefix);
    }
    QStringList rewritten;
    if (!MarkdownRenderer::imageSources(*result, &rewritten) || rewritten != expected) {
        if (error) *error = QStringLiteral("无法安全重写 Markdown 图片路径。");
        return false;
    }
    return true;
}

bool NoteDocumentExporter::writeNoteMarkdown(const QString &bookDirectory, const QString &title,
                                              const QString &markdown, const QString &path,
                                              QString *error)
{
    const QFileInfo target(path);
    const QFileInfo parent(target.absolutePath());
    const QString canonicalParent = parent.canonicalFilePath();
    const QString canonicalBook = QFileInfo(bookDirectory).canonicalFilePath();
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    if (target.exists() || target.isSymLink() || !parent.isDir()
        || canonicalParent.compare(parent.absoluteFilePath(), pathCase) != 0
        || canonicalBook.isEmpty() || isInside(canonicalBook, target.absoluteFilePath())) {
        if (error) *error = QStringLiteral("导出目标已存在或不允许写入该路径。");
        return false;
    }
    const QString sidecarName = target.completeBaseName() + QStringLiteral(".assets");
    const QDir targetParent(canonicalParent);
    const QString sidecarPath = targetParent.filePath(sidecarName);
    if (sidecarPath.compare(target.absoluteFilePath(), pathCase) == 0) {
        if (error) *error = QStringLiteral("笔记文件名与附件目录冲突。");
        return false;
    }

    QTemporaryDir staged(targetParent.filePath(QStringLiteral(".pano-note-XXXXXX")));
    if (!staged.isValid()) {
        if (error) *error = QStringLiteral("无法创建笔记导出临时目录。");
        return false;
    }
    QString body;
    if (!rewriteImagePaths(markdown, sidecarName + QLatin1Char('/'), &body, error)
        || !copyReferencedAssets(bookDirectory, {markdown}, staged.path(), error)) {
        return false;
    }
    if (!body.endsWith(QLatin1Char('\n')))
        body.append(QLatin1Char('\n'));
    const QString heading = MarkdownText::escapeHeading(title);
    const QString stagedMarkdown = staged.filePath(QStringLiteral("note.md"));
    if (!writeFile(stagedMarkdown,
                   (QStringLiteral("# ") + heading + QStringLiteral("\n\n") + body).toUtf8(), error)) {
        return false;
    }

    const QString stagedAssets = staged.filePath(QStringLiteral("assets"));
    const bool hasAssets = QFileInfo(stagedAssets).isDir();
    if (hasAssets && !targetParent.mkdir(sidecarName)) {
        if (error) *error = QStringLiteral("导出附件目录已存在或不可写：%1").arg(sidecarPath);
        return false;
    }
    const QString publishedAssets = QDir(sidecarPath).filePath(QStringLiteral("assets"));
    if (hasAssets && !QDir().rename(stagedAssets, publishedAssets)) {
        targetParent.rmdir(sidecarName);
        if (error) *error = QStringLiteral("无法发布笔记附件。");
        return false;
    }
    if (!QFile::rename(stagedMarkdown, target.absoluteFilePath())) {
        const bool rolledBack = !hasAssets
                                || (QDir().rename(publishedAssets, stagedAssets)
                                    && targetParent.rmdir(sidecarName));
        if (error) {
            *error = rolledBack ? QStringLiteral("无法发布 Markdown 文件，目标可能已存在。")
                                : QStringLiteral("Markdown 发布失败，附件目录仍保留：%1").arg(sidecarPath);
        }
        return false;
    }
    return true;
}

bool NoteDocumentExporter::publishReport(const QString &bookDirectory, const QString &markdown,
                                          QString *reportDirectory, QString *error)
{
    QString exportRoot;
    if (!ensureExportRoot(bookDirectory, &exportRoot, error))
        return false;
    const QString target = QDir(exportRoot).filePath(QStringLiteral("report"));
    const QFileInfo targetInfo(target);
    if (targetInfo.exists()) {
        QString markerKind;
        QString markerError;
        if (targetInfo.isSymLink() || !validReportMarker(target, &markerKind, &markerError)) {
            if (error) {
                *error = markerError.isEmpty()
                    ? QStringLiteral("无法确认报告目录归属，已保留原目录：%1").arg(target)
                    : markerError;
            }
            return false;
        }
        if (markerKind != QStringLiteral("book")) {
            if (error)
                *error = QStringLiteral("报告目录归属不匹配，已停止发布。");
            return false;
        }
    }
    const QString prepared = QDir(exportRoot).filePath(
        QStringLiteral(".pano-report-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(prepared)
        || !writeFile(QDir(prepared).filePath(QStringLiteral("report.md")), markdown.toUtf8(), error)
        || !copyReferencedAssets(bookDirectory, {markdown}, prepared, error)
        || !writeReportMarker(prepared, QStringLiteral("book"), error)) {
        QDir(prepared).removeRecursively();
        return false;
    }
    if (!publishPrepared(prepared, target, error)) {
        QDir(prepared).removeRecursively();
        return false;
    }
    if (reportDirectory) *reportDirectory = target;
    return true;
}

bool NoteDocumentExporter::createTemporaryReport(const QString &bookDirectory,
                                                   const QString &markdown,
                                                   QString *temporaryDirectory, QString *error)
{
    QString exportRoot;
    if (!ensureExportRoot(bookDirectory, &exportRoot, error))
        return false;
    const QString target = QDir(exportRoot).filePath(
        QStringLiteral(".review-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(target)
        || !writeFile(QDir(target).filePath(QStringLiteral("report.md")), markdown.toUtf8(), error)
        || !copyReferencedAssets(bookDirectory, {markdown}, target, error)
        || !writeReportMarker(target, QStringLiteral("review"), error)) {
        QDir(target).removeRecursively();
        return false;
    }
    if (temporaryDirectory) *temporaryDirectory = target;
    return true;
}

bool NoteDocumentExporter::removeTemporaryReport(const QString &bookDirectory,
                                                   const QString &directory, QString *error)
{
    const QString exportRoot = canonicalForExisting(
        QDir(bookDirectory).filePath(QStringLiteral("export")));
    const QString clean = canonicalForExisting(directory);
    QString markerKind;
    QString markerError;
    if (exportRoot.isEmpty() || clean.isEmpty() || !isInside(exportRoot, clean)
        || clean == exportRoot
        || !QFileInfo(clean).fileName().startsWith(QStringLiteral(".review-"))
        || !validReportMarker(clean, &markerKind, &markerError) || markerKind != QStringLiteral("review")) {
        if (error)
            *error = markerError.isEmpty() ? QStringLiteral("无法确认报告目录归属，已保留原目录。") : markerError;
        return false;
    }
    if (QFileInfo(clean).isSymLink() || !QDir(clean).removeRecursively()) {
        if (error) *error = QStringLiteral("无法清理临时报告。");
        return false;
    }
    return true;
}

bool NoteDocumentExporter::writeZip(const QString &reportDirectory, const QString &zipPath,
                                     const QString &rootName, QString *error)
{
    const QFileInfo reportInfo(reportDirectory);
    QString markerError;
    if (!reportInfo.isDir() || reportInfo.isSymLink() || !validReportMarker(reportDirectory, nullptr, &markerError)) {
        if (error)
            *error = markerError.isEmpty() ? QStringLiteral("无法读取或确认报告目录归属。") : markerError;
        return false;
    }
    if (QFileInfo::exists(zipPath)) {
        if (error) *error = QStringLiteral("ZIP 目标已存在，请选择其他文件名。");
        return false;
    }
    const QString zipAbsolute = QDir::cleanPath(QFileInfo(zipPath).absoluteFilePath());
    const QString bookRoot = QDir(QFileInfo(reportDirectory).absolutePath())
                                 .absoluteFilePath(QStringLiteral(".."));
    const QString canonicalBook = canonicalForExisting(bookRoot);
    const QString zipParent = canonicalForExisting(QFileInfo(zipPath).absolutePath());
    if (isInside(canonicalBook, QDir(zipParent).filePath(QFileInfo(zipPath).fileName()))
        || isInside(QDir::cleanPath(reportInfo.absoluteFilePath()), zipAbsolute)) {
        if (error) *error = QStringLiteral("ZIP 目标不能位于书籍或报告目录内。");
        return false;
    }
    const QFileInfo zipInfo(zipPath);
    if (!QDir().mkpath(zipInfo.absolutePath())) {
        if (error) *error = QStringLiteral("无法创建 ZIP 目标目录。");
        return false;
    }
    const QString temp = zipInfo.absolutePath() + QLatin1Char('/') + QStringLiteral(".pano-")
                         + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".zip");
    const QString safeRoot = safeRootName(rootName);

    QStringList files;
    qint64 total = 0;
    std::function<bool(const QString &, const QString &)> collect =
        [&](const QString &directory, const QString &prefix) -> bool {
            const QDir dir(directory);
            const QFileInfoList entries = dir.entryInfoList(
                QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            for (const QFileInfo &entry : entries) {
                if (entry.isSymLink()) {
                    if (error) *error = QStringLiteral("ZIP 拒绝符号链接：%1").arg(entry.fileName());
                    return false;
                }
                const QString name = prefix.isEmpty() ? entry.fileName()
                                                      : prefix + QLatin1Char('/') + entry.fileName();
                if (name == QString::fromLatin1(kReportMarkerName))
                    continue;
                if (entry.isDir()) {
                    if (!collect(entry.absoluteFilePath(), name))
                        return false;
                } else {
                    if (!isSafeRelative(name)) {
                        if (error) *error = QStringLiteral("ZIP 条目路径非法：%1").arg(name);
                        return false;
                    }
                    total += entry.size();
                    if (total > kMaxTotalAssetBytes || files.size() >= kMaxAssetCount) {
                        if (error) *error = QStringLiteral("报告过大，拒绝生成 ZIP64 以外的超限包。");
                        return false;
                    }
                    files.append(entry.absoluteFilePath() + QLatin1Char('\t') + name);
                }
            }
            return true;
        };
    if (!collect(reportDirectory, QString())) {
        QFile::remove(temp);
        return false;
    }
    mz_zip_archive archive{};
    if (!mz_zip_writer_init_file(&archive, temp.toUtf8().constData(), 0)) {
        if (error) *error = QStringLiteral("无法创建 ZIP 临时文件。");
        return false;
    }
    for (const QString &item : files) {
        const int tab = item.indexOf(QLatin1Char('\t'));
        const QString path = item.left(tab);
        const QString name = safeRoot + QLatin1Char('/') + item.mid(tab + 1);
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxAssetBytes) {
            mz_zip_writer_end(&archive);
            QFile::remove(temp);
            if (error) *error = QStringLiteral("无法读取 ZIP 内容：%1").arg(name);
            return false;
        }
        const QByteArray data = file.readAll();
        if (!mz_zip_writer_add_mem(&archive, name.toUtf8().constData(), data.constData(),
                                   size_t(data.size()), MZ_BEST_COMPRESSION)) {
            mz_zip_writer_end(&archive);
            QFile::remove(temp);
            if (error) *error = QStringLiteral("ZIP 写入失败：%1").arg(name);
            return false;
        }
    }
    if (!mz_zip_writer_finalize_archive(&archive) || !mz_zip_writer_end(&archive)) {
        QFile::remove(temp);
        if (error) *error = QStringLiteral("ZIP 完成失败。");
        return false;
    }
    if (!QFile::rename(temp, zipPath)) {
        QFile::remove(temp);
        if (error) *error = QStringLiteral("无法发布 ZIP；目标可能已存在。");
        return false;
    }
    return true;
}

} // namespace pano
