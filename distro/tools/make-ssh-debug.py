"""Package a client-specific, temporary Planux SSH server for offline use."""
import argparse
import ipaddress
from pathlib import Path
import subprocess
import zipfile

parser = argparse.ArgumentParser()
parser.add_argument("server", type=Path, help="stripped output of build-openssh-wsl.sh")
parser.add_argument("public_key", type=Path)
parser.add_argument("client_ip", type=ipaddress.IPv4Address)
parser.add_argument("output", type=Path)
args = parser.parse_args()
fields = args.public_key.read_bytes().strip().split()
if not args.client_ip.is_private or len(fields) < 2 or fields[0] != b"ssh-ed25519":
    parser.error("Provide a LAN IPv4 address and the Windows client's Ed25519 public key")
key = b" ".join(fields[:2]) + b"\n"
subprocess.run(["ssh-keygen", "-lf", "-"], input=key, check=True)
with zipfile.ZipFile(args.output, "x", compression=zipfile.ZIP_DEFLATED) as package:
    package.write(Path(__file__).with_name("planux-ssh-debug.py"), "__main__.py")
    package.writestr("client-ip", str(args.client_ip))
    package.writestr("authorized_keys", key)
    for file in ("sshd", "sshd-auth", "sshd-session", "LICENCE"):
        package.write(args.server / file, file)
