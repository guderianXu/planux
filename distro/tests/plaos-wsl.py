"""Exercise the WSLg launcher policy without a GPU, real desktop or system image."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile


def executable(path, script):
    path.write_text("#!/bin/dash\nset -eu\n" + script)
    path.chmod(0o755)


def check(root):
    text = (Path(__file__).resolve().parents[1] / "tools/plaos-wsl").read_text()
    text = text.replace("/usr/lib/plaos-wsl/gpu", str(root)).replace("/dev/dxg", "/dev/null")
    text = text.replace("/usr/lib/plaos-wsl", str(root / "private"))
    text = text.replace("dbus-run-session --", str(root / "session") + " --")
    launcher = root / "plaos"
    launcher.write_text(text)
    launcher.chmod(0o755)
    (root / "dzn_icd.json").touch()
    (root / "private").mkdir()
    (root / "private/libQt6WaylandClient.so.6").touch()
    executable(root / "probe-vulkan", """
        [ "$VK_DRIVER_FILES" = "$HOME/dzn_icd.json" ]
        [ "$CASE" != no-vk ] && [ "$CASE" != no-gpu ] || exit 1
        echo '1 abcdef0123456789abcdef0123456789 Microsoft Direct3D12 (Test GPU)'
    """)
    executable(root / "probe", """
        [ "$CASE" != no-gpu ] || exit 1
        echo 'D3D12 (Test GPU)'
    """)
    executable(root / "session", """
        [ "$PLANUX_DESKTOP" = plaos-wsl ]
        case ":${LD_LIBRARY_PATH:-}:" in
            *":$HOME/private:"*) ;;
            *) exit 3 ;;
        esac
        if [ "$CASE" = lowdpi ]; then
            [ "$PLANUX_WSLG_SINGLE_BUFFER_SCALE" = 1 ]
        else
            [ -z "${PLANUX_WSLG_SINGLE_BUFFER_SCALE:-}" ]
        fi
        if [ "$CASE" = isolated ]; then
            [ "$PLANUX_WSL_NO_CLIPBOARD" = 1 ]
        fi
        echo "$PLAOS_DESKTOP_RENDER_MODE" >> "$HOME/result"
        case "$PLAOS_DESKTOP_RENDER_MODE" in
            wsl-vulkan)
                [ "$QT_VK_PHYSICAL_DEVICE_INDEX" = 1 ]
                [ "$PLAOS_SHELL_VULKAN_DEVICE_UUID" = abcdef0123456789abcdef0123456789 ]
                [ "$QSG_RHI_BACKEND" = vulkan ]
                [ "$CASE" != early ] || exit 70
                echo 123 > "$PLANUX_SHELL_READY"
                [ "$CASE" != late ] || exit 70 ;;
            wsl-opengl)
                [ -z "${VK_DRIVER_FILES:-}${PLAOS_SHELL_VULKAN_DEVICE_UUID:-}" ]
                [ "$QSG_RHI_BACKEND" = opengl ] ;;
            software-raster) [ "$QT_QUICK_BACKEND" = software ] ;;
            *) exit 2 ;;
        esac
    """)
    for case, flags, modes, code in [
        ("normal", [], ["wsl-vulkan"], 0),
        ("lowdpi", ["--lowdpi"], ["wsl-vulkan"], 0),
        ("isolated", ["--hidpi"], ["wsl-vulkan"], 0),
        ("early", [], ["wsl-vulkan", "wsl-opengl"], 0),
        ("late", [], ["wsl-vulkan"], 70),
        ("no-vk", [], ["wsl-opengl"], 0),
        ("no-gpu", [], ["software-raster"], 0),
        ("normal", ["--opengl"], ["wsl-opengl"], 0),
        ("normal", ["--software"], ["software-raster"], 0),
        ("no-vk", ["--vulkan"], [], 1),
        ("early", ["--vulkan"], ["wsl-vulkan"], 70),
        ("normal", ["--gpu-info"], [], 0),
    ]:
        result = root / "result"
        result.write_text("")
        env = dict(HOME=str(root), WAYLAND_DISPLAY=str(root / "display"), CASE=case)
        if case == "isolated":
            env["PLANUX_WSL_NO_CLIPBOARD"] = "1"
        run = subprocess.run([launcher, *flags], env=env, capture_output=True, text=True, timeout=10)
        assert (run.returncode, result.read_text().splitlines()) == (code, modes), (
            case, flags, run.returncode, result.read_text(), run.stderr)
        if "--gpu-info" in flags:
            assert run.stdout.strip() == "Vulkan/Dozen Microsoft Direct3D12 (Test GPU)"
    print("WSLg GPU selection, first-frame fallback and backend overrides passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory, socket.socket(socket.AF_UNIX) as display:
        display.bind(os.path.join(directory, "display"))
        check(Path(directory))
