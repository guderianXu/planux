#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
patch --silent -p3 --batch plaagent_status.h < <(sed -n '/^--- a\/linux-desktop\/src\/plaagent_status.h/,$p' "$pkg/0110-plaagent.patch")
agent=$root/3rdparty/plaagent/src/platform
testfile=$root/distro/tests/plaagent-integration.cpp
flags=$(pkg-config --cflags Qt6Gui Qt6DBus)
plaos_host_moc $flags "$agent/desktopintegration.h" -o link.cpp
plaos_host_moc $flags plaagent_status.h -o shell.cpp
plaos_host_moc $flags "$testfile" -o plaagent-integration.moc
g++ -std=c++17 -fPIC -I. -I"$agent" $flags "$testfile" shell.cpp link.cpp $(pkg-config --libs Qt6Gui Qt6DBus) -o check
env -u LD_LIBRARY_PATH dbus-run-session -- env LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}" XDG_CONFIG_HOME="$work" ./check
