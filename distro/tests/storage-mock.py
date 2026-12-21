"""Private test bus. No real disks, sudo or host services."""
import os
import subprocess
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

BASE = "/org/freedesktop/UDisks2"
ROOT = "org.freedesktop.UDisks2"
MANAGER = "org.freedesktop.DBus.ObjectManager"
FS = ROOT + ".Filesystem"
DISK = BASE + "/drives/demo"
BLOCK = BASE + "/block_devices/test"
PATH = "/run/media/demo/test"


def interfaces(fs_type="ntfs"):
    return {ROOT + ".Block": {"Drive": dbus.ObjectPath(DISK), "IdUsage": "filesystem",
                              "IdLabel": "Test", "IdType": fs_type, "IdUUID": "abcd",
                              "HintAuto": True, "HintSystem": False, "Size": dbus.UInt64(1024)},
            FS: {"MountPoints": dbus.Array([], signature="ay")}}


class Manager(dbus.service.Object):
    snapshots = 0

    @dbus.service.method(MANAGER, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        self.snapshots += 1
        return {DISK: {ROOT + ".Drive": {"ConnectionBus": "usb", "CanPowerOff": True}},
                BLOCK: interfaces(),
                BLOCK + "efi": dict(interfaces(), **{ROOT + ".Partition": {"Type": "0xef"}})}

    @dbus.service.signal(MANAGER, signature="oas")
    def InterfacesRemoved(self, path, names):
        pass

    @dbus.service.signal(MANAGER, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, props):
        pass


class Device(dbus.service.Object):
    mounts = 0
    attempts = 0
    powers = 0

    @dbus.service.signal("org.freedesktop.DBus.Properties", signature="sa{sv}as")
    def PropertiesChanged(self, name, props, invalid):
        pass

    @dbus.service.method(FS, in_signature="a{sv}", out_signature="s")
    def Mount(self, options):
        self.mounts += 1
        assert bool(options.get("auth.no_user_interaction")) == (self.mounts == 3)
        if self.mounts == 1:
            assert options.get("fstype") == "ntfs3" and options.get("options") == "iocharset=utf8"
            raise dbus.exceptions.DBusException("dirty volume", name=ROOT + ".Error.Failed")
        if self.mounts == 2:
            assert options.get("fstype") == "ntfs3" and options.get("options") == "ro,iocharset=utf8"
        else:
            assert "fstype" not in options and "options" not in options
        data = dbus.Array([dbus.ByteArray(PATH.encode() + bytes(1))], signature="ay")
        self.PropertiesChanged(FS, {"MountPoints": data}, [])
        return PATH

    @dbus.service.method(FS, in_signature="a{sv}")
    def Unmount(self, options):
        self.attempts += 1
        if self.attempts == 1:
            raise dbus.exceptions.DBusException("busy", name=ROOT + ".Error.DeviceBusy")
        self.PropertiesChanged(FS, {"MountPoints": dbus.Array([], signature="ay")}, [])

    @dbus.service.method(ROOT + ".Drive", in_signature="a{sv}")
    def PowerOff(self, options):
        self.powers += 1
        manager.InterfacesRemoved(BLOCK, list(interfaces()))
        GLib.timeout_add(300, lambda: manager.InterfacesAdded(BLOCK, interfaces("exfat")))


DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
name = dbus.service.BusName(ROOT, bus)
manager = Manager(bus, BASE)
device = Device(bus, BLOCK)
drive = Device(bus, DISK)
loop = GLib.MainLoop()
env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"])
child = subprocess.Popen([sys.argv[1]], env=env)


def check():
    if child.poll() is None:
        return True
    loop.quit()
    return False


GLib.timeout_add(100, check)
loop.run()
assert child.returncode == 0
assert (manager.snapshots, device.mounts, device.attempts, drive.powers) == (1, 3, 2, 1)
print("NTFS read-only fallback, busy retry, unplug, device reuse and exFAT automount passed")
