#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <functional>

namespace pano {

struct ArchiveControl {
    std::function<bool()> cancelled;
    std::function<void(const QString &, qint64, qint64)> progress;
    std::function<bool(QString *)> beforePublish;

    bool isCancelled() const { return cancelled && cancelled(); }
};

struct ArchiveInput {
    QString member;
    QString filePath;
    QByteArray inlineData;
    QString expectedHash;
};

class PackageArchive
{
public:
    static bool safeMember(const QString &path);
    static bool write(const QString &target, QJsonObject manifest, const QVector<ArchiveInput> &files,
                      const ArchiveControl &control, QString *error);
    static bool inspect(const QString &archive, QJsonObject *manifest, QString *error);
    // destination is a private, empty directory owned by the caller. An empty
    // destination verifies all members without creating files.
    static bool unpack(const QString &archive, const QString &destination, QJsonObject *manifest,
                       const ArchiveControl &control, QString *error);
};

} // namespace pano
