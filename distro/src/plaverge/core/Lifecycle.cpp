#include "../Controller.h"
#include "../core/Profile.h"

void Controller::launch() {
    hot = running();
#ifdef Q_OS_WIN
    if (requestedTun.value_or(tun) && (!hot || !tun) && tunConflict())
        return finish("检测到其他虚拟网卡，请先关闭原有 TUN 模式");
#endif
    if (hot) {
        auto data = profile(pending, requestedTun.value_or(tun), secret, mixedPort, QUrl(endpoint).port(), mode, options);
        if (data.isEmpty() || !save("reload.yaml", data))
            return finish("无法准备配置，请检查内联节点和磁盘空间");
        busy = true;
        status = "正在校验新配置…";
        emit changed();
        validator.start(binary, {"-t", "-d", dir.path(), "-f", dir.filePath("reload.yaml")});
        return;
    }
#ifdef Q_OS_WIN
    if (!QFileInfo(binary).isFile())
        return finish("缺少内核：请将 verge-mihomo.exe 放在 PlaVerge 程序目录");
    const QString resources = QCoreApplication::applicationDirPath() + "/resources/";
#else
    if (binary.isEmpty())
        return finish("未找到 verge-mihomo 或 mihomo");
    const QString resources = "/usr/lib/plaverge/resources/";
#endif
    for (auto name : {"geoip.dat", "geosite.dat", "Country.mmdb"}) {
        auto file = dir.filePath(name);
        if (QFile::exists(file) || QFile::copy(resources + name, file))
            continue;
#ifndef Q_OS_WIN
        // Older Planux images and distribution packages. Inline rules need no GeoData.
        for (auto base : {"/usr/lib/Clash Verge/resources/", "/usr/local/share/mihomo/", "/usr/share/mihomo/"})
            if (QFile::copy(QString(base) + name, file))
                break;
#else
        return finish(QString("无法载入资源：%1").arg(name));
#endif
    }
    QTcpServer listener, api;
    QUdpSocket udp;
    if (!listener.listen(QHostAddress::LocalHost, mixedPort) ||
        !udp.bind(QHostAddress::LocalHost, mixedPort, QUdpSocket::DontShareAddress))
        return finish(QString("端口 %1 被占用，请在设置中更改").arg(mixedPort));
    if (!api.listen(QHostAddress::LocalHost, 0))
        return finish("无法分配控制端口");
    endpoint = QString("http://127.0.0.1:%1/").arg(api.serverPort());
    secret = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto data = profile(pending, tun, secret, mixedPort, api.serverPort(), mode, options);
    if (data.isEmpty() || !save("candidate.yaml", data))
        return finish("配置无效，需包含内联 proxies");
    busy = true;
    status = "正在校验配置…";
    emit changed();
    validator.start(binary, {"-t", "-d", dir.path(), "-f", dir.filePath("candidate.yaml")});
}

void Controller::applyRunning() {
    QNetworkRequest req(QUrl(endpoint + "configs?force=true"));
    req.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(10000);
    status = "正在切换配置…";
    emit changed();
    auto *reply = net.put(req, QJsonDocument(QJsonObject{{"path", dir.absoluteFilePath("reload.yaml")}}).toJson());
    connect(reply, &QNetworkReply::finished, this, [this, reply, epoch = generation] {
        reply->deleteLater();
        if (epoch != generation || !running())
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (!reply->error() && code / 100 == 2 && commitValidated()) {
            ++generation;
            cancelProbe();
            startup.stop();
            attempts = 0;
            groups.clear();
            nodeInfo.clear();
            rules = {};
            ruleState.clear();
            emit rulesChanged();
            if (requestedTun) {
                tun = *requestedTun;
                QSettings().setValue("tun", tun);
            }
            finish("配置已切换");
#ifdef Q_OS_WIN
            if (tun)
                verifyTun(generation, 12);
#endif
            reload();
            if (windowVisible)
                loadRules();
        } else if (code >= 400 && code < 500 && code != 408) {
            finish("核心拒绝切换，已保留原配置");
        } else {
            // Never claim the old subscription is running after an ambiguous PUT or disk failure.
            stopping = true;
            uncertain = true;
            core.kill();
        }
    });
}

Controller::Controller() {
    logs.append("应用", status);
    connect(this, &Controller::changed, this, [this, last = status]() mutable {
        if (status != last) {
            last = status;
            logs.append("应用", status);
        }
    });
    schedule.setSingleShot(true);
    schedule.setTimerType(Qt::VeryCoarseTimer);
    connect(&schedule, &QTimer::timeout, this, &Controller::checkSchedule);
    connect(this, &Controller::profilesChanged, this, &Controller::armSchedule);
    connect(&recovery.timer, &QTimer::timeout, this, [this] {
        if (closing || stopping || running() || busy)
            return;
        if (!configured())
            return finish("未恢复核心，请检查当前订阅");
        // Always revalidate the last committed snapshot, never a pending download.
        localName.clear();
        incoming.clear();
        target = active;
        pending = read(snapshot(entry(active)));
        launch();
    });
    watchMotionPreference();
    connect(&meter, &QTimer::timeout, this, &Controller::measure);
    connect(&core, &QProcess::started, this, [this] {
        uptime.start();
        if (windowVisible)
            meter.start(lite ? 5000 : 1000);
    });
    connect(&core, &QProcess::finished, this, [this] {
        schedule.stop();
        if (lease && lease->active())
            lease->restore(&recovery.resumeProxy);
        ++generation;
        if (validator.state() != QProcess::NotRunning) {
            validator.kill();
            validator.waitForFinished();
        }
        cancelProbe();
        startup.stop();
        sessions = {};
        rules = {};
        ruleState.clear();
        version.clear();
        emit rulesChanged();
        meter.stop();
        lastUp = -1;
        if (auto *r = sample.data()) {
            sample = nullptr;
            r->abort();
        }
        stats.clear();
        emit statsChanged();
    });
    net.setProxy(QNetworkProxy::NoProxy);
    for (auto *p : {&core, &validator}) {
        logs.attach(*p, p == &core ? "Mihomo" : "校验");
        connect(p, &QProcess::errorOccurred, this, [this](auto e) {
            if (e == QProcess::FailedToStart)
                finish("无法启动 Mihomo");
        });
    }
    connect(&validator, &QProcess::finished, this, [this](int code, auto state) {
        if (hot && !running())
            return;
        if (code || state != QProcess::NormalExit)
            return finish("配置校验失败，已保留原配置");
        if (hot)
            return applyRunning();
        if (!commitValidated())
            return finish("无法保存配置");
        attempts = 0;
        core.start(binary, {"-d", dir.path(), "-f", dir.filePath("candidate.yaml")});
    });
    connect(&core, &QProcess::started, this, [this] {
        QSettings().remove("corePaused");
        finish("正在连接 Mihomo…");
        startup.start(350);
#ifdef Q_OS_WIN
        if (tun)
            verifyTun(generation, 24);
#endif
    });
    connect(&core, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exitStatus) {
        groups.clear();
        nodeInfo.clear();
        const bool failed = !stopping && !closing && (code != 0 || exitStatus == QProcess::CrashExit);
        stopping = false;
        if (systemProxy())
            return finish("核心已停止，系统代理恢复失败，请在设置中重试");
#ifdef Q_OS_WIN
        if (tunFailed) {
            tunFailed = false;
            recovery.reset();
            return finish("虚拟网卡未启动，已停止核心。请检查驱动和权限后重试");
        }
#endif
        if (uncertain) {
            uncertain = false;
            return finish("切换结果无法确认，已停止核心，请重新启动原配置");
        }
        if (!failed) {
            recovery.reset();
            return finish("已停止");
        }
        const int delay = recovery.nextDelay(uptime.isValid() ? uptime.elapsed() : 0);
        if (!delay || !configured())
            return finish("核心异常退出，已停止自动重试，请检查配置");
        recovery.timer.start(delay);
        finish(QString("核心异常退出，%1 秒后自动恢复").arg(delay / 1000));
    });
    startup.setSingleShot(true);
    connect(&startup, &QTimer::timeout, this, &Controller::reload);
    refresh.setSingleShot(true);
    connect(&refresh, &QTimer::timeout, this, [this] {
        if (!busy && !running() && !subscription().isEmpty())
            update(subscription());
    });
}

Controller::~Controller() {
    closing = true;
    recovery.reset();
    if (lease)
        lease->restore();
    for (auto *p : {&validator, &core})
        if (p->state() != QProcess::NotRunning) {
            p->terminate();
            if (!p->waitForFinished(1000)) {
                p->kill();
                p->waitForFinished(2000);
            }
        }
}

void Controller::initialize() {
    dir.mkpath(".");
    QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    lease = std::make_unique<ProxyLease>(proxyStore, dir.filePath("session-proxy.ini"));
    const bool restored = lease->restore();
    if (!restored) {
        status = "请在设置中重试恢复系统代理";
        emit changed();
    }
    indexError = !loadProfiles();
    if (indexError)
        return finish("订阅索引损坏，已禁止覆盖 profiles.json");
    logs.initialize(dir.filePath("logs"), QSettings().value("logFiles", false).toBool());
    readPreferences();
    int port = QSettings().value("mixedPort", 7897).toInt();
    if (port >= 1024 && port <= 65535)
        mixedPort = port;
#ifdef Q_OS_WIN
    initializeWindowsTun();
#else
    tunAvailable = QProcess::execute("/usr/libexec/plaverge-tun", {"--check"}) == 0;
    tun = tunAvailable && QSettings().value("tun", true).toBool();
#endif
    emit changed();
    if (restored)
        restoreProfile();
}

void Controller::restoreProfile() {
    if (QSettings().value("corePaused", false).toBool())
        return;
    if (configured())
        useProfile(active, false);
    else if (!subscription().isEmpty() && entry(active)["file"] == "legacy")
        update(subscription());
}

#ifndef Q_OS_WIN
void Controller::restartForTun() {}
#endif

void Controller::toggleTun(bool enabled) {
    if (working() || recovering() || !tunAvailable || tun == enabled)
        return;
#ifdef Q_OS_WIN
    if (enabled && tunConflict())
        return finish("请先关闭其他程序的虚拟网卡模式，再开启 PlaVerge TUN");
#endif
    if (!running()) {
        tun = enabled;
        QSettings().setValue("tun", tun);
        status = tun ? "下次启动核心时启用虚拟网卡" : "虚拟网卡已关闭";
        emit changed();
        return;
    }
    if (!ready() || !configured())
        return;
    requestedTun = enabled;
    useProfile(active, false);
}

void Controller::setPort(int port) {
    if (busy || running() || port < 1024 || port > 65535)
        return;
    mixedPort = port;
    QSettings().setValue("mixedPort", port);
    finish("已保存，下次启动核心时生效");
}

void Controller::toggle() {
    if (working())
        return;
    if (recovering() || running())
        QSettings().setValue("corePaused", true);
    if (recovering()) {
        recovery.reset();
        return finish("已取消恢复");
    }
    recovery.reset();
    refresh.stop();
    if (running()) {
        stopping = true;
        emit changed();
#ifdef Q_OS_WIN
        // Console-only child processes do not handle WM_CLOSE.
        core.kill();
#else
        core.terminate();
#endif
        return;
    }
    mode = "rule";
    useProfile(active, false);
}

void Controller::quitApplication() {
    if (lease && !lease->restore()) {
        status = "无法恢复系统代理，请检查设置后重试";
        emit changed();
        return;
    }
    closing = true;
    recovery.reset();
    QCoreApplication::exit(0);
}

void Controller::setSystemProxy(bool enable) {
    if (!lease || enable == systemProxy())
        return;
    if (enable && (!running() || stopping || busy || version.isEmpty())) {
        status = "请等待核心启动完成";
        emit changed();
        return;
    }
    const bool ok = enable ? lease->enable(mixedPort) : lease->restore();
    status = ok ? (enable ? "已启用系统代理" : "已恢复原代理设置") : "无法更改系统代理，请检查系统设置";
    emit changed();
}
