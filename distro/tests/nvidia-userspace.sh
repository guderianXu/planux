#!/usr/bin/env bash
# Exercise the actual vendor archive and installer without a target rootfs or GPU.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
pkg="$src/package/planux-nvidia"
version=$(cat "$pkg/version")
archive=NVIDIA-Linux-x86_64-$version.run
cache=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$cache/downloads/planux-nvidia"
awk -v name="$archive" '$3 == name {print $2 "  " $3}' "$pkg/planux-nvidia.hash" | sha256sum -c -
sh "$archive" --extract-only --target "$tmp/payload" > /dev/null
cd "$tmp"
python3 "$pkg/install.py" payload component
test ! -e component/usr/lib/libEGL.so.1
test ! -e component/usr/lib/libGL.so.1
test ! -u component/usr/bin/nvidia-modprobe
test -x component/usr/bin/nvidia-smi
cmp "$pkg/nvidia-nodes.py" component/usr/libexec/nvidia-nodes.py
cmp "$src/tools/planux-gpu-recover" component/usr/libexec/planux-gpu-recover
test -x component/usr/libexec/planux-gpu-recover
for fw in gsp_{ga,tu}10x ucodes_{ga,tu}10x; do
    cmp "payload/firmware/$fw.bin" "component/lib/firmware/nvidia/$version/$fw.bin"
done
LD_LIBRARY_PATH="$tmp/component/usr/lib" python3 - <<'PY'
import ctypes
import json
from pathlib import Path
lib = Path("component/usr/lib")
for link in lib.rglob("*"):
    if link.is_symlink():
        assert link.is_file(), link
    elif link.is_file():
        ctypes.CDLL(str(link))
for manifest in Path("component/usr/share").rglob("*.json"):
    data = json.loads(manifest.read_text())
    for entry in data.get("layers", [data.get("ICD")]):
        if entry:
            assert (lib / entry["library_path"]).is_file(), manifest
for name in ["libEGL_nvidia.so.0", "libGLX_nvidia.so.0", "libcuda.so.1",
             "libnvidia-ml.so.1", "gbm/nvidia-drm_gbm.so", "libnvidia-egl-gbm.so.1",
             "libnvidia-egl-wayland.so.1", "libnvidia-egl-wayland2.so.1"]:
    ctypes.CDLL(str(lib / name))
print("NVIDIA firmware, ELF loading and vendor manifests passed")
PY
