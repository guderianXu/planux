#!/usr/bin/env bash
# Exercise the pinned client with Planux's desktop integration.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
exec bash "$root/3rdparty/plaagent/tests/plaagent-desktop.sh" \
    -DPLAAGENT_PLANUX=ON -DPLANUX_QT_COMMON_DIR="$root/distro/qt-common" \
    -DPLAOS_DIR="$root/3rdparty/plaos/linux-desktop" "$@"
