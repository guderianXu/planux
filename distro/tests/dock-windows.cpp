#include "window_model.h"
#include "application_model.h"
#include "desktop_input_router.h"
#include "dock_icon_provider.h"

#include <QProcess>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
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
        view.setSource(QUrl::fromLocalFile(QDir::currentPath() + "/linux-desktop/qml/PlaosDesktop/Harness.qml"));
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

    void plafoxWaylandIdentity() {
        ApplicationModel apps;
        const QString id = "plafox.desktop";
        QCOMPARE(apps.nameForDesktopId(id), QStringLiteral("Plafox"));
        // Preserve the raw Wayland application ID from Plaos.
        const QString profile = "plafox-default";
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
        const QVariantMap second{{"appId", "plafox"}, {"desktopId", "plafox"},
                                 {"wmClass", "plafox"}, {"token", "second"}};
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
        const QString id = "plafox.desktop";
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
            QCOMPARE(apps.stateForTitle("Plafox"), QStringLiteral("running-background"));
            client.closeWriteChannel();
            QVERIFY(client.waitForFinished());
        }
        // Even a fresh process sample must not hold a dead app until the 1 s poll.
        QTRY_VERIFY_WITH_TIMEOUT(apps.runningApplications().isEmpty(), 300);
    }

    void minimizedApplications() {
        ApplicationModel apps;
        const QString id = "plafox.desktop";
        QVariantMap row{{"appId", "plafox-default"}, {"desktopId", id},
            {"windowId", 1}, {"role","toplevel"}, {"title","Browser"}, {"token","browser"},
            {"managedToplevel", true}, {"mapped", true}, {"minimized", true}};
        QVERIFY(apps.setDockPins({"app:" + id}));
        QCOMPARE(apps.dockMinimizeEffect(), QStringLiteral("genie"));
        apps.updateWindowSnapshot({row}, {}, {}, true, {});
        QTRY_COMPARE(apps.nativeWindowsForDesktopId(id).size(), 1);
        QVERIFY(apps.nativeWindowsForDesktopId(id).first().toMap()["minimized"].toBool());
        QVERIFY(apps.setDockMinimizeIntoApp(false));
        QVERIFY(!apps.dockMinimizeIntoApp());
        row["minimized"] = false;
        apps.updateWindowSnapshot({row}, {}, {}, true, {});
        QVERIFY(!apps.nativeWindowsForDesktopId(id).first().toMap()["minimized"].toBool());
        QVERIFY(apps.setDockMinimizeIntoApp(true));
    }
};

QTEST_MAIN(DockWindows)
#include "dock-windows.moc"
