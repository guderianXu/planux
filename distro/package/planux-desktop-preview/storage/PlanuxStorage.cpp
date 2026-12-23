// UDisks property decoding follows Plaos' storage_volumes.cpp. A private bus
// connection lets storage reconnect without terminating the desktop process.
#include "PlanuxStorage.h"
#include "VolumePolicy.h"
#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QPointer>
#include <QProcess>
#include <QQueue>
#include <QSettings>
#include <QSet>
#include <QTimer>
#include <unistd.h>
#include <sys/sysmacros.h>
#include <algorithm>
#include <functional>
#include <memory>
#undef signals
#include <gio/gio.h>
#include <gio/gunixmounts.h>
#define signals Q_SIGNALS

namespace {
constexpr auto service = "org.freedesktop.UDisks2";
constexpr auto base = "/org/freedesktop/UDisks2";
constexpr auto blockInterface = "org.freedesktop.UDisks2.Block";
constexpr auto filesystemInterface = "org.freedesktop.UDisks2.Filesystem";
constexpr auto driveInterface = "org.freedesktop.UDisks2.Drive";
constexpr auto partitionInterface = "org.freedesktop.UDisks2.Partition";
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
Variant cachedProperty(GDBusProxy *proxy, const char *key) {
    return Variant(proxy ? g_dbus_proxy_get_cached_property(proxy, key) : nullptr, &g_variant_unref);
}
QString stringProperty(GDBusProxy *proxy, const char *key) {
    const auto value = cachedProperty(proxy, key);
    return value && (g_variant_is_of_type(value.get(), G_VARIANT_TYPE_STRING) || g_variant_is_of_type(value.get(), G_VARIANT_TYPE_OBJECT_PATH))
        ? QString::fromUtf8(g_variant_get_string(value.get(), nullptr)) : QString();
}
bool boolProperty(GDBusProxy *proxy, const char *key) {
    const auto value = cachedProperty(proxy, key);
    return value && g_variant_is_of_type(value.get(), G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(value.get());
}
QString byteString(GVariant *value) {
    if (!value || !g_variant_is_of_type(value, G_VARIANT_TYPE_BYTESTRING)) return {};
    gsize size = 0;
    const auto *bytes = static_cast<const char *>(g_variant_get_fixed_array(value, &size, 1));
    if (size && bytes[size - 1] == '\0') --size;
    return QFile::decodeName(QByteArray(bytes, qsizetype(size)));
}
QString mountPoint(GDBusProxy *filesystem) {
    auto paths = cachedProperty(filesystem, "MountPoints");
    if (!paths || !g_variant_is_of_type(paths.get(), G_VARIANT_TYPE("aay")) || !g_variant_n_children(paths.get())) return {};
    Variant first(g_variant_get_child_value(paths.get(), 0), &g_variant_unref);
    return byteString(first.get());
}
struct Unref { void operator()(GDBusProxy *p) const { g_object_unref(p); } };
using Proxy = std::unique_ptr<GDBusProxy, Unref>;
Proxy interfaceOf(GDBusObject *object, const char *name) {
    return Proxy(G_DBUS_PROXY(g_dbus_object_get_interface(object, name)));
}
QStringList strings(GDBusProxy *proxy, const char *key) {
    const auto v = cachedProperty(proxy, key);
    QStringList result;
    if (v && g_variant_is_of_type(v.get(), G_VARIANT_TYPE_STRING_ARRAY)) {
        GVariantIter iter;
        const char *s;
        g_variant_iter_init(&iter, v.get());
        while (g_variant_iter_next(&iter, "&s", &s)) result.append(QString::fromUtf8(s));
    }
    return result;
}
// UDisks Block.ReadOnly describes the medium, not the flags of this mount.
bool readOnlyMount(const QString &path) {
    if (path.isEmpty()) return false;
#if GLIB_CHECK_VERSION(2, 84, 0)
    auto *entry = g_unix_mount_entry_at(QFile::encodeName(path).constData(), nullptr);
    if (!entry) return false;
    const bool ro = g_unix_mount_entry_is_readonly(entry);
    g_unix_mount_entry_free(entry);
#else
    auto *entry = g_unix_mount_at(QFile::encodeName(path).constData(), nullptr);
    if (!entry) return false;
    const bool ro = g_unix_mount_is_readonly(entry);
    g_unix_mount_free(entry);
#endif
    return ro;
}
QString remoteCode(GError *error) {
    if (!error) return {};
    gchar *name = g_dbus_error_get_remote_error(error);
    const QString code = QString::fromUtf8(name).section('.', -1);
    g_free(name);
    return code;
}
QString explain(const QString &code, const QString &fs) {
    if (code.startsWith("NotAuthorized") || code == "AccessDenied")
        return QStringLiteral("没有操作该卷的权限，请检查账户授权");
    if (code == "DeviceBusy") return QStringLiteral("磁盘正在使用中，请关闭相关文件或终端后再推出");
    if (code == "NotSupported") return QStringLiteral("不支持该文件系统或操作");
    if (code == "UnknownObject" || code == "NoReply" || code == "NotMounted")
        return QStringLiteral("连接已改变，请重新选择磁盘");
    if (code == "AlreadyMounted") return QStringLiteral("卷已挂载，请刷新后打开");
    if (code == "OptionNotPermitted") return QStringLiteral("此卷不允许使用所请求的挂载选项");
    if (fs == "ntfs") return QStringLiteral("NTFS 挂载失败。请在「磁盘与卷」中选择「检测 NTFS」。");
    return QStringLiteral("磁盘操作失败，请检查连接和文件系统状态");
}
}

class VolumeCatalog : public QObject {
    Q_OBJECT
public:
    explicit VolumeCatalog(QObject *parent) : QObject(parent) {
        retry.setSingleShot(true);
        update.setSingleShot(true);
        update.setInterval(75);
        connect(&retry, &QTimer::timeout, this, &VolumeCatalog::start);
        connect(&update, &QTimer::timeout, this, &VolumeCatalog::scan);
    }
    ~VolumeCatalog() override { reset(); }
    QSettings prefs{"Planux", "Storage"};
    bool automatic = prefs.value("autoMount", false).toBool();
    bool ready = false;
    QVariantList rows;
    QString busy, warning;
    QQueue<QString> queue;
    void start();
    void scan();
    void operate(StorageVolumes *view, const QString &id, bool eject);
    void ntfs(StorageVolumes *view, const QString &id, bool repair);
    void drain();
signals:
    void changed();
    void volumesChanged();
    void removed(const QString &path);
private:
    GDBusConnection *bus = nullptr;
    GDBusObjectManager *manager = nullptr;
    GCancellable *cancel = nullptr;
    QTimer retry, update;
    QByteArray serviceOwner;
    int delay = 500;
    quint64 generation = 0, serial = 0;
    QPointer<StorageVolumes> requester;
    QHash<QString, QString> systems;
    QPointer<QProcess> helper;
    using Done = std::function<void(QString,QString)>;
    void call(const QString &path, const char *iface, const char *method, Done done,
              const char *ntfsOptions = nullptr);
    void mountExternal(const QVariantMap &row, bool readOnly);
    void finish(QString error = {}, const QString &path = {}, const QString &notice = {});
    void inspect(const QVariantMap &row);
    void authorize(const QVariantMap &row);
    void unavailable();
    void reset();
    void attach();
    void schedule() { if (!update.isActive()) update.start(); }
    QVariantMap find(const QString &id) const {
        for (const auto &v : rows)
            if (v.toMap().value("id").toString() == id) return v.toMap();
        return {};
    }
    Proxy get(const QString &path, const char *iface) const {
        return Proxy(manager && !path.isEmpty() && path != "/" ?
            G_DBUS_PROXY(g_dbus_object_manager_get_interface(manager, path.toUtf8().constData(), iface)) : nullptr);
    }
};

void VolumeCatalog::reset() {
    ++generation;
    update.stop();
    queue.clear();
    if (helper) { helper->disconnect(this); helper->kill(); helper->deleteLater(); helper.clear(); }
    if (cancel) { g_cancellable_cancel(cancel); g_clear_object(&cancel); }
    if (manager) { g_signal_handlers_disconnect_by_data(manager, this); g_clear_object(&manager); }
    if (bus) {
        g_signal_handlers_disconnect_by_data(bus, this);
        g_dbus_connection_close(bus, nullptr, nullptr, nullptr);
        g_clear_object(&bus);
    }
}

void VolumeCatalog::unavailable() {
    if (retry.isActive()) return;
    const bool hadService = ready;
    ready = false;
    busy.clear();
    requester.clear();
    reset();
    retry.start(delay);
    delay = std::min(30000, delay * 2);
    if (hadService) emit volumesChanged();
    if (warning.isEmpty() || hadService) {
        warning = QStringLiteral("磁盘服务连接中断，正在自动重连");
        emit changed();
    }
}

struct Attempt { QPointer<VolumeCatalog> self; quint64 generation; };
void VolumeCatalog::start() {
    if (cancel || retry.isActive()) return;
    cancel = g_cancellable_new();
    gchar *address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    if (!address) { unavailable(); return; }
    const auto flags = GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
    g_dbus_connection_new_for_address(address, flags, nullptr, cancel,
        [](GObject *, GAsyncResult *result, gpointer data) {
            std::unique_ptr<Attempt> op(static_cast<Attempt *>(data));
            auto *conn = g_dbus_connection_new_for_address_finish(result, nullptr);
            auto *self = op->self.data();
            if (!self || op->generation != self->generation) { g_clear_object(&conn); return; }
            if (!conn) { self->unavailable(); return; }
            self->bus = conn;
            g_dbus_connection_set_exit_on_close(conn, FALSE);
            g_signal_connect(conn, "closed", G_CALLBACK(+[](GDBusConnection *, gboolean, GError *, gpointer data) {
                static_cast<VolumeCatalog *>(data)->unavailable();
            }), self);
            self->attach();
        }, new Attempt{this, generation});
    g_free(address);
}

void VolumeCatalog::attach() {
    g_dbus_object_manager_client_new(bus, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE, service, base,
        nullptr, nullptr, nullptr, cancel, [](GObject *, GAsyncResult *result, gpointer data) {
            std::unique_ptr<Attempt> op(static_cast<Attempt *>(data));
            auto *m = g_dbus_object_manager_client_new_finish(result, nullptr);
            auto *self = op->self.data();
            if (!self || op->generation != self->generation) { g_clear_object(&m); return; }
            if (!m) { self->unavailable(); return; }
            self->manager = m;
            const auto objectChanged = +[](GDBusObjectManager *, GDBusObject *, gpointer p) {
                static_cast<VolumeCatalog *>(p)->schedule();
            };
            const auto interfaceChanged = +[](GDBusObjectManager *, GDBusObject *, GDBusInterface *, gpointer p) {
                static_cast<VolumeCatalog *>(p)->schedule();
            };
            g_signal_connect(m, "object-added", G_CALLBACK(objectChanged), self);
            g_signal_connect(m, "object-removed", G_CALLBACK(objectChanged), self);
            g_signal_connect(m, "interface-added", G_CALLBACK(interfaceChanged), self);
            g_signal_connect(m, "interface-removed", G_CALLBACK(interfaceChanged), self);
            g_signal_connect(m, "interface-proxy-properties-changed", G_CALLBACK(+[](
                GDBusObjectManagerClient *, GDBusObjectProxy *, GDBusProxy *proxy, GVariant *, const gchar *const *, gpointer p) {
                const QByteArray name(g_dbus_proxy_get_interface_name(proxy));
                if (name == filesystemInterface || name == blockInterface || name == partitionInterface || name == driveInterface)
                    static_cast<VolumeCatalog *>(p)->schedule();
            }), self);
            g_signal_connect(m, "notify::name-owner", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer p) {
                static_cast<VolumeCatalog *>(p)->schedule();
            }), self);
            self->scan();
        }, new Attempt{this, generation});
}

void VolumeCatalog::scan() {
    if (!manager) return;
    auto *owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
    const QByteArray currentOwner(owner);
    g_free(owner);
    // Two name changes can coalesce into one scan. Treat a replacement as
    // a reconnect, never as a batch of new media or a pending click target.
    if (currentOwner.isEmpty() || (ready && currentOwner != serviceOwner)) {
        unavailable();
        return;
    }
    serviceOwner = currentOwner;
    update.stop();
    QVariantList next;
    GList *objects = g_dbus_object_manager_get_objects(manager);
    for (auto *node = objects; node; node = node->next) {
        auto *object = G_DBUS_OBJECT(node->data);
        auto block = interfaceOf(object, blockInterface);
        if (!block || boolProperty(block.get(), "HintIgnore") || stringProperty(block.get(), "IdUsage") != "filesystem") continue;
        auto fs = interfaceOf(object, filesystemInterface);
        const auto drivePath = stringProperty(block.get(), "Drive");
        auto drive = get(drivePath, driveInterface);
        if (!fs || !drive) continue;
        auto partition = interfaceOf(object, partitionInterface);
        const QString part = stringProperty(partition.get(), "Type");
        const QString mount = mountPoint(fs.get());
        const QString type = stringProperty(block.get(), "IdType");
        if (type == "squashfs" || PlanuxStorage::systemPartition(part, mount)) continue;
        const auto config = cachedProperty(block.get(), "Configuration");
        if (mount.isEmpty() && config && g_variant_n_children(config.get())) continue;
        const auto transport = stringProperty(drive.get(), "ConnectionBus");
        const bool removable = boolProperty(drive.get(), "MediaRemovable");
        const bool external = transport == "usb" || transport == "ieee1394" || transport == "thunderbolt"
            || removable || boolProperty(drive.get(), "Removable");
        const auto speed = cachedProperty(drive.get(), "RotationRate");
        const int rpm = speed && g_variant_is_of_type(speed.get(), G_VARIANT_TYPE_INT32) ? g_variant_get_int32(speed.get()) : -1;
        const auto kind = PlanuxStorage::kind(transport, strings(drive.get(),"MediaCompatibility"), external, removable, rpm);
        const auto device = cachedProperty(block.get(), "PreferredDevice");
        const auto path = byteString(device.get());
        const auto size = cachedProperty(block.get(), "Size");
        const qulonglong bytes = size && g_variant_is_of_type(size.get(), G_VARIANT_TYPE_UINT64) ? g_variant_get_uint64(size.get()) : 0;
        auto label = stringProperty(block.get(), "HintName");
        if (label.isEmpty()) label = stringProperty(block.get(), "IdLabel");
        label = label.simplified().left(96);
        if (label.isEmpty()) label = kind + " " + QLocale().formattedDataSize(bytes);
        const QString blockPath = QString::fromUtf8(g_dbus_object_get_object_path(object));
        // A newly inserted disk can reuse /dev/sdX. Never resume an old click on it.
        auto *token = static_cast<quint64 *>(g_object_get_data(G_OBJECT(block.get()), "planux-generation"));
        if (!token) {
            token = g_new(quint64, 1);
            *token = ++serial;
            g_object_set_data_full(G_OBJECT(block.get()), "planux-generation", token, g_free);
        }
        const auto uuid = stringProperty(block.get(), "IdUUID");
        const auto id = blockPath + "#" + QString::number(*token) + "#" + uuid;
        const bool power = boolProperty(drive.get(), "CanPowerOff");
        const bool eject = boolProperty(drive.get(), "Ejectable");
        const bool system = boolProperty(block.get(), "HintSystem");
        QString diskSequence;
        if (type=="ntfs" && external && !system && partition && config && !g_variant_n_children(config.get())) {
            const auto dev = cachedProperty(block.get(),"DeviceNumber");
            if (dev && g_variant_is_of_type(dev.get(),G_VARIANT_TYPE_UINT64)) {
                const auto n = g_variant_get_uint64(dev.get());
                QFile seq(QStringLiteral("/sys/dev/block/%1:%2/../diskseq").arg(major(n)).arg(minor(n)));
                if (seq.open(QIODevice::ReadOnly)) diskSequence=QString::fromLatin1(seq.readLine(32).trimmed());
            }
        }
        const auto os = systems.value(id, PlanuxStorage::linuxRoot(part) ? QStringLiteral("Linux 根分区") : QString());
        next << QVariantMap{{"id",id},{"object",blockPath},{"drive",drivePath},{"device",path},{"uuid",uuid},
            {"name",label},{"mountPoint",mount},{"mounted",!mount.isEmpty()},{"fileSystem",type},{"size",bytes},
            {"diskSequence",diskSequence},{"ntfsTools",diskSequence.toULongLong()!=0 && uuid.size()==16},
            {"external",external},{"system",system},{"kind",kind},{"os",os},{"model",stringProperty(drive.get(),"Model")},
            {"readOnly",boolProperty(block.get(),"ReadOnly") || readOnlyMount(mount)},{"hintAuto",boolProperty(block.get(),"HintAuto")},
            {"canPowerOff",power},{"driveEjectable",eject},
            {"canEject",external ? (!mount.isEmpty() || power || eject) : mount.startsWith("/run/media/")}};
    }
    g_list_free_full(objects, g_object_unref);
    std::sort(next.begin(), next.end(), [](const QVariant &a, const QVariant &b) {
        const auto x = a.toMap(), y = b.toMap();
        const int cmp = x["name"].toString().localeAwareCompare(y["name"].toString());
        return cmp ? cmp < 0 : x["device"].toString() < y["device"].toString();
    });
    const bool initial = !ready;
    ready = true;
    delay = 500;
    if (initial) warning.clear();
    if (!initial && rows == next) return;
    const auto old = rows;
    rows = next;
    QSet<QString> known, present, mounts;
    for (const auto &v : rows) {
        const auto row = v.toMap();
        mounts.insert(row.value("mountPoint").toString());
        present.insert(row.value("id").toString());
    }
    for (const auto &v : old) {
        const auto row = v.toMap();
        const auto id = row["id"].toString(), path = row["mountPoint"].toString();
        known.insert(id);
        if (!path.isEmpty() && !mounts.contains(path)) emit removed(path);
        if (!present.contains(id)) systems.remove(id);
    }
    // The first snapshot (including reconnect) is never an insertion event.
    for (const auto &v : rows) {
        const auto row = v.toMap();
        const auto id = row["id"].toString();
        if (!initial && automatic && !known.contains(id) && PlanuxStorage::eligible(row))
            queue.enqueue(id);
    }
    emit volumesChanged();
    emit changed();
    QTimer::singleShot(0, this, &VolumeCatalog::drain);
}

void VolumeCatalog::call(const QString &path, const char *iface, const char *method, Done done,
                         const char *ntfsOptions) {
    auto proxy = get(path, iface);
    if (!proxy) { done("UnknownObject", {}); return; }
    struct Request { QPointer<VolumeCatalog> self; quint64 generation; Done done; };
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    if (ntfsOptions) {
        g_variant_builder_add(&options, "{sv}", "fstype", g_variant_new_string("ntfs3"));
        g_variant_builder_add(&options, "{sv}", "options", g_variant_new_string(ntfsOptions));
    }
    if (!requester) g_variant_builder_add(&options, "{sv}", "auth.no_user_interaction", g_variant_new_boolean(TRUE));
    g_dbus_proxy_call(proxy.get(), method, g_variant_new("(a{sv})", &options),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 60000, cancel,
        [](GObject *src, GAsyncResult *res, gpointer data) {
            std::unique_ptr<Request> op(static_cast<Request *>(data));
            GError *error = nullptr;
            Variant reply(g_dbus_proxy_call_finish(G_DBUS_PROXY(src), res, &error), &g_variant_unref);
            QString value;
            if (reply && g_variant_is_of_type(reply.get(), G_VARIANT_TYPE("(s)"))) {
                const char *s;
                g_variant_get(reply.get(), "(&s)", &s);
                value = QString::fromUtf8(s);
            }
            auto code = remoteCode(error);
            if (!reply && code.isEmpty()) code = "NoReply";
            g_clear_error(&error);
            if (op->self && op->self->generation == op->generation) op->done(code, value);
        }, new Request{this,generation,std::move(done)});
}

// Inspections are opt-in (open or busy error), never part of background scans.
static void inspectPath(QObject *owner, const QString &mode, const QString &path,
                        std::function<void(QString)> done) {
    auto *p = new QProcess(owner);
    auto complete = [p, done](bool success) {
        p->disconnect();
        const auto text = success ? QString::fromUtf8(p->read(512)).simplified() : QString();
        p->deleteLater();
        done(text);
    };
    QObject::connect(p, &QProcess::finished, p, [complete](int code, QProcess::ExitStatus status) {
        complete(status == QProcess::NormalExit && code == 0);
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [complete](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) complete(false);
    });
    QTimer::singleShot(2500, p, &QProcess::kill);
    p->start("/usr/bin/python3", {"-I", "/usr/libexec/planux-volume-info", mode, path});
}

void VolumeCatalog::inspect(const QVariantMap &row) {
    const auto id = row["id"].toString(), path = row["mountPoint"].toString();
    if (systems.contains(id) || path.isEmpty()) return;
    systems.insert(id, row["os"].toString());
    inspectPath(this, "os", path, [this,id,path](const QString &os) {
        if (find(id).value("mountPoint").toString() != path || os.isEmpty()) return;
        systems.insert(id, os);
        schedule();
    });
}

void VolumeCatalog::finish(QString error, const QString &path, const QString &notice) {
    const auto view = requester;
    const auto id = busy;
    requester.clear();
    busy.clear();
    if (view) view->error_ = error.isEmpty() ? notice : error;
    else if (!error.isEmpty()) warning = error;
    schedule();
    emit changed();
    if (view && view->active() && !path.isEmpty() && error.isEmpty()) {
        auto row = find(id);
        row["mountPoint"] = path;
        inspect(row);
        emit view->openRequested(path);
    }
    QTimer::singleShot(0, this, &VolumeCatalog::drain);
}

void VolumeCatalog::drain() {
    if (!ready || !busy.isEmpty() || !automatic) return;
    while (!queue.isEmpty()) {
        const auto id = queue.dequeue();
        if (!PlanuxStorage::eligible(find(id))) continue;
        operate(nullptr, id, false);
        break;
    }
}

void VolumeCatalog::mountExternal(const QVariantMap &row, bool readOnly) {
    const auto id = row["id"].toString(), type = row["fileSystem"].toString();
    const char *options = type != "ntfs" ? nullptr :
        (readOnly ? "ro,iocharset=utf8" : "iocharset=utf8");
    call(row["object"].toString(), filesystemInterface, "Mount",
         [this,id,type,readOnly](QString code, QString mount) {
        scan();
        if (busy != id) return;
        const auto current = find(id);
        if (current.isEmpty()) { finish(explain("UnknownObject", type)); return; }
        // ntfs3 can reject a dirty volume for writing but permit a read-only
        // mount. Never force it, bypass authorization or retry a replaced disk.
        if (!readOnly && code == "Failed" && type == "ntfs" && requester && requester->active()
            && current["fileSystem"] == type && current["external"].toBool()
            && !current["system"].toBool() && !current["mounted"].toBool()) {
            mountExternal(current, true);
            return;
        }
        if (!code.isEmpty()) { finish(explain(code,type)); return; }
        if (!mount.startsWith('/')) { finish(explain("UnknownObject",type)); return; }
        finish({}, mount, readOnly && type=="ntfs" ?
            QStringLiteral("此 NTFS 卷已只读挂载。请在「磁盘与卷」中检测 NTFS。") : QString());
    }, options);
}

void VolumeCatalog::operate(StorageVolumes *view, const QString &id, bool eject) {
    if (!busy.isEmpty() || !ready || id.isEmpty()) return;
    scan();
    if (!ready || !busy.isEmpty()) return;
    const auto row = find(id);
    if (!view && !PlanuxStorage::eligible(row)) { QTimer::singleShot(0, this, &VolumeCatalog::drain); return; }
    requester = view;
    if (view) view->error_.clear();
    warning.clear();
    busy = id;
    if (row.isEmpty()) { finish(QStringLiteral("磁盘已断开连接")); return; }
    const auto object = row["object"].toString(), path = row["mountPoint"].toString();
    const auto type = row["fileSystem"].toString(), drive = row["drive"].toString();
    if (!eject && !path.isEmpty()) { finish({}, path); return; }
    emit changed();
    if (!eject) {
        if (!row["external"].toBool() || row["system"].toBool()) {
            if (view) authorize(row);
            else finish();
            return;
        }
        mountExternal(row, row["readOnly"].toBool());
        return;
    }
    if (!row["canEject"].toBool()) { finish(QStringLiteral("此卷不能推出")); return; }
    // Check hidden siblings too. Never cut power while another volume is mounted.
    call(object, filesystemInterface, "Unmount", [this,row,object,drive,id,path,type](QString code, QString) {
        if (code == "DeviceBusy" && !path.isEmpty()) {
            inspectPath(this, "busy", path, [this,id,type](QString apps) {
                if (busy != id) return;
                finish(apps.isEmpty() ? explain("DeviceBusy",type) :
                    QStringLiteral("正在使用此卷：%1。请关闭相关文件后再推出").arg(apps));
            });
            return;
        }
        if (!code.isEmpty() && code != "NotMounted") { finish(explain(code,type)); return; }
        scan();
        if (busy != id) return;
        if (find(id).value("drive").toString() != drive) { finish(); return; }
        if (!row["external"].toBool()) { finish(); return; }
        bool sibling = false;
        GList *objects = g_dbus_object_manager_get_objects(manager);
        for (auto *node = objects; node && !sibling; node = node->next) {
            auto *o = G_DBUS_OBJECT(node->data);
            if (QString::fromUtf8(g_dbus_object_get_object_path(o)) == object) continue;
            auto b = interfaceOf(o, blockInterface);
            if (!b || stringProperty(b.get(),"Drive") != drive) continue;
            auto fs = interfaceOf(o, filesystemInterface);
            sibling = fs && !mountPoint(fs.get()).isEmpty();
        }
        g_list_free_full(objects, g_object_unref);
        if (sibling) { finish(QStringLiteral("已卸载此卷，请先推出该硬盘上的其他卷再拔出设备")); return; }
        const char *method = row["driveEjectable"].toBool() ? "Eject" :
                             row["canPowerOff"].toBool() ? "PowerOff" : nullptr;
        if (!method) { finish(); return; }
        call(drive, driveInterface, method, [this](QString err, QString) {
            finish(err.isEmpty() ? QString() : explain(err,{}));
        });
    });
}

void VolumeCatalog::ntfs(StorageVolumes *view, const QString &id, bool repair) {
    if (!view) return;
    if (!ready || !view->active() || !busy.isEmpty() || id.isEmpty()) {
        emit view->ntfsFinished(id,busy.isEmpty() ? QStringLiteral("changed") : QStringLiteral("busy"));
        return;
    }
    scan();
    const auto row=find(id);
    if (!ready || !busy.isEmpty() || !row.value("ntfsTools").toBool() ||
        (repair && view->repairCandidate_!=id)) {
        emit view->ntfsFinished(id,QStringLiteral("changed"));
        return;
    }
    view->repairCandidate_.clear();
    view->error_.clear();
    warning.clear();
    busy=id;
    requester=view;
    const auto seq=row["diskSequence"].toString();
    // The root action owns the entire offline operation, including remount.
    // Never kill it halfway through a write on a bus or window disconnect.
    auto *p=new QProcess(this);
    const auto epoch=generation;
    auto done=[this,p,id,seq,epoch](bool success) {
        p->disconnect(this);
        p->deleteLater();
        if (generation!=epoch || busy!=id) return;
        auto result=success ? QString::fromLatin1(p->readAllStandardOutput().trimmed()) : QStringLiteral("cancelled");
        scan();
        if (generation!=epoch || busy!=id) return;
        if (find(id).value("diskSequence").toString()!=seq) result="changed";
        const auto view=requester;
        if (view && result=="dirty") view->repairCandidate_=id;
        finish();
        if (view) emit view->ntfsFinished(id,result);
    };
    connect(p,&QProcess::finished,this,[done](int code,QProcess::ExitStatus status) {
        done(code==0 && status==QProcess::NormalExit);
    });
    connect(p,&QProcess::errorOccurred,this,[done](QProcess::ProcessError err) {
        if (err==QProcess::FailedToStart) done(false);
    });
    p->start("/usr/bin/planux-admin",{repair ? "ntfs-repair" : "ntfs-check"});
    p->write(row["object"].toString().toUtf8()+"\n"+row["uuid"].toString().toUtf8()+"\n"+seq.toLatin1()+"\n");
    p->closeWriteChannel();
    emit changed();
}

void VolumeCatalog::authorize(const QVariantMap &row) {
    if (row["uuid"].toString().isEmpty() || !PlanuxStorage::knownFilesystem(row["fileSystem"].toString())) {
        finish(QStringLiteral("无法安全确认卷的身份或格式，未挂载此卷"));
        return;
    }
    const auto id = busy;
    auto *p = new QProcess(this);
    helper = p;
    auto complete = [this,p,id](bool ok) {
        p->disconnect(this);
        p->deleteLater();
        helper.clear();
        if (busy != id) return;
        const auto path = QString::fromUtf8(p->readAllStandardOutput());
        scan();
        if (busy != id) return;
        if (!ok || !path.startsWith("/run/media/") || find(id).isEmpty())
            finish(QStringLiteral("未挂载此卷，授权已取消或只读挂载失败"));
        else finish({},path);
    };
    connect(p, &QProcess::finished, this, [complete](int status,QProcess::ExitStatus exit) {
        complete(!status && exit == QProcess::NormalExit);
    });
    connect(p, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) complete(false);
    });
    p->start("/usr/bin/planux-admin", {"mount-readonly"});
    p->write(row["object"].toString().toUtf8() + "\n" + row["uuid"].toString().toUtf8() + "\n");
    p->closeWriteChannel();
    QTimer::singleShot(160000, p, &QProcess::kill);
}

StorageVolumes::StorageVolumes(QObject *parent) : QObject(parent) {
    static QPointer<VolumeCatalog> shared;
    if (!shared) shared = new VolumeCatalog(QCoreApplication::instance());
    catalog_ = shared;
    connect(catalog_, &VolumeCatalog::changed, this, &StorageVolumes::changed);
    connect(catalog_, &VolumeCatalog::volumesChanged, this, &StorageVolumes::volumesChanged);
    connect(catalog_, &VolumeCatalog::removed, this, &StorageVolumes::volumeUnavailable);
    // Wait for QML to bind active. A hidden Finder need not wake disks at login.
    QTimer::singleShot(0, this, [this] { if (active_ || autoMount()) catalog_->start(); });
}
bool StorageVolumes::available() const { return catalog_->ready; }
QVariantList StorageVolumes::volumes() const { return available() ? catalog_->rows : QVariantList{}; }
QString StorageVolumes::busyVolume() const { return catalog_->busy; }
QString StorageVolumes::errorMessage() const { return error_.isEmpty() ? catalog_->warning : error_; }
bool StorageVolumes::autoMount() const { return catalog_->automatic; }
void StorageVolumes::setActive(bool value) {
    if (active_ == value) return;
    active_ = value;
    if (value) catalog_->start();
    emit activeChanged();
}
void StorageVolumes::setAutoMount(bool value) {
    if (value == autoMount()) return;
    catalog_->prefs.setValue("autoMount", value);
    catalog_->prefs.sync();
    if (catalog_->prefs.status() != QSettings::NoError) {
        error_ = QStringLiteral("无法保存自动挂载偏好");
    } else {
        catalog_->automatic = value;
        if (value) catalog_->start();
        else catalog_->queue.clear();
    }
    emit catalog_->changed();
}
void StorageVolumes::refresh() { catalog_->start(); catalog_->scan(); }
void StorageVolumes::openVolume(const QString &id) { catalog_->operate(this,id,false); }
void StorageVolumes::ejectVolume(const QString &id) { catalog_->operate(this,id,true); }
void StorageVolumes::checkNtfs(const QString &id) { catalog_->ntfs(this,id,false); }
void StorageVolumes::repairNtfs(const QString &id) { catalog_->ntfs(this,id,true); }
void StorageVolumes::dismissError() { error_.clear(); catalog_->warning.clear(); emit catalog_->changed(); }

#include "PlanuxStorage.moc"
