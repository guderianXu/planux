#!/usr/bin/env bash
# Run the packaged compositor's transition clock without a display or system image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-qt-host.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$root"/distro/package/planux-desktop-preview/[0-9]*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
python3 "$root/distro/window-style/generate.py" cpp > linux-desktop/planuxwindowstyle.h
cd linux-desktop/compositor
plaos_host_moc compositor_window.h -o moc.cpp
g++ -std=c++20 -fPIC -I. -include QtWaylandCompositor/QtWaylandCompositor \
    "$root/distro/tests/plaos-minimize.cpp" compositor_window.cpp motion_helper.cpp moc.cpp \
    $(pkg-config --cflags --libs Qt6WaylandCompositor wayland-server) -o minimize
HOME=$tmp XDG_CONFIG_HOME=$tmp/config XDG_RUNTIME_DIR=$tmp QT_QPA_PLATFORM=minimal \
    QT_QUICK_BACKEND=software timeout 15 ./minimize
