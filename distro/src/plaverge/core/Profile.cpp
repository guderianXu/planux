#include "Profile.h"
#include <yaml-cpp/yaml.h>

// Never pass a remote configuration to a capability-bearing core. Import only
// inline nodes, groups and rules; local policy owns listeners, files and TUN.
QByteArray profile(const QByteArray &input, bool tun, const QString &secret, int port, int api,
                   const QString &mode, const QVariantMap &options) {
    QJsonObject local{
        {"mixed-port", port},
        {"allow-lan", false},
        {"bind-address", "127.0.0.1"},
        {"external-controller", QString("127.0.0.1:%1").arg(api)},
        {"secret", secret},
        {"mode", mode},
        {"tun",
         QJsonObject{{"enable", tun}, {"stack", "mixed"}, {"auto-route", true}, {"auto-detect-interface", true}}}};
    local["tcp-concurrent"] = options.value("tcp-concurrent", false).toBool();
    local["find-process-mode"] = options.value("find-process-mode", "strict").toString();
    local["ipv6"] = options.value("ipv6").toBool();
    local["unified-delay"] = options.value("unified-delay").toBool();
    local["log-level"] = options.value("log-level", "info").toString();
    const auto resolver = options.value("resolver").toString();
#ifdef Q_OS_WIN
    if (tun) {
        auto settings = local["tun"].toObject();
        settings["device"] = "PlaVerge";
        settings["stack"] = "gvisor";
        settings["dns-mode"] = resolver.isEmpty() ? "disabled" : "native";
        if (!resolver.isEmpty())
            settings["dns-hijack"] = QJsonArray{"any:53", "tcp://any:53"};
        local["tun"] = settings;
    }
#endif
    if (tun) {
        auto settings = local["tun"].toObject();
        if (options.value("stack", "default") != "default")
            settings["stack"] = options.value("stack").toString();
        if (options.value("mtu").toInt() > 0)
            settings["mtu"] = options.value("mtu").toInt();
        local["tun"] = settings;
    }
    if (!resolver.isEmpty())
        local["dns"] = QJsonObject{{"enable", true}, {"ipv6", local.value("ipv6")},
                                   {"nameserver", QJsonArray{resolver}}};
#ifdef Q_OS_LINUX
    // With auto-route, Mihomo intercepts port 53 even if the subscription's DNS
    // block was stripped. Supply a local policy without exposing a DNS listener.
    if (tun) {
        auto settings = local["tun"].toObject();
        settings["dns-hijack"] = QJsonArray{"any:53", "tcp://any:53"};
        local["tun"] = settings;
        const QJsonArray upstream{resolver.isEmpty() ? QStringLiteral("system") : resolver};
        local["dns"] = QJsonObject{{"enable",true}, {"ipv6",local.value("ipv6")},
                                   {"enhanced-mode","fake-ip"}, {"nameserver",upstream},
                                   {"fake-ip-filter",QJsonArray{"+.lan","+.local","localhost"}}};
    }
#endif
    try {
        auto source = YAML::Load(input.toStdString());
        if (!source["proxies"].IsSequence() || !source["proxies"].size())
            return {};
        auto result = YAML::Load(QJsonDocument(local).toJson().toStdString());
        for (const auto &proxy : source["proxies"]) {
            if (!proxy.IsMap() || proxy["type"].as<std::string>() == "plugin" || proxy["private-key-path"] ||
                proxy["certificate"])
                return {};
        }
        for (auto name : {"proxies", "proxy-groups", "rules"})
            if (source[name].IsSequence())
                result[name] = source[name];
        return QByteArray::fromStdString(YAML::Dump(result));
    } catch (const YAML::Exception &) {
        return {};
    }
}
