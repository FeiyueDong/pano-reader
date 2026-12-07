#pragma once

#include <QString>

class QJsonObject;

namespace pano {

bool checkHeader(const QJsonObject &root, const QString &expectedFormat,
                 QString *error = nullptr, const QString &path = {});
void writeHeader(QJsonObject &root, const QString &format);
QJsonObject makeHeader(const QString &format);

} // namespace pano
