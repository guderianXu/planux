#include "../Controller.h"
#include "../core/Profile.h"
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <yaml-cpp/yaml.h>

namespace {
constexpr int maxBackup = 64 * 1024 * 1024;
bool writePrivate(const QUrl &url, const QByteArray &data) {
    if (!url.isLocalFile() || data.size() > maxBackup) return false;
    QSaveFile file(url.toLocalFile());
    return file.open(QFile::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
           && file.write(data) == data.size() && file.commit();
}
}

void Controller::setLite(bool value) {
    lite = value;
    QSettings().setValue("lite", value);
    if (meter.isActive()) meter.start(lite ? 5000 : 1000);
    emit changed();
}

void Controller::setLogLevel(QString level) {
    if (!validOption("log-level", level) || logPending || working() || recovering()) return;
    if (!running()) return setOption("log-level", level);
    if (!ready()) return notify("请等待核心启动完成");
    QNetworkRequest request(QUrl(endpoint + "configs"));
    request.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(4000);
    logPending = true;
    busy = true;
    emit changed();
    auto *reply = net.sendCustomRequest(request, "PATCH", QJsonDocument(QJsonObject{{"log-level", level}}).toJson());
    connect(reply, &QNetworkReply::finished, this, [this, reply, level, epoch = generation] {
        reply->deleteLater();
        logPending = false;
        if (epoch == generation) busy = false;
        if (epoch == generation && running() && !reply->error() &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() / 100 == 2) {
            options["log-level"] = level;
            QSettings().setValue("core/log-level", level);
            notify("日志级别已切换为 " + level);
        } else notify("未能确认日志级别，请重试");
        emit changed();
    });
}

QString Controller::directory(QString key) const {
    if (key == "core") return QFileInfo(binary).absolutePath();
    if (key == "config") return dir.absolutePath();
    if (key == "logs" && dir.mkpath("logs")) return dir.absoluteFilePath("logs");
    return {};
}

void Controller::openDirectory(QString key) {
#ifndef PLANUX_MENU
    auto path = directory(key);
    if (path.isEmpty() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        notify("无法打开目录");
#else
    Q_UNUSED(key)
#endif
}

QString Controller::runtimeYaml() const {
    if (!configured() || working()) return {};
    const auto content = profile(read(snapshot(entry(active))), tun, "[hidden]", mixedPort,
                                 running() ? QUrl(endpoint).port() : 0, mode, options);
    if (content.isEmpty()) return {};
    try {
        auto yaml = YAML::Load(content.toStdString());
        if (!running()) yaml.remove("external-controller");
        // Show only the public fields of a node, including for nested transport settings.
        YAML::Node nodes(YAML::NodeType::Sequence);
        for (const auto &proxy : yaml["proxies"]) {
            YAML::Node clean;
            for (auto key : {"name","type","server","port","udp","tls"})
                if (proxy[key] && proxy[key].IsScalar()) clean[key] = proxy[key].Scalar();
            nodes.push_back(clean);
        }
        yaml["proxies"] = nodes;
        return QString::fromStdString(YAML::Dump(yaml));
    } catch (const YAML::Exception &) { return {}; }
}

QString Controller::diagnostics() const {
    return QString("PlaVerge · C++ / Qt %1\n%2\nMihomo: %3\nTUN: %4\nSystem proxy: %5\n"
                   "Mixed port: %6\nMode: %7\nProfiles: %8\nLog level: %9\nLite: %10")
        .arg(qVersion(), systemInfo(), version.isEmpty() ? QStringLiteral("offline") : version)
        .arg(tun).arg(systemProxy()).arg(mixedPort).arg(mode).arg(entries.size())
        .arg(options.value("log-level").toString()).arg(lite);
}

void Controller::copyText(const QString &text) {
    QGuiApplication::clipboard()->setText(text);
    notify("已复制到剪贴板");
}

bool Controller::exportDiagnostics(const QUrl &url) {
    return writePrivate(url, diagnostics().toUtf8());
}

bool Controller::backup(const QUrl &url, const QVariantMap &ui) {
    if (working() || indexError || logPending) return false;
    QJsonArray items;
    qsizetype total = 0;
    for (auto value : entries) {
        auto item = value.toObject();
        const auto name = snapshot(item);
        const auto data = name.isEmpty() ? QByteArray() : read(name);
        total += data.size();
        if (data.size() > 8388608 || total > maxBackup || (data.isEmpty() && item["url"].toString().isEmpty()))
            return false;
        item.remove("file");
        item["content"] = QString::fromUtf8(data);
        items.append(item);
    }
    const QJsonObject doc{{"format","PlaVerge-1"},{"items",items},{"active",active},{"port",mixedPort},
                          {"core",QJsonObject::fromVariantMap(options)},{"lite",lite},{"ui",QJsonObject::fromVariantMap(ui)}};
    return writePrivate(url, QJsonDocument(doc).toJson(QJsonDocument::Compact));
}

QVariantMap Controller::restore(const QUrl &url) {
    if (!url.isLocalFile() || running() || working() || recovering() || indexError || systemProxy()) return {};
    QFile input(url.toLocalFile());
    if (!input.open(QIODevice::ReadOnly) || input.size() > maxBackup) return {};
    const auto doc = QJsonDocument::fromJson(input.read(maxBackup + 1)).object();
    const auto coreSettings = doc["core"].toObject();
    const int port = doc["port"].toInt();
    if (doc["format"] != "PlaVerge-1" || !doc["items"].isArray() || port < 1024 || port > 65535 ||
        !doc["ui"].isObject() || !doc["lite"].isBool() || coreSettings.size() != options.size()) return {};
    for (auto it = options.cbegin(); it != options.cend(); ++it) {
        auto value = coreSettings.value(it.key());
        if ((it.value().userType() == QMetaType::Bool ? !value.isBool() : !value.isString()) ||
            !validOption(it.key(), value.toVariant())) return {};
    }
    auto merged = entries;
    // Generated file names are always local. A second import of the same snapshot is a no-op.
    auto fingerprint = [](const QJsonObject &item, const QByteArray &data) {
        const auto meta = QJsonDocument(QJsonArray{item["url"].toString(), item["name"].toString(),
                                                    item["interval"].toInt(1440)}).toJson(QJsonDocument::Compact);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(meta);
        hash.addData(data);
        return hash.result();
    };
    QHash<QByteArray,QString> known;
    for (auto value : entries) {
        const auto item = value.toObject();
        const auto file = snapshot(item);
        known.insert(fingerprint(item, file.isEmpty() ? QByteArray() : read(file)), item["id"].toString());
    }
    QString selected = active;
    QStringList written;
    auto rollback = qScopeGuard([&] { for (const auto &file : std::as_const(written)) dir.remove(file); });
    const auto incomingItems = doc["items"].toArray();
    if (incomingItems.size() > 512) return {};
    for (auto value : incomingItems) {
        auto item = value.toObject();
        const auto data = item.take("content").toString().toUtf8();
        const auto address = item["url"].toString();
        const auto source = QUrl(address, QUrl::StrictMode);
        const auto mins = item["interval"].toInt(1440);
        if ((!address.isEmpty() && (source.scheme() != "https" || !source.isValid() || source.host().isEmpty())) ||
            (data.isEmpty() && address.isEmpty()) || data.size() > 8388608 ||
            (!data.isEmpty() && profile(data, false, "check").isEmpty()) ||
            item["name"].toString().isEmpty() || (mins != 0 && (mins < 5 || mins > 10080))) return {};
        const bool current = item["id"] == doc["active"];
        const auto key = fingerprint(item,data);
        if (known.contains(key)) {
            if (current && active.isEmpty()) selected = known.value(key);
            continue;
        }
        const auto id = uid();
        known.insert(key,id);
        QJsonObject copy{{"id",id},{"name",item["name"].toString().left(100)},{"url",address},
                         {"interval",mins},{"file",uid()},{"timestamp",QDateTime::currentSecsSinceEpoch()}};
        for (auto key : {"used","total","expiry","updated"})
            if (item[key].isDouble() || item[key].isString()) copy[key] = item[key];
        if (!data.isEmpty()) {
            if (!save(snapshot(copy), data)) return {};
            written.append(snapshot(copy));
        }
        if (current && active.isEmpty()) selected = id;
        merged.append(copy);
    }
    if (!merged.isEmpty() && (selected.isEmpty() || !commitIndex(merged,selected))) return {};
    rollback.dismiss();
    options = coreSettings.toVariantMap();
    QSettings settings;
    for (auto it = options.cbegin(); it != options.cend(); ++it)
        settings.setValue("core/" + it.key(), it.value());
    mixedPort = port;
    settings.setValue("mixedPort", mixedPort);
    setLite(doc["lite"].toBool());
    settings.sync();
    auto result = doc["ui"].toObject().toVariantMap();
    result["restored"] = true;
    result["saved"] = settings.status() == QSettings::NoError;
    return result;
}
