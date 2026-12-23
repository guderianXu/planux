// Separate, parameterless planux-admin actions. The caller supplies only
// UDisks identity, never a command, device path, user or mount option.
#include "NtfsHealth.h"
#include "VolumePolicy.h"
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QtEndian>
#include <fcntl.h>
#include <linux/fs.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#undef signals
#include <gio/gio.h>

namespace {
#ifdef PLANUX_NTFS_REPAIR
constexpr bool repair = true;
#else
constexpr bool repair = false;
#endif

// All proxies and cached properties belong to this single-use helper.
GVariant *property(GDBusProxy *p, const char *key, const GVariantType *type) {
    auto *v = p ? g_dbus_proxy_get_cached_property(p,key) : nullptr;
    return v && g_variant_is_of_type(v,type) ? v : nullptr;
}
QByteArray string(GDBusProxy *p, const char *key) {
    auto *v = property(p,key,G_VARIANT_TYPE_STRING);
    return v ? QByteArray(g_variant_get_string(v,nullptr)) : QByteArray();
}
bool flag(GDBusProxy *p, const char *key, bool expected) {
    auto *v = property(p,key,G_VARIANT_TYPE_BOOLEAN);
    return v && bool(g_variant_get_boolean(v))==expected;
}
bool sameDisk(int fd, quint64 seq, const QByteArray &uuid, dev_t number) {
    struct stat st{};
    quint64 disk=0;
    char boot[512];
    return fd>=0 && !fstat(fd,&st) && S_ISBLK(st.st_mode) && st.st_rdev==number &&
           !ioctl(fd,BLKGETDISKSEQ,&disk) && disk==seq &&
           pread(fd,boot,sizeof boot,0)==sizeof boot && !memcmp(boot+3,"NTFS    ",8) &&
           QByteArray::number(qFromLittleEndian<quint64>(boot+72),16).rightJustified(16,'0').toUpper()==uuid;
}
int report(const char *status) {
    puts(status);
    return 0;
}
const char *description(NtfsHealth state) {
    switch (state) {
    case Healthy: return "clean";
    case Dirty: return "dirty";
    case Hibernated: return "hibernated";
    case JournalPending: return "journal";
    case NeedsWindows: return "windows";
    default: return "unreadable";
    }
}
bool fix(const QString &path, const QString &mode) {
    QProcess tool;
    QProcessEnvironment env;
    env.insert("LC_ALL","C");
    env.insert("PATH","/usr/bin:/bin");
    tool.setProcessEnvironment(env);
    tool.setStandardInputFile(QProcess::nullDevice());
    tool.start("/usr/bin/ntfsfix",{mode,path});
    return tool.waitForFinished(-1) && tool.exitStatus()==QProcess::NormalExit &&
           tool.exitCode()==0 && tool.readAllStandardError().isEmpty() &&
           !tool.readAllStandardOutput().contains("FAILED");
}
}

int main(int argc, char **) {
    if (argc!=1 || getuid() || geteuid()) return 1;
    bool ok=false;
    const auto uid=qEnvironmentVariable("SUDO_UID").toUInt(&ok);
    auto *user=ok && uid ? getpwuid(uid) : nullptr;
    if (!user || qgetenv("SUDO_USER")!=user->pw_name) return 1;
    const QByteArray account(user->pw_name);
    QFile input;
    if (!input.open(stdin,QIODevice::ReadOnly)) return 1;
    const auto object=input.readLine(180).trimmed();
    const auto uuid=input.readLine(32).trimmed().toUpper();
    const auto seq=input.readLine(32).trimmed().toULongLong();
    if (!seq || !QRegularExpression("\\A/org/freedesktop/UDisks2/block_devices/[A-Za-z0-9_]+\\z").match(QString::fromLatin1(object)).hasMatch()
        || !QRegularExpression("\\A[0-9A-F]{16}\\z").match(QString::fromLatin1(uuid)).hasMatch()) return 1;
    auto *manager=g_dbus_object_manager_client_new_for_bus_sync(G_BUS_TYPE_SYSTEM,
        G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,"org.freedesktop.UDisks2",
        "/org/freedesktop/UDisks2",nullptr,nullptr,nullptr,nullptr,nullptr);
    if (!manager) return report("changed");
    auto get=[manager](const char *name, const char *iface) {
        return G_DBUS_PROXY(g_dbus_object_manager_get_interface(manager,name,iface));
    };
    auto *block=get(object,"org.freedesktop.UDisks2.Block");
    auto *part=get(object,"org.freedesktop.UDisks2.Partition");
    auto *fs=get(object,"org.freedesktop.UDisks2.Filesystem");
    auto *drivePath=property(block,"Drive",G_VARIANT_TYPE_OBJECT_PATH);
    auto *drive=drivePath ? get(g_variant_get_string(drivePath,nullptr),"org.freedesktop.UDisks2.Drive") : nullptr;
    auto *config=property(block,"Configuration",G_VARIANT_TYPE("a(sa{sv})"));
    auto *dev=property(block,"Device",G_VARIANT_TYPE_BYTESTRING);
    auto *devnum=property(block,"DeviceNumber",G_VARIANT_TYPE_UINT64);
    auto *points=property(fs,"MountPoints",G_VARIANT_TYPE("aay"));
    const auto bus=string(drive,"ConnectionBus");
    if (!drive || !part || !dev || !devnum || !points || !config || g_variant_n_children(config) ||
        !flag(block,"HintIgnore",false) || !flag(block,"HintSystem",false) ||
        (bus!="usb" && bus!="ieee1394" && bus!="thunderbolt" &&
         !flag(drive,"Removable",true) && !flag(drive,"MediaRemovable",true)) ||
        string(block,"IdUUID").toUpper()!=uuid || string(block,"IdUsage")!="filesystem" ||
        string(block,"IdType")!="ntfs" || string(part,"Type").isEmpty() ||
        PlanuxStorage::systemPartition(QString::fromLatin1(string(part,"Type")),{}))
        return report("protected");
    if (!flag(block,"ReadOnly",false)) return report("locked");
    const QByteArray device(g_variant_get_bytestring(dev));
    const dev_t number=g_variant_get_uint64(devnum);
    int fd=open(device.constData(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (!sameDisk(fd,seq,uuid,number)) return report("changed");
    if (flock(fd,LOCK_EX|LOCK_NB)) return report("busy");
    const bool mounted=g_variant_n_children(points)>0;
    bool readOnly=false;
    if (mounted) {
        const auto *path=g_variant_get_bytestring(g_variant_get_child_value(points,0));
        struct stat st{};
        struct statvfs flags{};
        if (g_variant_n_children(points)!=1 || !QByteArray(path).startsWith("/run/media/"+account+"/") ||
            stat(path,&st) || st.st_dev!=number || statvfs(path,&flags)) return report("protected");
        readOnly=flags.f_flag & ST_RDONLY;
        if (repair && !readOnly) return report("changed");
    }
    QByteArray mountedAt;
    auto call=[&](const char *method, const char *options) {
        GVariantBuilder b;
        g_variant_builder_init(&b,G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&b,"{sv}","auth.no_user_interaction",g_variant_new_boolean(TRUE));
        if (options) {
            g_variant_builder_add(&b,"{sv}","as-user",g_variant_new_string(account));
            g_variant_builder_add(&b,"{sv}","fstype",g_variant_new_string("ntfs3"));
            g_variant_builder_add(&b,"{sv}","options",g_variant_new_string(options));
        }
        auto *reply=g_dbus_proxy_call_sync(fs,method,g_variant_new("(a{sv})",&b),
            G_DBUS_CALL_FLAGS_NO_AUTO_START,60000,nullptr,nullptr);
        if (!reply) return false;
        if (options && g_variant_is_of_type(reply,G_VARIANT_TYPE("(s)"))) {
            const char *path=nullptr;
            g_variant_get(reply,"(&s)",&path);
            mountedAt=path;
        }
        g_variant_unref(reply);
        return true;
    };
    // A read-only mounted volume is stable. Never inspect a writable mount
    // concurrently, nor attempt a forced unmount if an application is using it.
    const bool detach=mounted && (repair || !readOnly);
    if (detach && !call("Unmount",nullptr)) return report("busy");
    const int access=detach || !mounted ? O_EXCL : 0;
    int pinned=open(device.constData(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|access);
    if (pinned<0) return report("busy");
    if (!sameDisk(pinned,seq,uuid,number)) return report("changed");
    const auto path=QByteArray("/proc/")+QByteArray::number(getpid())+"/fd/"+QByteArray::number(pinned);
    auto state=inspectNtfs(path);
    const char *status=description(state);
    if (repair && state==Dirty) {
        if (!fix(QString::fromLatin1(path),"-n") || !sameDisk(pinned,seq,uuid,number) ||
            !fix(QString::fromLatin1(path),"-d") || fsync(pinned) ||
            (state=inspectNtfs(path))!=Healthy) {
            state=Unreadable;
            status="failed";
        } else status="repaired";
    }
    close(pinned);
    if (!sameDisk(fd,seq,uuid,number)) return report("changed");
    if (detach || (repair && state==Healthy)) {
        const bool rw=state==Healthy;
        if (!call("Mount",rw ? "iocharset=utf8" : "ro,iocharset=utf8")) {
            if (rw && sameDisk(fd,seq,uuid,number) && call("Mount","ro,iocharset=utf8")) return report("readonly");
            return report("unmounted");
        }
        struct stat st{};
        struct statvfs flags{};
        if (mountedAt.isEmpty() || stat(mountedAt,&st) || st.st_dev!=number ||
            statvfs(mountedAt,&flags) || !sameDisk(fd,seq,uuid,number)) return report("changed");
        if (rw && (flags.f_flag & ST_RDONLY)) return report("readonly");
    }
    return report(status);
}
