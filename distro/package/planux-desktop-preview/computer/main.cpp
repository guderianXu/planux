#include "workspace.h"
#include "desktop_input_router.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExtensionPlugin>
#include <sys/prctl.h>
#include <csignal>
#include <unistd.h>
#include <QDBusConnection>
#include <QQuickWindow>
#include <QRegularExpression>

#include <QDBusContext>
#include <QDBusMessage>
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonObject>

// Bound to the originating connection, never the currently focused application.
// No input events, guest launch or approval methods are exposed.
class PreviewFocus final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.plaos.Preview1")
public:
    QQuickWindow *window=nullptr;
    Workspace *guest=nullptr;
    QString owner;
    bool trusted() const {
        return guest && window && calledFromDBus() && owner.startsWith(':') && message().service()==owner;
    }
public slots:
    void Show() {
        if (!trusted()) return;
        if (window->visibility()==QWindow::Minimized) window->showNormal();
        window->raise();
        window->requestActivate();
    }
    QString Thumbnail(int previous) {
        if (!trusted()) return {};
        const bool ready=guest->ready() && guest->state()!="failed" && guest->state()!="closed";
        const int revision=ready ? guest->frameRevision() : -1;
        QJsonObject data{{"state",guest->state()},{"epoch",guest->controlRevision()},
                         {"app",guest->application()},{"frame",revision}};
        if (ready && revision!=previous) {
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            if (!guest->thumbnail().save(&buffer,"PNG")) return {};
            data["image"]="data:image/png;base64,"+QString::fromLatin1(buffer.data().toBase64());
        }
        return QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
    }
    bool Control(QString op,int epoch) {
        if (!trusted() || guest->controlRevision()!=epoch) return false;
        const auto mode=guest->state();
        if (op=="pause" && mode=="running") guest->pause();
        else if (op=="take" && (mode=="running" || mode=="paused")) {
            guest->takeover();
            Show();
        } else if (op=="resume" && (mode=="paused" || mode=="manual")) {
            if (window->visibility()==QWindow::Minimized) window->showNormal();
            guest->resume();
        } else if (op=="stop") guest->stop();
        else return false;
        return true;
    }
};

Q_IMPORT_QML_PLUGIN(PlaosDesktop_WindowControlsPlugin)

int main(int argc, char **argv)
{
    // Do not inherit the desktop's DRM QPA, graphics context or input method.
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QT_QPA_PLATFORM", "wayland");
    qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
    if (argc < 2) return 2;
    const bool notes = QByteArray(argv[1]) == "--notes";
    const bool autoApprove = argc == 5 && QByteArray(argv[4]) == "--auto-approve";
    if (!notes && ((argc != 4 && !autoApprove) || (QByteArray(argv[1]) != "plafox"
                              && QByteArray(argv[1]) != "firefox"
                              && QByteArray(argv[1]) != "project"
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
    PreviewFocus focus;
    const auto prefix=qEnvironmentVariable("PLAAGENT_PREVIEW");
    if (!notes && !qEnvironmentVariableIsSet("PLANUX_PROFILE") &&
        QRegularExpression("^p[a-f0-9]{32}$").match(prefix).hasMatch()) {
        focus.window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        focus.owner=qEnvironmentVariable("PLAAGENT_OWNER");
        if (focus.window) focus.guest=focus.window->findChild<Workspace *>();
        auto bus=QDBusConnection::sessionBus();
        if (bus.registerObject("/Preview",&focus,QDBusConnection::ExportAllSlots))
            bus.registerService("org.plaos.Preview."+prefix+".w"+QString::number(QByteArray(argv[3]).toInt()));
    }
    return application.exec();
}

#include "main.moc"
