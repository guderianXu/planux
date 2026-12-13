#include "workspace.h"
#include "desktop_input_router.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExtensionPlugin>
#include <sys/prctl.h>
#include <csignal>
#include <unistd.h>

Q_IMPORT_QML_PLUGIN(MacosDesktop_WindowControlsPlugin)

int main(int argc, char **argv)
{
    // Do not inherit the desktop's DRM QPA, graphics context or input method.
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QT_QPA_PLATFORM", "wayland");
    qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
    if (argc < 2) return 2;
    const bool notes = QByteArray(argv[1]) == "--notes";
    const bool autoApprove = argc == 5 && QByteArray(argv[4]) == "--auto-approve";
    if (!notes && ((argc != 4 && !autoApprove) || (QByteArray(argv[1]) != "firefox"
                              && QByteArray(argv[1]) != "notes"))) return 2;
    const auto parent = getppid();
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent) return 1;
    QGuiApplication application(argc, argv);
    application.setApplicationName(notes ? "Notes" : "Plaos Computer");
    qmlRegisterType<Workspace>("Plaos.Computer", 1, 0, "Workspace");
    DesktopInputRouter input;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("inputRouter", &input);
    engine.rootContext()->setContextProperty("autoApprove", autoApprove);
    if (!notes) engine.rootContext()->setContextProperty("workspaceNumber", QString::fromLatin1(argv[3]));
    engine.load(QUrl(notes ? "qrc:/computer/Notes.qml" : "qrc:/computer/Preview.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    return application.exec();
}
