#!/usr/bin/env bash
# Native UI and policy checks. No system image or live account is needed.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-qt-host.sh"
pkg=$root/distro/package/planux-greeter
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
gcc -std=c11 -Wall -Wextra -Werror "$pkg/tests/policy-test.c" -o "$tmp/policy"
"$tmp/policy"
python3 -B "$pkg/tests/installer-test.py"
python3 "$root/distro/window-style/generate.py" cpp > "$tmp/planuxwindowstyle.h"
python3 "$pkg/boot-mark.py" \
    "$root/distro/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg" "$tmp/boot-mark.svg"
cp "$pkg/Greeter.qml" "$pkg/Installer.qml" "$pkg/moonlake.png" "$pkg/install-drive.svg" "$pkg/try-desktop.svg" "$tmp/"
cp "$root/distro/package/planux-desktop-preview/assets/wallpapers/tide-moon.png" "$tmp/"
plaos_host_moc "$pkg/main.cpp" -o "$tmp/main.moc"
flags=(-std=c++17 -Wall -Wextra -Werror -fPIC -I"$tmp" -I"$root/distro/window-style")
out=$cache/$desktop_output
qt=$out/target
loader=$qt/lib/ld-linux-x86-64.so.2
runner=()
# Buildroot's host Qt tools omit PNG and font rendering. When available,
# run the test with the existing x86-64 desktop libraries, read-only.
if [[ $(uname -m) == x86_64 && -x $loader && -x $out/host/bin/x86_64-linux-g++ &&
      -f $qt/usr/lib/qt6/plugins/platforms/libqoffscreen.so && $qt_qmake == "$out/host/bin/qmake6" ]]; then
    unset PKG_CONFIG_PATH LD_LIBRARY_PATH
    "$out/host/bin/x86_64-linux-g++" "${flags[@]}" "$pkg/tests/ui-test.cpp" \
        $("$out/host/bin/pkg-config" --cflags --libs Qt6Quick) -o "$tmp/ui"
    runner=("$loader" --library-path "$qt/lib:$qt/usr/lib")
    "$out/host/bin/x86_64-linux-gcc" -Wall -Wextra -Werror "$pkg/gpt-edit.c" -lfdisk -o "$tmp/gpt-edit"
    python3 -B "$pkg/tests/gpt-test.py" "${runner[@]}" "$tmp/gpt-edit"
    echo "<fontconfig><dir>$qt/usr/share/fonts</dir><cachedir>$tmp</cachedir></fontconfig>" > "$tmp/fonts.conf"
    export FONTCONFIG_FILE=$tmp/fonts.conf QT_PLUGIN_PATH=$qt/usr/lib/qt6/plugins QML_IMPORT_PATH=$qt/usr/lib/qt6/qml
else
    if pkg-config --exists fdisk; then
        gcc -Wall -Wextra -Werror "$pkg/gpt-edit.c" $(pkg-config --cflags --libs fdisk) -o "$tmp/gpt-edit"
        python3 -B "$pkg/tests/gpt-test.py" "$tmp/gpt-edit"
    else
        echo "Skipping GPT helper checks (libfdisk development files unavailable)" >&2
    fi
    g++ "${flags[@]}" "$pkg/tests/ui-test.cpp" $(pkg-config --cflags --libs Qt6Quick) -o "$tmp/ui"
fi
if [[ $# == 1 ]]; then mkdir -p -- "$1"; fi
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    timeout 15 "${runner[@]}" "$tmp/ui" "$tmp/Greeter.qml" "$@"
echo 'Installer, greeter setup, validation, keyboard focus, login and private socket checks passed'
