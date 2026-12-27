#include <QQuickItem>
#include <QApplication>
#include <QIcon>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QtNetwork>
#include "Controller.h"
#include "desktop/QuickControls.h"
#include "tests/Interface.h"
#ifdef PLANUX_MENU
#include "PlanuxAppMenu.h"
#include "PlanuxFileDialogs.h"
#include "PlanuxFinder.h"
#endif

int main(int argc, char **argv) {
#ifdef PLANUX_MENU
    PlanuxFileDialogs::configure();
#endif
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/plaverge.png")));
    app.setOrganizationName("Planux");
    app.setApplicationName("plaverge");
    app.setApplicationDisplayName(QStringLiteral("PlaVerge"));
    app.setDesktopFileName(QStringLiteral("plaverge"));
    const bool activationTest = app.arguments().contains("--check-activation");
    const bool test = app.arguments().contains("--self-test") || app.arguments().contains("--check-migration");
    if (test || activationTest || app.arguments().contains("--check-core"))
        app.setApplicationName("plaverge-ui-test");
    QQuickStyle::setStyle("Basic");
    QStandardPaths::setTestModeEnabled(test || activationTest || app.arguments().contains("--check-core"));
    const auto instance =
        activationTest
            ? QString("test-%1").arg(qEnvironmentVariableIntValue("PLAVERGE_TEST_INSTANCE"))
            : QString::fromLatin1(
                  QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex());
    QLockFile lock(QDir::temp().filePath("plaverge-" + instance + ".lock"));
    Controller controller;
    if (app.arguments().contains("--check-migration"))
        return controller.checkMigration();
    if (app.arguments().contains("--check-core"))
        return controller.checkCore();
    QLocalServer activation;
    const auto socketName = QStringLiteral("planux-plaverge-") + instance;
    const bool tunRestart = app.arguments().contains("--tun-settings");
    if (!test && !lock.tryLock(tunRestart ? 6000 : 0)) {
        QLocalSocket client;
        client.connectToServer(socketName);
        return client.waitForConnected(1500) ? 0 : 1;
    }
    QQmlApplicationEngine engine;
#ifdef PLANUX_MENU
    PlanuxFinder finder;
    engine.rootContext()->setContextProperty("planuxFinder", &finder);
#endif
    engine.rootContext()->setContextProperty("backend", &controller);
    engine.rootContext()->setContextProperty("testing", test);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 2;
    if (test)
        return checkInterface(app, engine, controller);
#ifdef PLANUX_MENU
    Planux::attachAppMenu(engine.rootObjects().first());
#endif
    auto *mainWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!mainWindow)
        return 5;
    QuickControls controls(controller, *mainWindow);
    activation.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(socketName);
    QObject::connect(&activation, &QLocalServer::newConnection, mainWindow, [&] {
        while (auto *client = activation.nextPendingConnection())
            client->deleteLater();
        controls.showWindow();
    });
    controller.setBackgroundAvailable(activation.listen(socketName));
    QObject::connect(mainWindow, &QWindow::visibilityChanged, &controller, [&](QWindow::Visibility state) {
        controller.setWindowVisible(state != QWindow::Hidden && state != QWindow::Minimized);
    });
    if (activationTest) {
        if (!activation.isListening())
            return 61;
        controller.setProperty("busy", true);
        mainWindow->setProperty("keepRunning", true);
        if (mainWindow->close() || mainWindow->isVisible())
            return 62;
        QProcess other;
        other.start(app.applicationFilePath(), QStringList{"--check-activation"});
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 5000 && (!mainWindow->isVisible() || other.state() != QProcess::NotRunning))
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return mainWindow->isVisible() && other.state() == QProcess::NotRunning && !other.exitCode() ? 0 : 63;
    }
    controller.initialize();
    controls.publish();
    if (tunRestart)
        mainWindow->setProperty("page", 5);
    if (!mainWindow->isVisible()) {
        if (!activation.isListening() || !QSystemTrayIcon::isSystemTrayAvailable())
            controls.showWindow();
        else
            controller.setWindowVisible(false);
    }
    return app.exec();
}
