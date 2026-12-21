"""Run the USB debug kit in the foreground on an installed Planux laptop."""
import ipaddress
import json
import os
from pathlib import Path
import pwd
import re
import subprocess
import sys
import tempfile
import zipfile


def main():
    if os.geteuid() != 0:
        sys.exit("请在笔记本上使用 sudo python3 -I planux-ssh.pyz")
    os.umask(0o077)
    account = pwd.getpwuid(Path("/home/planux").stat().st_uid)
    if (not account.pw_uid or account.pw_dir != "/home/planux"
            or not re.fullmatch(r"[a-zA-Z0-9_.-]+", account.pw_name)
            or not pwd.getpwnam("sshd").pw_uid):
        sys.exit("无法确认 Planux 桌面用户或 sshd 隔离账户")
    with zipfile.ZipFile(sys.argv[0]) as package, tempfile.TemporaryDirectory(
            prefix="planux-ssh-", dir="/run") as directory:
        work = Path(directory)
        peer = ipaddress.IPv4Address(package.read("client-ip").decode().strip())
        route = json.loads(subprocess.check_output(["/sbin/ip", "-j", "route", "get", str(peer)]))[0]
        local = ipaddress.IPv4Address(route["prefsrc"])
        if not peer.is_private or not local.is_private or "gateway" in route or local == peer:
            sys.exit("请连接到与调试电脑相同的局域网")
        for name in ("sshd", "sshd-auth", "sshd-session", "authorized_keys"):
            file = work / name
            file.write_bytes(package.read(name))
            file.chmod(0o644 if name == "authorized_keys" else 0o755)
        work.chmod(0o755)
        Path("/var/empty").mkdir(mode=0o755, exist_ok=True)
        key = Path("/etc/ssh/ssh_host_ed25519_key")
        key.parent.mkdir(mode=0o755, exist_ok=True)
        if not key.exists():
            subprocess.run(["/usr/bin/ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", key], check=True)
        config = work / "sshd_config"
        config.write_text(f"""Port 2223
AddressFamily inet
ListenAddress {local}
HostKey {key}
PidFile {work}/sshd.pid
SshdSessionPath {work}/sshd-session
SshdAuthPath {work}/sshd-auth
AllowUsers {account.pw_name}@{peer}
AuthorizedKeysFile {work}/authorized_keys
StrictModes yes
PermitRootLogin no
AuthenticationMethods publickey
PubkeyAuthentication yes
PasswordAuthentication no
KbdInteractiveAuthentication no
PermitEmptyPasswords no
AllowAgentForwarding no
AllowTcpForwarding local
PermitOpen localhost:* 127.0.0.1:* [::1]:*
X11Forwarding no
PermitTunnel no
Subsystem sftp internal-sftp
""")
        subprocess.run([work / "sshd", "-t", "-f", config], check=True)
        print(f"仅允许 {peer} 使用指定公钥连接。请核对主机指纹，按 Ctrl+C 停止监听。", flush=True)
        subprocess.run(["/usr/bin/ssh-keygen", "-lf", key], check=True)
        print(f"ssh -p 2223 {account.pw_name}@{local}", flush=True)
        try:
            subprocess.run([work / "sshd", "-D", "-e", "-f", config], check=True)
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
