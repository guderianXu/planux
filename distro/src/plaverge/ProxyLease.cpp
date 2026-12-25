#include "ProxyLease.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <wininet.h>
static const auto path = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings");
QVariantMap SessionProxyStore::desired(int port) const {
    return {{"server", QString("127.0.0.1:%1").arg(port)}, {"switch", 1}};
}
static QString name(const QString &key) { return key == "server" ? "ProxyServer" : "ProxyEnable"; }
bool SessionProxyStore::read(const QString &key, QVariant &value) {
    QSettings settings(path, QSettings::NativeFormat);
    value = settings.value(name(key));
    return settings.status() == QSettings::NoError;
}
bool SessionProxyStore::write(const QString &key, const QVariant &value) {
    QSettings settings(path, QSettings::NativeFormat);
    if (value.isValid()) settings.setValue(name(key), value);
    else settings.remove(name(key));
    settings.sync();
    return settings.status() == QSettings::NoError;
}
void SessionProxyStore::notify() {
    InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
    InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
}
#else
#undef signals
#include <gio/gio.h>
QVariantMap SessionProxyStore::desired(int port) const {
    QVariantMap result;
    for (const QString protocol : {"http", "https", "socks"}) {
        result.insert(protocol + "/host", "127.0.0.1");
        result.insert(protocol + "/port", port);
    }
    result.insert("z/mode", "manual");
    return result;
}

static bool accessSetting(const QString &key, QVariant &value, bool writing) {
    const auto section = key.section('/', 0, 0);
    const auto schema = (QStringLiteral("org.gnome.system.proxy") +
        (section == "z" ? QString() : "." + section)).toUtf8();
    const auto field = key.section('/', 1).toUtf8();
    auto *source = g_settings_schema_source_get_default();
    auto *spec = source ? g_settings_schema_source_lookup(source, schema.constData(), TRUE) : nullptr;
    if (!spec) return false;
    auto *settings = g_settings_new_full(spec, nullptr, nullptr);
    g_settings_schema_unref(spec);
    bool ok = true;
    if (writing) {
        ok = field == "port" ? g_settings_set_int(settings, field.constData(), value.toInt())
                             : g_settings_set_string(settings, field.constData(), value.toString().toUtf8().constData());
        g_settings_sync();
    } else if (field == "port") {
        value = g_settings_get_int(settings, field.constData());
    } else {
        auto *data = g_settings_get_string(settings, field.constData());
        value = QString::fromUtf8(data);
        g_free(data);
    }
    g_object_unref(settings);
    return ok;
}
bool SessionProxyStore::read(const QString &key, QVariant &value) { return accessSetting(key, value, false); }
bool SessionProxyStore::write(const QString &key, const QVariant &value) {
    auto copy = value;
    return accessSetting(key, copy, true);
}
void SessionProxyStore::notify() { g_settings_sync(); }
#endif
