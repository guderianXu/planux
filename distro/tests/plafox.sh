#!/usr/bin/env bash
# Test the package in a temporary directory. Optionally inspect a configured build.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pkg=$src/package/planux-plafox
branding=$src/../3rdparty/plafox/browser/branding
dest=$tmp/target/usr
apps=$dest/share/applications
dist=$tmp/obj/dist/plafox
mkdir -p "$apps" "$dist/browser/chrome/icons/default"
touch "$apps/firefox.desktop"
cp "$branding/official/default128.png" "$dist/browser/chrome/icons/default/"
install -m 755 /bin/true "$dist/plafox"
make -s -C "$tmp" -f - BR2_EXTERNAL_PLANUX_PATH="$src" TARGET_DIR="$tmp/target" <<'MAKE'
INSTALL = install
include $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-plafox/planux-plafox.mk
check:
	$(PLANUX_PLAFOX_INSTALL_TARGET_CMDS)
MAKE
test -x "$dest/bin/plafox"
test -x "$dest/lib/plafox/plafox"
test "$(readlink "$dest/bin/firefox")" = plafox
test ! -e "$apps/firefox.desktop"
test -s "$dest/share/icons/hicolor/128x128/apps/plafox.png"
grep -Fq 'plafox /usr/lib/plafox/plafox "$@"' "$dest/bin/plafox"
for entry in Name=Plafox Icon=plafox 'Exec=/usr/bin/plafox %u' StartupWMClass=plafox-default; do
    grep -Fxq "$entry" "$apps/plafox.desktop"
done
for type in text/html application/xhtml+xml x-scheme-handler/{http,https}; do
    grep -Fxq "$type=plafox.desktop;" "$src/board/x86_64/overlay-desktop/etc/xdg/mimeapps.list"
done
if [[ $# == 1 ]]; then
    for key in BASENAME=Plafox DISPLAYNAME=Plafox NAME=plafox REMOTINGNAME=plafox-default VENDOR=Planux UA_NAME=Firefox; do
        grep -Fxq "MOZ_APP_${key/=/ = }" "$1/config/autoconf.mk"
    done
    grep -Fxq 'MOZ_PKG_APPNAME = plafox' "$1/config/autoconf.mk"
    resources=$1/dist/bin/browser
    grep -Fxq -- '-brand-full-name = Plafox' "$resources/localization/en-US/branding/brand.ftl"
    for name in about firefox; do
        cmp "$branding/plafox/content/plafox-wordmark.svg" "$resources/chrome/browser/content/branding/$name-wordmark.svg"
    done
fi
echo 'Plafox package and desktop integration passed'
