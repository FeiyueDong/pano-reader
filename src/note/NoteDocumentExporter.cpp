#include "note/NoteDocumentExporter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <functional>

#include "miniz.h"

namespace pano {

namespace {

constexpr qint64 kMaxAssetBytes = 32LL * 1024 * 1024;
constexpr qint64 kMaxTotalAssetBytes = 512LL * 1024 * 1024;
constexpr int kMaxAssetCount = 4000;

QString normalizedRelative(const QString &value)
{
    QString path = value;
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString decoded = QUrl::fromPercentEncoding(path.toUtf8());
    return QDir::cleanPath(decoded);
}

bool isSafeRelative(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char(':')))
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

bool safeBookAsset(const QString &bookDirectory, const QString &reference, QString *absolute,
                   QString *relative, QString *error)
{
    const QString normalized = normalizedRelative(reference);
    if (!isSafeRelative(normalized) || !normalized.startsWith(QStringLiteral("assets/"))) {
        if (error)
            *error = QStringLiteral("资源必须位于书籍 assets/ 内：%1").arg(reference);
        return false;
    }
    const QString root = QDir(bookDirectory).filePath(QStringLiteral("assets"));
    const QString candidate = QDir(bookDirectory).filePath(normalized);
    const QString canonicalRoot = canonicalForExisting(root);
    const QString canonicalCandidate = canonicalForExisting(candidate);
    if (!isInside(canonicalRoot, canonicalCandidate)) {
        if (error)
            *error = QStringLiteral("资源路径越界：%1").arg(reference);
        return false;
    }
    const QFileInfo info(candidate);
    if (info.isSymLink() || !info.isFile()) {
        if (error)
            *error = QStringLiteral("资源缺失或不是普通文件：%1").arg(reference);
        return false;
    }
    if (info.size() > kMaxAssetBytes) {
        if (error)
            *error = QStringLiteral("资源超过 32 MiB：%1").arg(reference);
        return false;
    }
    if (absolute)
        *absolute = info.absoluteFilePath();
    if (relative)
        *relative = normalized.mid(QStringLiteral("assets/").size());
    return true;
}

// Scans image destinations without treating code fences, code spans or math
// blocks as real references.
QStringList imageReferences(const QString &markdown)
{
    QStringList refs;
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    QString fence;
    static const QRegularExpression inlineImage(
        QStringLiteral(R"(!\[[^\]]*\]\(\s*([^)\s]+)(?:\s+"[^"]*")?\s*\))"));
    static const QRegularExpression referenceImage(
        QStringLiteral(R"(!\[[^\]]*\]\[([^\]]*)\])"));
    static const QRegularExpression definition(
        QStringLiteral(R"(^\s{0,3}\[([^\]]+)\]:\s*(\S+))"));
    static const QRegularExpression fenceRe(QStringLiteral(R"(^\s{0,3}(```+|~~~+))"));
    QHash<QString, QString> definitions;
    for (const QString &line : lines) {
        const auto match = definition.match(line);
        if (match.hasMatch())
            definitions.insert(match.captured(1).trimmed().toLower(), match.captured(2).trimmed());
    }
    for (const QString &line : lines) {
        const auto fenceMatch = fenceRe.match(line);
        if (fenceMatch.hasMatch()) {
            const QString marker = fenceMatch.captured(1).left(3);
            if (fence.isEmpty())
                fence = marker;
            else if (fence == marker)
                fence.clear();
            continue;
        }
        if (!fence.isEmpty())
            continue;
        QString text = line;
        text.remove(QRegularExpression(QStringLiteral(R"(`[^`]*`)")));
        auto it = inlineImage.globalMatch(text);
        while (it.hasNext())
            refs.append(it.next().captured(1));
        auto ref = referenceImage.globalMatch(text);
        while (ref.hasNext()) {
            const QString id = ref.next().captured(1).trimmed().toLower();
            if (definitions.contains(id))
                refs.append(definitions.value(id));
        }
    }
    refs.removeDuplicates();
    return refs;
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

bool copyPayload(const QString &bookDirectory, const QString &markdown,
                 const QString &targetDirectory, QString *error)
{
    const QDir target(targetDirectory);
    if (!QDir().mkpath(target.filePath(QStringLiteral("assets")))) {
        if (error) *error = QStringLiteral("无法创建报告资源目录。");
        return false;
    }
    qint64 total = 0;
    int count = 0;
    const QStringList refs = imageReferences(markdown);
    for (const QString &ref : refs) {
        if (ref.startsWith(QStringLiteral("http:")) || ref.startsWith(QStringLiteral("https:"))
            || ref.startsWith(QStringLiteral("data:")) || ref.startsWith(QLatin1Char('#')))
            continue;
        QString source;
        QString relative;
        QString assetError;
        if (!safeBookAsset(bookDirectory, ref, &source, &relative, &assetError)) {
            if (error)
                *error = assetError;
            return false;
        }
        if (++count > kMaxAssetCount) {
            if (error) *error = QStringLiteral("报告资源数量超过限制。");
            return false;
        }
        const qint64 size = QFileInfo(source).size();
        total += size;
        if (total > kMaxTotalAssetBytes) {
            if (error) *error = QStringLiteral("报告资源总大小超过限制。");
            return false;
        }
        const QString destination = target.filePath(QStringLiteral("assets/") + relative);
        if (!QDir().mkpath(QFileInfo(destination).absolutePath())) {
            if (error) *error = QStringLiteral("无法创建资源子目录：%1").arg(relative);
            return false;
        }
        if (QFileInfo::exists(destination)) {
            if (error) *error = QStringLiteral("报告资源重名：%1").arg(relative);
            return false;
        }
        if (!QFile::copy(source, destination)) {
            if (error) *error = QStringLiteral("无法复制资源：%1").arg(ref);
            return false;
        }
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
    marker.insert(QStringLiteral("format"), QStringLiteral("pano-report"));
    marker.insert(QStringLiteral("schema_version"), 1);
    marker.insert(QStringLiteral("kind"), kind);
    QSaveFile file(QDir(directory).filePath(QString::fromLatin1(kReportMarkerName)));
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("无法写入报告归属标记。");
        return false;
    }
    file.write(QJsonDocument(marker).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) *error = QStringLiteral("无法提交报告归属标记。");
        return false;
    }
    return true;
}

bool validReportMarker(const QString &directory, QString *kind = nullptr)
{
    const QFileInfo dirInfo(directory);
    if (!dirInfo.isDir() || dirInfo.isSymLink())
        return false;
    QFile file(QDir(directory).filePath(QString::fromLatin1(kReportMarkerName)));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return false;
    const QJsonObject marker = document.object();
    if (marker.value(QStringLiteral("format")).toString() != QStringLiteral("pano-report")
        || marker.value(QStringLiteral("schema_version")).toInt() != 1)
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
    return imageReferences(markdown);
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
        if (targetInfo.isSymLink() || !validReportMarker(target, &markerKind)) {
            if (error)
                *error = QStringLiteral("检测到未由 PANO 标记的旧报告目录，已停止发布。请先备份或移除该目录后重试。");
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
        || !copyPayload(bookDirectory, markdown, prepared, error)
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
        || !copyPayload(bookDirectory, markdown, target, error)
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
    if (exportRoot.isEmpty() || clean.isEmpty() || !isInside(exportRoot, clean)
        || clean == exportRoot
        || !QFileInfo(clean).fileName().startsWith(QStringLiteral(".review-"))
        || !validReportMarker(clean, &markerKind) || markerKind != QStringLiteral("review")) {
        if (error) *error = QStringLiteral("拒绝删除未知目录。");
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
    if (!reportInfo.isDir() || reportInfo.isSymLink() || !validReportMarker(reportDirectory)) {
        if (error) *error = QStringLiteral("报告目录不可用或不是 PANO 生成的报告。");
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
