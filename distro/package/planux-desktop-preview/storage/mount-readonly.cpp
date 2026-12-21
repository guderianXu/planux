// Fixed Planux admin action. No device paths, mount points, commands or
// options from the GUI. Validate the selected UDisks object after sudo.
#include "VolumePolicy.h"
#include <QRegularExpression>
#include <QFile>
#include <pwd.h>
#include <unistd.h>
#undef signals
#include <gio/gio.h>

static QString property(GDBusProxy *proxy, const char *name) {
    GVariant *v = proxy ? g_dbus_proxy_get_cached_property(proxy, name) : nullptr;
    if (!v) return {};
    QString s;
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING) || g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH))
        s = QString::fromUtf8(g_variant_get_string(v, nullptr));
    g_variant_unref(v);
    return s;
}

static bool flag(GDBusProxy *proxy, const char *name, bool expected) {
    GVariant *v = proxy ? g_dbus_proxy_get_cached_property(proxy, name) : nullptr;
    if (!v) return false;
    const bool ok = g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) && bool(g_variant_get_boolean(v)) == expected;
    g_variant_unref(v);
    return ok;
}

int main(int argc, char **) {
    if (argc != 1 || getuid() || geteuid()) return 1;
    bool ok = false;
    const auto uid = qEnvironmentVariable("SUDO_UID").toUInt(&ok);
    if (!ok || !uid) return 1;
    const auto *user = getpwuid(uid);
    if (!user || !user->pw_name || qgetenv("SUDO_USER") != user->pw_name) return 1;
    const QByteArray account(user->pw_name);
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) return 1;
    const QByteArray path = input.readLine(180).trimmed();
    const QByteArray uuid = input.readLine(90).trimmed();
    if (!QRegularExpression("\\A/org/freedesktop/UDisks2/block_devices/[A-Za-z0-9_]+\\z").match(QString::fromLatin1(path)).hasMatch() ||
        !QRegularExpression("\\A[0-9a-fA-F-]{4,72}\\z").match(QString::fromLatin1(uuid)).hasMatch()) return 1;
    // The short-lived helper owns this snapshot until process exit.
    auto *manager = g_dbus_object_manager_client_new_for_bus_sync(G_BUS_TYPE_SYSTEM,
        G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START, "org.freedesktop.UDisks2",
        "/org/freedesktop/UDisks2", nullptr,nullptr,nullptr,nullptr,nullptr);
    if (!manager) return 1;
    auto get = [manager](const QByteArray &object, const char *iface) {
        return G_DBUS_PROXY(g_dbus_object_manager_get_interface(manager, object.constData(), iface));
    };
    auto *block = get(path, "org.freedesktop.UDisks2.Block");
    auto *part = get(path, "org.freedesktop.UDisks2.Partition");
    auto *fs = get(path, "org.freedesktop.UDisks2.Filesystem");
    if (!block || !fs || !flag(block,"HintIgnore",false) || !flag(block,"HintSystem",true)
        || property(block,"IdUUID") != QString::fromLatin1(uuid) || property(block,"IdUsage") != "filesystem"
        || PlanuxStorage::systemPartition(property(part,"Type"),{})) return 1;
    const auto drive = property(block,"Drive").toUtf8();
    if (!drive.startsWith("/org/freedesktop/UDisks2/drives/") || !get(drive,"org.freedesktop.UDisks2.Drive")) return 1;
    const auto type = property(block,"IdType");
    // UDisks uses the administrator's fstab options for managed mounts.
    // Do not let those options override this action's read-only contract.
    auto *config = g_dbus_proxy_get_cached_property(block, "Configuration");
    if (!config || g_variant_n_children(config)) return 1;
    auto *mounts = g_dbus_proxy_get_cached_property(fs, "MountPoints");
    if (!mounts || g_variant_n_children(mounts) || !PlanuxStorage::knownFilesystem(type)) return 1;
    QByteArray flags("ro,nodev,nosuid,noexec,nosymfollow");
    if (type == "ext3" || type == "ext4") flags += ",noload";
    GVariantBuilder options;
    g_variant_builder_init(&options,G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options,"{sv}","options",g_variant_new_string(flags.constData()));
    g_variant_builder_add(&options,"{sv}","as-user",g_variant_new_string(account.constData()));
    g_variant_builder_add(&options,"{sv}","auth.no_user_interaction",g_variant_new_boolean(TRUE));
    auto *result = g_dbus_proxy_call_sync(fs,"Mount",g_variant_new("(a{sv})",&options),
                                          G_DBUS_CALL_FLAGS_NO_AUTO_START,60000,nullptr,nullptr);
    if (!result || !g_variant_is_of_type(result,G_VARIANT_TYPE("(s)"))) return 1;
    const char *mounted = nullptr;
    g_variant_get(result,"(&s)",&mounted);
    if (!mounted || !g_str_has_prefix(mounted, "/run/media/")) return 1;
    fputs(mounted, stdout);
    return 0;
}
