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
    options["log-level"] = "warning";
    options["resolver"] = "127.0.0.1";
    mixedPort = reserved.serverPort();
    pending = R"(proxies: [{name: local, type: http, server: 127.0.0.1, port: 1}]
proxy-groups: [{name: Example, type: select, proxies: [DIRECT, local]}]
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
    toggle();
    if (!wait([&]{ return ready(); })) return 86;
    core.kill();
    if (!wait([&] { return recovering(); }))
        return 79;
    toggle();
    if (recovering() || running())
        return 80;
    toggle();
    if (!wait([&] { return ready(); }))
        return 81;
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
    const auto original = read("profiles.json");
    migrateProfiles(old);
    if (read("profiles.json") != original || running() || busy)
        return 54;
    setIntervalMinutes(0);
    if (!loadProfiles() || due(999999))
        return 55;
    setIntervalMinutes(15);
    retryAfter = 2000;
    if (due(1999) || !due(2000))
        return 56;
    return 0;
}
