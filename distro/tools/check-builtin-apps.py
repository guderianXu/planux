#!/usr/bin/env python3
"""Reject images missing the preinstalled applications (no root needed)."""

import argparse
import hashlib
import re
import subprocess
import tempfile
from pathlib import Path


def verify_weights(image, path, expected):
    """Read back the installed weights without loading the model into memory."""
    digest = hashlib.sha256()
    with subprocess.Popen(["debugfs", "-R", f'cat "{path}"', image],
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as reader:
        for block in iter(lambda: reader.stdout.read(1024 * 1024), b""):
            digest.update(block)
        return reader.wait() == 0 and digest.hexdigest() == expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", help="ext4 root filesystem")
    parser.add_argument("--cli-only", action="store_true", help="check the command-line image")
    args = parser.parse_args()
    required = {
        "/sbin/init": True,
        "/bin/planux-sh": True,
        "/bin/dash": True,
        "/usr/bin/btop": True,
        "/usr/bin/gh": True,
        "/usr/share/licenses/gh/LICENSE": False,
        "/usr/lib/locale/locale-archive": False,
        "/usr/bin/plaagent-cli": True,
        "/usr/libexec/plaagent-core": True,
        "/usr/bin/bwrap": True,
    }
    expected_links = {}
    excluded = ["/usr/bin/codex", "/usr/bin/codex-computer", "/usr/lib/planux-codex/bin/codex", "/usr/lib/planux-codex/bin/codex-exec-server",
                "/usr/lib/planux-codex/bin/codex-code-mode-host"]
    if not args.cli_only:
        manifest = Path(__file__).resolve().parents[1] / "package/planux-desktop-preview/ai-service/model.sha256"
        model_sha, model_name = manifest.read_text(encoding="ascii").split()
        model_path = f"/usr/share/planux/ai/{model_name}"
        for resource in ("compose.dir", "locale.alias", "en_US.UTF-8/Compose",
                         "zh_CN.UTF-8/Compose", "iso8859-1/Compose"):
            required["/usr/share/X11/locale/" + resource] = False
        required["/usr/lib/plaagent-webengine/libexec/QtWebEngineProcess"] = True
        for resource in ("lib/libQt6WebEngineCore.so.6", "lib/libQt6WebEngineQuick.so.6",
                         "qml/QtWebEngine/libqtwebenginequickplugin.so", "resources/icudtl.dat",
                         "resources/v8_context_snapshot.bin", "resources/qtwebengine_resources.pak"):
            required["/usr/lib/plaagent-webengine/" + resource] = False
        excluded.extend(["/usr/bin/weston", "/usr/bin/weston-terminal", "/usr/bin/lock-preview",
                         "/usr/share/applications/planux-lock-preview.desktop",
                         "/usr/libexec/planux-run-desktop-shell", "/etc/planux-preview.ini",
                         "/usr/bin/planux-codex", "/usr/share/applications/planux-codex.desktop",
                         "/usr/share/icons/hicolor/scalable/apps/planux-codex.svg",
                         "/usr/libexec/planux-codex", "/usr/libexec/planux-codex-web",
                         "/usr/bin/verge-mihomo-alpha"])
        for name in ("cmake", "ctest", "cpack"):
            expected_links[f"/usr/bin/{name}"] = f"/opt/planux-dev/bin/{name}"
            required[f"/opt/planux-dev/bin/{name}"] = True
        for name in ("moc", "rcc", "uic", "qmlcachegen", "qmlimportscanner", "qmltyperegistrar", "qtwaylandscanner"):
            expected_links[f"/usr/bin/{name}"] = f"/usr/lib/qt6/libexec/{name}"
            required[f"/usr/lib/qt6/libexec/{name}"] = True
        expected_links["/usr/bin/pkg-config"] = "pkgconf"
        expected_links["/etc/localtime"] = "../usr/share/zoneinfo/Asia/Shanghai"
        for name in ("ninja", "make", "patch", "pkgconf", "qsb", "qt-cmake"):
            required[f"/usr/bin/{name}"] = True
        for module in ("Core", "Widgets", "Test", "Quick", "WaylandCompositor", "ShaderTools"):
            required[f"/usr/include/Qt{module}/Qt{module}"] = False
            required[f"/usr/lib/cmake/Qt6{module}/Qt6{module}Config.cmake"] = False
        required["/usr/lib/cmake/Qt6CoreTools/Qt6CoreToolsConfig.cmake"] = False
        required["/usr/lib/pkgconfig/Qt6Core.pc"] = False
        required["/usr/include/placv/placv.h"] = False
        required["/usr/lib/libplacv.so"] = False
        required["/usr/lib/cmake/PlaCV/PlaCVConfig.cmake"] = False
        required["/opt/planux-dev/share/cmake-4.4/Modules/CMake.cmake"] = False
        required.update({
            "/usr/bin/desktop-preview": True,
            "/usr/libexec/planux-system-bus": False,
            "/usr/libexec/planux-volume-info": False,
            "/usr/libexec/planux-actions/mount-readonly": True,
            "/usr/share/planux/actions/mount-readonly.txt": False,
            "/usr/bin/dbus-uuidgen": True,
            "/usr/bin/dbus-daemon": True,
            "/usr/bin/dbus-send": True,
            "/usr/libexec/dbus-daemon-launch-helper": True,
            "/usr/libexec/udisks2/udisksd": True,
            "/usr/bin/udisksctl": True,
            "/lib/udev/rules.d/80-udisks2.rules": False,
            "/usr/share/dbus-1/system-services/org.freedesktop.UDisks2.service": False,
            "/usr/lib/polkit-1/polkitd": True,
            "/usr/share/dbus-1/system-services/org.freedesktop.PolicyKit1.service": False,
            "/etc/polkit-1/rules.d/49-planux-media.rules": False,
            "/usr/libexec/planux-wired": False,
            "/sbin/dhcpcd": True,
            "/sbin/planux-dhcp-hook": True,
            "/sbin/wifi": True,
            "/usr/sbin/wpa_supplicant": True,
            "/lib/firmware/rtl_nic/rtl8168h-1.fw": False,
            "/lib/firmware/rtl_nic/rtl8168h-2.fw": False,
            "/lib/firmware/intel/iwlwifi/iwlwifi-so-a0-hr-b0-89.ucode": False,
            "/usr/bin/placode": True,
            "/usr/libexec/placode-qt/placode-qt": True,
            "/usr/libexec/placode-qt/node": True,
            "/usr/libexec/placode-qt/app/out/server-main.js": False,
            "/usr/libexec/placode-qt/app/out/vs/code/browser/workbench/workbench.js": False,
            "/usr/libexec/placode-qt/app/product.json": False,
            "/usr/libexec/placode-qt/app/extensions/vscode-icons/icons.json": False,
            "/usr/libexec/placode-qt/app/out/nls.zh-cn.js": False,
            "/usr/libexec/placode-qt/app/extensions/plaagent/extension.js": False,
            "/usr/libexec/placode-qt/app/extensions/placode-native/out/main.js": False,
            "/usr/libexec/planux-rdp-peer": True,
            "/usr/libexec/planux-rdp-broker": True,
            "/usr/share/applications/placode.desktop": False,
            "/usr/share/pixmaps/placode.png": False,
            "/usr/bin/pladesk": True,
            "/usr/libexec/pladesk": True,
            "/usr/share/applications/io.remote.rdp.desktop": False,
            "/usr/share/icons/hicolor/scalable/apps/io.remote.rdp.svg": False,
            "/usr/bin/plaagent": True,
            "/usr/libexec/plaagent": True,
            "/usr/libexec/planux-qt-run": True,
            "/usr/libexec/planux-app-run": True,
            "/usr/libexec/planux-app-watch": True,
            "/usr/bin/planux-runtime": True,
            "/usr/share/planux/runtime/applications/plaverge.conf": False,
            "/usr/share/applications/plaagent.desktop": False,
            "/usr/share/icons/hicolor/scalable/apps/plaagent.svg": False,
            "/etc/fonts/conf.d/56-planux-ui.conf": False,
            **{f"/usr/share/fonts/noto/NotoSansCJKsc-{weight}.otf": False
               for weight in ("Regular", "Medium", "Bold")},
            **{f"/usr/share/fonts/inter/Inter-{weight}.ttf": False
               for weight in ("Regular", "Medium", "SemiBold", "Bold")},
            "/usr/libexec/planux-renderers": False,
            "/usr/sbin/lock-setup": True,
            "/etc/pam.d/passwd": False,
            "/usr/bin/dbus-run-session": True,
            "/usr/bin/plaos-desktop-compositor": True,
            "/usr/bin/ai": True,
            "/usr/libexec/planux-ai/planux_ai.py": True,
            "/usr/libexec/planux-llama-server": True,
            "/usr/libexec/planux-llama-server-avx2": True,
            "/usr/libexec/planux-llama-server-vulkan": True,
            model_path: False,
            "/usr/share/licenses/planux-llama/LICENSE": False,
            "/usr/bin/plaagent-computer": True,
            "/usr/libexec/plaos-computer": True,
            "/usr/libexec/plaos-computer-view": True,
            "/etc/plaagent/skills/plaos-computer-use/SKILL.md": False,
            "/etc/plaagent/skills/plaos-computer-use/agents/openai.yaml": False,
            "/usr/lib/qt6/plugins/platforms/libqplaos-drm.so": False,
            "/usr/libexec/planux-run-plaos": True,
            "/usr/libexec/planux-plaos-shell": True,
            "/usr/libexec/planux-lock-native": True,
            "/usr/share/planux/wallpapers/tide-dawn.png": False,
            "/usr/share/planux/wallpapers/tide-moon.png": False,
            "/usr/bin/lock-session": True,
            "/etc/pam.d/planux-lock": False,
            "/usr/bin/seatd": True,
            "/usr/libexec/plaos-greeter-compositor": True,
            "/usr/bin/jq": True,
            "/usr/lib/libvulkan_radeon.so": False,
            "/usr/share/vulkan/icd.d/radeon_icd.json": False,
            "/usr/bin/vulkaninfo": True,
            "/usr/bin/planux-session": True,
            "/bin/bash": True,
            "/usr/sbin/sshd": True,
            "/usr/libexec/sshd-auth": True,
            "/usr/libexec/sshd-session": True,
            "/usr/libexec/planux-sshd": True,
            "/usr/bin/ssh-keygen": True,
            "/etc/ssh/sshd_config.desktop": False,
            "/usr/libexec/planux-greeter": True,
            "/usr/libexec/planux-greeter-broker": True,
            "/usr/libexec/planux-greeter-ui": True,
            "/usr/libexec/planux-installer": False,
            "/usr/share/planux/boot-menu/refind_x64.efi": False,
            "/usr/share/planux/boot-menu/icons/os_planux.png": False,
            "/usr/share/planux/boot-menu/icons/horizon.png": False,
            "/usr/share/planux/boot-menu/icons/func_firmware.png": False,
            "/usr/libexec/planux-gpt-edit": True,
            "/usr/share/zoneinfo/Asia/Shanghai": False,
            "/etc/timezone": False,
            "/usr/sbin/usermod": True,
            "/usr/libexec/planux-start-session": True,
            "/usr/bin/plaos-desktop-ime-engine": True,
            "/usr/lib/qt6/plugins/platforminputcontexts/libplaos-wayland.so": False,
            "/usr/share/rime-data/pinyin_simp.schema.yaml": False,
            "/usr/share/rime-data/pinyin_simp.dict.yaml": False,
            "/usr/libexec/plaverge": True,
            "/usr/libexec/planux-clash-verge": True,
            "/usr/libexec/plaverge-tun": True,
            "/usr/bin/plafox": True,
            "/usr/lib/plafox/plafox": True,
            "/usr/lib/plafox/libxul.so": False,
            "/usr/lib/plafox/fonts/TwemojiMozilla.ttf": False,
            "/usr/lib/plafox/browser/omni.ja": False,
            "/usr/lib/plafox/browser/defaults/preferences/planux.js": False,
            "/usr/lib/plafox/distribution/policies.json": False,
            "/usr/lib/libdbusmenu-glib.so.4": False,
            "/usr/lib/libdbusmenu-gtk3.so.4": False,
            "/usr/share/applications/plafox.desktop": False,
            "/etc/xdg/mimeapps.list": False,
            "/usr/bin/verge-mihomo": True,
            "/usr/bin/gsettings": True,
            "/bin/ps": True,
            "/usr/share/glib-2.0/schemas/gschemas.compiled": False,
            "/usr/share/applications/plaverge.desktop": False,
            "/usr/share/icons/hicolor/128x128/apps/plaverge.png": False,
            "/usr/lib/plaverge/resources/geosite.dat": False,
            "/usr/lib/plaverge/resources/geoip.dat": False,
            "/usr/lib/plaverge/resources/Country.mmdb": False,
            "/usr/lib/plaverge/resources/ASN.mmdb": False,
        })
        version = (Path(__file__).resolve().parents[1] / "package/planux-nvidia/version").read_text().strip()
        required.update({
            "/usr/bin/nvidia-smi": True,
            "/usr/bin/nvitop": True,
            "/usr/bin/nvidia-modprobe": True,
            "/usr/libexec/planux-nvidia-init": True,
            "/usr/libexec/nvidia-nodes.py": False,
            "/etc/modprobe.d/planux-nvidia.conf": False,
            "/usr/share/glvnd/egl_vendor.d/10_nvidia.json": False,
            "/usr/share/glvnd/egl_vendor.d/50_mesa.json": False,
            "/usr/share/egl/egl_external_platform.d/15_nvidia_gbm.json": False,
            "/usr/share/egl/egl_external_platform.d/10_nvidia_wayland.json": False,
            "/usr/share/vulkan/icd.d/nvidia_icd.json": False,
            "/usr/bin/gcc": True,
            "/usr/bin/g++": True,
            "/usr/bin/cpp": True,
            "/usr/bin/as": True,
            "/usr/bin/ld": True,
            "/opt/planux-gcc/bin/gcc": True,
            "/opt/planux-gcc/bin/g++": True,
            "/opt/planux-gcc/libexec/gcc/x86_64-buildroot-linux-gnu/15.3.0/cc1": True,
            "/opt/planux-gcc/libexec/gcc/x86_64-buildroot-linux-gnu/15.3.0/cc1plus": True,
            "/opt/planux-gcc/lib/gcc/x86_64-buildroot-linux-gnu/15.3.0/libgcc.a": False,
            "/opt/planux-gcc/x86_64-buildroot-linux-gnu/include/c++/15.3.0/vector": False,
            "/usr/lib/crt1.o": False,
            "/usr/lib/libc_nonshared.a": False,
            "/usr/lib/libc.so": False,
            "/etc/profile.d/cuda.sh": False,
            "/usr/local/cuda/bin/nvcc": True,
            "/usr/local/cuda/bin/nvcc.bin": True,
            "/usr/local/cuda/bin/ptxas": True,
            "/usr/local/cuda/nvvm/bin/cicc": True,
            "/usr/local/cuda/host/bin/clang": True,
            "/usr/local/cuda/host/bin/clang++.cfg": False,
            "/usr/local/cuda/include/cuda_runtime.h": False,
        })
        expected_links["/usr/bin/planux-ai"] = "../libexec/planux-ai/planux_ai.py"
        expected_links["/usr/bin/cc"] = "gcc"
        expected_links["/usr/bin/plaverge"] = "../libexec/planux-clash-verge"
        expected_links["/usr/bin/clash-verge"] = "../libexec/planux-clash-verge"
        expected_links["/lib/firmware/iwlwifi-so-a0-hr-b0-89.ucode"] = "intel/iwlwifi/iwlwifi-so-a0-hr-b0-89.ucode"
        expected_links["/usr/bin/c++"] = "g++"
        expected_links["/usr/bin/nvcc"] = "../local/cuda/bin/nvcc"
        expected_links["/bin/sh"] = "dash"
        expected_links["/usr/lib/libnvidia-ml.so.1"] = f"libnvidia-ml.so.{version}"
        for library in ("libcudart.so.13", "libnvrtc.so.13", "libnvJitLink.so.13", "libcublas.so.13"):
            expected_links[f"/usr/lib/{library}"] = f"../local/cuda/lib/{library}"
        for library in ("EGL_nvidia", "GLX_nvidia", "nvidia-allocator", "nvidia-ml", "cuda"):
            required[f"/usr/lib/lib{library}.so.{version}"] = False
        for chip in ("tu10x", "ga10x"):
            for kind in ("gsp", "ucodes"):
                required[f"/lib/firmware/nvidia/{version}/{kind}_{chip}.bin"] = False
    interpreter = "/lib64/ld-linux-x86-64.so.2"
    failures = []
    if not args.cli_only:
        def read_text(path):
            return subprocess.run(["debugfs", "-R", f'cat "{path}"', args.image],
                                  capture_output=True, text=True, check=True).stdout

        accounts = {fields[0]: fields for line in read_text("/etc/passwd").splitlines()
                    if len(fields := line.split(":")) == 7}
        identities = set()
        for name in ("plaos-display", "planux-greeter"):
            account = accounts.get(name)
            if not account or "0" in account[2:4] or account[2] in identities or account[6] != "/bin/false":
                failures.append(f"missing or invalid login service account: {name}")
            else:
                identities.add(account[2])

        for desktop_id, command in (("plaagent", "plaagent"), ("io.remote.rdp", "pladesk")):
            desktop = read_text(f"/usr/share/applications/{desktop_id}.desktop").splitlines()
            for key in ("Exec", "TryExec"):
                launcher_suffix = " %u" if command == "plaagent" and key == "Exec" else ""
                if [line for line in desktop if line.startswith(key + "=")] != [f"{key}=/usr/bin/{command}{launcher_suffix}"]:
                    failures.append(f"incorrect {command} desktop {key}")
    for path in excluded:
        result = subprocess.run(
            ["debugfs", "-R", f'stat "{path}"', args.image],
            capture_output=True, text=True, check=True,
        )
        if "Inode:" in result.stdout:
            failures.append(f"unexpected file: {path}")
    for path, executable in required.items():
        result = subprocess.run(
            ["debugfs", "-R", f'stat "{path}"', args.image],
            capture_output=True, text=True, check=True,
        )
        mode = re.search(r"Type:\s+regular\s+Mode:\s+(0[0-7]+)", result.stdout)
        size = re.search(r"Size:\s+(\d+)", result.stdout)
        if not mode or not size or int(size[1]) == 0:
            failures.append(f"missing or empty file: {path}")
        elif executable and not int(mode[1], 8) & 0o111:
            failures.append(f"not executable: {path}")
    if not args.cli_only and not verify_weights(args.image, model_path, model_sha):
        failures.append(f"incorrect local model SHA-256: {model_path}")
    for path, destination in expected_links.items():
        link = subprocess.run(
            ["debugfs", "-R", f'stat "{path}"', args.image],
            capture_output=True, text=True, check=True,
        )
        if f'Fast link dest: "{destination}"' not in link.stdout:
            failures.append(f"missing or incorrect link: {path}")
    # All profiles and bundled PlaAgent executables use the same glibc loader.
    with tempfile.TemporaryDirectory(prefix="planux-elf-") as directory:
        elf_paths = ["/sbin/init", "/bin/planux-sh", "/bin/dash", "/usr/libexec/plaagent-core", "/usr/bin/bwrap", "/usr/bin/btop"]
        if not args.cli_only:
            elf_paths.extend(["/usr/libexec/planux-llama-server", "/usr/libexec/planux-llama-server-avx2",
                              "/usr/libexec/planux-llama-server-vulkan", "/usr/bin/vulkaninfo",
                              "/usr/bin/nvidia-smi", "/usr/bin/nvidia-modprobe", "/usr/libexec/plaagent",
                              "/usr/libexec/pladesk"])
            elf_paths.extend(["/opt/planux-gcc/bin/gcc", "/opt/planux-gcc/bin/g++"])
            elf_paths.extend(["/usr/libexec/placode-qt/placode-qt", "/usr/libexec/placode-qt/node", "/usr/lib/plafox/plafox", "/usr/libexec/plaverge", "/usr/bin/jq"])
        for path in elf_paths:
            binary = Path(directory) / Path(path).name
            subprocess.run(
                ["debugfs", "-R", f'dump "{path}" "{binary}"', args.image],
                capture_output=True, check=True,
            )
            result = subprocess.run(
                ["readelf", "-l", str(binary)], capture_output=True, text=True,
            )
            if result.returncode or f"interpreter: {interpreter}]" not in result.stdout:
                failures.append(f"incorrect target ELF interpreter: {path}")
    if failures:
        raise SystemExit("Built-in applications check failed:\n" + "\n".join(failures))
    applications = ["PlaAgent C++ CLI", "btop", "GitHub CLI"]
    if not args.cli_only:
        applications.extend(["Placode", "PlaAgent", "PlaDesk", "Plafox", "plaverge", "Mihomo", "nvitop"])
    print("Built-in applications present: " + ", ".join(applications))


if __name__ == "__main__":
    main()
