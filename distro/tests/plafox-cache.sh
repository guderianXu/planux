#!/usr/bin/env bash
# Exercise invalidation with a real Git index and a simulated Buildroot output.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
source_dir=$tmp/distro
output_dir=$tmp/out
checkout=$tmp/3rdparty/plafox
pkg=$source_dir/package/planux-plafox
mkdir -p "$source_dir/package" "$output_dir" "$checkout"/{browser/{config,branding/plafox,themes/linux,base/content},toolkit/content}
cp -R "$root/package/planux-plafox" "$source_dir/package/"
cp -R "$root/window-style" "$source_dir/"
source "$root/tools/package-cache.sh"
build=$output_dir/build/planux-plafox-$(awk '$1=="PLANUX_PLAFOX_VERSION" {print $3}' "$pkg/planux-plafox.mk")
touch "$output_dir/.config" "$checkout"/{mach,browser/config/version_display.txt,browser/branding/plafox/moz.build,toolkit/content/license.html}
css=browser/themes/linux/browser.css
echo first > "$checkout/$css"
echo original > "$checkout/browser/base/content/has space.js"
module=browser/components/tabbrowser/TabUnloader.sys.mjs
mkdir -p "$checkout/browser/components/"{tabbrowser,search}
echo original > "$checkout/PLAFOX.md"
echo original > "$checkout/browser/components/search/SearchSERPTelemetry.sys.mjs"
echo original > "$checkout/$module"
echo old > "$checkout/browser/native.cpp"
git -C "$checkout" init -q
git -C "$checkout" add .
git -C "$checkout" -c user.name=Test -c user.email=test@example.invalid commit -qm baseline
br=(record_change)
record_change() {
    echo "$1" >> "$tmp/actions"
    case $1 in
        planux-plafox-dirclean) rm -rf -- "$build" ;;
        planux-plafox-clean-for-rebuild) rm -f "$build/.stamp_built" ;;
    esac
}
check() {
    : > "$tmp/actions"
    refresh_plafox style
    [[ $(<"$tmp/actions") == "${1:-}" ]]
}
finish_build() {
    if [[ ! -d $build ]]; then
        mkdir -p "$build/obj/dist/bin" "$build/obj/faster"
        tar -xf "$PLANUX_PLAFOX_SNAPSHOT" -C "$build"
        cp "$PLANUX_PLAFOX_SNAPSHOT.tree" "$build/.planux-tree"
        echo library > "$build/obj/dist/bin/libxul.so"
        touch "$build/obj/faster/Makefile"
    fi
    rm -f "$build/.planux-build-mode"
    touch "$build/.stamp_built"
}
check planux-plafox-dirclean
finish_build
check
echo changed >> "$pkg/gtk-wayland.immodules"
check planux-plafox-clean-for-reinstall
echo changed >> "$pkg/planux-prefs.js"
check planux-plafox-clean-for-reinstall
echo second > "$checkout/$css"
git -C "$checkout" add "$css"
echo third > "$checkout/$css"
echo modified > "$checkout/browser/base/content/has space.js"
echo updated > "$checkout/$module"
echo updated > "$checkout/PLAFOX.md"
echo updated > "$checkout/browser/components/search/SearchSERPTelemetry.sys.mjs"
check planux-plafox-clean-for-rebuild
[[ $(<"$build/.planux-build-mode") == faster && $(head -1 "$build/$css") == third ]]
[[ $(<"$build/browser/base/content/has space.js") == modified ]]
[[ $(<"$build/$module") == updated ]]
[[ $(<"$build/PLAFOX.md") == updated ]]
[[ $(<"$build/browser/components/search/SearchSERPTelemetry.sys.mjs") == updated ]]
[[ $(git -C "$checkout" show ":$css") == second ]]
finish_build
check
echo first > "$checkout/$css"
check planux-plafox-clean-for-rebuild
[[ $(grep -c -- '--planux-titleHeight:' "$build/$css") == 1 ]]
finish_build
echo new > "$checkout/browser/native.cpp"
check planux-plafox-clean-for-rebuild
[[ $(<"$build/.planux-build-mode") == build && $(<"$build/browser/native.cpp") == new ]]
[[ $(<"$build/obj/dist/bin/libxul.so") == library ]]
# An interrupted build must never be treated as a successful cache hit.
check planux-plafox-dirclean
finish_build
rm "$checkout/browser/native.cpp"
check planux-plafox-dirclean
finish_build
[[ ! -e $build/browser/native.cpp ]]
echo changed >> "$pkg/mozconfig"
check planux-plafox-dirclean
finish_build
echo BR2_GCC_VERSION_15_X=y >> "$output_dir/.config"
check planux-plafox-dirclean
echo 'Plafox incremental build checks passed'
