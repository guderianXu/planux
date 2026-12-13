#!/usr/bin/env bash
# Stage only the four native modules and regenerate the target's kmod indexes.
set -euo pipefail
source_dir=${1:?module output}
root=${2:?staging directory}
release=${3:?kernel release}
cross=${4:?cross prefix}
[[ $root == /* && $root != / && -d $root/lib/modules/$release ]]
modules="$root/lib/modules/$release"
names=(nvidia nvidia-modeset nvidia-drm nvidia-uvm)
for name in "${names[@]}"; do
    install -D -m 0644 "$source_dir/$name.ko" "$modules/updates/$name.ko"
    "${cross}strip" --strip-debug "$modules/updates/$name.ko"
done
depmod -b "$root" "$release"
for name in "${names[@]}"; do
    grep -Fq "updates/$name.ko:" "$modules/modules.dep"
done
