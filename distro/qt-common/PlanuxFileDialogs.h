#pragma once
#include <QByteArray>
#include <QList>

// Call before QGuiApplication. Qt's native dialog helper exports the parent
// window, encodes filters and URLs, and talks to the public XDG FileChooser.
namespace PlanuxFileDialogs {
inline void configure()
{
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")
        || !qEnvironmentVariableIsEmpty("QT_QPA_PLATFORMTHEME"))
        return;
    const auto session = qgetenv("PLANUX_DESKTOP");
    const auto desktops = qgetenv("XDG_CURRENT_DESKTOP").toLower().split(':');
    if (session == "plaos" || session == "plaos-wsl" || desktops.contains("macoslinux")
        || desktops.contains("plaos"))
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
}
}
