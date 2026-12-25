#pragma once
#include <QtCore>

// A lease is saved before changing the session. Only undo values we still own.
class ProxyStore {
public:
    virtual ~ProxyStore() = default;
    virtual QVariantMap desired(int port) const = 0;
    virtual bool read(const QString &key, QVariant &value) = 0;
    virtual bool write(const QString &key, const QVariant &value) = 0;
    virtual void notify() {}
};

class SessionProxyStore final : public ProxyStore {
public:
    QVariantMap desired(int port) const override;
    bool read(const QString &, QVariant &) override;
    bool write(const QString &, const QVariant &) override;
    void notify() override;
};

class ProxyLease {
    ProxyStore &store;
    QSettings journal;
    static constexpr auto group = "systemProxyLease";
public:
    explicit ProxyLease(ProxyStore &s, const QString &file)
        : store(s), journal(file, QSettings::IniFormat) {}

    bool active() const { return journal.contains("systemProxyLease/port"); }

    bool restore(QVariantMap *resume = nullptr) {
        if (resume) resume->clear();
        if (!active()) return true;
        const auto expected = store.desired(journal.value("systemProxyLease/port").toInt());
        if (expected.isEmpty()) return false;
        const auto old = journal.value(QString(group) + "/before").toMap();
        if (old.keys()!=expected.keys()) return false;
        bool replaced=false, owned=true;
        for (auto it=expected.cbegin(); it!=expected.cend(); ++it) {
            QVariant current;
            if (!store.read(it.key(),current)) return false;
            if (current!=it.value()) owned=false;
            if (current!=it.value() && current!=old.value(it.key())) replaced=true;
        }
        // Restore mode first so a partial setup never enables an incomplete proxy.
        for (auto it = expected.cend(); it != expected.cbegin();) {
            --it;
            QVariant current;
            if (!store.read(it.key(), current)) return false;
            if (current != it.value() || current == old.value(it.key())) continue;
            if (replaced && (it.key()=="switch" || it.key()=="z/mode")) continue;
            if (!store.write(it.key(), old.value(it.key()))) return false;
        }
        store.notify();
        journal.remove(group);
        journal.sync();
        if (resume && owned && journal.status()==QSettings::NoError) *resume=old;
        return journal.status() == QSettings::NoError;
    }

    bool enable(int port, const QVariantMap &requiredBefore = {}) {
        if (active() || port < 1024 || port > 65535) return false;
        const auto expected = store.desired(port);
        if (expected.isEmpty()) return false;
        QVariantMap before;
        for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
            QVariant value;
            if (!store.read(it.key(), value)) return false;
            before.insert(it.key(), value);
        }
        if (!requiredBefore.isEmpty() && before!=requiredBefore) return false;
        journal.setValue("systemProxyLease/before", before);
        journal.setValue("systemProxyLease/port", port);
        journal.sync();
        if (journal.status() != QSettings::NoError) return false;
        for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
            QVariant actual;
            if (!store.write(it.key(), it.value()) || !store.read(it.key(), actual) || actual != it.value()) {
                restore();
                return false;
            }
        }
        store.notify();
        return true;
    }
};
