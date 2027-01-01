#include "../Controller.h"
#include "../core/Profile.h"
#include <yaml-cpp/yaml.h>

bool Controller::due(qint64 now) const {
    return !subscription().isEmpty() && interval() > 0 && now >= retryAfter &&
           now >= entry(active)["timestamp"].toInteger() + 60LL * interval();
}

void Controller::armSchedule() {
    schedule.stop();
    if (!running() || stopping || version.isEmpty() || interval() <= 0 || subscription().isEmpty())
        return;
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto deadline = qMax(retryAfter, entry(active)["timestamp"].toInteger() + 60LL * interval());
    schedule.start(int(std::clamp<qint64>(deadline - now, 1, 604800)) * 1000);
}

void Controller::checkSchedule() {
    if (!running() || stopping || version.isEmpty())
        return;
    if (busy || probeTotal) {
        schedule.start(30000);
        return;
    }
    const auto now = QDateTime::currentSecsSinceEpoch();
    if (!due(now))
        return armSchedule();
    retryAfter = now + 300;
    armSchedule();
    update(subscription());
}

QByteArray Controller::read(QString name) const {
    QFile file(dir.filePath(name));
    return file.open(QFile::ReadOnly) ? file.read(8 * 1024 * 1024 + 1).trimmed() : QByteArray();
}

bool Controller::save(QString name, const QByteArray &data) {
    QSaveFile file(dir.filePath(name));
    return file.open(QFile::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
           file.write(data) == data.size() && file.commit();
}

int Controller::findEntry(const QString &id) const {
    for (int i = 0; i < entries.size(); ++i)
        if (entries[i].toObject()["id"].toString() == id)
            return i;
    return -1;
}

QJsonObject Controller::entry(const QString &id) const {
    int i = findEntry(id);
    return i < 0 ? QJsonObject{} : entries.at(i).toObject();
}

QString Controller::uid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString Controller::snapshot(const QJsonObject &item) {
    const QString key = item["file"].toString();
    if (key == "legacy")
        return "profile.yaml";
    return QUuid(key).isNull() ? QString() : "subscription-" + QUuid(key).toString(QUuid::WithoutBraces) + ".yaml";
}

bool Controller::loadProfiles() {
    entries = {};
    active.clear();
    if (dir.exists("profiles.json")) {
        auto obj = QJsonDocument::fromJson(read("profiles.json")).object();
        entries = obj["items"].toArray();
        active = obj["active"].toString();
        if (active.isEmpty() || findEntry(active) < 0) {
            entries = {};
            return false;
        }
    } else {
        auto url = read("subscription.url");
#ifndef Q_OS_WIN
        if (url.isEmpty() && !QStandardPaths::isTestModeEnabled())
            url = read("/etc/plaverge/subscription.url");
#endif
        if (!url.isEmpty() || dir.exists("profile.yaml")) {
            active = uid();
            entries.append(QJsonObject{{"id", active},
                                       {"url", QString::fromUtf8(url)},
                                       {"file", "legacy"},
                                       {"name", url.isEmpty() ? "本地配置" : "原有订阅"}});
        }
    }
    emit profilesChanged();
    return true;
}

bool Controller::commitIndex(const QJsonArray &items, const QString &selected) {
    auto data = QJsonDocument(QJsonObject{{"active", selected}, {"items", items}}).toJson(QJsonDocument::Compact);
    if (indexError || data.size() > 8388608 || !save("profiles.json", data))
        return false;
    if (active != selected)
        retryAfter = 0;
    entries = items;
    active = selected;
    emit profilesChanged();
    return true;
}

void Controller::quota(QJsonObject &item, const QByteArray &header) {
    QMap<QByteArray, qint64> fields;
    for (auto part : header.toLower().split(';')) {
        auto pair = part.split('=');
        if (pair.size() != 2)
            continue;
        bool ok = false;
        auto n = pair.last().trimmed().toLongLong(&ok);
        if (ok && n >= 0)
            fields.insert(pair.first().trimmed(), n);
    }
    if (fields.contains("upload") && fields.contains("download") && fields.value("total") > 0) {
        item["used"] = double(fields["upload"]) + fields["download"];
        item["total"] = fields["total"];
    }
    if (fields.value("expire") > 0 && fields["expire"] < 253402300800LL)
        item["expiry"] = QDateTime::fromSecsSinceEpoch(fields["expire"]).toString("yyyy-MM-dd");
}

bool Controller::commitValidated() {
    if (incoming.isEmpty() && localName.isEmpty())
        return active == target || commitIndex(entries, target);
    auto items = entries;
    int i = findEntry(target);
    const auto old = entry(target);
    const QString id = i < 0 ? uid() : target;
    QJsonObject item{{"id", id},
                     {"file", uid()},
                     {"url", incoming},
                     {"name", localName.isEmpty() ? old["name"].toString(QUrl(incoming).host()) : localName},
                     {"updated", QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm")}};
    quota(item, usage);
    item["timestamp"] = QDateTime::currentSecsSinceEpoch();
    item["interval"] = old["interval"].toInt(1440);
    if (i < 0)
        items.append(item);
    else
        items.replace(i, item);
    if (!save(snapshot(item), pending))
        return false;
    if (!commitIndex(items, id)) {
        dir.remove(snapshot(item));
        return false;
    }
    if (i >= 0 && old["file"] != "legacy")
        dir.remove(snapshot(old));
    return true;
}

QVariantList Controller::cards() const {
    QVariantList result;
    for (auto v : entries) {
        auto item = v.toObject();
        item["remote"] = !item.take("url").toString().isEmpty();
        item.remove("file");
        item["current"] = item["id"].toString() == active;
        result.append(item.toVariantMap());
    }
    return result;
}

QString Controller::profileName() const {
    return entry(active)["name"].toString();
}

void Controller::migrateProfiles(const QDir &legacy) {
    if (busy || stopping || indexError)
        return;
    QFile index(legacy.filePath("profiles.yaml"));
    if (!index.open(QIODevice::ReadOnly) || index.size() > 8388608)
        return finish("未找到可读取的旧版 profiles.yaml");
    YAML::Node doc;
    try {
        doc = YAML::Load(index.read(8388609).toStdString());
        if (!doc.IsMap() || !doc["items"].IsSequence() || doc["items"].size() > 512)
            return finish("旧版订阅索引格式不支持");
    } catch (const YAML::Exception &) {
        return finish("旧版订阅索引无法解析");
    }
    auto items = entries;
    QString selected = active;
    QStringList staged;
    QSet<QString> known;
    for (const auto &v : entries) {
        auto obj = v.toObject();
        known.insert(obj["legacyId"].toString());
        known.insert(obj["url"].toString());
    }
    const auto current = QString::fromStdString(doc["current"].as<std::string>(""));
    const QDir files(legacy.filePath("profiles"));
    int skipped = 0;
    qint64 remaining = 64 * 1024 * 1024;
    for (const auto &row : doc["items"]) {
        if (!row.IsMap())
            continue;
        auto field = [&](const char *key) { return QString::fromStdString(row[key].as<std::string>("")); };
        const auto type = field("type");
        if (type != "remote" && type != "local")
            continue;
        const auto oldId = field("uid");
        const auto key =
            QString::fromLatin1(QCryptographicHash::hash(oldId.toUtf8(), QCryptographicHash::Sha256).toHex());
        const QUrl url(field("url"), QUrl::StrictMode);
        const QString address = type == "remote" ? QString::fromUtf8(url.toEncoded()) : QString();
        if (oldId.isEmpty() || known.contains(key) ||
            (type == "remote" && (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() ||
                                  !url.userInfo().isEmpty() || known.contains(address)))) {
            ++skipped;
            continue;
        }
        const auto file = field("file");
        const QFileInfo info(files.filePath(file));
        QByteArray data;
        if (!file.isEmpty() && !file.contains('/') && !file.contains('\\') && !file.contains(':') &&
            !QFileInfo(files.path()).isSymLink() && !info.isSymLink() && info.isFile() &&
            QStringList{"yaml", "yml"}.contains(info.suffix().toLower()) && info.size() <= 8388608 &&
            info.size() <= remaining) {
            QFile f(info.absoluteFilePath());
            if (f.open(QIODevice::ReadOnly))
                data = f.read(8388609);
            remaining -= data.size();
            if (data.size() > 8388608 || profile(data, false, "migration").isEmpty())
                data.clear();
        }
        if (data.isEmpty() && address.isEmpty()) {
            ++skipped;
            continue;
        }
        const auto id = uid();
        auto name = field("name").simplified().left(48);
        if (name.isEmpty() || name.contains("://"))
            name = address.isEmpty() ? "旧版本地配置" : url.host();
        int minutes = 1440;
        const auto opt = row["option"];
        if (opt && opt.IsMap()) {
            minutes = qBound(5, opt["update_interval"].as<int>(1440), 10080);
            if (!opt["allow_auto_update"].as<bool>(true) || opt["update_interval"].as<int>(1440) == 0)
                minutes = 0;
        }
        QJsonObject item{{"id", id},
                         {"legacyId", key},
                         {"file", uid()},
                         {"name", name},
                         {"url", address},
                         {"interval", minutes},
                         {"timestamp", row["updated"].as<qint64>(0)}};
        if (!data.isEmpty()) {
            if (!save(snapshot(item), data)) {
                for (const auto &path : staged)
                    dir.remove(path);
                return finish("旧版配置写入失败，已取消导入");
            }
            staged.append(snapshot(item));
        }
        items.append(item);
        known.insert(key);
        known.insert(address);
        if (selected.isEmpty() || (active.isEmpty() && oldId == current))
            selected = id;
    }
    const int count = items.size() - entries.size();
    if (count && !commitIndex(items, selected)) {
        for (const auto &path : staged)
            dir.remove(path);
        return finish("无法保存导入的订阅索引");
    }
    finish(QString("导入 %1 项，跳过 %2 项，旧版文件已保留").arg(count).arg(skipped));
}

void Controller::importLegacy() {
#ifdef Q_OS_WIN
    const auto base = qEnvironmentVariable("APPDATA");
#else
    const auto base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#endif
    if (!QDir::isAbsolutePath(base))
        return finish("无法定位旧版数据目录");
    migrateProfiles(QDir(QDir(base).filePath("io.github.clash-verge-rev.clash-verge-rev")));
}

void Controller::setIntervalMinutes(int minutes) {
    if (busy || subscription().isEmpty() || (minutes != 0 && (minutes < 5 || minutes > 10080)))
        return;
    auto items = entries;
    auto item = entry(active);
    item["interval"] = minutes;
    items.replace(findEntry(active), item);
    if (!commitIndex(items, active))
        return finish("无法保存刷新周期");
    retryAfter = 0;
    armSchedule();
    finish(minutes ? "已设置当前订阅刷新周期" : "已关闭当前订阅自动刷新");
}

void Controller::importLocal(const QUrl &url) {
    if (busy || stopping)
        return;
    recovery.reset();
    const QFileInfo info(url.toLocalFile());
    if (!url.isLocalFile() || !url.host().isEmpty() || !info.isFile() ||
        !QStringList{"yaml", "yml"}.contains(info.suffix().toLower()) || info.size() > 8388608)
        return finish("请选择不超过 8 MiB 的本地 YAML 文件");
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return finish("无法打开配置文件");
    const auto data = file.read(8388609);
    if (data.isEmpty() || data.size() > 8388608 || file.error() != QFile::NoError || indexError)
        return finish("无法导入，请检查文件及订阅索引");
    refresh.stop();
    target.clear();
    incoming.clear();
    usage.clear();
    localName = info.completeBaseName().simplified().left(48);
    if (localName.isEmpty())
        localName = "本地配置";
    pending = data;
    launch();
}

void Controller::useProfile(QString id, bool download) {
    if (busy || stopping || findEntry(id) < 0)
        return;
    recovery.reset();
    refresh.stop();
    localName.clear();
    incoming.clear();
    target = id;
    auto item = entry(id);
    if (!download && !snapshot(item).isEmpty() && dir.exists(snapshot(item))) {
        pending = read(snapshot(item));
        launch();
    } else
        update(item["url"].toString());
}

void Controller::editProfile(QString id, QString name, bool remove) {
    int i = findEntry(id);
    if (i < 0 || busy || (remove && id == active))
        return;
    auto items = entries;
    auto item = entry(id);
    if (remove)
        items.removeAt(i);
    else {
        name = name.simplified().left(48);
        if (name.isEmpty())
            return;
        item["name"] = name;
        items.replace(i, item);
    }
    if (!commitIndex(items, active))
        return finish("无法保存订阅列表");
    if (remove && item["file"] != "legacy")
        dir.remove(snapshot(item));
    finish(remove ? "已移除订阅" : "已修改名称");
}

void Controller::update(QString value) {
    if (busy || stopping)
        return;
    if (!running()) recovery.reset();
    localName.clear();
    QUrl url(value.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() || !url.userInfo().isEmpty())
        return finish("请输入 HTTPS 订阅地址");
    if (indexError)
        return finish("请先修复 profiles.json");
    refresh.stop();
    incoming = QString::fromUtf8(url.toEncoded());
    target.clear();
    for (auto v : entries) {
        auto item = v.toObject();
        if (QUrl(item["url"].toString()) == url) {
            target = item["id"].toString();
            break;
        }
    }
    busy = true;
    status = "正在下载…";
    emit changed();
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "clash-verge/2.5.10");
    req.setTransferTimeout(30000);
    auto *reply = net.get(req);
    connect(reply, &QIODevice::readyRead, this, [reply] {
        if (reply->bytesAvailable() > 8388608)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, epoch = generation] {
        reply->deleteLater();
        if (epoch != generation)
            return;
        if (reply->error() || reply->bytesAvailable() > 8388608) {
            if (!running() && !active.isEmpty() && target == active) {
                refresh.start(300000);
                return finish("下载失败，5 分钟后重试");
            }
            return finish("下载失败，当前订阅未改变");
        }
        usage = reply->rawHeader("Subscription-Userinfo");
        refresh.stop();
        pending = reply->readAll();
        launch();
    });
}

QVariantMap Controller::profileSource(const QString &id) const {
    const auto name = snapshot(entry(id));
    QFile file(dir.filePath(name));
    const QFileInfo info(file);
    if (name.isEmpty() || info.isSymLink() || !info.isFile())
        return {{"error", "没有本地 YAML 文件，请先更新订阅"}};
    if (!file.open(QIODevice::ReadOnly)) return {{"error", "无法打开订阅文件"}};
    constexpr int limit = 8 * 1024 * 1024;
    const auto data = file.read(limit + 1);
    if (file.error() != QFile::NoError) return {{"error", "读取订阅文件失败"}};
    if (data.size() > limit) return {{"error", "文件超过 8 MiB，请通过订阅文件详情在访达中打开"}};
    if (data.isEmpty()) return {{"error", "订阅文件为空"}};
    return {{"text", QString::fromUtf8(data)}};
}

QVariantMap Controller::profileDetails(const QString &id) const {
    const auto item = entry(id);
    if (item.isEmpty()) return {};
    QVariantMap result{{"host", QUrl(item["url"].toString()).host()},
                       {"status", "暂无本地文件，请先更新订阅"}};
    const auto name = snapshot(item);
    QFile file(dir.filePath(name));
    const QFileInfo info(file);
    if (name.isEmpty() || info.isSymLink() || !info.isFile()) return result;
    result.insert("path", info.absoluteFilePath());
    result.insert("bytes", info.size());
    result.insert("modified", info.lastModified().toString("yyyy-MM-dd HH:mm:ss"));
    result.insert("status", "无法读取配置文件");
    if (!file.open(QIODevice::ReadOnly)) return result;
    const auto data = file.read(8388609);
    if (data.size() > 8388608 || file.error() != QFile::NoError) return result;
    try {
        const auto doc = YAML::Load(data.toStdString());
        if (!doc.IsMap()) return result;
        for (auto key : {"proxies", "proxy-groups", "rules", "proxy-providers"})
            result.insert(key, int(doc[key].size()));
        result.remove("status");
    } catch (const YAML::Exception &) {
        result.insert("status", "无法解析 YAML 文件");
    }
    return result;
}
