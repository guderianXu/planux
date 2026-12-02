#!/bin/sh
set -eu

target_dir=$1
test -x "${target_dir}/bin/planux-sh"
ln -sfn planux-sh "${target_dir}/bin/sh"
mkdir -p "${target_dir}/var"
ln -sfnT ../run "${target_dir}/var/run"
# OpenSSH resolves its home directory from the account entry.
sed -i '/^root:/s|:/root:|:/data:|' "${target_dir}/etc/passwd"
test ! -e "${target_dir}/bin/busybox"
test ! -e "${target_dir}/bin/bash"
