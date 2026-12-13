#!/usr/bin/env python3
"""Install a Planux desktop WSL OpenSSH build from a trusted tar stream."""
import argparse
import ipaddress
import os
from pathlib import Path
import pwd
import shutil
import subprocess
import sys
import tarfile
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("lan", type=ipaddress.IPv4Interface, help="local LAN address with prefix length")
args = parser.parse_args()
lan = args.lan
if os.geteuid() or "microsoft" not in Path("/proc/sys/kernel/osrelease").read_text().lower():
    sys.exit("Run as root inside the target WSL distribution")
if not any(lan.network.subnet_of(ipaddress.ip_network(cidr)) for cidr in
           ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")):
    sys.exit("Expected a private IPv4 subnet")
if not pwd.getpwnam("planux").pw_uid or not pwd.getpwnam("sshd").pw_uid:
    sys.exit("Requires unprivileged planux and sshd accounts")
os.umask(0o077)
boot = Path("/etc/wsl.conf")
original = boot.read_bytes() if boot.exists() else b""
command = b"command=/usr/local/sbin/planux-sshd"
if command not in original.splitlines() and b"[boot]" in original.lower():
    sys.exit("Existing [boot] section must be merged manually")
files = {"sshd": "/usr/sbin/sshd", "sshd-auth": "/usr/libexec/sshd-auth",
         "sshd-session": "/usr/libexec/sshd-session", "sftp-server": "/usr/libexec/sftp-server",
         "LICENCE": "/usr/share/licenses/openssh-wsl/LICENCE"}
with tarfile.open(fileobj=sys.stdin.buffer, mode="r|*") as archive:
    binaries = {m.name: archive.extractfile(m).read() for m in archive
                if m.isfile() and m.name in files and 0 < m.size <= 16 * 1024 * 1024}
if set(binaries) != set(files) or any(not b.startswith(b"\x7fELF") for k,b in binaries.items() if k != "LICENCE"):
    sys.exit("Incomplete OpenSSH build")

def write(path, data, mode):
    if path.is_symlink():
        sys.exit(f"Unexpected symlink at {path}")
    if not path.parent.exists():
        subprocess.run(["/bin/mkdir", "-p", str(path.parent)], check=True,
                       umask=0o022)
    if path.exists() and path.read_bytes() == data and path.stat().st_mode & 0o777 == mode:
        return
    if path.exists():
        backup = Path("/var/backups/planux-sshd") / path.relative_to("/")
        backup.parent.mkdir(parents=True, exist_ok=True)
        if not backup.exists():
            shutil.copy2(path, backup)
    with tempfile.TemporaryDirectory(dir=path.parent) as folder:
        temp = Path(folder) / path.name
        temp.write_bytes(data)
        temp.chmod(mode)
        os.replace(temp, path)

for name, path in files.items():
    write(Path(path), binaries[name], 0o644 if name == "LICENCE" else 0o755)
here = Path(__file__).resolve().parent
launcher = Path("/usr/local/sbin/planux-sshd")
write(launcher, (here / "planux-sshd").read_bytes(), 0o755)
write(Path("/usr/bin/planux-authorize-key"), (here / "planux-authorize-key").read_bytes(), 0o755)
write(Path("/usr/bin/planux-ssh-session"), (here / "planux-ssh-session").read_bytes(), 0o755)
config = (here / "sshd_config.planux").read_text()
config = config.replace("@LAN_ADDRESS@",str(lan.ip)).replace("@LAN_SUBNET@",str(lan.network))
settings = Path("/etc/ssh/sshd_config.planux")
write(settings, config.encode(), 0o600)
hostkey = Path("/etc/ssh/ssh_host_ed25519_key")
if not hostkey.exists():
    subprocess.run(["/usr/bin/ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", str(hostkey)], check=True)
    hostkey.with_suffix(".pub").chmod(0o644)
subprocess.run(["/usr/sbin/sshd", "-t", "-f", str(settings)], check=True)
if command not in original.splitlines():
    write(boot, original.rstrip() + b"\n\n[boot]\n" + command + b"\n", 0o644)
print("Installed and validated. Boot command runs on the next distribution start.")
