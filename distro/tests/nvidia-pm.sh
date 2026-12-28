#!/usr/bin/env bash
# Takes the configured kernel output and the completed NVIDIA module build.
# Build only a test object, then run it without a kernel module or GPU.
set -euo pipefail
tests=$(cd "$(dirname "$0")/nvidia-pm" && pwd)
kernel=$(realpath "${1:?configured kernel output}")
nv=$(realpath "${2:?NVIDIA module build directory}/kernel-open")
cross=${3:-}
test -f "$nv/nvidia/nv.c"
test -d "$nv/conftest"
grep -qx CONFIG_HIBERNATION=y "$kernel/.config"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp "$tests"/{Kbuild,pm-check.c} "$tmp/"
make -s -C "$kernel" M="$tmp" NV_SRC="$nv" ARCH=x86_64 CROSS_COMPILE="$cross" pm-check.o
# Static linking avoids exporting the module's init_module as a libc symbol.
gcc -static -no-pie -Wl,--gc-sections "$tmp/pm-check.o" -o "$tmp/check"
timeout 10 "$tmp/check"
