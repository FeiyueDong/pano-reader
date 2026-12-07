#include "common/Version.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

#include "app/MainWindow.h"

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("PANO"));
    QApplication::setApplicationName(QStringLiteral("PANO"));
    QApplication::setApplicationVersion(pano::Version::applicationVersion());
    QApplication::setApplicationDisplayName(QStringLiteral("PANO"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("PANO — local-first PDF reading and annotation workspace."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("library"),
                                 QStringLiteral("Library directory to open."),
                                 QStringLiteral("[library]"));
    parser.process(application);

    application.setWindowIcon(QIcon(QStringLiteral(":/branding/pano-icon.svg")));
    pano::MainWindow window;
    window.show();

    QTimer::singleShot(0, &window, [&window, path = parser.positionalArguments().value(0)] {
        window.restoreStartup(path);
    });

    return application.exec();
}
