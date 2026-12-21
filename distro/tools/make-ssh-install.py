"""Build a one-time SSH upgrade for an already installed Planux desktop."""
import argparse
from pathlib import Path
import runpy
import zipfile

parser = argparse.ArgumentParser()
parser.add_argument("server", type=Path, help="stripped output of build-openssh-wsl.sh")
parser.add_argument("public_key", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
here = Path(__file__).resolve().parent
session = here.parent / "package/planux-session"
key = runpy.run_path(str(session / "install-ssh-key.py"))["public_key"](args.public_key.read_bytes())
with zipfile.ZipFile(args.output, "x", compression=zipfile.ZIP_DEFLATED) as package:
    package.write(here / "planux-ssh-install.py", "__main__.py")
    package.writestr("planux_authorized_keys", key)
    for name in ("sshd", "sshd-auth", "sshd-session", "LICENCE"):
        package.write(args.server / name, name)
    for name in ("planux-sshd", "sshd_config.desktop"):
        package.write(session / name, name)
