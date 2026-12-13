#!/usr/bin/env bash
# Only build into a caller-supplied scratch directory. Never use host modules_install.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
src=${1:?kernel source}
kernel=${2:?kernel output}
cross=${3:?cross prefix}
out=${4:?empty module build directory}
module=3rdparty/open-gpu-kernel-modules
ref=$(git -C "$repo" rev-parse --verify ":$module")
release=$(cat "$kernel/include/config/kernel.release")
version=$(cat "$repo/distro/package/planux-nvidia/version")
mkdir "$out"
git -C "$repo/$module" archive "$ref" | tar -xf - -C "$out"
grep -Fxq "NVIDIA_VERSION = $version" "$out/version.mk" || {
    echo "NVIDIA submodule $ref does not match userspace $version" >&2
    exit 1
}
# NVIDIA's OS-independent core does not inherit kbuild's return thunk flag.
# Pass it through the environment so the upstream makefiles still append their flags.
if grep -qx CONFIG_MITIGATION_RETHUNK=y "$kernel/.config"; then
    export CFLAGS="-Wall -mfunction-return=thunk-extern"
fi
make -s -C "$out" -j"${PLANUX_NVIDIA_JOBS:-8}" modules \
    TARGET_ARCH=x86_64 ARCH=x86_64 SYSSRC="$src" SYSOUT="$kernel" \
    CROSS_COMPILE="$cross" CC="${cross}gcc" CXX="${cross}g++" \
    LD="${cross}ld" AR="${cross}ar" OBJCOPY="${cross}objcopy"
for name in nvidia nvidia-modeset nvidia-drm nvidia-uvm; do
    file="$out/kernel-open/$name.ko"
    [[ $(modinfo -F vermagic "$file") == "$release "* ]]
    echo "$name checked against $release"
done
[[ $(modinfo -F version "$out/kernel-open/nvidia.ko") == "$version" ]]
modinfo -F firmware "$out/kernel-open/nvidia.ko" | LC_ALL=C sort -u > "$out/firmware.list"
printf 'nvidia/%s/%s.bin\n' "$version" gsp_ga10x "$version" gsp_tu10x \
    "$version" ucodes_ga10x "$version" ucodes_tu10x | diff -u - "$out/firmware.list"
