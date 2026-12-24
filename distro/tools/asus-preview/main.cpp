#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include "desktop_input_router.h"
#include "terminal/terminal_surface.h"

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    app.setDesktopFileName("planux-night");
    DesktopInputRouter router;
    qmlRegisterType<TerminalSurface>("MacosTerminal",1,0,"TerminalSurface");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("inputRouter", &router);
    engine.loadData(R"(
import QtQuick
import MacosDesktop 1.0
TerminalWindow {
    width: Math.min(1170, Screen.desktopAvailableWidth - 32)
    height: Math.min(674, Screen.desktopAvailableHeight - 40)
    Component.onCompleted: showTerminal("")
    onClosingTerminal: Qt.callLater(Qt.quit)
}
)");
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
