#include "common/Version.h"

#include "BuildVersion.h"

#define PANO_STRINGIFY_VALUE(value) #value
#define PANO_STRINGIFY(value) PANO_STRINGIFY_VALUE(value)

namespace pano {

QString Version::applicationVersion()
{
    return QString::fromLatin1(build::ApplicationVersion);
}

QString Version::dataFormatVersion()
{
    return QStringLiteral("0.1.0");
}

QString Version::buildMode()
{
    return QString::fromLatin1(build::Mode);
}

QString Version::compiler()
{
#if defined(__clang__)
    return QStringLiteral("Clang " __clang_version__);
#elif defined(_MSC_VER)
    return QStringLiteral("MSVC " PANO_STRINGIFY(_MSC_FULL_VER));
#elif defined(__GNUC__)
    return QStringLiteral("GCC " __VERSION__);
#else
    return {};
#endif
}

QString Version::buildCommit()
{
    const auto commit = QLatin1StringView(build::Commit);
    return build::HasGit && commit != QLatin1String("none") ? commit.toString() : QString();
}

} // namespace pano
