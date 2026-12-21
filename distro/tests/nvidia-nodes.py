"""Exercise the actual boot helper without driver access or root permissions."""
import os
from pathlib import Path
import runpy
import stat
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import Mock, patch


helper = runpy.run_path(str(Path(__file__).resolve().parents[1] / "package/planux-nvidia/nvidia-nodes.py"))
devices = helper["devices"]
ensure_node = helper["ensure_node"]

with TemporaryDirectory() as tmp:
    proc = Path(tmp)
    majors = proc / "devices"
    basic = "Character devices:\n195 nvidia\n195 nvidiactl\n"
    majors.write_text(basic)
    for index, minor in enumerate([3, 0, 3, 255]):
        info = proc / f"driver/nvidia/gpus/{index}/information"
        info.parent.mkdir(parents=True)
        info.write_text(f"Device Minor:   {minor}\n")
    expected = [("nvidiactl", 195, 255), ("nvidia0", 195, 0), ("nvidia3", 195, 3)]
    assert list(devices(proc)) == expected
    majors.write_text(basic + "195 nvidia-modeset\n510 nvidia-uvm\nBlock devices:\n8 nvidia\n")
    assert list(devices(proc)) == expected + [("nvidia-modeset", 195, 254), ("nvidia-uvm", 510, 0)]

node = Mock()
device = os.makedev(195, 0)
with patch.object(os, "mknod") as create, patch.object(os, "chown") as owner, patch.object(os, "chmod") as mode:
    node.lstat.return_value = SimpleNamespace(st_mode=stat.S_IFCHR, st_rdev=device, st_uid=0)
    ensure_node(node, 195, 0, 28)
    create.assert_called_once_with(node, stat.S_IFCHR | 0o600, device)
    owner.assert_called_once_with(node, 0, 28, follow_symlinks=False)
    mode.assert_called_once_with(node, 0o660)
    create.side_effect = FileExistsError
    ensure_node(node, 195, 0, 28)
    for kind, rdev, uid in [(stat.S_IFLNK, device, 0), (stat.S_IFREG, device, 0),
                            (stat.S_IFCHR, 0, 0), (stat.S_IFCHR, device, 1)]:
        node.lstat.return_value = SimpleNamespace(st_mode=kind, st_rdev=rdev, st_uid=uid)
        try:
            ensure_node(node, 195, 0, 28)
        except RuntimeError:
            continue
        raise AssertionError("invalid device accepted")
    assert owner.call_count == mode.call_count == 2
print("NVIDIA device discovery, permissions and invalid paths passed")
