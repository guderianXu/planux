#!/bin/sh
set -eu

target_dir=$1
test -x "${target_dir}/bin/planux-sh"
if [ -n "${BR2_CONFIG:-}" ] && grep -qx 'BR2_SYSTEM_BIN_SH_DASH=y' "$BR2_CONFIG"; then
    test -x "${target_dir}/bin/dash"
    ln -sfn dash "${target_dir}/bin/sh"
else
    ln -sfn planux-sh "${target_dir}/bin/sh"
fi
mkdir -p "${target_dir}/var"
ln -sfnT ../run "${target_dir}/var/run"
# OpenSSH resolves its home directory from the account entry.
sed -i '/^root:/s|:/root:|:/data:|' "${target_dir}/etc/passwd"
test ! -e "${target_dir}/bin/busybox"
test ! -e "${target_dir}/bin/bash"
