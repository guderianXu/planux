#!/usr/bin/env bash
# Only build into a caller-supplied scratch directory. Never use host modules_install.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
src=${1:?kernel source}
kernel=${2:?kernel output}
cross=${3:?cross prefix}
out=${4:?empty module build directory}
module=3rdparty/open-gpu-kernel-modules
release=$(cat "$kernel/include/config/kernel.release")
version=$(cat "$repo/distro/package/planux-nvidia/version")
[[ $# == 4 || ( $# == 5 && $5 == --worktree ) ]] || exit 2
mkdir "$out"
if [[ ${5:-} == --worktree ]]; then
    # Explicit development tests only. Use tracked sources directly, never
    # untracked objects, downloaded assets or a previous module build.
    ref=worktree
    [[ -e "$repo/$module/.git" ]]
    git -C "$repo/$module" ls-files -z |
        tar -C "$repo/$module" --null --no-recursion -cf - -T - | tar -xf - -C "$out"
    cmp "$repo/$module/kernel-open/nvidia/nv.c" "$out/kernel-open/nvidia/nv.c"
else
    ref=$(git -C "$repo" rev-parse --verify ":$module")
    git -C "$repo/$module" archive "$ref" | tar -xf - -C "$out"
fi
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
