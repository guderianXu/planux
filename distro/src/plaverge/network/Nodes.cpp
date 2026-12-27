#include "../Controller.h"
#include <algorithm>

void Controller::request(QString path, QByteArray method, QJsonObject body) {
    if (!running())
        return;
    QNetworkRequest req(QUrl(endpoint + path));
    req.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(3000);
    auto *r = net.sendCustomRequest(req, method, body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson());
    connect(r, &QNetworkReply::finished, this, [this, r, path, body, epoch = generation] {
        r->deleteLater();
        if (!running() || epoch != generation)
            return;
        if (r->error() || r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() / 100 != 2) {
            if (path == "rules") {
                ruleState = "读取规则失败，请重试";
                emit rulesChanged();
                return;
            }
            if (path == "version")
                return;
            if (path == "proxies" && attempts++ < 8)
                startup.start(500);
            else {
                status = "控制接口不可用，请检查端口或配置";
                emit changed();
            }
            return;
        }
        if (path == "rules") {
            const auto data = QJsonDocument::fromJson(r->readAll()).object().value("rules");
            rules = data.toArray();
            ruleState = data.isArray() ? QString() : QStringLiteral("规则格式无效");
            emit rulesChanged();
            return;
        }
        if (path == "version") {
            version = QJsonDocument::fromJson(r->readAll()).object()["version"].toString();
            if (ready() && lease && !recovery.resumeProxy.isEmpty()) {
                if (!lease->enable(mixedPort,recovery.resumeProxy))
                    status="核心已恢复，系统代理未重新启用，请检查设置";
                recovery.resumeProxy.clear();
            }
            armSchedule();
            emit changed();
            return;
        }
        if (path == "proxies") {
            if (version.isEmpty())
                request("version");
            parseGroups(QJsonDocument::fromJson(r->readAll()).object()["proxies"].toObject());
            status = "运行中 · 127.0.0.1:" + QString::number(mixedPort);
        } else if (path == "configs")
            mode = body["mode"].toString();
        else
            reload();
        emit changed();
    });
}

void Controller::dispatchProbe() {
    while (probeReplies.size() < 4 && !probing.isEmpty()) {
        const QString name = probing.takeFirst();
        const auto path = endpoint.toUtf8() + "proxies/" + QUrl::toPercentEncoding(name) +
                          "/delay?timeout=5000&url=https%3A%2F%2Fwww.gstatic.com%2Fgenerate_204";
        QNetworkRequest req(QUrl::fromEncoded(path));
        req.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(7500);
        auto *r = net.get(req);
        probeReplies.insert(r);
        connect(r, &QNetworkReply::finished, this, [this, r, name] {
            r->deleteLater();
            if (!probeReplies.remove(r))
                return;
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            int ms = (status == 504 || r->error() == QNetworkReply::TimeoutError) ? 0 : -2;
            if (status == 200 && !r->error())
                ms = QJsonDocument::fromJson(r->readAll()).object()["delay"].toInt(-2);
            results.insert(name, ms);
            latency.insert(name, ms);
            if (probeDone() == probeTotal) {
                const int count = probeTotal;
                const int ok = int(std::count_if(results.cbegin(), results.cend(), [](int t) { return t > 0; }));
                finishProbe();
                if (count == 1)
                    notify(ms > 0 ? QString("延迟 %1 ms").arg(ms) :
                           ms == 0 ? QStringLiteral("检测超时，请检查节点或切换线路") : QStringLiteral("检测失败，请查看内核日志"));
                else
                    notify(QString("检测完成，%1 / %2 个节点可用").arg(ok).arg(count));
            } else
                dispatchProbe();
        });
    }
    emit probeChanged();
}

void Controller::finishProbe() {
    for (auto it = results.cbegin(); it != results.cend(); ++it) {
        if (!nodeInfo.contains(it.key()))
            continue;
        auto meta = nodeInfo.value(it.key()).toMap();
        auto recent = meta["recent"].toList();
        recent.append(it.value());
        if (recent.size() > 8)
            recent.removeFirst();
        meta["recent"] = recent;
        meta["delay"] = it.value();
        nodeInfo[it.key()] = meta;
    }
    results.clear();
    latency.clear();
    probeTotal = 0;
    emit probeChanged();
    emit changed();
}

void Controller::cancelProbe() {
    if (!probeTotal)
        return;
    probing.clear();
    const auto old = probeReplies;
    probeReplies.clear();
    for (auto *r : old)
        r->abort();
    finishProbe();
}

void Controller::probe(const QStringList &names) {
    if (!running()) return notify("请先启动核心");
    if (working()) return notify("核心正在切换配置，请稍后重试");
    if (probeTotal) return notify("已有检测任务，可先取消再重试");
    for (const auto &name : names)
        if (nodeInfo.value(name).toMap().value("probeable").toBool())
            probing.append(name);
    probing.removeDuplicates();
    probeTotal = probing.size();
    if (!probeTotal) return notify("没有可检测的节点");
    for (const auto &name : std::as_const(probing)) latency.insert(name, -3);
    dispatchProbe();
}

void Controller::parseGroups(const QJsonObject &all) {
    groups.clear();
    QVariantMap nodes;
    for (auto it = all.begin(); it != all.end(); ++it) {
        const auto item = it.value().toObject();
        const auto history = item["history"].toArray();
        const auto type = item["type"].toString();
        const int delay = history.isEmpty() ? -1 : history.last().toObject()["delay"].toInt(-1);
        QVariantList recent;
        for (auto entry : history) {
            int ms = entry.toObject()["delay"].toInt(-1);
            if (ms >= 0)
                recent.append(ms);
            if (recent.size() > 8)
                recent.removeFirst();
        }
        const bool probeable =
            !item["all"].isArray() && !type.isEmpty() &&
            !QStringList{"direct", "reject", "rejectdrop", "pass", "compatible"}.contains(type.toLower()) &&
            !it.key().isEmpty() && it.key() != "." && it.key() != "..";
        nodes.insert(it.key(), QVariantMap{{"type", type},
                                           {"delay", delay},
                                           {"recent", recent},
                                           {"udp", item["udp"].toVariant()},
                                           {"probeable", probeable}});
        if (!item["all"].isArray() || item["hidden"].toBool())
            continue;
        QVariantMap group{{"name", it.key()},
                          {"type", type},
                          {"now", item["now"].toString()},
                          {"all", item["all"].toArray().toVariantList()}};
        groups.append(group);
    }
    nodeInfo = std::move(nodes);
    emit changed();
}

void Controller::loadRules() {
    if (!running() || ruleState == "读取中…")
        return;
    ruleState = "读取中…";
    emit rulesChanged();
    request("rules");
}

void Controller::reload() {
    request("proxies");
}

void Controller::setMode(QString value) {
    if (ready() && (value == "rule" || value == "global" || value == "direct"))
        request("configs", "PATCH", {{"mode", value}});
}

void Controller::choose(QString group, QString node) {
    if (!ready() || group.isEmpty() || group == "." || group == "..")
        return;
    for (const auto &item : groups) {
        const auto current = item.toMap();
        if (current["type"] == "Selector" && current["name"] == group && current["now"] != node &&
            current["all"].toList().contains(node)) {
            request("proxies/" + QString::fromLatin1(QUrl::toPercentEncoding(group)), "PUT", {{"name", node}});
            return;
        }
    }
}
