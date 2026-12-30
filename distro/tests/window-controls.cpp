// Exercise the shared control with an editor focused and a stationary pointer.
#include "desktop_input_router.h"
#include <QDir>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    DesktopInputRouter router;
    QQmlEngine engine;
    engine.addImportPath(QDir::currentPath());
    engine.rootContext()->setContextProperty("router", &router);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import PlaosDesktop.WindowControls
        Window {
            width: 320; height: 120
            WindowControls { id: lights; objectName: "lights"; altHeld: router.altHeld }
            TextInput { focus: true; y: 60; width: 200 }
        }
    )", QUrl());
    if (!component.isReady()) qFatal("%s", qPrintable(component.errorString()));
    std::unique_ptr<QObject> root(component.create());
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    Q_ASSERT(window);
    window->installEventFilter(&router);
    window->show();
    if (!QTest::qWaitForWindowExposed(window)) qFatal("no test surface");
    auto *lights = window->findChild<QQuickItem *>("lights");
    Q_ASSERT(lights);
    QQuickItem *green = nullptr;
    for (auto *item : lights->childItems())
        if (item->objectName() == "traffic-light-2") green = item;
    Q_ASSERT(green && green->property("green").toBool());
    const auto center = green->mapToScene(green->boundingRect().center()).toPoint();
    QSignalSpy maximize(lights, SIGNAL(maximizeRequested()));
    QSignalSpy fullscreen(lights, SIGNAL(fullscreenRequested()));
    auto zoom = [green] { return green->property("zoom").toBool(); };
    auto click = [&] { QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center); };
    QTest::mouseMove(window, center);
    Q_ASSERT(!zoom());
    // Window switchers can consume the release before it reaches the scene.
    QTest::keyPress(window, Qt::Key_Alt);
    router.clearHeldAlt();
    Q_ASSERT(!zoom());
    QTest::keyRelease(window, Qt::Key_Alt);
    QTest::keyPress(window, Qt::Key_Alt);
    Q_ASSERT(router.altHeld());
    Q_ASSERT(lights->property("altHeld").toBool());
    Q_ASSERT(zoom());
    click(); // A remote pointer may have no modifier flags of its own.
    Q_ASSERT(maximize.size() == 1 && fullscreen.isEmpty());
    lights->setProperty("maximized", true);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, center);
    QTest::keyRelease(window, Qt::Key_Alt);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, center);
    Q_ASSERT(!zoom() && maximize.size() == 2 && fullscreen.isEmpty());
    click();
    Q_ASSERT(fullscreen.size() == 1);
    QTest::mousePress(window, Qt::LeftButton, Qt::AltModifier, center);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, center);
    Q_ASSERT(maximize.size() == 3 && fullscreen.size() == 1);
    lights->setProperty("fullscreen", true);
    QTest::keyPress(window, Qt::Key_Alt);
    Q_ASSERT(!zoom());
    click();
    Q_ASSERT(fullscreen.size() == 2 && maximize.size() == 3);
    lights->setProperty("fullscreen", false);
    QEvent deactivate(QEvent::WindowDeactivate);
    QCoreApplication::sendEvent(window, &deactivate);
    Q_ASSERT(!zoom());
    click();
    Q_ASSERT(fullscreen.size() == 3 && maximize.size() == 3);
    qInfo("Alt green button: stationary hover, press, restore, fullscreen and deactivation passed");
}
