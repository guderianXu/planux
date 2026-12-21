"""Remove only the retired Planux Codex desktop files from a Planux installation."""

import argparse
import os
from pathlib import Path


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def remove_legacy(root):
    usr = root / "usr"
    for name in ("bin/plaagent", "libexec/plaagent", "libexec/plaagent-core"):
        app = usr / name
        require(app.is_file() and os.access(app, os.X_OK), f"缺少 {app}，未清理。")
    desktop = usr / "share/applications/plaagent.desktop"
    lines = desktop.read_text(encoding="utf-8").splitlines()
    for key in ("Exec", "TryExec"):
        require([s for s in lines if s.startswith(key + "=")] == [key + "=/usr/bin/plaagent"],
                "PlaAgent 启动项异常，未清理。")

    files = [usr / name for name in (
        "share/applications/planux-codex.desktop", "bin/planux-codex",
        "libexec/planux-codex", "share/icons/hicolor/scalable/apps/planux-codex.svg",
    )]
    web = usr / "libexec/planux-codex-web"
    for path in [*files, web]:
        require(path.parent.resolve() == path.parent, f"目录指向其他位置，未清理 {path}")
    if web.is_symlink():
        files.append(web)
    elif web.exists():
        known = {"app.js", "forecast.py", "index.html", "planux-codex.svg", "server.py", "style.css"}
        for item in web.iterdir():
            require(item.name in known, f"发现其他文件，未清理 {item}")
            files.append(item)
    for path in files:
        require(path.is_symlink() or not path.exists() or path.is_file(), f"文件类型异常，未清理 {path}")
    for path in files:
        path.unlink(missing_ok=True)
    if web.is_dir():
        web.rmdir()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", type=Path, help="Buildroot target directory")
    args = parser.parse_args()
    if args.target is not None:
        root = args.target.resolve(strict=True)
        require(root != Path("/") and (root / "bin/planux-sh").is_file(), "无效的构建目录。")
    else:
        root = Path("/")
        require(os.geteuid() == 0, "请用 sudo python3 -I remove-planux-codex.py 运行。")
        require("ID=planux" in Path("/etc/os-release").read_text().splitlines()
                and not Path("/usr/share/planux/install-kernel.efi").exists(),
                "请在已安装的 Planux 系统中运行。")
    remove_legacy(root)
    if args.target is None:
        print("已清理旧版 Planux Codex，PlaAgent 保持不变。请重新登录桌面。")
