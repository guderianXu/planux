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
    auto *book = controller.property("logs").value<LogBook *>();
    if (!book) return 117;
    book->append("校验", "level=info msg=Configuration test passed");
    book->append("Mihomo", "level=info msg=Mixed proxy listening at 127.0.0.1:7897");
    book->append("Mihomo", "level=warning msg=Test connection timed out");
    book->setPaused(false);
    const auto shots = qEnvironmentVariable("PLAVERGE_TEST_SHOTS");
    if (!shots.isEmpty() || app.platformName() == "offscreen")
        window->show();
    for (int mode : {1, 2}) {
        window->setProperty("themeMode", mode);
        app.processEvents();
        if (window->property("dark").toBool() != (mode == 2))
            return 22;
        for (int width : {800, 1280, 1060}) {
            window->resize(width, width == 800 ? 620 : width == 1280 ? 744 : 716);
            for (int page : {0, 1, 2, 3, 4, 6, 7, 5}) {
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
    auto *advanced = window->findChild<QObject *>("advancedSettings");
    if (!advanced || !advanced->property("visible").toBool()) return 118;
    auto *settings = window->findChild<QObject *>("settingsView");
    auto *flick = settings ? settings->property("contentItem").value<QQuickItem *>() : nullptr;
    if (!flick || flick->property("contentHeight").toReal() <= flick->height()) return 122;
    flick->setProperty("contentY", qMax(0.0, advanced->property("y").toDouble() - 7.0));
    app.processEvents();
    if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath("advanced.png"))) return 123;
    flick->setProperty("contentY",0);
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
        auto *viewer = window->findChild<QObject *>("profileSourceDialog");
        auto *text = window->findChild<QObject *>("profileSourceText");
        if (!viewer || !text || !QMetaObject::invokeMethod(viewer, "showProfile", Q_ARG(QString, QStringLiteral("second"))) ||
            !viewer->property("visible").toBool() || !text->property("readOnly").toBool() ||
            text->property("placeholderText").toString().isEmpty()) return 118;
        QMetaObject::invokeMethod(viewer, "close");
        auto *details = window->findChild<QObject *>("profileDetails");
        const QString id = w == 800 ? "first" : "second";
        if (!details || !QMetaObject::invokeMethod(details, "showProfile", Q_ARG(QString, id)) ||
            !details->property("visible").toBool() || details->property("key").toString() != id) return 116;
        app.processEvents();
        QMetaObject::invokeMethod(details, "close");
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
    window->setProperty("themeMode",1);
    controller.parseGroups(QJsonDocument::fromJson(R"({
        "GLOBAL":{"type":"Selector","all":["DIRECT","PROXY"],"now":"DIRECT"},
        "PROXY":{"type":"Selector","all":["TCP","UDP"],"now":"TCP"},
        "TCP":{"type":"Trojan","udp":false},"UDP":{"type":"Hysteria2","udp":true}
    })").object());
    window->setProperty("page", 1);
    app.processEvents();
    window->grabWindow();
    auto findControl = [&](auto self, QQuickItem *item, const QString &name) -> QQuickItem * {
        if (item->objectName() == name && item->isVisible()) return item;
        for (auto *child : item->childItems())
            if (auto *result = self(self,child,name)) return result;
        return nullptr;
    };
    // A delegate can be visible before its Canvas has painted the action icon.
    auto groupFrame = [&](const QString &group) -> QImage {
        QElapsedTimer timer;
        timer.start();
        do {
            app.processEvents();
            const auto frame = window->grabWindow();
            const auto *gauge = findControl(findControl, window->contentItem(), "groupProbe:" + group);
            if (gauge && !frame.isNull()) {
                const auto area = gauge->mapRectToScene(gauge->boundingRect());
                const auto dpr = frame.devicePixelRatio();
                const auto rect = QRectF(area.topLeft() * dpr, area.size() * dpr).toAlignedRect().intersected(frame.rect());
                if (rect.isEmpty()) return {};
                const auto background = frame.pixelColor(rect.topLeft()).lightness();
                for (int y = rect.top(); y <= rect.bottom(); ++y)
                    for (int x = rect.left(); x <= rect.right(); ++x)
                        if (qAbs(frame.pixelColor(x, y).lightness() - background) > 100)
                            return frame;
            }
            QThread::msleep(2);
        } while (timer.elapsed() < 1500);
        return {};
    };
    // Keep samples independent of the mutable backend stats map.
    for (int i = 0; i < 65; ++i)
        controller.setProperty("stats", QVariantMap{{"up", i * 1024}, {"down", (i % 7) * 16384}});
    const auto history = window->property("history").value<QJSValue>();
    if (history.property("length").toInt() != 60 || history.property(0).property("up").toInt() != 5120)
        return 132;
    // A zero-rate interval must still have a visible graph, not just grid lines.
    controller.setProperty("stats", QVariantMap{});
    controller.setProperty("stats", QVariantMap{{"up", 0}, {"down", 0}});
    auto *idle = findControl(findControl, window->contentItem(), "trafficIdle");
    auto *graph = findControl(findControl, window->contentItem(), "sidebarTraffic");
    if (!idle || !graph) return 136;
    QElapsedTimer idleTimer;
    idleTimer.start();
    for (;;) {
        app.processEvents();
        const auto frame = window->grabWindow();
        bool orange = false, blue = false;
        for (int x = 1; x < graph->width(); ++x) {
            const auto pos = graph->mapToScene(QPointF(x, graph->height()-2)) * frame.devicePixelRatio();
            const auto pixel = frame.pixelColor(pos.toPoint());
            orange |= pixel.red() - pixel.blue() > 40;
            blue |= pixel.blue() - pixel.red() > 80;
        }
        if (orange && blue) {
            if (!shots.isEmpty()) frame.save(QDir(shots).filePath("idle.png"));
            break;
        }
        if (idleTimer.elapsed() > 1500) return 137;
        QThread::msleep(2);
    }
    controller.setProperty("stats", QVariantMap{{"up", 0}, {"down", 512}});
    if (idle->isVisible()) return 138;
    // A single new sample must advance the texture over multiple frames.
    auto *trace = findControl(findControl, window->contentItem(), "trafficTrace");
    if (!trace) return 139;
    if (graph->property("canScroll").toBool()) {
        const auto end = trace->x();
        controller.setProperty("stats", QVariantMap{{"up", 64}, {"down", 1024}, {"sampleInterval", 1000}});
        auto last = trace->x();
        if (last <= end) return 140;
        int positions = 0;
        idleTimer.restart();
        while (positions < 3 && idleTimer.elapsed() < 1500) {
            app.processEvents();
            if (trace->x() < last && trace->x() > end) ++positions;
            last = trace->x();
            QThread::msleep(2);
        }
        if (positions < 3) return 141;
        controller.setProperty("stats", QVariantMap{{"up", 128}, {"down", 2048}, {"sampleInterval", 1000}});
        if (!qFuzzyCompare(trace->x(), last + graph->width()/30)) return 142;
        controller.setProperty("sessionReducedMotion", true);
        if (!qFuzzyCompare(trace->x(), end)) return 143;
        controller.setProperty("sessionReducedMotion", false);
    }
    // A large upload must not flatten the much smaller download onto the baseline.
    for (int i = 0; i < 31; ++i)
        controller.setProperty("stats", QVariantMap{{"up", (253 + i % 4) * 1024}, {"down", 7004}});
    auto *spark = findControl(findControl, window->contentItem(), "sidebarTraffic");
    if (!spark) return 133;
    QElapsedTimer paint;
    paint.start();
    bool bothVisible = false;
    while (!bothVisible && paint.elapsed() < 1500) {
        app.processEvents();
        const auto frame = window->grabWindow();
        bool orange = false;
        for (int y = 0; y < spark->height() * 0.8; ++y) {
            const auto pt = spark->mapToScene(QPointF(spark->width()/2, y)) * frame.devicePixelRatio();
            if (!frame.rect().contains(pt.toPoint())) return 134;
            const auto pixel = frame.pixelColor(pt.toPoint());
            if (pixel.red() - pixel.blue() > 40) orange = true;
            if (orange && pixel.blue() - pixel.red() > 80) bothVisible = true;
        }
        if (!bothVisible) QThread::msleep(2);
    }
    if (!bothVisible) return 135;
    const auto cards = groupFrame("PROXY");
    if (cards.isNull()) return 104;
    auto *button = findControl(findControl, window->contentItem(), "probe:TCP");
    if (!button || !button->isEnabled()) return 129;
    const auto pt = button->mapToScene(QPointF(button->width()/2, button->height()/2));
    if (!shots.isEmpty() && !cards.save(QDir(shots).filePath("proxy-cards.png"))) return 130;
    for (auto type : {QEvent::MouseMove, QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,pt,window->mapToGlobal(pt.toPoint()),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
        QCoreApplication::sendEvent(window,&event);
        app.processEvents();
        if (type == QEvent::MouseMove && !shots.isEmpty())
            window->grabWindow().save(QDir(shots).filePath("proxy-hover.png"));
    }
    if (controller.property("notice").toString() != "请先启动核心") return 131;
    QMetaObject::invokeMethod(window->findChild<QObject *>("noticeToast"),"close");
    window->setProperty("themeMode",2);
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
    window->setProperty("page", 7);
    app.processEvents();
    auto *diagnostics = window->findChild<QObject *>("diagnosticList");
    auto *filter = window->findChild<QObject *>("diagnosticFilter");
    if (!diagnostics || !filter || diagnostics->property("count").toInt() != 3)
        return 95;
    if (!shots.isEmpty() && !window->grabWindow().save(QDir(shots).filePath("latency.png")))
        return 96;
    filter->setProperty("text", "东京");
    if (diagnostics->property("count").toInt() != 1)
        return 97;
    window->setProperty("page", 6);
    app.processEvents();
    auto *logList = window->findChild<QObject *>("logList");
    if (!logList || logList->property("count").toInt() < 4)
        return 98;
    window->setProperty("page", 1);
    auto *proxy = window->findChild<QObject *>("proxyPage");
    if (!proxy || proxy->property("rowCount").toInt() < 2)
        return 13;
    controller.setProperty("mode","global");
    proxy->setProperty("opened", QStringList{"GLOBAL"});
    for (int w : {800, 1060}) {
        window->resize(w, w == 800 ? 620 : 716);
        app.processEvents();
        if (proxy->property("rowCount").toInt() <= 3 || proxy->property("columns").toInt() != (w == 800 ? 2 : 3))
            return 14;
        const auto frame = groupFrame("GLOBAL");
        if (frame.isNull()) return 103;
        if (!shots.isEmpty() && !frame.save(QDir(shots).filePath(QString("groups-%1.png").arg(w))))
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
    auto *search = window->findChild<QObject *>("nodeSearch");
    if (!search || search->property("visible").toBool() ||
        !QMetaObject::invokeMethod(proxy, "filterNodes", Q_ARG(QVariant, QVariant(true))) ||
        !search->property("visible").toBool())
        return 101;
    proxy->setProperty("query", "新加坡");
    if (proxy->property("rowCount").toInt() != 2)
        return 16;
    proxy->setProperty("query", "unknown");
    if (proxy->property("rowCount").toInt() != 0)
        return 17;
    if (!QMetaObject::invokeMethod(proxy, "filterNodes", Q_ARG(QVariant, QVariant(false))) ||
        search->property("visible").toBool() || !proxy->property("query").toString().isEmpty() ||
        proxy->property("rowCount").toInt() <= 3)
        return 102;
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
#ifdef Q_OS_LINUX
    const auto tunConfig = YAML::Load(profile(sample, true, "local").toStdString());
    if (!tunConfig["dns"]["enable"].as<bool>() || tunConfig["dns"]["listen"] ||
        tunConfig["dns"]["nameserver"][0].as<std::string>() != "system" ||
        tunConfig["tun"]["dns-hijack"].size() != 2 || safe["dns"]) return 128;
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
