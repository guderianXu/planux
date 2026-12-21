#pragma once
#include <QStringList>
#include <QVariantMap>

namespace PlanuxStorage {
inline bool systemPartition(QString type, const QString &mount)
{
    type = type.toLower();
    // EFI, MSR, Windows recovery, BIOS boot, XBOOTLDR and legacy hidden types.
    static const QStringList protectedTypes = {
        "c12a7328-f81f-11d2-ba4b-00a0c93ec93b", "e3c9e316-0b5c-4db8-817d-f92df00215ae",
        "de94bba4-06d1-4d40-a16a-bfd50179d6ac", "21686148-6449-6e6f-744e-656564454649",
        "bc13c2ff-59e6-4262-a352-b275fd6f7172", "0xef", "0x27", "0x12", "0x17", "0x1b", "0x1c", "0x1e"
    };
    if (protectedTypes.contains(type)) return true;
    return !mount.isEmpty() && !mount.startsWith("/media/") &&
           !mount.startsWith("/run/media/") && !mount.startsWith("/mnt/");
}

inline bool knownFilesystem(const QString &fs)
{
    static const QStringList types = {"vfat", "ntfs", "exfat", "ext2", "ext3", "ext4", "xfs", "btrfs"};
    return types.contains(fs);
}

inline bool linuxRoot(const QString &type)
{
    return type.compare("4f68bce3-e8cd-4db1-96e7-fbcaf984b709", Qt::CaseInsensitive) == 0 ||
           type.compare("44479540-f297-41b2-9af7-d131d5f0458a", Qt::CaseInsensitive) == 0;
}

inline QString kind(const QString &bus, const QStringList &media, bool external,
                    bool removable, int rotation)
{
    for (const auto &name : media)
        if (name.startsWith("flash_sd") || name == "flash_mmc") return QStringLiteral("存储卡");
    if (bus == "usb" && removable && rotation <= 0) return QStringLiteral("USB 移动存储");
    if (rotation > 0) return external ? QStringLiteral("外接机械硬盘") : QStringLiteral("内置机械硬盘");
    if (rotation == 0) return external ? QStringLiteral("外接固态硬盘") : QStringLiteral("内置固态硬盘");
    return external ? QStringLiteral("外接磁盘") : QStringLiteral("内置磁盘");
}

inline bool eligible(const QVariantMap &v)
{
    return v.value("external").toBool() && v.value("hintAuto").toBool()
        && !v.value("system").toBool() && !v.value("mounted").toBool()
        && v.value("os").toString().isEmpty() && knownFilesystem(v.value("fileSystem").toString());
}
}
