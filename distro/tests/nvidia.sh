#!/usr/bin/env bash
# Host checks only. Resolve Buildroot configuration in a fresh directory.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
br=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/buildroot-2026.08.1
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
# Buildroot's optional local version probe need not walk every desktop submodule.
export GIT_CEILING_DIRECTORIES="$(dirname "$src")"
python3 -I "$src/tests/nvidia-nodes.py"
for variant in archive cli standard iris; do
    case $variant in
        archive) cp "$src/archive/0.1/planux_x86_64_defconfig" "$tmp/config" ;;
        cli) cp "$src/configs/planux_c_x86_64_defconfig" "$tmp/config" ;;
        standard) bash "$src/tools/desktop-config.sh" 0 > "$tmp/config" ;;
        iris) bash "$src/tools/desktop-config.sh" 1 > "$tmp/config" ;;
    esac
    make_br=(make -s -C "$br" O="$tmp/$variant" BR2_EXTERNAL="$src")
    "${make_br[@]}" BR2_DEFCONFIG="$tmp/config" defconfig >/dev/null 2>"$tmp/config.err" || {
        cat "$tmp/config.err" >&2
        exit 1
    }
    if grep -q 'error:' "$tmp/config.err"; then cat "$tmp/config.err" >&2; exit 1; fi
    grep -qx BR2_TOOLCHAIN_USES_GLIBC=y "$tmp/$variant/.config"
    if [[ $variant == archive ]]; then echo "archive glibc configuration passed"; continue; fi
    for package in PLANUX_PLAAGENT_CORE PLANUX_BTOP LIBCAP QT6BASE_NETWORK BUBBLEWRAP OPENSSL DASH; do
        grep -qx "BR2_PACKAGE_$package=y" "$tmp/$variant/.config" || { echo "$variant missing $package"; exit 1; }
    done
    vars=$("${make_br[@]}" printvars VARS='RUSTC_TARGET_NAME MESA3D_CONF_OPTS MESA3D_FINAL_DEPENDENCIES GNU_TARGET_NAME PLANUX_CLASH_VERGE_FINAL_DEPENDENCIES PLANUX_NVIDIA_VERSION QT6BASE_CONF_OPTS')
    [[ $vars == *"GNU_TARGET_NAME=x86_64-buildroot-linux-gnu"* ]]
    deps=$("${make_br[@]}" planux-plaagent-core-show-recursive-depends)
    if grep -Eq '(^| )(host-)?(cargo|rust|rustc|rust-bin|ripgrep)( |$)' <<< "$deps"; then
        echo "Unexpected CLI dependency: $deps" >&2
        exit 1
    fi
    if [[ $variant == cli ]]; then
        grep -qx BR2_SYSTEM_BIN_SH_NONE=y "$tmp/$variant/.config"
        if grep -Eq '^BR2_PACKAGE_(PLANUX_NVIDIA|PLANUX_CUDA|PYTHON_NVITOP|PLANUX_PLAAGENT_DESKTOP|PLANUX_PLACODE)=y$' "$tmp/$variant/.config"; then exit 1; fi
        echo "CLI glibc configuration passed"
        continue
    fi
    [[ $vars == *"RUSTC_TARGET_NAME=x86_64-unknown-linux-gnu"* ]] # Other desktop packages use Rust.
    if grep -Eq '^BR2_PACKAGE_(WESTON[^=]*|SEATD_BUILTIN)=y$' "$tmp/$variant/.config"; then
        echo "Unexpected development compositor or in-process seat backend in $variant" >&2
        exit 1
    fi
    for symbol in PLANUX_GREETER QT6WAYLAND_COMPOSITOR SEATD_DAEMON LIBINPUT XKEYBOARD_CONFIG; do
        grep -qx "BR2_PACKAGE_$symbol=y" "$tmp/$variant/.config"
    done
    grep -qx BR2_PACKAGE_BASH=y "$tmp/$variant/.config"
    grep -qx BR2_PACKAGE_PLANUX_PLAAGENT_DESKTOP=y "$tmp/$variant/.config"
    if grep -qx 'BR2_PACKAGE_GDAL=y' "$tmp/$variant/.config"; then
        echo "Unexpected external GIS dependency in $variant" >&2
        exit 1
    fi
    drivers=amd
    if [[ $variant == iris ]]; then drivers=amd,intel; fi
    [[ " $vars " == *" -Dvulkan-drivers=$drivers "* ]]
    if grep -Eq '^BR2_PACKAGE_(MESA3D_GALLIUM_DRIVER_(NOUVEAU|ZINK)|LIBDRM_NOUVEAU)=y$' "$tmp/$variant/.config"; then
        echo "Unexpected secondary graphics driver in $variant" >&2
        exit 1
    fi
    for token in -DFEATURE_vulkan=ON host-python-glslang -Dvulkan-manifest-per-architecture=false; do
        [[ $vars == *"$token"* ]] || { echo "$variant missing $token" >&2; exit 1; }
    done
    grep -qx BR2_PACKAGE_VULKAN_TOOLS=y "$tmp/$variant/.config"
    grep -qx BR2_PACKAGE_QT6BASE_WIDGETS=y "$tmp/$variant/.config"
    grep -qx 'BR2_GCC_VERSION="15.3.0"' "$tmp/$variant/.config"
    grep -qx BR2_TOOLCHAIN_BUILDROOT_CXX=y "$tmp/$variant/.config"
    [[ $vars == *qt6declarative* && $vars != *webkitgtk* ]]
    grep -qx BR2_SYSTEM_BIN_SH_DASH=y "$tmp/$variant/.config"
    for package in PLANUX_PLACODE LIBNSS CUPS XLIB_LIBXDAMAGE XLIB_LIBXCOMPOSITE \
                   PLANUX_PLAFOX PLANUX_DBUSMENU PLANUX_CLASH_VERGE PLANUX_NVIDIA PLANUX_CUDA \
                   PLANUX_SESSION PLANUX_GREETER PLANUX_DESKTOP_MENU PLANUX_DESKTOP_PREVIEW PLANUX_PLACV \
                   LINUX_PAM SHADOW SEATD_DAEMON XKEYBOARD_CONFIG DBUS \
                   CLANG BINUTILS_TARGET MPC MPFR GMP LIBGLVND_DISPATCH_EGL LIBGLVND_DISPATCH_GL LIBGLVND_DISPATCH_GLES MESA3D_GBM \
                   PYTHON_NVITOP PYTHON_NVIDIA_ML_PY PYTHON_PSUTIL PYTHON3_CURSES PYTHON3_ZLIB NCURSES_WCHAR; do
        grep -qx "BR2_PACKAGE_$package=y" "$tmp/$variant/.config" || { echo "missing $package"; exit 1; }
    done
    [[ $vars == *"-Dglvnd=enabled"* ]]
    [[ $vars == *"PLANUX_NVIDIA_VERSION=$(cat "$src/package/planux-nvidia/version")"* ]]
    echo "$variant NVIDIA and CUDA configuration passed"
done

bash "$src/tests/desktop-renderers.sh"
