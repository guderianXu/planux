#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

inline QString privatePath(const QString &name)
{
    QDir base(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    base.mkpath(".");
    return base.filePath(name);
}

inline bool savePrivate(const QString &path, const QJsonObject &obj)
{
    QSaveFile out(path);
    auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    return out.open(QIODevice::WriteOnly)
        && out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && out.write(bytes) == bytes.size() && out.commit();
}

inline QJsonObject readPrivate(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

// Keys never enter the provider list or the app-server arguments. Only
// Codex's provider auth helper reads the selected entry at request time.
class Services final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
public:
    Services() { reload(); }
    QVariantList entries() const
    {
        QVariantList result;
        for (const auto &id : data.keys()) {
            auto service = data[id].toObject();
            service.remove("key");
            service.insert("id", id);
            result.append(service.toVariantMap());
        }
        return result;
    }
    Q_INVOKABLE void reload()
    {
        const auto fresh = readPrivate(path);
        if (fresh != data) { data = fresh; emit changed(); }
    }
    Q_INVOKABLE QString save(QString name, QString base, QString models, QString key)
    {
        name = name.trimmed();
        base = base.trimmed();
        while (base.endsWith('/')) base.chop(1);
        const QUrl url(base, QUrl::StrictMode);
        const auto host = url.host();
        const bool local = host == "localhost" || host == "127.0.0.1" || host == "::1";
        if (!url.isValid() || host.isEmpty() || !url.userInfo().isEmpty() || url.hasQuery()
                || url.hasFragment() || !(url.scheme() == "https" || (local && url.scheme() == "http")))
            return tr("请填写 HTTPS 服务地址。本机可用 http://127.0.0.1 或 localhost");
        if (url.path().endsWith("/responses") || url.path().endsWith("/chat/completions"))
            return tr("请填写基础地址，不含 /responses 或 /chat/completions");
        QStringList names;
        for (const auto &part : models.replace(QChar(0xff0c), ',').split(',')) {
            const auto model = part.trimmed();
            if (!model.isEmpty() && !names.contains(model)) names.append(model);
        }
        key = key.trimmed();
        if (name.isEmpty() || names.isEmpty() || key.contains('\n') || key.contains('\r'))
            return tr("请填写服务名称和至少一个模型 ID，并检查 API Key");
        const QString id = "planux_" + QString::fromLatin1(QCryptographicHash::hash(
            (name + "\n" + base).toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
        reload();
        auto next = data;
        if (key.isEmpty()) key = data.value(id).toObject().value("key").toString();
        if (key.isEmpty() && !local) return tr("请填写此服务的 API Key");
        next[id] = QJsonObject{{"name",name},{"url",base},{"models",QJsonArray::fromStringList(names)},{"key",key}};
        if (!savePrivate(path, next)) return tr("无法保存本机模型设置");
        reload();
        return {};
    }
    Q_INVOKABLE bool remove(const QString &id)
    {
        reload();
        auto next = data;
        next.remove(id);
        if (!savePrivate(path, next)) return false;
        reload();
        return true;
    }
    Q_INVOKABLE QVariantMap config(const QString &id) const
    {
        const auto service = data[id].toObject();
        if (service.isEmpty()) return {};
        QVariantMap provider{{"name",service["name"].toString()},
                             {"base_url",service["url"].toString()},
                             {"wire_api","responses"},{"requires_openai_auth",false}};
        if (!service["key"].toString().isEmpty()) {
            const QStringList args{"-I", "-c",
                "import json,sys;print(json.load(open(sys.argv[1],encoding='utf-8'))[sys.argv[2]]['key'])",
                path, id};
            provider.insert("auth",QVariantMap{{"command","/usr/bin/python3"},{"args",args},{"cwd","/"}});
        }
        return {{"model_providers." + id, provider}};
    }
signals:
    void changed();
private:
    QString path = privatePath("providers.json");
    QJsonObject data;
};
