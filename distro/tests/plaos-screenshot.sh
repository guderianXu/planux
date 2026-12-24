#!/usr/bin/env bash
# Qt Quick component tests in an isolated session. No system image or live clipboard.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for change in "$root"/distro/package/planux-desktop-preview/[0-9]*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$change"
done
python3 "$root/distro/window-style/generate.py" cpp > linux-desktop/planuxwindowstyle.h
cd linux-desktop/compositor
cp "$root/distro/tests/plaos-screenshot.cpp" .
"$(qmake6 -query QT_INSTALL_LIBEXECS)/moc" plaos-screenshot.cpp -o plaos-screenshot.moc
flags=()
if [[ -n ${PLANUX_TEST_OCR_WORKER:-} ]]; then
    [[ -x $PLANUX_TEST_OCR_WORKER && $PLANUX_TEST_OCR_WORKER == /* ]]
    flags+=("-DPLANUX_OCR_WORKER=\"$PLANUX_TEST_OCR_WORKER\"")
fi
g++ -std=c++20 -fPIC "${flags[@]}" plaos-screenshot.cpp screenshot_{file_writer,selection_geometry,selection_overlay,ui}.cpp \
    $(pkg-config --cflags --libs Qt6Test Qt6Quick Qt6Concurrent) -o test
mkdir -p "$work/home"
export HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_RUNTIME_DIR="$work"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
timeout 90 ./test
