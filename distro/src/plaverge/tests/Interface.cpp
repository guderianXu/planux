#include <QQuickItem>
#include <QGuiApplication>
#include <QIcon>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QtNetwork>
#include <yaml-cpp/yaml.h>
#include "../Controller.h"
#include "../core/Profile.h"
#include "Interface.h"

int checkInterface(QGuiApplication &app, QQmlApplicationEngine &engine, Controller &controller) {

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!window)
        return 5;
    if (window->title() != "PlaVerge" || app.applicationDisplayName() != "PlaVerge" ||
        app.desktopFileName() != "plaverge")
        return 87;
    window->setProperty("compactSidebar", false);
    const auto shots = qEnvironmentVariable("PLAVERGE_TEST_SHOTS");
    if (!shots.isEmpty() || app.platformName() == "offscreen")
        window->show();
    for (int mode : {1, 2}) {
        window->setProperty("themeMode", mode);
        app.processEvents();
        if (window->property("dark").toBool() != (mode == 2))
            return 22;
        for (int width : {800, 1060}) {
            window->resize(width, width == 800 ? 620 : 716);
            for (int page = 0; page < 6; ++page) {
                window->setProperty("page", page);
                app.processEvents();
                if (page == 5) {
                    window->grabWindow();
                    auto *layout = window->findChild<QObject *>("settingsGrid");
                    if (!layout || layout->property("columns").toInt() != (width == 800 ? 1 : 2))
                        return 88;
                }
                if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath(
                                            QString("pv-%1-%2-%3.png").arg(mode).arg(width).arg(page))))
                    return 6;
            }
        }
    }
    auto *editor = window->findChild<QObject *>("portEditor");
    if (!editor || !QMetaObject::invokeMethod(editor, "open"))
        return 23;
    app.processEvents();
    if (!editor->property("visible").toBool())
        return 24;
    if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath("port.png")))
        return 25;
    QMetaObject::invokeMethod(editor, "close");
    auto *compact = window->findChild<QObject *>("compactSwitch");
    auto *sidebar = window->findChild<QQuickItem *>("sidebar");
    if (!compact || !sidebar)
        return 18;
    for (int i = 0; i < 2; ++i) {
        if (compact->metaObject()->indexOfMethod("click()") < 0) {
            QMetaObject::invokeMethod(compact, "toggle");
            QMetaObject::invokeMethod(compact, "clicked");
        } else if (!QMetaObject::invokeMethod(compact, "click"))
            return 19;
        app.processEvents();
        window->grabWindow(); // Force a layout pass even without screenshot export.
        if ((sidebar->width() < 100) != compact->property("checked").toBool())
            return 20;
        if (!shots.isEmpty() && compact->property("checked").toBool() &&
            !window->grabWindow().save(QDir(shots).filePath("compact.png")))
            return 21;
    }
    controller.fixtureProfiles();
    window->setProperty("page", 2);
    for (int w : {800, 1060}) {
        window->setProperty("themeMode", w == 800 ? 1 : 2);
        window->resize(w, 620);
        app.processEvents();
        auto *grid = window->findChild<QObject *>("profilesGrid");
        if (!grid || grid->property("count").toInt() != 2)
            return 37;
        if (!shots.isEmpty() &&
            !window->grabWindow().save(QDir(shots).filePath(QString("profiles-%1.png").arg(w))))
            return 38;
    }
    // Exercise delegates and filtering without connecting to a running core.
    const auto fixture = QJsonDocument::fromJson(R"([
        {"metadata":{"host":"first.invalid"},"download":5,"upload":8},
        {"metadata":{"host":"second.invalid","process":"example"},"download":12,"upload":2}
    ])")
                             .array();
    controller.setProperty("sessions", QVariant::fromValue(fixture));
    window->setProperty("page", 3);
    app.processEvents();
    auto *sessions = window->findChild<QObject *>("sessionList");
    if (!sessions || sessions->property("resultCount").toInt() != 2)
        return 7;
    sessions->setProperty("sortIndex", 1);
    if (sessions->property("firstLabel").toString() != "second.invalid")
        return 8;
    sessions->setProperty("sortIndex", 2);
    if (sessions->property("firstLabel").toString() != "first.invalid")
        return 9;
    sessions->setProperty("filterText", "EXAMPLE");
    if (sessions->property("resultCount").toInt() != 1)
        return 10;
    const QJsonArray rules{QJsonObject{{"type", "Domain"}, {"payload", "example.invalid"}, {"proxy", "DIRECT"}},
                           QJsonObject{{"type", "Match"}, {"proxy", "REJECT"}}};
    controller.setProperty("rules", QVariant::fromValue(rules));
    window->setProperty("page", 4);
    app.processEvents();
    auto *ruleList = window->findChild<QObject *>("ruleList");
    if (!ruleList || ruleList->property("resultCount").toInt() != 2)
        return 11;
    ruleList->setProperty("filterText", "direct");
    if (ruleList->property("resultCount").toInt() != 1 ||
        ruleList->property("firstLabel").toString() != "example.invalid")
        return 12;
    controller.parseGroups(QJsonDocument::fromJson(R"({
        "GLOBAL":{"type":"Selector","all":["自动选择","香港 01","东京 02","新加坡 03","DIRECT"],"now":"香港 01"},
        "自动选择":{"type":"URLTest","all":["香港 01","东京 02"],"now":"东京 02"},
        "视频服务":{"type":"Selector","all":["自动选择","东京 02"],"now":"自动选择"},
        "香港 01":{"type":"Trojan","history":[{"delay":75},{"delay":34}]},
        "东京 02":{"type":"Shadowsocks","history":[{"delay":129}]},
        "新加坡 03":{"type":"VLESS","history":[{"delay":0}]},"DIRECT":{"type":"Direct"}
    })")
                               .object());
    window->setProperty("page", 1);
    auto *proxy = window->findChild<QObject *>("proxyPage");
    if (!proxy || proxy->property("rowCount").toInt() != 3)
        return 13;
    proxy->setProperty("opened", QStringList{"GLOBAL"});
    for (int w : {800, 1060}) {
        window->resize(w, w == 800 ? 620 : 716);
        app.processEvents();
        if (proxy->property("rowCount").toInt() <= 3)
            return 14;
        if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath(QString("groups-%1.png").arg(w))))
            return 15;
    }
    window->setProperty("themeMode", 0);
    if (!QMetaObject::invokeMethod(proxy, "showDetails", Q_ARG(QString, QStringLiteral("香港 01"))))
        return 23;
    app.processEvents();
    auto *details = window->findChild<QObject *>("nodeDetails");
    if (!details || !details->property("visible").toBool() ||
        proxy->property("detail").toMap()["recent"].toList().size() != 2)
        return 21;
    if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath("node.png")))
        return 22;
    QMetaObject::invokeMethod(details, "close");
    proxy->setProperty("query", "新加坡");
    if (proxy->property("rowCount").toInt() != 2)
        return 16;
    proxy->setProperty("query", "unknown");
    if (proxy->property("rowCount").toInt() != 0)
        return 17;
    const QByteArray sample =
        "proxies: [{name: sample, type: direct}]\nallow-lan: true\nexternal-ui: /tmp\ntun: {enable: true}\n";
    auto safe = YAML::Load(profile(sample, false, "local").toStdString());
    if (safe["allow-lan"].as<bool>() || safe["external-ui"] || safe["tun"]["enable"].as<bool>() ||
        safe["secret"].as<std::string>() != "local" || !profile("invalid: [", true, "local").isEmpty())
        return 4;
#ifdef Q_OS_WIN
    auto tunConfig = YAML::Load(profile(sample, true, "local").toStdString())["tun"];
    if (!tunConfig["enable"].as<bool>() || tunConfig["device"].as<std::string>() != "PlaVerge" ||
        !tunConfig["auto-route"].as<bool>() || !tunConfig["auto-detect-interface"].as<bool>() ||
        tunConfig["stack"].as<std::string>() != "gvisor" ||
        tunConfig["dns-mode"].as<std::string>() != "disabled" ||
        !window->findChild<QObject *>("tunElevation"))
        return 93;
#endif
    controller.setOption("log-level", "debug");
    controller.setOption("log-level", "unsupported");
    controller.setOption("ipv6", true);
    controller.setOption("unified-delay", true);
    controller.setOption("resolver", "192.0.2.10");
    controller.setOption("resolver", "invalid");
    controller.setOption("allow-lan", true);
    auto config = YAML::Load(profile(sample, false, "local", 7897, 19091, "rule",
                                    controller.property("options").toMap()).toStdString());
    if (config["allow-lan"].as<bool>() || !config["ipv6"].as<bool>() || !config["unified-delay"].as<bool>() ||
        config["log-level"].as<std::string>() != "debug" ||
        config["dns"]["nameserver"][0].as<std::string>() != "192.0.2.10")
        return 89;
    controller.update("http://example.invalid");
    return controller.property("status").toString().contains("HTTPS") ? 0 : 3;
}
