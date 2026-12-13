#!/bin/bash
# Check the actual font files and Qt fallback without touching a system image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
downloads=${PLANUX_DOWNLOADS:-"$HOME/.cache/planux-dist/downloads"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir fonts cache
cp "$downloads/planux-cjk-font/"{NotoSansCJKsc-{Regular,Medium,Bold}.otf,LICENSE} fonts/
ln -s "$downloads/planux-inter/Inter-4.1.zip" fonts/
(
    cd fonts
    unzip -qj Inter-4.1.zip LICENSE.txt 'extras/ttf/Inter-Regular.ttf' \
        'extras/ttf/Inter-Medium.ttf' 'extras/ttf/Inter-SemiBold.ttf' 'extras/ttf/Inter-Bold.ttf'
    awk '$1 == "sha256" { print $2 "  " $3 }' "$root"/distro/package/planux-{cjk-font,inter}/*.hash |
        sha256sum -c -
)
cp "$(fc-match -f '%{file}' 'DejaVu Sans Mono')" fonts/
cat > fonts.conf <<EOF
<fontconfig>
  <dir>$work/fonts</dir>
  <cachedir>$work/cache</cachedir>
  <include>$root/distro/package/planux-desktop-preview/56-planux-ui.conf</include>
</fontconfig>
EOF
export FONTCONFIG_FILE="$work/fonts.conf" FONTCONFIG_PATH="$work"
check_face() {
    local actual
    actual=$(fc-match -f '%{family[0]}' "$1")
    [[ $actual == "$2" ]] || { echo "$1 resolved to $actual, expected $2" >&2; exit 1; }
}
check_face ':family=sans-serif:lang=zh-cn:charset=41' Inter
check_face ':family=system-ui:charset=7a97' 'Noto Sans CJK SC'
check_face 'monospace:lang=zh-cn:charset=41' 'DejaVu Sans Mono'
python3 "$root/distro/window-style/generate.py" cpp > planuxwindowstyle.h
g++ -std=c++17 -I. -I"$root/distro/window-style" "$root/distro/tests/desktop-typography.cpp" \
    -o check-type $(pkg-config --cflags --libs Qt6Quick)
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=offscreen
for scale in 1 1.25 2; do
    QT_SCALE_FACTOR="$scale" ./check-type
done
