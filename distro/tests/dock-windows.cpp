#include "window_model.h"
#include "application_model.h"
#include "desktop_input_router.h"
#include "dock_icon_provider.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QLocalServer>
#include <QLocalSocket>
#include <QScopeGuard>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QRasterWindow>
#include <QSignalSpy>
#include <QTest>

class DockWindows : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("PlanuxDockTest");
    }

    void idleSettings() {
        ApplicationModel apps(QVariantList{}, {});
        DesktopInputRouter router;
        QScopedPointer<QObject> query;
        QQuickView view;
        view.engine()->addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        view.engine()->addImageProvider("dockicons", new DockIconProvider(&apps));
        view.rootContext()->setContextProperty("applicationModel", &apps);
        view.rootContext()->setContextProperty("inputRouter", &router);
        view.rootContext()->setContextProperty("assetProvider", QVariantMap{{"wallpaper/macos-forest-hires.png", ""}});
        QQmlComponent settings(view.engine());
        settings.setData(R"(
            import QtQuick
            QtObject {
                property string service
                property bool active
                property var values
                property int reads: 0
                property var state: ({loaded: true, available: true, busy: false, marker: 1})
                function createSettingsQuery(owner) { return this }
                function refresh() { reads++; return true }
            }
        )", QUrl());
        query.reset(settings.create());
        QVERIFY2(query, qPrintable(settings.errorString()));
        view.rootContext()->setContextProperty("linuxServices", query.data());
        view.setSource(QUrl::fromLocalFile(QDir::currentPath() + "/linux-desktop/qml/MacosDesktop/Harness.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        auto *dock = view.rootObject()->findChild<QQuickItem *>("dockGeometry");
        QVERIFY(dock);
        QTRY_COMPARE(query->property("service").toString(), QString("desktopDock"));
        QVERIFY(query->property("active").toBool());
        QTest::qWait(1600);
        QCOMPARE(query->property("reads").toInt(), 0);
        // A completed service readback must still propagate immediately.
        query->setProperty("state", QVariantMap{{"loaded", true}, {"busy", false}, {"available", true}, {"marker", 2}});
        QCOMPARE(dock->property("dockState").toMap().value("marker").toInt(), 2);
        query->setProperty("state", QVariantMap{{"available", false}, {"busy", false}});
        QTRY_COMPARE_WITH_TIMEOUT(query->property("reads").toInt(), 1, 4500);
        QCOMPARE(dock->property("dockState").toMap().value("marker").toInt(), 2);
    }

    void firefoxWaylandIdentity() {
        ApplicationModel apps;
        const QString id = "firefox.desktop";
        QCOMPARE(apps.nameForDesktopId(id), QStringLiteral("Firefox ESR"));
        // Plaos forwards the raw Wayland app ID in all four fields. Sway
        // already normalizes it, so a Sway-only test cannot catch a split.
        const QString profile = "firefox-default";
        QVariantMap browser{{"appId", profile}, {"desktopId", profile}, {"wmClass", profile},
                            {"gtkApplicationId", profile}, {"token", "browser"}, {"clientPid", 12345},
                            {"mapped", true}, {"role", "toplevel"}, {"managedToplevel", true}};
        for (bool minimized : {false, true, false}) {
            browser["active"] = !minimized;
            browser["minimized"] = minimized;
            apps.updateWindowSnapshot({browser}, {}, {}, true, {});
            const auto running = apps.runningApplications();
            QCOMPARE(running.size(), 1);
            QCOMPARE(running.first().toMap()["desktopId"].toString(), id);
            QCOMPARE(apps.nativeWindowsForDesktopId(id).value(0).toMap()["token"], browser["token"]);
            if (!minimized) QCOMPARE(apps.activeDesktopId(), id);
        }
        const QVariantMap second{{"appId", "firefox"}, {"desktopId", "firefox"},
                                 {"wmClass", "firefox"}, {"token", "second"}};
        apps.updateWindowSnapshot({browser, second}, {}, {}, true, {});
        QCOMPARE(apps.runningApplications().size(), 1);
        QCOMPARE(apps.nativeWindowsForDesktopId(id).size(), 2);
    }

    void lastWindowExit_data() {
        QTest::addColumn<bool>("exitFirst");
        QTest::newRow("exit-before-window-removal") << true;
        QTest::newRow("exit-in-background") << false;
    }

    void lastWindowExit() {
        QFETCH(bool, exitFirst);
        ApplicationModel apps;
        const QString id = "firefox.desktop";
        QProcess client;
        client.start("/bin/cat", QStringList{});
        QVERIFY(client.waitForStarted());
        const QVariantMap window{{"desktopId", id}, {"pid", client.processId()}, {"token", "main"}};
        apps.updateWindowSnapshot({window}, {}, {}, true, {});
        auto observed = [&] {
            for (const auto &item : apps.processIdentityCatalog()) {
                const auto entry = item.toMap();
                if (entry["desktopId"] == id) return !entry["processIdentities"].toList().isEmpty();
            }
            return false;
        };
        QTRY_VERIFY(observed());
        if (exitFirst) {
            client.closeWriteChannel();
            QVERIFY(client.waitForFinished());
        }
        apps.updateWindowSnapshot({}, {}, {}, true, {});
        if (!exitFirst) {
            QCOMPARE(apps.stateForTitle("Firefox ESR"), QStringLiteral("running-background"));
            client.closeWriteChannel();
            QVERIFY(client.waitForFinished());
        }
        // Even a fresh process sample must not hold a dead app until the 1 s poll.
        QTRY_VERIFY_WITH_TIMEOUT(apps.runningApplications().isEmpty(), 300);
    }

    void dockClicks_data() {
        QTest::addColumn<QSize>("size");
        QTest::newRow("1280x800") << QSize(1280, 800);
        QTest::newRow("1024x768") << QSize(1024, 768);
        QTest::newRow("800x600") << QSize(800, 600);
    }

    void dockClicks() {
        QFETCH(QSize, size);
        WindowModel model;
        const QString id = "firefox.desktop";
        // Use normal discovery so process polling observes the last client exit.
        ApplicationModel apps;
        QCOMPARE(apps.nameForDesktopId(id), QStringLiteral("Firefox ESR"));
        apps.setWindowModel(&model);
        connect(&model, &WindowModel::snapshotReady, &apps, &ApplicationModel::updateWindowSnapshot);
        model.refresh();
        QTRY_VERIFY(model.supported());
        QVERIFY(apps.setDockPins({"app:" + id}));
        // Keep the artwork stationary while comparing the two Dock targets.
        QVERIFY(apps.setDockBounce(false));
        DesktopInputRouter router;
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(size);
        view.engine()->addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        view.engine()->addImageProvider("dockicons", new DockIconProvider(&apps));
        view.rootContext()->setContextProperty("applicationModel", &apps);
        view.rootContext()->setContextProperty("windowModel", &model);
        view.rootContext()->setContextProperty("inputRouter", &router);
        view.rootContext()->setContextProperty("assetProvider", QVariantMap{{"wallpaper/macos-forest-hires.png", ""}});
        view.setSource(QUrl::fromLocalFile(QDir::currentPath() + "/linux-desktop/qml/MacosDesktop/Harness.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_COMPARE(view.size(), size);
        auto tile = [&](bool minimized) -> QQuickItem * {
            QList<QQuickItem *> pending{view.rootObject()};
            while (!pending.isEmpty()) {
                auto *item = pending.takeLast();
                pending.append(item->childItems());
                if (item->isVisible() && item->objectName() == "dockTile" && item->property("artworkId") == id
                    && item->property("minimizedWindow").toBool() == minimized) return item;
            }
            return nullptr;
        };
        auto click = [&](QQuickItem *item, Qt::MouseButton button) {
            const QPoint point = item->mapToScene(item->boundingRect().center()).toPoint();
            QVERIFY(QRect({}, size).contains(point));
            QTest::mouseClick(&view, button, {}, point);
        };
        QTRY_VERIFY(tile(false));
        QVERIFY(!tile(false)->property("running").toBool());
        click(tile(false), Qt::LeftButton);
        QTRY_COMPARE(apps.activeDesktopId(), id);
        QTRY_VERIFY(tile(false) && tile(false)->property("running").toBool());
        const auto browser = apps.activeNativeWindow();
        QVERIFY(apps.dockMinimizeIntoApp());
        QCOMPARE(apps.dockMinimizeEffect(), QStringLiteral("genie"));
        auto *dock = view.rootObject()->findChild<QQuickItem *>("dockGeometry");
        QVERIFY(dock);
        auto dockTarget = [&] {
            const auto record = apps.nativeWindowsForDesktopId(id).value(0);
            QVariant target;
            if (!QMetaObject::invokeMethod(dock, "windowTargetForRecord",
                                          Q_RETURN_ARG(QVariant, target), Q_ARG(QVariant, record)))
                return QRectF();
            return target.toRectF();
        };
        const auto appTarget = dockTarget();
        QVERIFY(appTarget.isValid());
        QVERIFY(apps.minimizeNativeWindow(browser));
        QTRY_VERIFY(apps.nativeWindowsForDesktopId(id).value(0).toMap()["minimized"].toBool());
        QVERIFY(!tile(true));
        QVERIFY(tile(false) && tile(false)->property("running").toBool());
        QCOMPARE(dockTarget(), appTarget);
        click(tile(false), Qt::LeftButton);
        QTRY_COMPARE(apps.activeNativeWindow()["token"], browser["token"]);
        QCOMPARE(model.windows().size(), 1);

        // A user can still request a separate tile for each minimized window.
        QVERIFY(apps.setDockMinimizeIntoApp(false));
        QVERIFY(apps.minimizeNativeWindow(browser));
        QTRY_VERIFY(tile(true));
        QCOMPARE(tile(true)->property("windowToken"), browser["token"]);
        click(tile(true), Qt::LeftButton);
        QTRY_COMPARE(apps.activeNativeWindow()["token"], browser["token"]);
        QTRY_VERIFY(!tile(true));
        QVERIFY(apps.minimizeNativeWindow(browser));
        QTRY_VERIFY(tile(true));
        QVERIFY(apps.setDockMinimizeIntoApp(true));
        QTRY_VERIFY(!tile(true));
        click(tile(false), Qt::LeftButton);
        QTRY_COMPARE(apps.activeNativeWindow()["token"], browser["token"]);
        QCOMPARE(model.windows().size(), 1);
        QTRY_VERIFY(!tile(true));
        QProcess second;
        second.start("foot", {"-a", "firefox", "-T", "Second", "/bin/sleep", "60"});
        QTRY_COMPARE(apps.nativeWindowsForDesktopId(id).size(), 2);
        click(tile(false), Qt::RightButton);
        auto *menu = dock->property("menuItem").value<QObject *>();
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("caption").toString(), "Firefox ESR");
        const auto alpha = menu->property("tintAlpha").toDouble();
        QVERIFY(alpha > 0 && alpha < 1);
        QCOMPARE(menu->property("opacity").toDouble(), 1.0);
        // The three-pixel stripe should stay distinct from its immediate
        // neighbors through translucent glass and vanish in opaque mode.
        auto stripeContrast = [&]() {
            const auto frame = view.grabWindow();
            const auto rect = menu->property("inputRect").toRectF();
            const auto pixel = [&](int inset) {
                const auto scale = frame.devicePixelRatio();
                return qGray(frame.pixel(qFloor((rect.right() - inset + 0.5) * scale),
                                         qFloor((rect.top() + 19.5) * scale)));
            };
            return pixel(14) - (pixel(16) + pixel(12)) / 2;
        };
        QTRY_VERIFY(stripeContrast() > 15);
        view.rootObject()->setProperty("opaqueMenus", true);
        QCOMPARE(menu->property("tintAlpha").toDouble(), 1.0);
        QTRY_COMPARE(stripeContrast(), 0);
        view.rootObject()->setProperty("opaqueMenus", false);
        QTRY_VERIFY(stripeContrast() > 15);
        auto bounds = [](QObject *item) {
            return item->property("inputRect").toRectF();
        };
        const QRectF viewport(QPointF(), size);
        QVERIFY(viewport.contains(bounds(menu)));
        QVERIFY(bounds(menu).bottom() < tile(false)->mapToScene(QPointF()).y());
        auto *subMenu = dock->property("subMenuItem").value<QObject *>();
        QVERIFY(subMenu);
        const auto actions = menu->property("actions").value<QJSValue>();
        QCOMPARE(actions.property(0).property("record").property("title").toString(), "Second");
        QCOMPARE(actions.property(1).property("record").property("token").toString(), browser["token"].toString());
        // The installed launcher adds its New Window action before Options.
        QCOMPARE(actions.property(3).property("actionId").toString(), QStringLiteral("new-window"));
        QTest::keyClick(&view, Qt::Key_Home);
        QTest::keyClick(&view, Qt::Key_Down);
        QTest::keyClick(&view, Qt::Key_Down);
        QTest::keyClick(&view, Qt::Key_Down);
        QTest::keyClick(&view, Qt::Key_Right);
        QTRY_VERIFY(subMenu->property("opened").toBool());
        QCOMPARE(subMenu->property("tintAlpha").toDouble(), alpha);
        QVERIFY(viewport.contains(bounds(subMenu)));
        QVERIFY(!bounds(menu).intersects(bounds(subMenu)));
        QTest::keyClick(&view, Qt::Key_Escape);
        QVERIFY(!subMenu->property("opened").toBool());
        QVERIFY(menu->property("opened").toBool());
        QTest::keyClick(&view, Qt::Key_Up);
        QTest::keyClick(&view, Qt::Key_Up);
        QTest::keyClick(&view, Qt::Key_Return);
        QTRY_VERIFY(!menu->property("opened").toBool());
        QTRY_COMPARE(apps.activeNativeWindow()["token"], browser["token"]);
        // An unpinned app stays in the Dock until it exits. Recent history
        // alone must not keep it there unless the user opts in.
        QVERIFY(!apps.dockShowRecents());
        QVERIFY(apps.dockRecents().contains(id));
        QVERIFY(apps.setDockPins({}));
        QTRY_VERIFY(tile(false) && tile(false)->property("running").toBool());
        QElapsedTimer closeTime;
        closeTime.start();
        QVERIFY(apps.closeAllWindowsForDesktopId(id));
        QTRY_VERIFY(model.windows().isEmpty());
        QTRY_COMPARE(second.state(), QProcess::NotRunning);
        const auto windowsGone = closeTime.elapsed();
        QTRY_VERIFY(!tile(false));
        qInfo() << "Windows closed by" << windowsGone << "ms, Dock tile removed by"
                << closeTime.elapsed() << "ms";
        QVERIFY(apps.setDockShowRecents(true));
        QTRY_VERIFY(tile(false) && !tile(false)->property("running").toBool());
        QVERIFY(apps.setDockShowRecents(false));
        QTRY_VERIFY(!tile(false));
        QVERIFY(apps.setDockPins({"app:" + id}));
        QTRY_VERIFY(tile(false) && !tile(false)->property("running").toBool());

        // Stress the same menu at the screen edge without launching 24 clients.
        QVariantList entries;
        for (int i = 0; i < 24; ++i)
            entries.append(QVariantMap{{"id", "window"}, {"label", QString(80, 'W') + QString::number(i)}});
        const QRectF edge(size.width() - 64, size.height() - 80, 56, 56);
        QVERIFY(QMetaObject::invokeMethod(menu, "openDock", Q_ARG(QVariant, entries),
                                          Q_ARG(QVariant, edge), Q_ARG(QVariant, QStringLiteral("BOTTOM"))));
        QVERIFY(viewport.contains(bounds(menu)));
        QVERIFY(bounds(menu).right() <= size.width() - 8);
        QVERIFY(bounds(menu).width() <= 300);
        QVERIFY(bounds(menu).bottom() < edge.top());
        QTest::keyClick(&view, Qt::Key_End);
        QCOMPARE(menu->property("currentIndex").toInt(), entries.size() - 1);
        QVERIFY(menu->property("scrollOffset").toInt() > 0);
        QTest::keyClick(&view, Qt::Key_Home);
        QCOMPARE(menu->property("scrollOffset").toInt(), 0);
        QTest::keyClick(&view, Qt::Key_Escape);
        QVERIFY(!menu->property("opened").toBool());
    }

    void builtins() {
        WindowModel model;
        model.refresh();
        QTRY_VERIFY(model.supported());
        QRasterWindow terminal, another;
        terminal.setTitle("Terminal 1");
        another.setTitle("Terminal 2");
        terminal.show();
        QTRY_VERIFY(terminal.isActive());
        another.show();
        QTRY_VERIFY(another.isActive());
        QTRY_VERIFY(model.focusBuiltin(terminal.title()));
        QTRY_VERIFY(terminal.isActive());
        QCOMPARE(QProcess::execute("swaymsg", {"-q", "move scratchpad"}), 0);
        QTRY_VERIFY(!terminal.isActive());
        QVERIFY(model.focusBuiltin(terminal.title()));
        QTRY_VERIFY(terminal.isActive());
        QVERIFY(model.windows().isEmpty());
        QVERIFY(!model.focusBuiltin("unknown"));
    }

    void reconnect() {
        // The compositor can reuse the same container number after a restart.
        // Keep an open menu record across two independent IPC connections.
        const auto original = qgetenv("SWAYSOCK");
        auto restore = qScopeGuard([&] { qputenv("SWAYSOCK", original); });
        QLocalServer server;
        QVERIFY(server.listen(QDir::currentPath() + "/mock.sock"));
        qputenv("SWAYSOCK", server.fullServerName().toUtf8());
        auto frame = [](quint32 type, const QByteArray &body) {
            QByteArray result("i3-ipc");
            const quint32 size = body.size();
            result.append(reinterpret_cast<const char *>(&size), 4);
            result.append(reinterpret_cast<const char *>(&type), 4);
            return result + body;
        };
        WindowModel model;
        model.refresh();
        QVariantMap stale;
        for (int i = 0; i < 2; ++i) {
            QTRY_VERIFY(server.hasPendingConnections());
            auto *peer = server.nextPendingConnection();
            QTRY_VERIFY(peer->bytesAvailable() > 14);
            QVERIFY(peer->readAll().contains("window"));
            peer->write(frame(2, R"({"success":true})"));
            QTRY_COMPARE(peer->bytesAvailable(), 14);
            QCOMPARE(peer->readAll(), frame(4, {}));
            const auto tree = frame(4, R"({"type":"root","nodes":[{"type":"con","id":7,"pid":2147483646,"app_id":"firefox","name":"Same"}]})");
            peer->write(tree.left(9));
            peer->flush();
            QTest::qWait(10);
            QVERIFY(model.windows().isEmpty());
            peer->write(tree.mid(9));
            QTRY_COMPARE(model.windows().size(), 1);
            if (!i) {
                stale = model.windows().first().toMap();
                peer->disconnectFromServer();
                QTRY_VERIFY(!model.supported());
                QVERIFY(model.windows().isEmpty());
            } else {
                QVERIFY(!model.closeWindowRecord(stale));
                QVERIFY(!model.activateWindowRecord(stale));
                QSignalSpy failure(&model, &WindowModel::windowActionFailed);
                QVERIFY(model.activateWindowRecord(model.windows().first().toMap()));
                QTRY_VERIFY(peer->bytesAvailable() > 14);
                QCOMPARE(peer->readAll(), frame(0, "[con_id=7] focus"));
                peer->write(frame(0, R"([{"success":false}])"));
                QTRY_COMPARE(failure.count(), 1);
                QCOMPARE(model.activeWindow(), 0);
            }
        }
    }

    void lifecycle() {
        WindowModel model;
        const QString firefox = "firefox.desktop";
        ApplicationModel apps(QVariantList{
            QVariantMap{{"desktopId", firefox}, {"name", "Firefox ESR"}},
            QVariantMap{{"desktopId", "clash-verge.desktop"}, {"name", "Clash Verge"}}
        }, {});
        apps.setWindowModel(&model);
        connect(&model, &WindowModel::snapshotReady, &apps, &ApplicationModel::updateWindowSnapshot);
        QSignalSpy snapshots(&model, &WindowModel::snapshotReady);
        model.refresh();
        QTRY_VERIFY(model.supported());
        QVERIFY(model.windows().isEmpty());
        auto window = [&](const QString &name) -> QVariantMap {
            for (const auto &row : model.windows())
                if (row.toMap()["title"] == name) return row.toMap();
            return {};
        };
        auto start = [](QProcess &process, QString id, QString title) {
            process.start("foot", {"-a", id, "-T", title, "/bin/sleep", "60"});
        };
        QProcess browser, second, other;
        start(browser, "firefox-default", "A");
        QTRY_VERIFY(window("A")["active"].toBool());
        const auto first = window("A");
        QVERIFY(!first["token"].toString().isEmpty());
        QVERIFY(apps.isRunningDesktopId(firefox));
        start(second, "firefox", "B");
        QTRY_VERIFY(window("B")["active"].toBool());
        QCOMPARE(apps.nativeWindowsForDesktopId(firefox).size(), 2);
        QCOMPARE(apps.runningApplications().size(), 1);
        start(other, "io.github.clash-verge-rev.clash-verge-rev", "C");
        QTRY_VERIFY(window("C")["active"].toBool());
        QCOMPARE(apps.activeDesktopId(), "clash-verge.desktop");
        QCOMPARE(apps.runningApplications().size(), 2);
        QVERIFY(apps.openDockApplication(firefox));
        QTRY_VERIFY(window("B")["active"].toBool());

        QVERIFY(model.activateWindowRecord(first));
        QTRY_VERIFY(window("A")["active"].toBool());
        QVERIFY(window("A")["mru"].toULongLong() > window("B")["mru"].toULongLong());
        // Simulate an independent minimize (e.g. the yellow window button).
        // The Dock must receive it without issuing any refresh itself.
        QCOMPARE(QProcess::execute("swaymsg", {"-q", "move scratchpad"}), 0);
        QTRY_VERIFY(window("A")["minimized"].toBool());
        QCOMPARE(model.windows().size(), 3);
        QVERIFY(model.minimizeWindowRecord(window("B")));
        QTRY_VERIFY(window("B")["minimized"].toBool());
        QVERIFY(apps.isRunningDesktopId(firefox));
        QVERIFY(apps.activateNativeWindow(first));
        QTRY_VERIFY(window("A")["active"].toBool());
        QVERIFY(!window("A")["minimized"].toBool());
        QVERIFY(window("B")["minimized"].toBool());
        QCOMPARE(window("A")["token"], first["token"]);
        QVERIFY(apps.hideDockApplication(firefox));
        QTRY_VERIFY(apps.dockApplicationHidden(firefox));
        QVERIFY(apps.restoreDockApplication(firefox));
        QTRY_VERIFY(window("A")["active"].toBool());
        QVERIFY(window("B")["minimized"].toBool());

        // A workspace switch hides a view without minimizing it.
        QCOMPARE(QProcess::execute("swaymsg", {"-q", "workspace 2"}), 0);
        QTRY_VERIFY(!window("A")["active"].toBool());
        QVERIFY(!window("A")["minimized"].toBool());
        QVERIFY(model.activateWindowRecord(first));
        QTRY_VERIFY(window("A")["active"].toBool());
        const auto count = snapshots.count();
        QTest::qWait(650);
        QCOMPARE(snapshots.count(), count);

        QVERIFY(model.closeWindowRecord(first));
        QTRY_VERIFY(window("A").isEmpty());
        QVERIFY(!model.activateWindowRecord(first));
        QVERIFY(!model.closeWindowRecords({window("C"), first}));
        QVERIFY(model.closeWindowRecords({window("B"), window("C")}));
        QTRY_VERIFY(model.windows().isEmpty());
        for (auto *process : {&browser, &second, &other})
            QTRY_COMPARE(process->state(), QProcess::NotRunning);
    }
};

QTEST_MAIN(DockWindows)
#include "dock-windows.moc"
