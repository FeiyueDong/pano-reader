#pragma once

#include <QString>

namespace pano {

class Version
{
public:
    static QString applicationVersion();
    static QString dataFormatVersion();
    static QString buildMode();
    static QString compiler();
    static QString buildCommit();
};

} // namespace pano
