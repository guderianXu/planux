#!/usr/bin/env bash
# Give tests that create temporary imports or probe sources their own clean tree.
# Read the working files so an uncommitted desktop change can be tested too.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
desktop=${1:-"$repo/3rdparty/plaos/linux-desktop"}
test ! -e linux-desktop
test -f "$desktop/qml/PlaosDesktop/TopBar.qml"
test -f "$desktop/src/applications/application_lifecycle.h"
mkdir linux-desktop
tar -C "$desktop" --exclude=./build --exclude='./build-*' --exclude=./.git \
    --exclude='__pycache__' --exclude=.pytest_cache -cf - . | tar -C linux-desktop -xf -
