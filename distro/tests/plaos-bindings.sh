#!/usr/bin/env bash
# Exercise QML models and scheduling on the host without a DRM device.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
p=$root/3rdparty/plaos/linux-desktop/compositor
source "$root/distro/tests/plaos-qt-host.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
g++ -std=c++20 -fPIC -I"$p" "$root/distro/tests/plaos-bindings.cpp" \
    $(pkg-config --cflags --libs Qt6Quick) -o bindings
HOME=$tmp XDG_RUNTIME_DIR=$tmp QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software timeout 20 ./bindings
