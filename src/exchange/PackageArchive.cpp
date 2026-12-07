#include "exchange/PackageArchive.h"

#include "common/DataCompatibility.h"

#include "common/PerformanceTrace.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QTemporaryFile>

#include <cstdlib>
#include <limits>

#include "miniz.h"

namespace pano {

namespace {

constexpr qint64 ManifestLimit = 16 * 1024 * 1024;
constexpr qsizetype EntryLimit = 50000;
constexpr qint64 FileLimit = 64LL * 1024 * 1024 * 1024;
constexpr qint64 TotalLimit = 1024LL * 1024 * 1024 * 1024;
constexpr size_t AllocationLimit = 64 * 1024 * 1024;
const QString Manifest = QStringLiteral("manifest.json");

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

void *allocate(void *, size_t count, size_t size)
{
    return size && count <= AllocationLimit / size ? std::calloc(count, size) : nullptr;
}

void *reallocate(void *, void *address, size_t count, size_t size)
{
    return size && count <= AllocationLimit / size ? std::realloc(address, count * size) : nullptr;
}

void release(void *, void *address)
{
    std::free(address);
}

size_t readDevice(void *data, mz_uint64 offset, void *buffer, size_t amount)
{
    auto &file = *static_cast<QIODevice *>(data);
    if (offset > std::numeric_limits<qint64>::max() || amount > std::numeric_limits<qint64>::max()
        || (file.pos() != qint64(offset) && !file.seek(qint64(offset))))
        return 0;
    const qint64 count = file.read(static_cast<char *>(buffer), qint64(amount));
    return count < 0 ? 0 : size_t(count);
}

size_t writeDevice(void *data, mz_uint64 offset, const void *buffer, size_t amount)
{
    auto &file = *static_cast<QIODevice *>(data);
    if (offset > std::numeric_limits<qint64>::max() || amount > std::numeric_limits<qint64>::max()
        || (file.pos() != qint64(offset) && !file.seek(qint64(offset))))
        return 0;
    const qint64 count = file.write(static_cast<const char *>(buffer), qint64(amount));
    return count < 0 ? 0 : size_t(count);
}

struct Zip {
    mz_zip_archive handle{};
    explicit Zip(QIODevice &device)
    {
        handle.m_pAlloc = allocate;
        handle.m_pRealloc = reallocate;
        handle.m_pFree = release;
        handle.m_pRead = readDevice;
        handle.m_pWrite = writeDevice;
        handle.m_pIO_opaque = &device;
    }
    ~Zip()
    {
        if (handle.m_zip_mode != MZ_ZIP_MODE_INVALID)
            mz_zip_end(&handle);
    }
    QString error() const
    {
        return QString::fromLatin1(mz_zip_get_error_string(handle.m_last_error));
    }
};

QString folded(const QString &s)
{
    return s.normalized(QString::NormalizationForm_C).toCaseFolded().normalized(QString::NormalizationForm_C);
}

struct Members {
    QHash<QString, QString> files;
    QHash<QString, QString> folders;
    QSet<QString> explicitFolders;
    bool add(const QString &name, bool directory)
    {
        if (!PackageArchive::safeMember(name))
            return false;
        const QString key = folded(name);
        if (files.contains(key) || explicitFolders.contains(key))
            return false;
        if (!directory && folders.contains(key))
            return false;
        QString cursor = name;
        if (directory)
            explicitFolders.insert(key);
        else {
            files.insert(key, name);
            const qsizetype slash = cursor.lastIndexOf(QLatin1Char('/'));
            cursor = slash < 0 ? QString() : cursor.left(slash);
        }
        while (!cursor.isEmpty()) {
            const QString key = folded(cursor);
            if (files.contains(key) || (folders.contains(key) && folders.value(key) != cursor))
                return false;
            folders.insert(key, cursor);
            const qsizetype slash = cursor.lastIndexOf(QLatin1Char('/'));
            if (slash < 0)
                break;
            cursor.truncate(slash);
        }
        return true;
    }
};

bool validHash(const QString &value)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
    return hex.match(value).hasMatch();
}

struct Member {
    mz_uint index = 0;
    qint64 size = 0;
    QString hash;
};

struct Output {
    QIODevice *device = nullptr;
    const ArchiveControl *control = nullptr;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QString name;
    qint64 offset = 0;
    qint64 size = 0;
    qint64 before = 0;
    qint64 total = 0;
};

size_t extractBytes(void *opaque, mz_uint64 offset, const void *bytes, size_t length)
{
    auto &entry = *static_cast<Output *>(opaque);
    if (offset != mz_uint64(entry.offset) || length > size_t(entry.size - entry.offset)
        || (entry.control && entry.control->isCancelled()))
        return 0;
    const auto *buffer = static_cast<const char *>(bytes);
    if (entry.device && entry.device->write(buffer, qint64(length)) != qint64(length))
        return 0;
    entry.hash.addData(QByteArrayView(buffer, qsizetype(length)));
    entry.offset += qint64(length);
    if (entry.control && entry.control->progress)
        entry.control->progress(entry.name, entry.before + entry.offset, entry.total);
    return length;
}

bool loadManifest(Zip &zip, QJsonObject *manifest, QHash<QString, Member> *files, qint64 *bytes,
                  QString *error)
{
    const mz_uint count = mz_zip_reader_get_num_files(&zip.handle);
    if (!count || count > EntryLimit + 1)
        return fail(error, QStringLiteral("归档条目数超限或归档为空。"));
    Members names;
    qint64 total = 0;
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        const mz_uint length = mz_zip_reader_get_filename(&zip.handle, i, nullptr, 0);
        if (!length || length > 4097 || !mz_zip_reader_file_stat(&zip.handle, i, &stat)
            || stat.m_is_encrypted || !stat.m_is_supported || stat.m_uncomp_size > mz_uint64(FileLimit))
            return fail(error, QStringLiteral("归档条目格式、压缩方式或大小不受支持。"));
        QByteArray raw(length, Qt::Uninitialized);
        if (mz_zip_reader_get_filename(&zip.handle, i, raw.data(), length) != length)
            return fail(error, QStringLiteral("归档条目名称读取失败。"));
        raw.chop(1);
        const QString name = QString::fromUtf8(raw);
        const unsigned unixType = (stat.m_external_attr >> 16) & 0170000;
        const bool directory = name.endsWith(QLatin1Char('/'));
        const QString path = directory ? name.chopped(1) : name;
        if (name.toUtf8() != raw || directory != bool(stat.m_is_directory)
            || (stat.m_external_attr & 0x400u) != 0 // Windows reparse point
            || (unixType != 0 && unixType != (directory ? 0040000u : 0100000u))
            || (directory && stat.m_uncomp_size)
            || !names.add(path, directory))
            return fail(error, QStringLiteral("归档成员非法、冲突或不是普通文件：%1").arg(name));
        if (directory)
            continue;
        total += qint64(stat.m_uncomp_size);
        if (total > TotalLimit)
            return fail(error, QStringLiteral("归档解压总大小超限。"));
        files->insert(name, {i, qint64(stat.m_uncomp_size), {}});
    }
    const auto description = files->take(Manifest);
    if (description.size <= 0 || description.size > ManifestLimit)
        return fail(error, QStringLiteral("归档缺少有效的 manifest.json。"));
    QByteArray json(qsizetype(description.size), Qt::Uninitialized);
    if (!mz_zip_reader_extract_to_mem(&zip.handle, description.index, json.data(), size_t(json.size()), 0))
        return fail(error, QStringLiteral("无法读取归档清单：%1").arg(zip.error()));
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    const auto root = doc.object();
    const auto format = root.value(QStringLiteral("format"));
    const auto mode = root.value(QStringLiteral("mode"));
    const auto declared = root.value(QStringLiteral("files"));
    if (!doc.isObject() || (format != QLatin1String("pano-book-package")
                           && format != QLatin1String("pano-library-backup")))
        return fail(error, QStringLiteral("归档清单的数据类型无效。"));
    if (!checkHeader(root, format.toString(), error, Manifest))
        return false;
    if ((mode != QLatin1String("full") && mode != QLatin1String("light"))
        || !declared.isArray() || declared.toArray().size() != files->size())
        return fail(error, QStringLiteral("归档模式或文件数量不一致。"));
    for (const auto &value : declared.toArray()) {
        const auto record = value.toObject();
        const QString path = record.value(QStringLiteral("path")).toString();
        auto member = files->find(path);
        const QString hash = record.value(QStringLiteral("sha256")).toString();
        if (member == files->end() || !member->hash.isEmpty() || !validHash(hash)
            || member->size != record.value(QStringLiteral("size_bytes")).toInteger(-1))
            return fail(error, QStringLiteral("清单成员重复或大小、哈希无效：%1").arg(path));
        member->hash = hash;
    }
    *manifest = root;
    *bytes = total - description.size;
    return true;
}

bool startReader(QFile &archive, Zip &zip, QString *error)
{
    if (!QFileInfo(archive.fileName()).isFile() || !archive.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("归档不可读取：%1").arg(archive.fileName()));
    if (!mz_zip_reader_init(&zip.handle, mz_uint64(archive.size()), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
        return fail(error, QStringLiteral("ZIP 目录无法读取：%1").arg(zip.error()));
    return true;
}

struct Input {
    QIODevice *device = nullptr;
    const ArchiveControl *control = nullptr;
    QString name;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    qint64 offset = 0;
    qint64 before = 0;
    qint64 total = 0;
};

size_t appendBytes(void *opaque, mz_uint64 offset, void *buffer, size_t amount)
{
    auto &entry = *static_cast<Input *>(opaque);
    if (entry.control->isCancelled() || offset != mz_uint64(entry.offset))
        return 0;
    const size_t count = readDevice(entry.device, offset, buffer, amount);
    entry.hash.addData(QByteArrayView(static_cast<const char *>(buffer), qsizetype(count)));
    entry.offset += qint64(count);
    if (entry.control->progress)
        entry.control->progress(entry.name, entry.before + entry.offset, entry.total);
    return count;
}

QString checkedInputHash(const QString &path, const ArchiveControl &control)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (!control.isCancelled()) {
        const qint64 read = file.read(buffer.data(), buffer.size());
        if (read < 0)
            return {};
        if (read == 0)
            return QString::fromLatin1(hash.result().toHex());
        hash.addData(QByteArrayView(buffer.constData(), read));
    }
    return {};
}

} // namespace

bool PackageArchive::safeMember(const QString &path)
{
    if (path.isEmpty() || path.toUtf8().size() > 1024 || path.contains(QLatin1Char(92)))
        return false;
    static const QRegularExpression invalid(QStringLiteral("[<>:\"|?*\\x00-\\x1f\\x7f-\\x9f]"));
    static const QRegularExpression device(
        QStringLiteral("^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³]|conin\\$|conout\\$)$"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QString &piece : path.split(QLatin1Char('/'))) {
        if (piece.isEmpty() || piece == QLatin1String(".") || piece == QLatin1String("..")
            || piece.endsWith(QLatin1Char('.')) || piece.endsWith(QLatin1Char(' '))
            || piece.toUtf8().size() > 255 || invalid.match(piece).hasMatch()
            || device.match(piece.section(QLatin1Char('.'), 0, 0).trimmed()).hasMatch())
            return false;
    }
    return true;
}

bool PackageArchive::inspect(const QString &archive, QJsonObject *manifest, QString *error)
{
    QFile file(archive);
    Zip zip(file);
    QHash<QString, Member> files;
    qint64 bytes = 0;
    return startReader(file, zip, error) && loadManifest(zip, manifest, &files, &bytes, error)
        && (mz_zip_reader_end(&zip.handle) || fail(error, QStringLiteral("无法关闭归档读取器。")));
}

bool PackageArchive::unpack(const QString &archive, const QString &destination, QJsonObject *manifest,
                             const ArchiveControl &control, QString *error)
{
    PerformanceTimer extraction(destination.isEmpty() ? "archive_verify_extract" : "archive_restore_extract");
    QFile file(archive);
    Zip zip(file);
    QHash<QString, Member> files;
    qint64 total = 0;
    if (!startReader(file, zip, error) || !loadManifest(zip, manifest, &files, &total, error))
        return false;
    const QDir root(destination);
    if (!destination.isEmpty()) {
        const QFileInfo info(destination);
        const QStorageInfo storage(destination);
        if (info.isSymLink() || !info.isDir() || info.canonicalFilePath() != info.absoluteFilePath()
            || !root.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty()
            || (storage.isValid() && storage.bytesAvailable() < total))
            return fail(error, QStringLiteral("临时解包目录不安全或目标磁盘空间不足。"));
    }
    qint64 completed = 0;
    QStringList ordered = files.keys();
    ordered.sort(Qt::CaseSensitive);
    for (const QString &name : ordered) {
        if (control.isCancelled())
            return fail(error, QStringLiteral("已取消归档读取。"));
        const auto &member = files[name];
        QFile output;
        Output entry;
        if (!destination.isEmpty()) {
            const QString path = root.filePath(name);
            const QFileInfo target(path);
            if (!root.mkpath(target.absolutePath())
                || QFileInfo(target.absolutePath()).canonicalFilePath() != target.absolutePath()
                || target.isSymLink())
                return fail(error, QStringLiteral("解包路径不安全：%1").arg(name));
            output.setFileName(path);
            if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                return fail(error, QStringLiteral("无法创建临时文件：%1（%2）").arg(name, output.errorString()));
            entry.device = &output;
        }
        entry.control = &control;
        entry.name = name;
        entry.size = member.size;
        entry.before = completed;
        entry.total = total;
        if (!mz_zip_reader_extract_to_callback(&zip.handle, member.index, extractBytes, &entry, 0)
            || entry.offset != member.size
            || QString::fromLatin1(entry.hash.result().toHex()) != member.hash
            || (entry.device && !output.flush()))
            return fail(error, control.isCancelled() ? QStringLiteral("已取消归档读取。")
                : QStringLiteral("归档成员写入或校验失败：%1（%2）").arg(name, zip.error()));
        completed += entry.offset;
    }
    PerformanceTrace::observe("archive_extracted_bytes", completed);
    PerformanceTrace::observe("archive_extracted_members", files.size());
    return mz_zip_reader_end(&zip.handle) || fail(error, QStringLiteral("无法关闭归档读取器。"));
}

bool PackageArchive::write(const QString &target, QJsonObject manifest,
                           const QVector<ArchiveInput> &files, const ArchiveControl &control, QString *error)
{
    const QFileInfo output(target);
    const QString parent = output.absolutePath();
    if (output.exists() || output.isSymLink() || QFileInfo(parent).canonicalFilePath() != parent
        || files.isEmpty() || files.size() > EntryLimit)
        return fail(error, QStringLiteral("归档目标已存在、不安全或成员数量无效。"));
    Members names;
    names.add(Manifest, false);
    qint64 total = 0;
    QVector<qint64> sizes;
    for (const auto &entry : files) {
        const QFileInfo input(entry.filePath);
        if (!names.add(entry.member, false)
            || (!entry.filePath.isEmpty() && (!input.isFile() || input.isSymLink())))
            return fail(error, QStringLiteral("归档输入不安全或重名：%1").arg(entry.member));
        const qint64 size = entry.filePath.isEmpty() ? entry.inlineData.size() : input.size();
        total += size;
        if (size < 0 || size > FileLimit || total > TotalLimit)
            return fail(error, QStringLiteral("归档输入大小超限。"));
        sizes.append(size);
    }
    QTemporaryFile temporary(QDir(parent).filePath(QStringLiteral(".pano-archive-XXXXXX")));
    if (!temporary.open())
        return fail(error, QStringLiteral("无法创建临时归档：%1").arg(temporary.errorString()));
    QJsonArray list;
    PerformanceTimer streamWrite("archive_stream_write");
    {
        Zip zip(temporary);
        if (!mz_zip_writer_init_v2(&zip.handle, 0, MZ_ZIP_FLAG_WRITE_ZIP64))
            return fail(error, QStringLiteral("无法创建 ZIP64：%1").arg(zip.error()));
        qint64 completed = 0;
        for (qsizetype i = 0; i < files.size(); ++i) {
            const auto &input = files.at(i);
            if (control.isCancelled())
                return fail(error, QStringLiteral("已取消归档写入。"));
            const auto name = input.member.toUtf8();
            const qint64 size = sizes.at(i);
            QString digest;
            bool added = false;
            if (input.filePath.isEmpty()) {
                digest = QString::fromLatin1(QCryptographicHash::hash(input.inlineData,
                                           QCryptographicHash::Sha256).toHex());
                added = mz_zip_writer_add_mem(&zip.handle, name.constData(), input.inlineData.constData(),
                                              size_t(size), MZ_DEFAULT_COMPRESSION);
            } else {
                QFile source(input.filePath);
                if (!source.open(QIODevice::ReadOnly) || source.size() != size)
                    return fail(error, QStringLiteral("归档输入已变化或无法读取：%1").arg(input.filePath));
                Input stream;
                stream.device = &source;
                stream.control = &control;
                stream.name = input.member;
                stream.before = completed;
                stream.total = total;
                const QString suffix = QFileInfo(input.member).suffix().toLower();
                const mz_uint compression = (suffix == QLatin1String("pdf") || suffix == QLatin1String("png")
                    || suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
                    || suffix == QLatin1String("webp")) ? 0 : MZ_BEST_SPEED;
                added = mz_zip_writer_add_read_buf_callback(&zip.handle, name.constData(), appendBytes, &stream,
                    mz_uint64(size), nullptr, nullptr, 0, compression, nullptr, 0, nullptr, 0);
                if (stream.offset != size || source.error() != QFileDevice::NoError || source.size() != size)
                    added = false;
                digest = QString::fromLatin1(stream.hash.result().toHex());
            }
            if (!added || control.isCancelled() || (!input.expectedHash.isEmpty() && digest != input.expectedHash))
                return fail(error, control.isCancelled() ? QStringLiteral("已取消归档写入。")
                    : QStringLiteral("成员导出失败或内容已变化：%1（%2）").arg(input.member, zip.error()));
            list.append(QJsonObject{{QStringLiteral("path"), input.member},
                {QStringLiteral("size_bytes"), size}, {QStringLiteral("sha256"), digest}});
            completed += size;
        }
        manifest.insert(QStringLiteral("files"), list);
        const QByteArray json = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
        if (json.size() > ManifestLimit
            || !mz_zip_writer_add_mem(&zip.handle, "manifest.json", json.constData(), size_t(json.size()),
                                      MZ_DEFAULT_COMPRESSION)
            || !mz_zip_writer_finalize_archive(&zip.handle)
            || !mz_zip_writer_end(&zip.handle) || !temporary.flush())
            return fail(error, QStringLiteral("归档清单或 ZIP64 收尾失败：%1").arg(zip.error()));
    }
    streamWrite.finish();
    PerformanceTrace::observe("archive_input_bytes", total);
    PerformanceTrace::observe("archive_input_members", files.size());
    PerformanceTrace::observe("archive_bytes", temporary.size());
    const QString staged = temporary.fileName();
    temporary.close();
    QJsonObject validated;
    if (!unpack(staged, {}, &validated, control, error) || validated != manifest)
        return false;
    PerformanceTimer validation("archive_verify_sources");
    for (qsizetype i = 0; i < files.size(); ++i) {
        const auto &input = files.at(i);
        if (!input.filePath.isEmpty()
            && checkedInputHash(input.filePath, control)
                != list.at(i).toObject().value(QStringLiteral("sha256")).toString())
            return fail(error, QStringLiteral("归档校验期间输入变化或已取消：%1").arg(input.filePath));
    }
    if (control.beforePublish && !control.beforePublish(error))
        return false;
    validation.finish();
    PerformanceTimer publish("archive_publish");
    const QFileInfo latest(target);
    if (control.isCancelled() || latest.exists() || latest.isSymLink()
        || QFileInfo(parent).canonicalFilePath() != parent || !temporary.rename(latest.absoluteFilePath()))
        return fail(error, QStringLiteral("归档未发布：目标已存在、取消或重命名失败。"));
    temporary.setAutoRemove(false);
    return true;
}

} // namespace pano
