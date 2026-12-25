#include "ProxyLease.h"

class MemoryStore final : public ProxyStore {
public:
    QVariantMap values{{"server", "old.example:8000"}, {"switch", 0}};
    bool failOnce=false;
    QVariantMap desired(int port) const override {
        return {{"server", QString("127.0.0.1:%1").arg(port)}, {"switch", 1}};
    }
    bool read(const QString &key, QVariant &value) override {
        value=values.value(key);
        return true;
    }
    bool write(const QString &key, const QVariant &value) override {
        if (failOnce && key=="switch") { failOnce=false; return false; }
        values[key]=value;
        return true;
    }
};

int main() {
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    auto file=temp.filePath("lease.ini");
    MemoryStore store;
    const auto original=store.values;
    {
        ProxyLease lease(store,file);
        store.failOnce=true;
        if (lease.enable(7897) || lease.active() || store.values!=original) return 2;
        if (!lease.enable(7897) || store.values!=store.desired(7897)) return 3;
    }
    ProxyLease recovered(store,file);
    if (!recovered.active() || !recovered.restore() || store.values!=original) return 4;
    if (!recovered.enable(7897)) return 5;
    store.values["server"]="external:9000";
    if (!recovered.restore() || store.values["server"]!="external:9000" || store.values["switch"]!=1) return 6;
    QVariantMap resume;
    store.values=original;
    if (!recovered.enable(7897) || !recovered.restore(&resume) || resume!=original) return 7;
    store.values["server"]="external:9001";
    if (recovered.enable(7897,resume) || store.values["server"]!="external:9001") return 8;
    store.values=original;
    if (!recovered.enable(7897,resume) || !recovered.restore()) return 9;
    return 0;
}
