#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
p=$root/3rdparty/plaos/linux-desktop/compositor
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
cd "$t"
source "$root/distro/tests/plaos-qt-host.sh"
inc=$(pkg-config --variable=includedir Qt6Core)
flags=(-std=c++20 -fPIC -I. -I"$p" -I"$t")
for mod in QtGui QtCore QtWaylandCompositor QtQuick QtQml; do flags+=("-I$inc/$mod/$qt_version" "-I$inc/$mod/$qt_version/$mod"); done
for proto in staging/fractional-scale/fractional-scale-v1 unstable/xdg-output/xdg-output-unstable-v1 stable/viewporter/viewporter; do
    stem=${proto##*/}
    for tool in server-header client-header; do
        wayland-scanner "$tool" "/usr/share/wayland-protocols/$proto.xml" "$t/$stem-${tool%-header}-protocol.h"
    done
    wayland-scanner private-code "/usr/share/wayland-protocols/$proto.xml" "$t/$stem.c"
    gcc -c "$t/$stem.c" -o "$t/$stem.o"
done
mods="Qt6WaylandCompositor Qt6Quick Qt6Gui Qt6Core wayland-server wayland-client"
g++ "${flags[@]}" "$root/distro/tests/plaos-outputs.cpp" "$p/native_outputs.cpp" "$t/"*.o \
    $(pkg-config --cflags --libs $mods) -o "$t/outputs"
export XDG_RUNTIME_DIR=$t QT_QPA_PLATFORM=minimal
timeout 15 "$t/outputs"
timeout 15 "$t/outputs" --shell
