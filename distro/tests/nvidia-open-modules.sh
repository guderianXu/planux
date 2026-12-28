#!/usr/bin/env bash
# Compile and index the pinned modules or explicitly test tracked working sources.
set -euo pipefail
if [[ $# -gt 1 || ( $# == 1 && $1 != --worktree ) ]]; then
    echo "Usage: $0 [--worktree]" >&2
    exit 2
fi
repo=$(cd "$(dirname "$0")/../.." && pwd)
cache=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
source "$repo/distro/tools/desktop-paths.sh"
kernel="$cache/$uefi_output/kernel"
host="$cache/$desktop_output/host"
cross="$host/bin/x86_64-buildroot-linux-gnu-"
if [[ ! -s $kernel/Module.symvers || ! -x ${cross}gcc ]]; then
    echo 'Requires an existing Planux kernel build tree and desktop toolchain.' >&2
    exit 1
fi
version=$(cat "$kernel/include/config/kernel.release")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export PATH="$host/bin:$host/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
bash "$repo/distro/tools/build-nvidia-modules.sh" "${kernel%/kernel}/linux-${version%-uefi}" \
    "$kernel" "$cross" "$tmp/modules" "$@"
mkdir -p "$tmp/index/lib/modules/$version"
cp "$kernel"/modules.{builtin,builtin.modinfo,order} "$tmp/index/lib/modules/$version/"
bash "$repo/distro/tools/index-nvidia-modules.sh" "$tmp/modules/kernel-open" "$tmp/index" "$version" "$cross"
modprobe -d "$tmp/index" -S "$version" --show-depends nvidia-drm > "$tmp/deps"
for name in nvidia nvidia-modeset nvidia-drm; do
    grep -Fq "/updates/$name.ko" "$tmp/deps"
done
echo 'NVIDIA module dependency index passed'
params=$(modinfo -F parm "$tmp/index/lib/modules/$version/updates/nvidia.ko")
if [[ ${1:-} == --worktree ]] || grep -q '^pm_hibernate_balanced:' <<< "$params"; then
    grep '^pm_hibernate_balanced:' <<< "$params"
    bash "$repo/distro/tests/nvidia-pm.sh" "$kernel" "$tmp/modules" "$cross"
fi
