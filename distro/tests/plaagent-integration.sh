#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
desktop="$root/3rdparty/plaos/linux-desktop/src"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
agent=$root/3rdparty/plaagent/src/platform
testfile=$root/distro/tests/plaagent-integration.cpp
flags=$(pkg-config --cflags Qt6Gui Qt6DBus)
plaos_host_moc $flags "$agent/desktopintegration.h" -o link.cpp
plaos_host_moc $flags "$desktop/plaagent_status.h" -o shell.cpp
plaos_host_moc $flags "$testfile" -o plaagent-integration.moc
g++ -std=c++17 -fPIC -I. -I"$desktop" -I"$agent" $flags "$testfile" shell.cpp link.cpp $(pkg-config --libs Qt6Gui Qt6DBus) -o check
env -u LD_LIBRARY_PATH dbus-run-session -- env LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}" XDG_CONFIG_HOME="$work" ./check
