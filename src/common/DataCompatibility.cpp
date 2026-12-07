#include "common/DataCompatibility.h"

#include <QJsonObject>
#include <QRegularExpression>

#include "common/Version.h"

namespace pano {

bool checkHeader(const QJsonObject &root, const QString &expectedFormat,
                 QString *error, const QString &path)
{
    const auto fail = [&](const QString &reason) {
        if (error)
            *error = path.isEmpty() ? reason : QStringLiteral("%1：%2").arg(path, reason);
        return false;
    };
    const auto format = root.value(QStringLiteral("format"));
    if (format != expectedFormat) {
        return fail(QStringLiteral("数据类型标识无效（实际 %1，预期 %2）。")
                        .arg(format.toString(QStringLiteral("缺失或非字符串")), expectedFormat));
    }

    const auto version = root.value(QStringLiteral("format_version"));
    const auto legacy = root.value(QStringLiteral("schema_version"));
    if (!legacy.isUndefined()) {
        if (!version.isUndefined())
            return fail(QStringLiteral("format_version 与 schema_version 同时存在，数据协议头冲突。"));
        if (legacy.isDouble() && legacy == QJsonValue(legacy.toInteger())) {
            return fail(QStringLiteral("此文件来自 PANO 首次公开发布前的开发版本（schema_version %1），"
                                       "写入受保护。请使用原开发版访问，或在新目录建立数据。")
                            .arg(legacy.toInteger()));
        }
        return fail(QStringLiteral("旧协议字段 schema_version 无效。"));
    }

    const QString actual = version.toString();
    static const QRegularExpression pattern(
        QStringLiteral("\\A(?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*)\\z"));
    if (!pattern.match(actual).hasMatch())
        return fail(QStringLiteral("%1 的 format_version 缺失或无效，应为三段数字字符串。").arg(expectedFormat));
    if (actual != Version::dataFormatVersion()) {
        return fail(QStringLiteral("%1 的数据版本 %2 不受支持（当前支持 %3）。"
                                   "写入受保护，请使用支持该数据版本的 PANO。")
                        .arg(expectedFormat, actual, Version::dataFormatVersion()));
    }
    return true;
}

void writeHeader(QJsonObject &root, const QString &format)
{
    root.insert(QStringLiteral("format"), format);
    root.insert(QStringLiteral("format_version"), Version::dataFormatVersion());
}

QJsonObject makeHeader(const QString &format)
{
    QJsonObject root;
    writeHeader(root, format);
    return root;
}

} // namespace pano
