#include "../Controller.h"
#include "../core/Profile.h"
#include "../desktop/QuickControls.h"

void Controller::fixtureProfiles() {
    active = "first";
    entries = QJsonArray{QJsonObject{{"id", active},
                                     {"name", "日常线路"},
                                     {"url", "https://example.invalid"},
                                     {"total", 107374182400LL},
                                     {"used", 36077725286LL},
                                     {"expiry", "2027-08-01"},
                                     {"updated", "2026-12-25 09:45"}},
                         QJsonObject{{"id", "second"}, {"name", "备用线路"}, {"url", "https://second.invalid"}}};
    emit profilesChanged();
    emit changed();
}

int Controller::checkCore() {
    QTemporaryDir scratch;
    QTcpServer origin, reserved;
    if (!scratch.isValid() || !origin.listen(QHostAddress::LocalHost) || !reserved.listen(QHostAddress::LocalHost))
        return 10;
    dir = QDir(scratch.path());
    options["unified-delay"] = true;
    options["log-level"] = "info";
    options["tcp-concurrent"] = true;
    options["find-process-mode"] = "off";
    options["mtu"] = "1400";
    logs.initialize(dir.filePath("logs"), true);
    options["resolver"] = "127.0.0.1";
    mixedPort = reserved.serverPort();
    pending = R"(proxies: [{name: local, type: http, server: 127.0.0.1, port: 1},
          {name: UDP, type: http, server: 127.0.0.1, port: 2}]
proxy-groups: [{name: Example, type: select, proxies: [DIRECT, local, UDP]}]
rules: ["MATCH,Example"])";
    incoming = "https://first.invalid/private";
#ifdef Q_OS_WIN
    // Parse only. Never install an adapter or change host routes during core tests.
    for (bool overrideDns : {false, true}) {
        auto policy = options;
        if (!overrideDns)
            policy["resolver"] = "";
        if (!save("tun-test.yaml", profile(pending, true, "test", mixedPort, 19091, "rule", policy)))
            return 90;
        QProcess check;
        check.start(binary, {"-t", "-d", dir.path(), "-f", dir.filePath("tun-test.yaml")});
        if (!check.waitForFinished(10000) || check.exitStatus() != QProcess::NormalExit || check.exitCode())
            return 91;
    }
    if (qEnvironmentVariableIsSet("PLAVERGE_EXPECT_META") && !tunConflict())
        return 94;
    if (tunConflict()) {
        tunAvailable = true;
        toggleTun(true);
        tunAvailable = false;
        if (tun || !status.contains("其他程序"))
            return 92;
    }
#endif
    launch();
    if (busy || !status.contains(QString::number(mixedPort)))
        return 11;
    reserved.close();
    launch();
    auto wait = [](auto done) {
        QElapsedTimer timer;
        timer.start();
        while (!done() && timer.elapsed() < 8000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(2);
        }
        return done();
    };
    if (!wait([&] { return !version.isEmpty() && nodeInfo.contains("Example"); })) {
        qWarning() << status;
        return 12;
    }
    logs.filter("Mihomo", {}, {}, true);
    if (!wait([&] { return logs.rowCount() > 0; }) || !dir.exists("logs/mihomo.log"))
        return 101;
    const auto livePid = core.processId();
    setLogLevel("debug");
    if (!wait([&]{ return !logPending; }) || options.value("log-level") != "debug" || livePid != core.processId())
        return 102;
    QNetworkRequest configRequest(QUrl(endpoint + "configs"));
    configRequest.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
    auto *configReply = net.get(configRequest);
    if (!wait([&]{ return configReply->isFinished(); }) ||
        QJsonDocument::fromJson(configReply->readAll()).object()["log-level"] != "debug")
        return 103;
    configReply->deleteLater();
    const auto display = runtimeYaml();
    if (!display.contains("mixed-port") || display.contains(secret) || diagnostics().contains("first.invalid"))
        return 104;
    setLite(true);
    if (meter.interval() != 5000) return 105;
    setLite(false);
    if (meter.interval() != 1000) return 106;
    probe({"local", "local", "DIRECT"});
    if (probeTotal != 1 || latency.value("local").toInt() != -3) return 125;
    probe({"UDP"});
    probe({"local", "UDP"});
    if (probeTotal != 2 || probeReplies.size() != 2) return 130;
    cancelNodeProbe("UDP");
    if (probeTotal != 1 || !probeReplies.contains("local") || latency.contains("UDP")) return 131;
    probe({"UDP"});
    if (!wait([&] { return !probeTotal; }) || nodeInfo.value("UDP").toMap()["delay"].toInt() == -1 || nodeInfo.value("local").toMap()["delay"].toInt() == -1 ||
        !latency.isEmpty()) return 126;
    probe({"local"});
    cancelProbe();
    if (probeTotal || !latency.isEmpty() || !probeReplies.isEmpty()) return 127;
    loadRules();
    if (!wait([&] { return !rules.isEmpty() && stats.contains("count"); }))
        return 13;
    if (!schedule.isActive() || schedule.remainingTime() < 80000000)
        return 71;
    QWindow window;
    QuickControls tray(*this, window);
    auto action = [](QMenu *m, const QString &text) -> QAction * {
        if (m)
            for (auto *a : m->actions())
                if (a->text() == text)
                    return a;
        return nullptr;
    };
    auto submenu = [&](QMenu *m, const QString &text) -> QMenu * {
        auto *a = action(m, text);
        return a ? a->menu() : nullptr;
    };
    auto *modes = submenu(&tray.contextMenu(), "代理模式");
    auto *direct = action(modes, "直连");
    if (!direct || !direct->isEnabled())
        return 72;
    direct->trigger();
    if (!wait([&] { return mode == "direct" && direct->isChecked(); }))
        return 73;
    auto *nodes = submenu(&tray.contextMenu(), "切换节点");
    auto *localNode = action(submenu(nodes, "Example"), "local");
    if (!localNode)
        return 74;
    localNode->trigger();
    if (!wait([&] {
            auto *a = action(submenu(nodes, "Example"), "local");
            return a && a->isChecked();
        }))
        return 75;
    auto *directNode = action(submenu(nodes, "Example"), "DIRECT");
    if (!directNode)
        return 82;
    directNode->trigger();
    if (!wait([&] {
            auto *a = action(submenu(nodes, "Example"), "DIRECT");
            return a && a->isChecked();
        }))
        return 83;
    setWindowVisible(false);
    measure();
    if (meter.isActive() || sample || !sessions.isEmpty() || !stats.isEmpty())
        return 76;
    const auto beforeCrash = core.processId();
    core.kill();
    if (!wait([&] { return recovering(); }) || !wait([&] { return ready(); }) || core.processId() == beforeCrash ||
        mode != "direct" || meter.isActive())
        return 77;
    setWindowVisible(true);
    if (!meter.isActive() || !wait([&] { return stats.contains("count"); }))
        return 78;
    for (int delay : {2000,4000}) {
        core.kill();
        if (!wait([&]{ return recovering(); }) || recovery.timer.interval()!=delay ||
            !wait([&]{ return ready(); })) return 84;
    }
    core.kill();
    if (!wait([&]{ return !running(); }) || recovering() || !status.contains("停止自动重试")) return 85;
    if (!loadProfiles()) return 132;
    restoreProfile();
    if (!wait([&]{ return ready(); })) return 86;
    core.kill();
    if (!wait([&] { return recovering(); }))
        return 79;
    toggle();
    restoreProfile();
    if (recovering() || running() || busy)
        return 80;
    toggle();
    if (!wait([&] { return ready(); }))
        return 81;
    // Establish the counter baseline before sending traffic through the loopback proxy.
    if (!wait([&] { return stats.contains("count"); }))
        return 101;
#ifdef Q_OS_LINUX
    if (stats.value("memory").toLongLong() <= 0)
        return 102;
#endif
    QTcpSocket client;
    client.setProxy(QNetworkProxy::NoProxy);
    client.connectToHost(QHostAddress::LocalHost, mixedPort);
    auto host = "127.0.0.1:" + QByteArray::number(origin.serverPort());
    client.write("GET http://" + host + "/check HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n");
    if (!wait([&] { return origin.hasPendingConnections(); }))
        return 14;
    auto peer = origin.nextPendingConnection();
    if (!wait([&] { return peer->canReadLine(); }) || !peer->readLine().startsWith("GET /check "))
        return 15;
    peer->write("HTTP/1.1 200 OK\r\nContent-Length: 7\r\nConnection: close\r\n\r\ncore-ok");
    peer->disconnectFromHost();
    if (!wait([&] { return client.peek(4096).contains("core-ok"); }))
        return 16;
    if (!wait([&] { return stats.value("down").toDouble() > 0; }))
        return 103;
    toggle();
    if (!wait([&] { return !running(); }) || !reserved.listen(QHostAddress::LocalHost, mixedPort))
        return 17;
    if (!configured() || entries.size() != 1 || recovering())
        return 31;
    auto first = active;
    target.clear();
    incoming = "https://second.invalid/private";
    usage = "upload=5; download=7; total=20; expire=1900000000";
    if (!commitValidated() || !loadProfiles() || entries.size() != 2 || active == first)
        return 32;
    auto second = active;
    auto card = cards().last().toMap();
    if (card.contains("url") || card["used"].toInt() != 12 || card["expiry"].toString().isEmpty())
        return 33;
    editProfile(first, "备用", false);
    reserved.close();
    useProfile(first, false);
    if (!wait([&] { return running() && !busy; }) || active != first || profileName() != "备用")
        return 34;
    if (!wait([&] { return nodeInfo.contains("Example"); }))
        return 40;
    const auto pid = core.processId();
    auto path = dir.filePath("本地测试.yml");
    if (!save(path, QByteArray(pending).replace("Example", "LocalGroup")))
        return 41;
    importLocal(QUrl::fromLocalFile(path));
    if (!wait([&] { return !busy && nodeInfo.contains("LocalGroup"); }) || core.processId() != pid ||
        !subscription().isEmpty() || active == first || !loadProfiles()) {
        qWarning() << status;
        return 42;
    }
    const auto local = active;
    if (!save(path, "proxies: [{name: bad, type: nonexistent}]"))
        return 43;
    const auto original = read("profiles.json");
    importLocal(QUrl::fromLocalFile(path));
    if (!wait([&] { return !busy; }) || read("profiles.json") != original || active != local ||
        core.processId() != pid)
        return 44;
    useProfile(first, false);
    if (!wait([&] { return !busy && nodeInfo.contains("Example"); }) || active != first || core.processId() != pid)
        return 45;
    editProfile(local, {}, true);
    toggle();
    if (!wait([&] { return !running(); }))
        return 35;
    const auto before = read("profiles.json");
    incoming = "https://invalid.invalid";
    target.clear();
    pending = R"(proxies: [{name: bad, type: nonexistent}])";
    launch();
    if (!wait([&] { return !busy; }) || running() || active != first || read("profiles.json") != before)
        return 39;
    logs.filter("校验", {}, "nonexistent", true);
    if (!wait([&]{ return logs.rowCount() > 0; })) return 107;
    editProfile(first, {}, true);
    editProfile(second, {}, true);
    if (!loadProfiles() || active != first || entries.size() != 1)
        return 36;
    return 0;
}

int Controller::checkMigration() {
    CoreRecovery budget;
    if (budget.nextDelay(0) != 1000 || budget.nextDelay(100) != 2000 || budget.nextDelay(1000) != 4000 ||
        budget.nextDelay(500) != 0 || budget.nextDelay(60000) != 1000)
        return 57;
    QTemporaryDir scratch;
    if (!scratch.isValid())
        return 50;
    dir = QDir(scratch.path());
    if (!dir.mkpath("old/profiles"))
        return 51;
    QDir old(dir.filePath("old"));
    const QByteArray sample = "proxies: [{name: local, type: direct}]";
    const QByteArray source = R"(current: a
items:
  - {uid: b, type: local, name: local, file: b.yaml}
  - {uid: a, type: remote, name: Test, url: https://example.invalid/token, updated: 1000, option: {update_interval: 60}}
  - {uid: c, type: local, file: ../escape.yaml}
  - {uid: d, type: remote, url: http://example.invalid/insecure}
  - {uid: e, type: script, file: b.yaml}
)";
    if (!save("old/profiles/b.yaml", sample) || !save("old/escape.yaml", sample) ||
        !save("old/profiles.yaml", source))
        return 52;
    migrateProfiles(old);
    if (!loadProfiles() || entries.size() != 2 || profileName() != "Test" || interval() != 60 || due(4599) ||
        !due(4600) || read("old/profiles.yaml") != source.trimmed())
        return 53;
    const auto local = entries.at(0).toObject();
    const auto raw = profileSource(local["id"].toString()).value("text").toString();
    if (raw.isEmpty() || raw.toUtf8() != read(snapshot(local)) ||
        !profileSource("missing").contains("error")) return 117;
    const auto localDetails = profileDetails(entries.at(0).toObject()["id"].toString());
    if (localDetails.value("proxies").toInt() != 1 || !profileDetails("missing").isEmpty() ||
        profileDetails(active).value("host").toString() != "example.invalid" ||
        QJsonDocument::fromVariant(profileDetails(active)).toJson().contains("token")) return 115;
    const auto original = read("profiles.json");
    migrateProfiles(old);
    if (read("profiles.json") != original || running() || busy)
        return 54;
    const auto file = QUrl::fromLocalFile(dir.filePath("备份 test.json"));
    if (!backup(file, {{"flags", 17}}) || !exportDiagnostics(QUrl::fromLocalFile(dir.filePath("report.txt"))) ||
        read("report.txt").contains("example.invalid")) return 108;
    auto invalid = QJsonDocument::fromJson(read("备份 test.json")).object();
    auto badItems = invalid["items"].toArray();
    badItems.append(QJsonObject{{"url","http://invalid.invalid"},{"name","bad"}});
    invalid["items"] = badItems;
    if (!save("bad.json", QJsonDocument(invalid).toJson()) ||
        !restore(QUrl::fromLocalFile(dir.filePath("bad.json"))).isEmpty() || read("profiles.json") != original)
        return 109;
    QTemporaryDir clean;
    if (!clean.isValid()) return 110;
    const auto prior = dir;
    dir = QDir(clean.path());
    if (!loadProfiles() || restore(file).value("flags").toInt() != 17 || !loadProfiles() || entries.size() != 2 ||
        subscription() != "https://example.invalid/token" || profileName() != "Test" ||
        read(snapshot(entries.first().toObject())) != sample) return 111;
    if (restore(file).isEmpty() || entries.size() != 2) return 119;
    dir = prior;
    if (!loadProfiles() || restore(file).isEmpty() || entries.size() != 2) return 112;
    LogBook capture;
    capture.initialize(dir.filePath("logs"),true);
    capture.append("Mihomo", "level=warning msg=test https://example.invalid/token password=hidden123");
    capture.setPaused(true);
    capture.append("校验", "level=error msg=bad");
    if (capture.rowCount() != 1 || capture.buffered() != 1) return 113;
    capture.setPaused(false);
    capture.filter("Mihomo","warning","TEST",true);
    if (capture.rowCount() != 1 || !capture.exportFile(QUrl::fromLocalFile(dir.filePath("capture.log"))) ||
        read("capture.log").contains("hidden123") || read("logs/mihomo.log").contains("example.invalid") ||
        !read("capture.log").contains("[URL]")) return 114;
    capture.filter({}, {}, {}, true);
    for (int i=0; i<5100; ++i) capture.append("Mihomo",QString::number(i));
    capture.setPaused(true);
    if (capture.rowCount()!=5000 || capture.index(0,0).data(Qt::UserRole+4).toString()!="5099") return 115;
    capture.clear();
    if (capture.rowCount()) return 116;
    if (!save("logs/mihomo.log", QByteArray(4*1024*1024, 'a'))) return 120;
    capture.append("Mihomo", "rotation");
    capture.setPaused(false);
    if (!dir.exists("logs/mihomo.log.1") || !read("logs/mihomo.log").contains("rotation")) return 121;
    setIntervalMinutes(0);
    if (!loadProfiles() || due(999999))
        return 55;
    setIntervalMinutes(15);
    retryAfter = 2000;
    if (due(1999) || !due(2000))
        return 56;
    return 0;
}
