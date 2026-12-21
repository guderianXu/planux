"""Private first-boot installer. The Qt process can select only a scanned disk and plan."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import uuid

MIB = 1024 ** 2
ESP = 512
MIN_ROOT = 12 * 1024
MEDIA = Path("/usr/share/planux/install-kernel.efi")
MENU = Path("/usr/share/planux/boot-menu")
LOADER = r"\EFI\Planux\refind_x64.efi"
EFIVARS = Path("/sys/firmware/efi/efivars")
ESP_TYPE = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
ROOT_TYPE = "0fc63daf-8483-4772-8e79-3d69d8477de4"
DISK = re.compile(r"(?:sd[a-z]+|vd[a-z]+|nvme\d+n\d+|mmcblk\d+)")
STALE = "磁盘状态已变化，请重新扫描并确认。"


class Refused(Exception):
    pass


def require(condition, reason=STALE):
    if not condition:
        raise Refused(reason)


def run(*args, script=None):
    result = subprocess.run(args, input=script, capture_output=True, text=True, errors="replace")
    if result.returncode:
        print(args[0], result.stderr[-1200:], file=sys.stderr, flush=True)
        raise Refused(f"{args[0]} 执行失败，请检查磁盘和固件设置。")
    return result.stdout


def volume(mib):
    return f"{mib / 1024:.2f} GiB" if mib >= 1024 else f"{mib} MiB"


def table_for(name):
    table = json.loads(run("sfdisk", "--json", "/dev/" + name))["partitiontable"]
    require(table["device"] == "/dev/" + name and table["unit"] == "sectors")
    return table


def free_extents(table, sector, capacity):
    """Return complete, MiB-aligned gaps between GPT entries, end exclusive."""
    require(table["label"] == "gpt" and table["sectorsize"] == sector)
    unit = MIB // sector
    cursor, limit = table["firstlba"], table["lastlba"] + 1
    require(0 < cursor < limit < capacity // sector)
    spaces = []
    for part in sorted(table["partitions"], key=lambda p: p["start"]) + [{"start": limit, "size": 0}]:
        start, stop = part["start"], part["start"] + part["size"]
        require(cursor <= start <= stop <= limit)
        first = (cursor + unit - 1) // unit
        size = start // unit - first
        if size >= ESP + MIN_ROOT:
            spaces.append({"start": first, "size": size, "text": f"从 {volume(first)} 开始 · 可用 {volume(size)}"})
        cursor = stop
    return spaces


def root_disk():
    dev = os.stat("/").st_dev
    node = Path(f"/sys/dev/block/{os.major(dev)}:{os.minor(dev)}").resolve(strict=True)
    require((node / "partition").is_file() and (Path("/sys/class/block") / node.parent.name).resolve(strict=True) == node.parent,
            "无法识别启动介质，已禁止写入磁盘。")
    return node.parent.name


def identity(name):
    node = Path("/sys/class/block") / name
    dev = os.stat("/dev/" + name, follow_symlinks=False)
    require(stat.S_ISBLK(dev.st_mode) and dev.st_rdev != 0)
    require((node / "dev").read_text().strip() == f"{os.major(dev.st_rdev)}:{os.minor(dev.st_rdev)}")
    require(not any((node / "holders").iterdir()))
    return dev.st_rdev


# Partition type describes a role, not proof that an OS is installed.
PARTITION_ROLES = {
    ESP_TYPE: ("EFI 启动分区", "多系统可共用启动文件"),
    "e3c9e316-0b5c-4db8-817d-f92df00215ae": ("Microsoft 保留分区", "Windows 磁盘管理（MSR）"),
    "de94bba4-06d1-4d40-a16a-bfd50179d6ac": ("Windows 恢复分区", "系统修复（WinRE）"),
    "21686148-6449-6e6f-744e-656564454649": ("BIOS 引导分区", "存放传统 BIOS 启动程序"),
    "bc13c2ff-59e6-4262-a352-b275fd6f7172": ("Linux 启动分区", "存放内核和启动文件（/boot）"),
    "933ac7e1-2eb4-4f13-b844-0e14e2aef915": ("Linux 用户目录", "存放个人文件和设置（/home）"),
    "4d21b016-b534-45c2-a9fb-5c16e091fd2d": ("Linux 系统数据", "存放日志、缓存和服务数据（/var）"),
    "0657fd6d-a4ab-43c4-84e5-0933c84b4f4f": ("Linux 交换分区", "虚拟内存与休眠"),
    "e6d6d379-f507-44c2-a23c-238f2a3df928": ("Linux LVM 物理卷", "内部逻辑卷未展开"),
    "a19d880f-05fc-4d3b-a006-743f0f84911e": ("Linux RAID 成员", "属于磁盘阵列，未组装"),
}
TYPE_ALIASES = {
    "0xef": ESP_TYPE,
    "0x82": "0657fd6d-a4ab-43c4-84e5-0933c84b4f4f",
    "0x8e": "e6d6d379-f507-44c2-a23c-238f2a3df928",
    "0xfd": "a19d880f-05fc-4d3b-a006-743f0f84911e",
}
LINUX_ROOT_TYPES = {
    "44479540-f297-41b2-9af7-d131d5f0458a",  # x86
    "4f68bce3-e8cd-4db1-96e7-fbcaf984b709",  # x86-64
    "b921b045-1df0-41c3-af44-4c6f280d3fae",  # ARM64
}
# Read-only mounts in the installer's private namespace. Suppress journal
# recovery explicitly on filesystems where a read-only mount can replay it.
PROBE_FS = {
    "ntfs": ("ntfs3", "nocase"),
    "ext2": ("ext4", "noload"), "ext3": ("ext4", "noload"), "ext4": ("ext4", "noload"),
    "xfs": ("xfs", "norecovery,nouuid"),
    "btrfs": ("btrfs", "rescue=nologreplay,subvolid=5"),
}


def display_text(value, length=48):
    return " ".join("".join(c if c.isprintable() else " " for c in value or "").split())[:length]


def system_files(root, fs):
    """Only inspect known paths. Never run or source files from another OS."""
    if fs == "ntfs":
        win = root / "Windows/System32"
        if (win / "ntoskrnl.exe").is_file() and (win / "config/SYSTEM").is_file():
            return "Windows", "Windows"
        return None
    roots = [root]
    if fs == "btrfs":
        roots.extend([root / "@", root / "root", root / "@rootfs"])
    for base in roots:
        if not (base / "etc").is_dir() or not (base / "usr").is_dir():
            continue
        if (base / "bin/planux-sh").is_file() and (base / "usr/libexec/planux-greeter").is_file():
            return "Linux", "Planux"
        if not ((base / "etc/fstab").is_file() or (base / "usr/lib/systemd/systemd").is_file()
                or (base / "sbin/init").is_file()):
            continue
        # /etc/os-release often links to /usr/lib/os-release. nosymfollow
        # prevents a link on the volume from reaching the live system.
        for location in ("usr/lib/os-release", "etc/os-release"):
            path = base / location
            if not path.is_file() or path.is_symlink():
                continue
            with path.open("rb") as release:
                lines = release.read(8192).decode("utf-8", "replace").splitlines()
            fields = {}
            for line in lines:
                key, _, value = line.partition("=")
                if key in ("PRETTY_NAME", "NAME", "ID"):
                    fields[key] = display_text(value.strip().strip("\"'"))
            name = fields.get("PRETTY_NAME") or fields.get("NAME") or fields.get("ID")
            if name:
                return "Linux", name
        if (base / "etc/fstab").is_file() and (base / "usr/lib/systemd/systemd").is_file():
            return "Linux", "Linux"
    return None


def probe_system(part):
    fs = part["fs"]
    driver, options = PROBE_FS[fs]
    # No external mount helpers, executable files, device nodes or symlinks.
    directory = tempfile.mkdtemp(prefix="planux-probe-", dir="/run")
    try:
        flags = "ro,nodev,nosuid,noexec,nosymfollow," + options
        try:
            run("mount", "-i", "-t", driver, "-o", flags, "/dev/" + part["name"], directory)
        except Refused:
            return None, False
        try:
            root = Path(directory)
            if not os.statvfs(root).f_flag & os.ST_RDONLY:
                return None, False
            return system_files(root, fs), True
        except OSError:
            return None, False
        finally:
            run("umount", directory)
    finally:
        # Never recursively clean up a mount if detaching it fails.
        if not os.path.ismount(directory):
            os.rmdir(directory)


def describe_partition(part):
    fs, kind = part["fs"], part["kind"]
    kind = TYPE_ALIASES.get(kind, kind)
    family = system = ""
    if fs in ("bitlocker", "crypto_luks"):
        role = "BitLocker 加密卷" if fs == "bitlocker" else "LUKS 加密卷"
        detail = "未解锁，内容未知"
    elif fs in ("lvm2_member", "linux_raid_member", "swap"):
        alias = {"lvm2_member": "0x8e", "linux_raid_member": "0xfd", "swap": "0x82"}[fs]
        role, detail = PARTITION_ROLES[TYPE_ALIASES[alias]]
    elif kind == "0x27":
        role, detail = "恢复分区", "用于系统修复或厂商恢复"
    elif kind in PARTITION_ROLES:
        role, detail = PARTITION_ROLES[kind]
    elif fs in PROBE_FS:
        found, readable = probe_system(part)
        if found:
            family, system = found
            role = "Windows 系统分区" if family == "Windows" else "Linux 系统分区"
            detail = "Windows 系统文件" if family == "Windows" else system + "  ·  根目录 /"
        elif kind in LINUX_ROOT_TYPES:
            role, detail = "Linux 根分区", "分区表标为根目录，未确认已安装的系统"
        else:
            role = fs.upper() + " 分区"
            detail = "未发现系统文件，用途未确认" if readable else "无法只读检查，系统和用途未确认"
    elif kind in LINUX_ROOT_TYPES:
        role, detail = "Linux 根分区", "分区表标为根目录，未确认已安装的系统"
    elif fs in ("vfat", "exfat", "fat32"):
        role, detail = "数据分区", "文件存储"
    else:
        role, detail = "用途未确认", "未识别文件系统或不支持检查"
    return dict(name=part["name"], fs=fs.upper() or "未识别格式", size=part["size"], label=part["label"],
                start=part.get("start"), mib=part.get("mib"),
                role=role, detail=detail, family=family, system=system,
                boot=kind in (ESP_TYPE, "21686148-6449-6e6f-744e-656564454649", "bc13c2ff-59e6-4262-a352-b275fd6f7172"))


def inspect_disk(row, source):
    name = row["name"]
    if row["type"] != "disk" or not DISK.fullmatch(name) or name == source:
        return None
    if row["rm"] or row["ro"] or row["tran"] == "usb" or row["log-sec"] not in (512, 4096):
        return None
    node = Path("/sys/class/block") / name
    if re.search(r"/usb\d+/", str(node.resolve(strict=True))):
        return None
    parts = row.get("children", [])
    if any(p["type"] != "part" or p.get("children") for p in parts):
        return None
    if any(p["ro"] or any(p["mountpoints"] or []) for p in [row] + parts):
        return None
    if row["size"] // MIB < MIN_ROOT + ESP + 2:
        return None
    dev = identity(name)
    part_names = {p["name"] for p in parts}
    require(part_names == {p.parent.name for p in node.glob("*/partition")})
    devices = {dev} | {identity(p) for p in part_names}
    mounted = {line.split()[2] for line in Path("/proc/self/mountinfo").read_text().splitlines()}
    require(all(f"{os.major(d)}:{os.minor(d)}" not in mounted for d in devices))
    for line in Path("/proc/swaps").read_text().splitlines()[1:]:
        path = line.split()[0]
        if path.startswith("/dev/"):
            require(os.stat(path).st_rdev not in devices)
    sector = row["log-sec"]
    table, spaces = None, []
    blank = not parts and not row["pttype"] and not row["fstype"]
    if row["pttype"] == "gpt":
        table = table_for(name)
        require({p["node"] for p in table["partitions"]} == {"/dev/" + n for n in part_names})
        spaces = free_extents(table, sector, row["size"])
    elif blank:
        # Missing signatures do not prove the disk contains no data. A new
        # table needs the same explicit confirmation as a whole-disk erase.
        available = row["size"] // MIB - 2
        spaces = [{"start": 1, "size": available, "text": f"新建 GPT 分区表 · 可用 {volume(available)}"}]
    entries = {p["node"]: p for p in table["partitions"]} if table else {}
    layout = []
    for part in parts:
        entry = entries.get("/dev/" + part["name"], {})
        layout.append(dict(name=part["name"], size=volume(part["size"] // MIB),
                           start=entry["start"] * sector / MIB if entry else None, mib=part["size"] / MIB,
                           fs=(part["fstype"] or "").lower(),
                           kind=(entry.get("type") or part.get("parttype") or "").lower(),
                           label=display_text(part.get("label") or part.get("partlabel") or entry.get("name"))))
    return dict(name=name, model=(row["model"] or name).strip(), serial=row["serial"] or "",
                size=row["size"], capacity=volume(row["size"] // MIB), sector=sector,
                seq=int((node / "diskseq").read_text()), dev=dev, table=table, spaces=spaces,
                layout=layout, blank=blank, scheme=row["pttype"] or row["fstype"] or "未识别分区表")


def scan():
    source = root_disk()
    columns = "NAME,TYPE,MODEL,SERIAL,SIZE,LOG-SEC,TRAN,RM,RO,PTTYPE,FSTYPE,MOUNTPOINTS,PARTTYPE,PARTLABEL,LABEL"
    rows = json.loads(run("lsblk", "--bytes", "--json", "--tree", "--output", columns))["blockdevices"]
    disks = {}
    for row in rows:
        try:
            disk = inspect_disk(row, source)
            if disk:
                disks[disk["name"]] = disk
        except (OSError, Refused, ValueError, KeyError, TypeError) as exc:
            print("Skipping disk:", exc, file=sys.stderr)
    return disks


def removal_entries(disk, names):
    require(isinstance(names, list) and all(isinstance(n, str) for n in names))
    if not names:
        return []
    table = disk["table"]
    require(table and table["label"] == "gpt", "仅支持删除 GPT 磁盘上的分区。")
    entries = {p["node"]: p for p in table["partitions"]}
    require(len(names) == len(set(names)) and all("/dev/" + n in entries for n in names))
    return [entries["/dev/" + n] for n in names]


def planned_spaces(disk, names):
    removed = removal_entries(disk, names)
    if not removed:
        return disk["spaces"]
    table = disk["table"]
    kept = [p for p in table["partitions"] if p not in removed]
    return free_extents(dict(table, partitions=kept), disk["sector"], disk["size"])


def plan(disk, mode, gap=0, gib=0, *, remove=None):
    require(mode in ("erase", "alongside", "custom"), "请选择安装方式。")
    remove = [] if remove is None else remove
    require(isinstance(remove, list) and (not remove or mode == "custom"),
            "已标记删除分区，请使用自定义分区。")
    if mode == "erase":
        offset, available = 1, disk["size"] // MIB - 2
    else:
        require(disk["table"] is not None or (mode == "custom" and disk["blank"]),
                "保留现有分区需要有效的 GPT 分区表。")
        spaces = planned_spaces(disk, remove)
        require(spaces, "需要至少 12.5 GiB 连续 GPT 未分配空间。")
        require(type(gap) is int and 0 <= gap < len(spaces))
        chosen = spaces[gap] if mode == "custom" else max(spaces, key=lambda s: s["size"])
        offset, available = chosen["start"], chosen["size"]
    size = available - ESP
    if mode == "custom":
        require(type(gib) is int and MIN_ROOT <= gib * 1024 <= size, "请在所选空闲区域内设置系统分区大小。")
        size = gib * 1024
    require(size >= MIN_ROOT, "系统分区至少需要 12 GiB。")
    return dict(mode=mode, remove=remove, initialize=mode == "erase" or disk["blank"],
                offset=offset, root=size, remaining=available - ESP - size,
                espId=str(uuid.uuid4()), rootId=str(uuid.uuid4()))


def partition_script(disk, spec):
    sectors = MIB // disk["sector"]
    lines = ["label: gpt", ""] if spec["initialize"] else []
    for start, size, kind, uid, label in (
        (spec["offset"], ESP, ESP_TYPE, spec["espId"], "Planux-EFI"),
        (spec["offset"] + ESP, spec["root"], ROOT_TYPE, spec["rootId"], "Planux-Root"),
    ):
        lines.append(f'start={start * sectors}, size={size * sectors}, type={kind}, uuid={uid}, name="{label}"')
    return "\n".join(lines) + "\n"


def check_disk(disk):
    name = disk["name"]
    require(identity(name) == disk["dev"] and name != root_disk())
    require(int((Path("/sys/class/block") / name / "diskseq").read_text()) == disk["seq"])


def partition_nodes(disk, spec, table):
    name = disk["name"]
    require(table["label"] == "gpt" and table["sectorsize"] == disk["sector"])
    entries = table["partitions"]
    if not spec["initialize"]:
        previous = disk["table"]
        removed = removal_entries(disk, spec["remove"])
        kept = [p for p in previous["partitions"] if p not in removed]
        require(table["id"] == previous["id"] and len(entries) == len(kept) + 2)
        require(all(p in entries for p in kept))
        require(not {p["uuid"].lower() for p in removed} & {p["uuid"].lower() for p in entries})
    else:
        require(len(entries) == 2)
    result = []
    for guid, kind, start, length in (
        (spec["espId"], ESP_TYPE, spec["offset"], ESP),
        (spec["rootId"], ROOT_TYPE, spec["offset"] + ESP, spec["root"]),
    ):
        match = [p for p in entries if p["uuid"].lower() == guid]
        require(len(match) == 1)
        p = match[0]
        require(p["type"].lower() == kind and p["start"] * disk["sector"] == start * MIB
                and p["size"] * disk["sector"] == length * MIB)
        path = Path(p["node"])
        require(path.parent == Path("/dev") and re.fullmatch(name + (r"p" if name[-1].isdigit() else "") + r"[1-9]\d*", path.name))
        result.append(path)
    return result


def check_partition(disk, path, guid):
    check_disk(disk)
    node = (Path("/sys/class/block") / path.name).resolve(strict=True)
    require(node.parent.name == disk["name"] and identity(path.name))
    dev = (node / "dev").read_text().strip()
    require(not any(line.split()[2] == dev for line in Path("/proc/self/mountinfo").read_text().splitlines()))
    require(run("blkid", "-p", "-s", "PART_ENTRY_UUID", "-o", "value", str(path)).strip().lower() == guid)
    return int((node / "partition").read_text())


@contextmanager
def mounted(path, kind):
    target = Path(tempfile.mkdtemp(prefix="install-", dir="/run"))
    try:
        run("mount", "-t", kind, "-o", "nodev,nosuid,noexec", str(path), str(target))
        try:
            require(os.stat(target).st_dev == os.stat(path).st_rdev, "无法验证安装挂载点。")
            yield target
        finally:
            run("umount", str(target))
    finally:
        if not target.is_mount():
            target.rmdir()


def copy_system(target, progress, *, source=Path("/")):
    # No live mounts, trial files, per-machine IDs or installation trigger.
    exclude = ["dev/*", "sys/*", "proc/*", "run/*", "tmp/*", "home/planux/*", "data/*",
               "etc/machine-id", "var/lib/dbus/machine-id", "etc/ssh/ssh_host_*",
               str(MEDIA).lstrip("/")]
    args = ["rsync", "-aHx", "--numeric-ids", "--no-inc-recursive", "--info=progress2", "--outbuf=L"]
    args += ["--include=/data/.planux-ui-assets/***"] + ["--exclude=/" + item for item in exclude]
    last = 0
    with subprocess.Popen([*args, os.path.join(source, ""), str(target) + "/"], stdout=subprocess.PIPE,
                          text=True, errors="replace") as proc:
        for line in proc.stdout:
            match = re.search(r"\s(\d+)%", line)
            if match:
                percent = 15 + min(100, int(match[1])) * 70 // 100
                if percent > last:
                    progress(percent, "正在复制系统文件")
                    last = percent
        require(proc.wait() == 0, "复制系统文件失败，请检查目标磁盘容量。")
    require(not (target / MEDIA.relative_to("/")).exists() and
            all((target / path).exists() for path in ("sbin/init", "usr/libexec/planux-greeter",
                                                       "etc/shadow", "home/planux", "etc/localtime")),
            "系统文件不完整，未写入启动项。")


def boot_config(root_id):
    # The manual entry uses the manager's own ESP. Never derive the root from
    # disk numbering or boot the USB's built-in kernel command line alone.
    return f"""timeout 8
default_selection 1
use_nvram false
scanfor manual,internal
dont_scan_dirs + EFI/Planux
showtools firmware,reboot,shutdown
banner icons/horizon.png
banner_scale fillscreen
hideui badges
enable_mouse
mouse_size 24

menuentry Planux {{
    icon /EFI/Planux/icons/os_planux.png
    loader /EFI/Planux/linux.efi
    options "root=PARTUUID={uuid.UUID(str(root_id))} rw noresume"
}}
"""


def check_menu():
    loader = MENU / "refind_x64.efi"
    error = "安装介质缺少有效的 UEFI 启动菜单。"
    require(loader.is_file() and loader.stat().st_size >= 4096, error)
    with loader.open("rb") as stream:
        header = stream.read(4096)
    offset = int.from_bytes(header[60:64], "little")
    require(header[:2] == b"MZ" and header[offset:offset+6] == b"PE\0\0\x64\x86" and
            header[offset+92:offset+94] == b"\x0a\x00", error)
    for name in ("os_planux", "os_win", "os_linux", "func_firmware", "mouse", "horizon"):
        icon = MENU / "icons" / (name + ".png")
        require(icon.is_file() and icon.stat().st_size > 0, error)


def install_boot_files(boot, spec):
    directory = boot / "EFI/Planux"
    directory.mkdir(parents=True)
    (directory / "icons").mkdir()
    for source, destination in [(MEDIA, directory / "linux.efi"),
                                (MENU / "refind_x64.efi", directory / "refind_x64.efi")]:
        shutil.copyfile(source, destination)
        require(destination.read_bytes() == source.read_bytes(), "EFI 启动文件复制失败。")
    for icon in (MENU / "icons").glob("*.png"):
        shutil.copyfile(icon, directory / "icons" / icon.name)
    config = boot_config(spec["rootId"])
    path = directory / "refind.conf"
    path.write_text(config, encoding="ascii")
    require(path.read_text(encoding="ascii") == config, "启动菜单配置写入失败。")


def preflight():
    check_menu()
    require(MEDIA.is_file() and MEDIA.stat().st_size > MIB, "找不到安装介质上的 EFI 内核。")
    with MEDIA.open("rb") as kernel:
        require(kernel.read(2) == b"MZ", "安装介质上的 EFI 内核无效。")
    require(Path("/etc/localtime").samefile("/usr/share/zoneinfo/Asia/Shanghai"), "安装介质缺少东八区设置。")
    for tool in ("sfdisk", "mkfs.fat", "mke2fs", "rsync", "mount", "umount", "udevadm", "blkid", "efibootmgr"):
        require(shutil.which(tool), "安装介质缺少 " + tool)
    require(EFIVARS.is_dir(), "当前设备需以 UEFI 模式启动。")
    if not EFIVARS.is_mount():
        run("mount", "-t", "efivarfs", "efivarfs", str(EFIVARS))
    require(not os.statvfs(EFIVARS).f_flag & os.ST_RDONLY, "固件启动项为只读，无法安装。")
    run("efibootmgr")


def verify_boot(spec):
    # efivarfs stores four bytes of attributes before each variable's payload.
    suffix = "-8be4df61-93ca-11d2-aa0d-00e098032b8c"
    error = "未能核实 Planux 首选启动项，请检查 UEFI 固件设置。"
    try:
        order = (EFIVARS / ("BootOrder" + suffix)).read_bytes()
        require(len(order) >= 6, error)
        first = int.from_bytes(order[4:6], "little")
        entry = (EFIVARS / (f"Boot{first:04X}" + suffix)).read_bytes()[4:]
    except OSError as exc:
        raise Refused(error) from exc
    require(uuid.UUID(spec["espId"]).bytes_le in entry and
            (LOADER + "\0").encode("utf-16-le") in entry, error)


def edit_gpt(disk, spec, *, apply):
    # Only use partition numbers and UUIDs from the original, revalidated GPT.
    name = disk["name"]
    prefix = name + ("p" if name[-1].isdigit() else "")
    sectors = MIB // disk["sector"]
    args = ["/usr/libexec/planux-gpt-edit", "--apply" if apply else "--check",
            str(disk["seq"]), str(disk["sector"]), disk["table"]["id"],
            str(spec["offset"] * sectors), str(spec["root"] * sectors), spec["espId"], spec["rootId"]]
    for part in removal_entries(disk, spec["remove"]):
        match = re.fullmatch("/dev/" + prefix + r"([1-9]\d*)", part["node"])
        require(match)
        args.extend([match[1], part["uuid"], str(part["start"]), str(part["size"])])
    flags = os.O_RDWR | os.O_EXCL if apply else os.O_RDONLY
    fd = os.open("/dev/" + name, flags | os.O_NOFOLLOW)
    try:
        info = os.fstat(fd)
        require(stat.S_ISBLK(info.st_mode) and info.st_rdev == disk["dev"])
        result = subprocess.run(args, stdin=fd)
        require(result.returncode == 0, "无法写入分区表，请检查磁盘。" if apply else "无法验证分区方案，请重新选择。")
    finally:
        os.close(fd)


def install(disk, spec, progress):
    preflight()
    name = disk["name"]
    device = "/dev/" + name
    require(scan().get(name) == disk)
    if not spec["initialize"]:
        run("sfdisk", "--verify", device)
    if spec["remove"]:
        edit_gpt(disk, spec, apply=False)
    else:
        options = ["sfdisk", "--lock=yes", "--wipe-partitions", "never"]
        options += ["--wipe", "always"] if spec["initialize"] else ["--append", "--wipe", "never"]
        script = partition_script(disk, spec)
        run(*options, "--no-act", device, script=script)
    require(scan().get(name) == disk)
    check_disk(disk)
    progress(3, "正在写入 GPT 分区表")
    if spec["remove"]:
        edit_gpt(disk, spec, apply=True)
    else:
        run(*options, device, script=script)
    run("udevadm", "settle", "--timeout=20")
    esp, root = partition_nodes(disk, spec, table_for(name))
    progress(8, "正在格式化新分区")
    number = check_partition(disk, esp, spec["espId"])
    run("mkfs.fat", "-F", "32", "-n", "PLANUXEFI", str(esp))
    check_partition(disk, root, spec["rootId"])
    run("mke2fs", "-t", "ext4", "-F", "-L", "planux-root", "-m", "1", str(root))
    progress(15, "正在复制系统文件")
    check_partition(disk, root, spec["rootId"])
    with mounted(root, "ext4") as target:
        copy_system(target, progress)
    progress(88, "正在安装启动菜单和内核")
    check_partition(disk, esp, spec["espId"])
    with mounted(esp, "vfat") as boot:
        install_boot_files(boot, spec)
    progress(95, "正在注册 Planux 启动项")
    check_partition(disk, root, spec["rootId"])
    require(check_partition(disk, esp, spec["espId"]) == number)
    run("efibootmgr", "--create", "--disk", device, "--part", str(number), "--label", "Planux",
        "--loader", LOADER)
    os.sync()
    verify_boot(spec)


def serve(channel):
    disks = {}
    pending = None
    finished = False
    started = False

    def reply(**values):
        channel.sendall(json.dumps(values, ensure_ascii=False).encode())

    def progress(value, message):
        # Losing a display during installation must not abort a filesystem copy.
        try:
            reply(event="progress", percent=value, message=message)
        except OSError:
            pass

    while True:
        packet = channel.recv(4097)
        if not packet or len(packet) > 4096:
            return 1
        try:
            request = json.loads(packet)
            require(isinstance(request, dict))
            action = request.get("action")
            if action == "poweroff" or (action == "reboot" and finished):
                os.kill(1, signal.SIGUSR2 if action == "reboot" else signal.SIGUSR1)
                return 1
            require(not finished)
            if action == "try":
                return 20
            if action == "scan":
                pending = None
                disks = scan()
                # Keep raw GPT metadata and hardware identity in this process.
                keys = ("name", "model", "serial", "capacity", "spaces", "scheme", "blank")
                # File probing is for display only. Revalidation compares the
                # original hardware/partition data without remounting volumes.
                items = []
                for disk in disks.values():
                    item = {key: disk[key] for key in keys}
                    item["mib"] = disk["size"] / MIB
                    item["layout"] = [describe_partition(p) for p in disk["layout"]]
                    items.append(item)
                require(len(json.dumps(items, ensure_ascii=False).encode()) < 60000, "磁盘信息过多，请断开不需要的设备。")
                reply(event="disks", disks=items)
            elif action in ("layout", "plan"):
                pending = None
                disk = disks.get(request.get("disk"))
                require(disk and scan().get(disk["name"]) == disk)
                remove = request.get("remove", [])
                require(isinstance(remove, list))
                if action == "layout":
                    reply(event="layout", name=disk["name"], remove=remove, spaces=planned_spaces(disk, remove))
                    continue
                spec = plan(disk, request["mode"], request.get("gap", 0), request.get("gib", 0), remove=remove)
                token = secrets.token_hex(16)
                pending = disk, spec, token
                reply(event="review", token=token, name=disk["name"], mode=spec["mode"], initialize=spec["initialize"],
                      remove=spec["remove"], root=volume(spec["root"]), start=volume(spec["offset"]), esp=volume(ESP),
                      remaining=volume(spec["remaining"]))
            elif action == "apply":
                require(pending)
                disk, spec, token = pending
                pending = None
                require(request.get("token") == token and request.get("confirm") == disk["name"]
                        and request.get("remove", []) == spec["remove"]
                        and request.get("acknowledged") is True, "未确认目标磁盘。")
                disks.clear()
                started = True
                install(disk, spec, progress)
                finished = True
                reply(event="done")
            else:
                raise Refused("无效的安装请求。")
        except (Refused, ValueError, KeyError, TypeError, OSError) as exc:
            pending = None
            print("Planux installer:", exc, file=sys.stderr, flush=True)
            reason = str(exc) if isinstance(exc, Refused) else "无法读取或写入设备，请检查硬件连接。"
            reply(event="error", message=reason, started=started)
            started = False


if __name__ == "__main__":
    if os.geteuid() != 0 or not MEDIA.is_file():
        sys.exit(1)
    os.environ.update(PATH="/usr/bin:/usr/sbin:/bin:/sbin", LC_ALL="C.UTF-8")
    with socket.socket(fileno=3) as connection:
        connection.set_inheritable(False)
        sys.exit(serve(connection))
