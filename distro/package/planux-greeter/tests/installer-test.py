"""Installer tests with synthetic GPT data. Never issue a disk or firmware command."""
from contextlib import nullcontext, redirect_stderr
from copy import deepcopy
from io import StringIO
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import installer as app


def fixture(sector=512, name="nvme0n1"):
    unit = app.MIB // sector
    size = 65536 * app.MIB
    parts = [dict(node=f"/dev/{name}p{i}", start=start * unit, size=length * unit,
                  uuid=str(uuid.uuid4()), type=app.ROOT_TYPE)
             for i, start, length in [(1, 1, 255), (2, 16384, 8192)]]
    table = dict(label="gpt", id=str(uuid.uuid4()), firstlba=34, lastlba=size // sector - 34,
                 sectorsize=sector, partitions=parts)
    return dict(name=name, size=size, sector=sector, table=table, seq=12, dev=1, blank=False,
                spaces=app.free_extents(table, sector, size), model="Demo", serial="test",
                layout=[dict(name=Path(p["node"]).name, size="256 MiB", fs="", kind=p["type"], label="")
                        for p in parts], capacity="64 GiB", scheme="gpt")


def written(disk, spec):
    table = deepcopy(disk["table"])
    if spec["initialize"]:
        table["partitions"] = []
    parts = table["partitions"]
    unit = app.MIB // disk["sector"]
    for kind, uid, start, size in [(app.ESP_TYPE, spec["espId"], spec["offset"], app.ESP),
                                   (app.ROOT_TYPE, spec["rootId"], spec["offset"] + app.ESP, spec["root"])]:
        parts.append(dict(node=f'/dev/{disk["name"]}p{len(parts)+1}', type=kind.upper(),
                          uuid=uid.upper(), start=start * unit, size=size * unit))
    return table


class Layout(unittest.TestCase):
    def test_remove_merges_gaps_and_undo_restores_original_layout(self):
        for sector in (512, 4096):
            disk = fixture(sector)
            before = deepcopy(disk)
            with self.assertRaises(app.Refused):
                app.plan(disk, "custom", 0, 32)
            remove = ["nvme0n1p2"]
            gaps = app.planned_spaces(disk, remove)
            self.assertEqual([(s["start"], s["size"]) for s in gaps], [(256, 65279)])
            spec = app.plan(disk, "custom", 0, 32, remove=remove)
            self.assertEqual(spec["offset"], 256)
            self.assertFalse(spec["initialize"])
            self.assertEqual(app.planned_spaces(disk, remove + ["nvme0n1p1"])[0]["start"], 1)
            self.assertEqual(app.planned_spaces(disk, []), before["spaces"])
            self.assertEqual(disk, before)

    def test_removals_are_unique_and_local_to_a_custom_gpt_plan(self):
        disk = fixture()
        part = "nvme0n1p2"
        for names in ([part, part], ["nvme1n1p2"], ["nvme0n1p7"], ["/dev/" + part], [1], part):
            with self.assertRaises(app.Refused):
                app.plan(disk, "custom", 0, 12, remove=names)
        for mode in ("erase", "alongside"):
            with self.assertRaises(app.Refused):
                app.plan(disk, mode, remove=[part])
        disk["table"]["label"] = "dos"
        with self.assertRaises(app.Refused):
            app.planned_spaces(disk, [part])

    def test_only_removed_slots_can_be_reused(self):
        disk = fixture()
        spec = app.plan(disk, "custom", 0, 32, remove=["nvme0n1p2"])
        table = written(disk, spec)
        with self.assertRaises(app.Refused):
            app.partition_nodes(disk, spec, table)
        parts = table["partitions"]
        parts[2]["node"] = parts[1]["node"]
        del parts[1]
        self.assertEqual(app.partition_nodes(disk, spec, table),
                         [Path("/dev/nvme0n1p2"), Path("/dev/nvme0n1p4")])
        parts[0]["size"] -= 1
        with self.assertRaises(app.Refused):
            app.partition_nodes(disk, spec, table)

    def test_gaps_and_custom_size(self):
        for sector in (512, 4096):
            disk = fixture(sector)
            self.assertEqual([s["start"] for s in disk["spaces"]], [256, 24576])
            auto = app.plan(disk, "alongside")
            self.assertEqual(auto["offset"], 24576)
            custom = app.plan(disk, "custom", 0, 12)
            self.assertEqual((custom["offset"], custom["root"], custom["remaining"]), (256, 12288, 3328))
            script = app.partition_script(disk, custom)
            self.assertIn(f"start={256 * app.MIB // sector},", script)
            self.assertNotIn("label: gpt", script)
            self.assertNotEqual(custom["rootId"], auto["rootId"])
            self.assertEqual(app.partition_nodes(disk, custom, written(disk, custom)),
                             [Path("/dev/nvme0n1p3"), Path("/dev/nvme0n1p4")])

    def test_erase_only_by_request(self):
        disk = fixture()
        disk.update(spaces=[], table=None)
        for mode in ("alongside", "custom", "", "unknown"):
            with self.assertRaises(app.Refused):
                app.plan(disk, mode)
        spec = app.plan(disk, "erase")
        self.assertEqual(spec["root"] + app.ESP + 2, 65536)
        self.assertTrue(app.partition_script(disk, spec).startswith("label: gpt\n"))
        disk["size"] = 4096 * app.MIB
        with self.assertRaises(app.Refused):
            app.plan(disk, "erase")

    def test_bad_layout_or_size(self):
        disk = fixture()
        for gap, size in ((-1, 12), (2, 12), (True, 13), (0, 11), (0, 16), (1, 12.5)):
            with self.assertRaises(app.Refused):
                app.plan(disk, "custom", gap, size)
        disk["table"]["partitions"][1]["start"] = 2050
        with self.assertRaises(app.Refused):
            app.free_extents(disk["table"], 512, disk["size"])

    def test_unrecognized_empty_disk_requires_initialization(self):
        disk = fixture()
        disk.update(blank=True, table=None, spaces=[dict(start=1, size=65534)])
        with self.assertRaises(app.Refused):
            app.plan(disk, "alongside")
        spec = app.plan(disk, "custom", 0, 16)
        self.assertTrue(spec["initialize"])
        self.assertEqual(spec["remaining"], 65534 - 512 - 16384)
        self.assertTrue(app.partition_script(disk, spec).startswith("label: gpt\n"))

    def test_reject_partition_mismatch(self):
        disk = fixture()
        spec = app.plan(disk, "alongside")
        for idx, change in [(0, {"size": 42}), (2, {"type": app.ROOT_TYPE}),
                            (3, {"uuid": spec["espId"]}), (3, {"start": 1}), (2, {"node": "/dev/sda1"})]:
            table = written(disk, spec)
            table["partitions"][idx].update(change)
            with self.assertRaises(app.Refused):
                app.partition_nodes(disk, spec, table)

    def test_excluded_devices(self):
        row = {"type": "disk", "name": "sda", "tran": "sata", "rm": False, "ro": False, "log-sec": 512}
        for flag in ({"name": "sdb"}, {"type": "loop"}, {"rm": True}, {"ro": True}, {"tran": "usb"}):
            self.assertIsNone(app.inspect_disk({**row, **flag}, "sdb"))

    def test_scan_checks_mounts_and_active_swap(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            node = base / "sys/class/block/sda"
            node.mkdir(parents=True)
            (node / "diskseq").write_text("73")
            proc = base / "proc"
            (proc / "self").mkdir(parents=True)
            mounts = proc / "self/mountinfo"
            mounts.write_text("")
            swaps = proc / "swaps"
            swaps.write_text("Filename Type Size Used Priority\n")
            row = dict(type="disk", name="sda", tran="sata", rm=False, ro=False, size=32 * 1024**3,
                       pttype=None, fstype=None, model="Test", serial=None, mountpoints=[None])
            row["log-sec"] = 512
            def local(path):
                return base / path.lstrip("/")
            with patch.object(app, "Path", side_effect=local), patch.object(app, "identity", return_value=app.os.makedev(8, 0)):
                self.assertTrue(app.inspect_disk(row, "sdb")["blank"])
                self.assertIsNone(app.inspect_disk(dict(row, mountpoints=["/media"]), "sdb"))
                mounts.write_text("10 1 8:0 / /media rw - ext4 /dev/sda rw\n")
                with self.assertRaises(app.Refused):
                    app.inspect_disk(row, "sdb")
                mounts.write_text("")
                swaps.write_text("Filename Type Size Used Priority\n/dev/sda partition 4096 0 -2\n")
                real_stat = app.os.stat
                def stat(path, *args, **kw):
                    if path == "/dev/sda":
                        return type("Swap", (), {"st_rdev": app.os.makedev(8, 0)})
                    return real_stat(path, *args, **kw)
                with patch.object(app.os, "stat", side_effect=stat), self.assertRaises(app.Refused):
                    app.inspect_disk(row, "sdb")

    def test_multiple_internal_disks_and_installer_media(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            (base / "proc/self").mkdir(parents=True)
            (base / "proc/self/mountinfo").write_text("")
            (base / "proc/swaps").write_text("")
            names = ["nvme0n1", "nvme1n1", "sda", "sdb", "sdc", "sdd"]
            rows = []
            for index, name in enumerate(names):
                node = base / "sys/class/block" / name
                node.mkdir(parents=True)
                (node / "diskseq").write_text(str(index + 1))
                rows.append({"name": name, "type": "disk", "model": "Identical SSD", "serial": f"SN{index}",
                             "size": 64 * 1024**3, "log-sec": 512, "pttype": None, "fstype": None,
                             "rm": False, "ro": False, "tran": "nvme" if index < 2 else "sata",
                             "mountpoints": [None]})
            rows[4]["tran"] = "usb"
            rows[5]["mountpoints"] = ["/media"]
            with patch.object(app, "Path", side_effect=lambda p: base / p.lstrip("/")), \
                    patch.object(app, "root_disk", return_value="sdb"), \
                    patch.object(app, "identity", side_effect=lambda n: app.os.makedev(8, names.index(n))), \
                    patch.object(app, "run", return_value=json.dumps({"blockdevices": rows})):
                disks = app.scan()
            self.assertEqual({k: v["serial"] for k, v in disks.items()},
                             {"nvme0n1": "SN0", "nvme1n1": "SN1", "sda": "SN2"})


class PartitionDescriptions(unittest.TestCase):
    @staticmethod
    def part(fs, kind=""):
        return dict(name="nvme1n1p3", fs=fs, kind=kind, size="80 GiB", label="OS")

    def test_windows_requires_both_system_files(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            system = root / "Windows/System32"
            (system / "config").mkdir(parents=True)
            (system / "ntoskrnl.exe").touch()
            self.assertIsNone(app.system_files(root, "ntfs"))
            (system / "config/SYSTEM").touch()
            self.assertEqual(app.system_files(root, "ntfs"), ("Windows", "Windows"))

    def test_linux_distribution_and_btrfs_subvolume(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            base = root / "@"
            (base / "etc").mkdir(parents=True)
            (base / "usr/lib").mkdir(parents=True)
            release = base / "usr/lib/os-release"
            release.write_text('NAME=Ubuntu\nPRETTY_NAME="Ubuntu 24.04 LTS"\n')
            self.assertIsNone(app.system_files(root, "btrfs"))
            (base / "etc/fstab").touch()
            (base / "etc/os-release").symlink_to("../usr/lib/os-release")
            self.assertEqual(app.system_files(root, "btrfs"), ("Linux", "Ubuntu 24.04 LTS"))
            self.assertEqual(app.system_files(base, "ext4"), ("Linux", "Ubuntu 24.04 LTS"))
            release.unlink()
            (base / "bin").mkdir()
            (base / "usr/libexec").mkdir()
            (base / "bin/planux-sh").touch()
            (base / "usr/libexec/planux-greeter").touch()
            self.assertEqual(app.system_files(base, "ext4"), ("Linux", "Planux"))

    def test_do_not_infer_os_from_label_or_format(self):
        for fs in ("ntfs", "ext4", "xfs", "btrfs"):
            for readable in (True, False):
                with patch.object(app, "probe_system", return_value=(None, readable)):
                    result = app.describe_partition(dict(self.part(fs), label="Windows Ubuntu"))
                    self.assertFalse(result["system"])
                    self.assertFalse(result["family"])
                    self.assertIn("未发现" if readable else "无法只读检查", result["detail"])

    def test_special_roles_do_not_probe_or_claim_an_os(self):
        with patch.object(app, "probe_system") as probe:
            for fs, kind, role in [
                ("vfat", app.ESP_TYPE, "EFI"), ("", "e3c9e316-0b5c-4db8-817d-f92df00215ae", "保留"),
                ("ntfs", "de94bba4-06d1-4d40-a16a-bfd50179d6ac", "恢复"),
                ("ext4", "933ac7e1-2eb4-4f13-b844-0e14e2aef915", "用户目录"),
                ("swap", "", "交换"), ("bitlocker", "", "BitLocker"), ("crypto_luks", "", "LUKS"),
                ("lvm2_member", "", "LVM"), ("linux_raid_member", "", "RAID"), ("", "", "未确认")
            ]:
                result = app.describe_partition(self.part(fs, kind))
                self.assertIn(role, result["role"])
                self.assertFalse(result["system"])
            probe.assert_not_called()

    def test_root_partition_type_without_readable_files_is_not_an_installation(self):
        with patch.object(app, "probe_system", return_value=(None, False)):
            result = app.describe_partition(self.part("ext4", "4f68bce3-e8cd-4db1-96e7-fbcaf984b709"))
        self.assertEqual(result["role"], "Linux 根分区")
        self.assertFalse(result["system"])
        self.assertIn("未确认", result["detail"])

    def test_probe_is_read_only_and_detaches_on_error(self):
        for fs, flag in [("ntfs", "nocase"), ("ext4", "noload"), ("btrfs", "rescue=nologreplay"),
                         ("xfs", "norecovery")]:
            with tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / "probe"
                path.mkdir()
                with patch.object(app.tempfile, "mkdtemp", return_value=str(path)), \
                        patch.object(app, "run") as run, patch.object(app.os, "statvfs") as info, \
                        patch.object(app, "system_files", side_effect=OSError):
                    info.return_value.f_flag = app.os.ST_RDONLY
                    self.assertEqual(app.probe_system(self.part(fs)), (None, False))
                    mount, detach = [c.args for c in run.call_args_list]
                    self.assertEqual(mount[0:2], ("mount", "-i"))
                    self.assertEqual(mount[-2:], ("/dev/nvme1n1p3", str(path)))
                    options = set(mount[mount.index("-o") + 1].split(","))
                    self.assertTrue({"ro", "nodev", "nosuid", "noexec", "nosymfollow", flag} <= options)
                    self.assertNotIn("rw", options)
                    self.assertEqual(detach, ("umount", str(path)))
                    self.assertFalse(path.exists())

    def test_display_metadata_is_separate_from_write_checks(self):
        disk = fixture()
        disk["layout"] = [dict(self.part("ntfs"), start=1, mib=255),
                          dict(self.part("ext4"), name="nvme1n1p4", start=16384, mib=8192)]
        snapshot = deepcopy(disk)
        results = [(("Windows", "Windows"), True), (("Linux", "Ubuntu 24.04 LTS"), True)]
        with patch.object(app, "probe_system", side_effect=results) as probe, \
                patch.object(app, "scan", return_value={disk["name"]: disk}):
            channel = Channel(dict(action="scan"), dict(action="plan", disk=disk["name"], mode="alongside"))
            app.serve(channel)
        rows = channel.messages[0]["disks"][0]["layout"]
        self.assertEqual(channel.messages[0]["disks"][0]["mib"], 65536)
        self.assertEqual([(p["start"], p["mib"]) for p in rows], [(1, 255), (16384, 8192)])
        self.assertEqual([p["system"] for p in rows], ["Windows", "Ubuntu 24.04 LTS"])
        self.assertEqual(channel.messages[1]["event"], "review")
        self.assertEqual(probe.call_count, 2)
        self.assertEqual(disk, snapshot)


class Operations(unittest.TestCase):
    def setUp(self):
        self.disk = fixture()
        menu = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (menu / "refind_x64.efi").write_bytes(b"menu")
        (menu / "icons").mkdir()
        (menu / "icons/os_planux.png").write_bytes(b"icon")
        self.replace("MENU", new=menu)
        self.scan = self.replace("scan", return_value={self.disk["name"]: self.disk})
        self.run = self.replace("run")
        self.replace("preflight")
        self.replace("check_disk")
        self.replace("check_partition", return_value=3)
        self.replace("copy_system")
        self.replace("verify_boot")
        self.enterContext(patch.object(app.os, "sync"))

    def replace(self, name, **kw):
        return self.enterContext(patch.object(app, name, **kw))

    def test_replaced_disk_after_dry_run(self):
        name = self.disk["name"]
        self.scan.side_effect = [{name: self.disk}, {name: dict(self.disk, seq=13)}]
        with self.assertRaises(app.Refused):
            app.install(self.disk, app.plan(self.disk, "erase"), lambda *_: None)
        self.assertEqual(self.run.call_count, 1)
        self.assertIn("--no-act", self.run.call_args.args)

    def test_changed_table_after_removal_dry_run_stops_before_write(self):
        edit = self.replace("edit_gpt")
        name = self.disk["name"]
        changed = deepcopy(self.disk)
        changed["table"]["partitions"][1]["uuid"] = str(uuid.uuid4())
        self.scan.side_effect = [{name: self.disk}, {name: changed}]
        spec = app.plan(self.disk, "custom", 0, 32, remove=["nvme0n1p2"])
        with self.assertRaises(app.Refused):
            app.install(self.disk, spec, lambda *_: None)
        edit.assert_called_once_with(self.disk, spec, apply=False)
        self.run.assert_called_once_with("sfdisk", "--verify", "/dev/" + name)

    def test_helper_uses_verified_partition_numbers_and_exclusive_write(self):
        for name, node in (("sda", "sda12"), ("nvme1n1", "nvme1n1p12")):
            disk = fixture(name=name)
            part = disk["table"]["partitions"][1]
            part["node"] = "/dev/" + node
            spec = app.plan(disk, "custom", 0, 32, remove=[node])
            with patch.object(app.os, "open", return_value=42) as opened, \
                    patch.object(app.os, "close") as closed, patch.object(app.os, "fstat") as info, \
                    patch.object(app.subprocess, "run") as helper:
                info.return_value.st_mode = app.stat.S_IFBLK
                info.return_value.st_rdev = disk["dev"]
                helper.return_value.returncode = 0
                for apply in (False, True):
                    app.edit_gpt(disk, spec, apply=apply)
                    flags = app.os.O_RDWR | app.os.O_EXCL if apply else app.os.O_RDONLY
                    opened.assert_called_with("/dev/" + name, flags | app.os.O_NOFOLLOW)
                    closed.assert_called_with(42)
                    args = helper.call_args.args[0]
                    self.assertEqual(args[1], "--apply" if apply else "--check")
                    self.assertEqual(args[9:], ["12", part["uuid"], str(part["start"]), str(part["size"])])
                    self.assertEqual(helper.call_args.kwargs["stdin"], 42)
                info.return_value.st_rdev = disk["dev"] + 1
                with self.assertRaises(app.Refused):
                    app.edit_gpt(disk, spec, apply=True)
                self.assertEqual(helper.call_count, 2)

    def test_second_disk_keeps_its_identity_after_reordering(self):
        first = self.disk
        second = dict(fixture(name="nvme1n1"), seq=13, dev=2, serial="other")
        disks = {d["name"]: d for d in (first, second)}
        reordered = dict(reversed(list(disks.items())))
        self.scan.side_effect = [disks, reordered, reordered, reordered]
        spec = app.plan(second, "custom", 1, 16)
        self.enterContext(patch.object(app.uuid, "uuid4", side_effect=[spec["espId"], spec["rootId"]]))
        self.replace("table_for", return_value=written(second, spec))
        self.enterContext(patch.object(app.secrets, "token_hex", return_value="once"))
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            media = target / "source"
            media.write_bytes(b"test")
            self.replace("MEDIA", new=media)
            self.replace("mounted", side_effect=lambda *_: nullcontext(target))
            channel = Channel(dict(action="scan"), dict(action="plan", disk="nvme1n1", mode="custom", gap=1, gib=16),
                              dict(action="apply", confirm="nvme1n1", acknowledged=True, token="once"))
            app.serve(channel)
        self.assertEqual(channel.messages[1]["name"], "nvme1n1")
        self.assertEqual(channel.messages[-1]["event"], "done")
        calls = [call.args for call in self.run.call_args_list]
        self.assertEqual({a[-1] for a in calls if a[0] == "sfdisk"}, {"/dev/nvme1n1"})
        self.assertEqual([a[-1] for a in calls if a[0] in ("mkfs.fat", "mke2fs")],
                         ["/dev/nvme1n1p3", "/dev/nvme1n1p4"])
        boot, = [a for a in calls if a[0] == "efibootmgr"]
        self.assertEqual(boot[boot.index("--disk") + 1], "/dev/nvme1n1")
        self.assertEqual(boot[-1], app.LOADER)

    def test_only_new_partitions_formatted(self):
        edit = self.replace("edit_gpt")
        for mode, remove in (("alongside", []), ("custom", []), ("erase", []), ("custom", ["nvme0n1p2"])):
            with self.subTest(mode=mode, remove=remove), tempfile.TemporaryDirectory() as folder:
                self.run.reset_mock()
                edit.reset_mock()
                spec = app.plan(self.disk, mode, 0, 13, remove=remove)
                target = Path(folder)
                media = target / "source"
                media.write_bytes(b"test")
                self.replace("MEDIA", new=media)
                table = written(self.disk, spec)
                if remove:
                    del table["partitions"][1]
                self.replace("table_for", return_value=table)
                self.replace("mounted", side_effect=lambda *_: nullcontext(target))
                progress = []
                app.install(self.disk, spec, lambda n, _: progress.append(n))
                calls = [c.args for c in self.run.call_args_list]
                edits = [a for a in calls if a[0] == "sfdisk" and "--verify" not in a]
                if remove:
                    self.assertEqual(edits, [])
                    self.assertEqual([c.kwargs["apply"] for c in edit.call_args_list], [False, True])
                else:
                    edit.assert_not_called()
                    self.assertEqual(len(edits), 2)
                    self.assertIn("--no-act", edits[0])
                    self.assertNotIn("--no-act", edits[1])
                    self.assertEqual("--append" in edits[1], mode != "erase")
                numbers = (1, 2) if mode == "erase" else (3, 4)
                self.assertEqual([a[-1] for a in calls if a[0] in ("mkfs.fat", "mke2fs")],
                                 [f"/dev/nvme0n1p{i}" for i in numbers])
                self.assertEqual(calls[-1][0], "efibootmgr")
                self.assertEqual(calls[-1][-2:], ("--loader", r"\EFI\Planux\refind_x64.efi"))
                directory = target / "EFI/Planux"
                self.assertEqual((directory / "refind_x64.efi").read_bytes(), b"menu")
                self.assertEqual((directory / "icons/os_planux.png").read_bytes(), b"icon")
                config = (directory / "refind.conf").read_text()
                self.assertIn(f'options "root=PARTUUID={spec["rootId"]} rw noresume"', config)
                self.assertIn("loader /EFI/Planux/linux.efi", config)
                self.assertIn("scanfor manual,internal", config)
                self.assertIn("showtools firmware,reboot,shutdown", config)
                self.assertIn("timeout 8", config)
                self.assertIn("default_selection 1", config)
                self.assertIn("enable_mouse", config)
                self.assertEqual((target / "EFI/Planux/linux.efi").read_bytes(), b"test")
                self.assertEqual(progress, sorted(progress))


class Copy(unittest.TestCase):
    @unittest.skipUnless(app.shutil.which("rsync"), "requires rsync")
    def test_live_files_stay_on_media(self):
        with tempfile.TemporaryDirectory() as folder:
            source, target = Path(folder) / "source", Path(folder) / "target"
            keep = ["sbin/init", "usr/libexec/planux-greeter", "etc/shadow", "etc/localtime",
                    "data/.planux-ui-assets/manifest.json", "etc/ssh/planux_authorized_keys"]
            skip = ["dev/test", "sys/test", "proc/test", "run/test", "tmp/test", "home/planux/.trial",
                    "etc/machine-id", "var/lib/dbus/machine-id", "data/.planux-proxy/settings",
                    "etc/ssh/ssh_host_ed25519_key", "etc/ssh/ssh_host_ed25519_key.pub",
                    str(app.MEDIA.relative_to("/"))]
            for path in keep + skip:
                file = source / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(path)
            progress = []
            app.copy_system(target, lambda n, _: progress.append(n), source=source)
            for path in keep:
                self.assertEqual((target / path).read_text(), path)
            for path in skip:
                self.assertFalse((target / path).exists(), path)
            self.assertTrue((target / "home/planux").is_dir())
            self.assertTrue(progress and progress == sorted(set(progress)) and progress[-1] <= 85)


class Boot(unittest.TestCase):
    def test_missing_or_invalid_menu_stops_before_partitioning(self):
        with tempfile.TemporaryDirectory() as folder, patch.object(app, "MENU", Path(folder)), \
                patch.object(app, "run") as run:
            disk = fixture()
            for bad in (b"", b"MZ" + bytes(8000)):
                (app.MENU / "refind_x64.efi").write_bytes(bad)
                with self.assertRaisesRegex(app.Refused, "启动菜单"):
                    app.install(disk, app.plan(disk, "alongside"), lambda *_: None)
            run.assert_not_called()

    def test_firmware_identity(self):
        spec = app.plan(fixture(), "alongside")
        suffix = "-8be4df61-93ca-11d2-aa0d-00e098032b8c"
        with tempfile.TemporaryDirectory() as folder, patch.object(app, "EFIVARS", Path(folder)):
            (app.EFIVARS / ("BootOrder" + suffix)).write_bytes(bytes(4) + b"\x1a\x00")
            path = app.EFIVARS / ("Boot001A" + suffix)
            path.write_bytes(bytes(4) + uuid.UUID(spec["espId"]).bytes_le)
            with self.assertRaises(app.Refused):
                app.verify_boot(spec)
            path.write_bytes(path.read_bytes() + (r"\EFI\Planux\linux.efi" + "\0").encode("utf-16-le"))
            with self.assertRaises(app.Refused):
                app.verify_boot(spec)
            path.write_bytes(bytes(4) + uuid.UUID(spec["espId"]).bytes_le +
                             (app.LOADER + "\0").encode("utf-16-le"))
            app.verify_boot(spec)


class Channel:
    def __init__(self, *commands):
        self.commands = iter(commands)
        self.messages = []

    def recv(self, _):
        command = next(self.commands, None)
        return json.dumps(command).encode() if command else b""

    def sendall(self, data):
        self.messages.append(json.loads(data))


class Protocol(unittest.TestCase):
    scan = dict(action="scan")
    preview = dict(action="plan", disk="nvme0n1", mode="alongside")
    confirm = dict(action="apply", confirm="nvme0n1", acknowledged=True, token="once")

    def setUp(self):
        disk = fixture()
        self.enterContext(patch.object(app, "scan", side_effect=lambda: {disk["name"]: disk}))
        self.enterContext(patch.object(app.secrets, "token_hex", return_value="once"))
        self.enterContext(redirect_stderr(StringIO()))
        self.install = self.enterContext(patch.object(app, "install"))
        self.kill = self.enterContext(patch.object(app.os, "kill"))

    def test_explicit_trial_only(self):
        self.assertEqual(app.serve(Channel()), 1)
        self.assertEqual(app.serve(Channel(dict(action="try"))), 20)
        self.install.assert_not_called()

    def test_removal_preview_undo_and_exact_confirmation(self):
        names = ["nvme0n1p2"]
        edit = dict(action="layout", disk="nvme0n1", remove=names)
        plan = dict(self.preview, mode="custom", gib=32, remove=names)
        confirm = dict(self.confirm, remove=names)
        c = Channel(self.scan, edit, plan, dict(edit, remove=[]), confirm, plan, self.confirm)
        app.serve(c)
        self.assertEqual([m["event"] for m in c.messages],
                         ["disks", "layout", "review", "layout", "error", "review", "error"])
        self.assertEqual(len(c.messages[1]["spaces"]), 1)
        self.assertEqual(c.messages[2]["remove"], names)
        self.assertEqual(c.messages[3]["spaces"], c.messages[0]["disks"][0]["spaces"])
        self.install.assert_not_called()
        c = Channel(self.scan, edit, plan, confirm)
        app.serve(c)
        self.assertEqual(c.messages[-1]["event"], "done")
        self.install.assert_called_once()
        self.assertEqual(self.install.call_args.args[1]["remove"], names)

    def test_confirmation_is_bound_and_single_use(self):
        for change in ({"confirm": "sda"}, {"token": "stale"}, {"acknowledged": 1}):
            c = Channel(self.scan, self.preview, dict(self.confirm, **change), self.confirm)
            app.serve(c)
            self.assertEqual([m["event"] for m in c.messages], ["disks", "review", "error", "error"])
            self.assertNotIn("table", c.messages[0]["disks"][0])
        app.serve(Channel(self.scan, self.preview, self.scan, self.confirm, dict(action="reboot")))
        self.kill.assert_not_called()
        self.install.assert_not_called()

    def test_no_retry_after_failure_or_success(self):
        self.install.side_effect = app.Refused("failure")
        c = Channel(self.scan, self.preview, self.confirm, self.confirm)
        app.serve(c)
        self.assertTrue(c.messages[2]["started"])
        self.install.assert_called_once()
        self.install.reset_mock(side_effect=True)
        c = Channel(self.scan, self.preview, self.confirm, dict(action="try"), dict(action="reboot"))
        self.assertEqual(app.serve(c), 1)
        self.assertEqual(c.messages[2]["event"], "done")
        self.install.assert_called_once()
        self.kill.assert_called_once_with(1, app.signal.SIGUSR2)


if __name__ == "__main__":
    unittest.main()
