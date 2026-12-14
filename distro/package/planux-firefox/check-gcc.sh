#!/bin/bash
# Verify the configured compiler commands and the exact sysroot used by Rust.
set -eu
config=$1/config/autoconf.mk
value() { sed -n "s/^$1 = //p" "$config"; }
require() {
    if ! "$@"; then
        echo "Unexpected Firefox toolchain in $config ($*)" >&2
        exit 1
    fi
}
require test "$(value CC_TYPE)" = gcc
for key in CC HOST_CC CXX HOST_CXX; do
    command_line=$(value "$key")
    driver=${command_line%% *}
    case "$key:${driver##*/}" in
        CC:*gcc|HOST_CC:*gcc|CXX:*g++|HOST_CXX:*g++) ;;
        *) echo "Unexpected $key compiler $driver" >&2; exit 1 ;;
    esac
done
require test -z "$(value MOZ_CLANG_PATH)"
require test "$(value MOZ_BINDGEN_GCC_HEADERS)" = 1
require test -z "$(value MOZ_USING_WASM_SANDBOXING)"
cxx=$(value CXX)
root=$("${cxx%% *}" -print-sysroot)
require test -d "$root"
require grep -Fq -- "--sysroot=$root " "$config"
require grep -q '^BINDGEN_SYSTEM_FLAGS .*--gcc-install-dir=' "$config"
