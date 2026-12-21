"""Install the native port 22 service once on an older Planux installation."""
import os
from pathlib import Path
import pwd
import subprocess
import sys
import tempfile
import time
import zipfile


def write(path, contents, mode):
    path.parent.mkdir(parents=True, mode=0o755, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temp:
        temp.write(contents)
        os.fchmod(temp.fileno(), mode)
    os.replace(temp.name, path)


def main():
    if os.geteuid() != 0:
        sys.exit("请运行 sudo python3 -I planux-ssh-install.pyz")
    if Path("/usr/share/planux/install-kernel.efi").exists() or not Path("/etc/planux-lock-enabled").is_file():
        sys.exit("请先在已安装的 Planux 系统中完成首次登录。")
    account = subprocess.check_output(["/usr/libexec/planux-start-session", "--account"], text=True).strip()
    if not pwd.getpwnam(account).pw_uid or not pwd.getpwnam("sshd").pw_uid:
        sys.exit("未找到有效的桌面用户或 sshd 隔离账户。")
    supervisor = Path("/usr/bin/planux-session")
    original = supervisor.read_bytes()
    greeter = b"\n/usr/libexec/planux-greeter\n"
    if original.count(greeter) != 1:
        sys.exit("当前登录流程不匹配，未修改系统。")
    files = {
        "/usr/sbin/sshd": 0o755,
        "/usr/libexec/sshd-auth": 0o755,
        "/usr/libexec/sshd-session": 0o755,
        "/usr/libexec/planux-sshd": 0o755,
        "/etc/ssh/sshd_config.desktop": 0o644,
        "/etc/ssh/planux_authorized_keys": 0o644,
        "/usr/share/licenses/planux-ssh/LICENCE": 0o644,
    }
    with zipfile.ZipFile(sys.argv[0]) as package:
        entries = {Path(name): package.read(Path(name).name) for name in files}
    for path, data in entries.items():
        if path.is_symlink() or (path.exists() and path.read_bytes() != data):
            sys.exit(f"已存在不同的 {path}，未覆盖原配置。")
    for path, data in entries.items():
        if not path.exists():
            write(path, data, files[str(path)])
    subprocess.run(["/usr/libexec/planux-sshd"], check=True)
    for _ in range(40):
        try:
            pid = int(Path("/run/planux-sshd.pid").read_text())
            if Path(f"/proc/{pid}/exe").samefile("/usr/sbin/sshd"):
                break
        except (OSError, ValueError):
            pass
        time.sleep(0.05)
    else:
        sys.exit("SSH 未能启动。请检查端口 22 和 /run/planux-sshd.log。")
    if b"/usr/libexec/planux-sshd" not in original:
        backup = Path("/var/backups/planux-session.before-ssh")
        if not backup.exists():
            write(backup, original, 0o600)
        hook = b"/usr/libexec/planux-sshd || echo 'Planux: SSH startup failed.' >&2"
        write(supervisor, original.replace(greeter, b"\n" + hook + greeter + hook + b"\n"), 0o755)
    subprocess.run(["/usr/bin/ssh-keygen", "-lf", "/etc/ssh/ssh_host_ed25519_key"], check=True)
    print("SSH 已启动并设置为开机自启。首次连接时请核对上方主机指纹。")
    print(f"ssh {account}@<笔记本局域网IP>", flush=True)
    subprocess.run(["/sbin/ip", "-4", "-brief", "address", "show", "scope", "global"], check=True)


if __name__ == "__main__":
    main()
