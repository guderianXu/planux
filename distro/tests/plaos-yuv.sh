#!/usr/bin/env bash
# Build only this diagnostic client. Without arguments it needs no display or GPU.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
protocols=${WAYLAND_PROTOCOLS_DIR:-$(pkg-config --variable=pkgdatadir wayland-protocols)/stable}
for protocol in linux-dmabuf xdg-shell; do
    xml=$protocols/$protocol/$protocol.xml
    if [[ $protocol == linux-dmabuf ]]; then
        xml=$protocols/linux-dmabuf/linux-dmabuf-v1.xml
        if [[ ! -f $xml ]]; then xml=$protocols/../unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml; fi
    fi
    wayland-scanner client-header "$xml" "$protocol.h"
    wayland-scanner private-code "$xml" "$protocol.c"
done
flags=$(pkg-config --cflags --libs libavcodec libavformat libavutil wayland-client libdrm)
"${CC:-cc}" -std=c11 -Wall -Wextra -Wno-unused-parameter -I. "$src/plaos-yuv.c" \
    linux-dmabuf.c xdg-shell.c $flags -o test-yuv
cd - >/dev/null
if (( $# == 0 )); then set -- --self-test; fi
"$work/test-yuv" "$@"
