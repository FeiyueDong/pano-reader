#include "RibbonDemoWindow.h"

#include <QApplication>
#include <QResource>
#include <SARibbonUtil.h>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("PANO Ribbon Demo"));
    QCoreApplication::setApplicationName(QStringLiteral("pano-ribbon-demo"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("PANO Ribbon Demo"));
    Q_INIT_RESOURCE(SARibbonResource);
    SA::setEnableSystemDarkModeAutoSwitch(false);

    RibbonDemoWindow window;
    window.show();
    return application.exec();
}
