#!/usr/bin/env bash
# Compose the desktop defconfig from the common CLI settings and desktop packages.
set -euo pipefail
source_dir=$(cd "$(dirname "$0")/.." && pwd)
source "$source_dir/tools/desktop-paths.sh"
sed \
  -e '/^BR2_PACKAGE_QT6\(BASE\(_NETWORK\)\?\)\?=y$/d' \
  -e 's@^BR2_GLOBAL_PATCH_DIR=.*@BR2_GLOBAL_PATCH_DIR="$(BR2_EXTERNAL_PLANUX_PATH)/patches $(BR2_EXTERNAL_PLANUX_PATH)/patches-desktop"@' \
  -e 's@^BR2_ROOTFS_OVERLAY=.*@BR2_ROOTFS_OVERLAY="$(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-c $(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-desktop"@' \
  -e 's/^BR2_SYSTEM_BIN_SH_NONE=y$/BR2_SYSTEM_BIN_SH_DASH=y/' \
  -e 's@^BR2_STRIP_EXCLUDE_DIRS=.*@BR2_STRIP_EXCLUDE_DIRS="usr/lib/placode usr/local/cuda-13.5"@' \
  -e 's@^BR2_TARGET_ROOTFS_EXT2_SIZE=.*@BR2_TARGET_ROOTFS_EXT2_SIZE="7424M"@' \
  -e 's@^BR2_TARGET_ROOTFS_EXT2_LABEL=.*@BR2_TARGET_ROOTFS_EXT2_LABEL="planux-desktop"@' \
  "${source_dir}/configs/planux_c_x86_64_defconfig"
if [[ $desktop_sway == 1 ]]; then
  cat "${source_dir}/configs/planux_desktop.fragment"
else
  sed 's/^BR2_PACKAGE_PLANUX_SWAY=y$/# BR2_PACKAGE_PLANUX_SWAY is not set/' \
    "${source_dir}/configs/planux_desktop.fragment"
fi
if [[ $1 == 1 ]]; then
  cat "${source_dir}/configs/planux_desktop_iris.fragment"
fi
