#!/usr/bin/env python3
"""Stage native NVIDIA components without running nvidia-installer or touching the host."""

from pathlib import Path
import re
import shutil
import subprocess
import sys


def install(payload, target):
    package = Path(__file__).parent
    version = (package / "version").read_text().strip()

    def copy(source, destination, mode=0o644):
        path = target / destination / source.name
        path.parent.mkdir(parents=True, exist_ok=True)
        if path.is_symlink():
            path.unlink()
        shutil.copyfile(source, path)
        path.chmod(mode)

    def link(name, destination):
        path = target / "usr/lib" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if path.is_symlink():
            path.unlink()
        path.symlink_to(destination)

    # Keep Mesa's GBM loader and Buildroot's libglvnd dispatch libraries.
    libraries = [
        "EGL_nvidia", "GLX_nvidia", "GLESv1_CM_nvidia", "GLESv2_nvidia",
        "cuda", "nvcuvid",
    ]
    libraries.extend("nvidia-" + name for name in (
        "allocator", "cfg", "eglcore", "glcore", "glsi", "glvkspirv", "gpucomp",
        "present", "rtcore", "tls", "wayland-client", "encode", "ml", "nvvm",
        "ptxjitcompiler", "tileiras", "pkcs11-openssl3",
    ))
    files = [payload / f"lib{name}.so.{version}" for name in libraries]
    files.extend([payload / "libnvidia-nvvm70.so.4", payload / "libnvidia-api.so.1"])
    for platform in ("gbm", "wayland", "wayland2", "xcb", "xlib"):
        library, = payload.glob(f"libnvidia-egl-{platform}.so.*")
        files.append(library)
    for library in files:
        copy(library, "usr/lib", 0o755)
        dynamic = subprocess.check_output(["readelf", "-d", library], text=True, env={"LC_ALL": "C"})
        soname = re.search(r"\(SONAME\).*?\[([^/\]]+)\]", dynamic)
        if soname and soname[1] != library.name:
            link(soname[1], library.name)
    link("gbm/nvidia-drm_gbm.so", "../libnvidia-allocator.so.1")
    link("libcuda.so", "libcuda.so.1")
    link("libnvidia-ml.so", "libnvidia-ml.so.1")
    copy(payload / "10_nvidia.json", "usr/share/glvnd/egl_vendor.d")
    for manifest in payload.glob("??_nvidia_*.json"):
        copy(manifest, "usr/share/egl/egl_external_platform.d")
    copy(payload / "nvidia_icd.json", "usr/share/vulkan/icd.d")
    copy(payload / "nvidia_layers.json", "usr/share/vulkan/implicit_layer.d")
    for suffix in ("rc", "key-documentation"):
        copy(payload / f"nvidia-application-profiles-{version}-{suffix}", "usr/share/nvidia")
    for chip in ("tu10x", "ga10x"):
        for kind in ("gsp", "ucodes"):
            copy(payload / "firmware" / f"{kind}_{chip}.bin", f"lib/firmware/nvidia/{version}")
    copy(payload / "LICENSE", "usr/share/licenses/planux-nvidia")
    for tool in ("nvidia-smi", "nvidia-modprobe"):
        copy(payload / tool, "usr/bin", 0o755)
    copy(package / "planux-nvidia-init", "usr/libexec", 0o755)
    copy(package.parents[1] / "tools/planux-gpu-recover", "usr/libexec", 0o755)
    copy(package / "nvidia-nodes.py", "usr/libexec")
    copy(package / "planux-nvidia.conf", "etc/modprobe.d")


if __name__ == "__main__":
    install(Path(sys.argv[1]), Path(sys.argv[2]))
