# Sourced by the desktop and command-line builders after defconfig.
# Buildroot does not track local source edits or changed package options.
input_digest() {
  find "$@" -type f ! -name '*.pyc' ! -name '*.o' -print0 |
    sort -z | xargs -0 -r sha256sum | sha256sum
}

refresh_package() {
  local package=$1 stamp="$output_dir/.planux-$1-inputs" digest
  shift
  digest=$(printf '%s\0' "$@" | sha256sum)
  if [[ ! -f $stamp || $(<"$stamp") != "$digest" ]]; then
    "${br[@]}" "$package-dirclean"
    printf '%s\n' "$digest" > "$stamp"
  fi
}

refresh_base() {
  local base codex codex_tree package
  base=$(input_digest "$source_dir/package/planux-base" "$source_dir"/src/{Makefile,LICENSE,*.c,*.h})
  codex=$(input_digest "$source_dir/package/planux-codex")
  export PLANUX_CODEX_SNAPSHOT="$output_dir/planux-codex-source.tar"
  codex_tree=$(bash "$source_dir/package/planux-codex/snapshot.sh" \
    "$source_dir/../3rdparty/plaagent/3rdparty/codex" "$PLANUX_CODEX_SNAPSHOT") || return 1
  refresh_package planux-base "$base" "$(grep -E '^BR2_PACKAGE_(PLANUX_DESKTOP_PREVIEW|COREUTILS)=' "$output_dir/.config")"
  for package in coreutils p7zip; do
    grep -qx "BR2_PACKAGE_${package^^}=y" "$output_dir/.config" || continue
    refresh_package "$package" "$(input_digest "$source_dir/tools/command-tools.mk")"
  done
  refresh_package planux-codex "$codex" "$codex_tree"
  refresh_package planux-btop "$(input_digest "$source_dir/package/planux-btop")"
}

refresh_desktop() {
  local style qt packages package recipe features development symbol plafox_tree
  refresh_base
  export PLANUX_PLAFOX_SNAPSHOT="$output_dir/planux-plafox-source.tar"
  plafox_tree=$(bash "$source_dir/package/planux-plafox/snapshot.sh" \
    "$source_dir/../3rdparty/plafox" "$PLANUX_PLAFOX_SNAPSHOT") || return 1
  refresh_package tzdata "$(grep '^BR2_TARGET_\(LOCALTIME\|TZ_\)' "$output_dir/.config")"
  style=$(input_digest "$source_dir/window-style")
  qt=$(grep -E '^BR2_PACKAGE_QT6(BASE|WAYLAND)' "$output_dir/.config")
  # Enabling Qt Test also requires a matching host Test library and qmltestrunner.
  features=$(awk '/^BR2_PACKAGE_HOST_QT6BASE/ {print}' "$output_dir/.config")
  refresh_package host-qt6base "$features"
  refresh_package host-qt6declarative "$features"
  development=$(input_digest "$source_dir/tools/desktop-development.mk")
  refresh_package cmake "$development"
  for package in qt6declarative qt6shadertools qt6svg; do
    refresh_package "$package" "$development" "$qt"
  done
  packages=(planux-clash-verge planux-desktop-preview planux-portal planux-codex-desktop planux-placode planux-dbusmenu planux-plafox planux-librime planux-rime-data
            planux-session planux-greeter planux-desktop-menu planux-cjk-font planux-inter planux-player
            planux-nvidia planux-cuda planux-ninja python-nvidia-ml-py python-nvitop)
  if grep -qx 'BR2_PACKAGE_PLANUX_SWAY=y' "$output_dir/.config"; then
    packages+=(planux-sway)
  fi
  for package in ncurses python3 util-linux libopenssl sqlite; do
    symbol=${package^^}
    features=$(grep "^BR2_PACKAGE_${symbol//-/_}" "$output_dir/.config")
    refresh_package "$package" "$features"
  done
  local placv_inputs
  placv_inputs=$(input_digest "$source_dir/package/planux-placv")
  refresh_package planux-placv "$placv_inputs" "$placv_ref"
  for package in "${packages[@]}"; do
    recipe=$(input_digest "$source_dir/package/$package")
    case "$package" in
      planux-session|planux-greeter|planux-desktop-menu)
        recipe+=" $(input_digest "$source_dir/src/desktop-account.h")" ;;
    esac
    case "$package" in
      planux-clash-verge) refresh_package "$package" "$recipe" "$clash_ref" "$style" ;;
      planux-desktop-preview) refresh_package "$package" "$recipe" "$desktop_ref" "$style" "$qt" "$placv_ref" "$placv_inputs" \
        "$(input_digest "$source_dir/qt-common")" "$(input_digest "$source_dir/package/planux-portal/macoslinux-portals.conf")" ;;
      planux-codex-desktop) refresh_package "$package" "$recipe" "$plaagent_ref" "$desktop_ref" "$qt" "$(input_digest "$source_dir/qt-common")" ;;
      planux-player) refresh_package "$package" "$recipe" "$qt" "$(input_digest "$source_dir/qt-common")" ;;
      planux-greeter) refresh_package "$package" "$recipe" "$style" \
        "$(input_digest "$source_dir/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg")" ;;
      planux-plafox) refresh_package "$package" "$recipe" "$style" "$plafox_tree" ;;
      planux-placode) refresh_package "$package" "$recipe" "$placode_ref" ;;
      *) refresh_package "$package" "$recipe" ;;
    esac
  done

  for package in libgtk3 qt6base qt6wayland; do
    recipe=$(input_digest "$source_dir/patches-desktop/$package")
    case "$package" in
      libgtk3) features=$(grep '^BR2_PACKAGE_LIBGTK3' "$output_dir/.config") ;;
      qt6base) features="$development $(grep '^BR2_PACKAGE_QT6BASE' "$output_dir/.config")" ;;
      qt6wayland)
        features="$qt $style $development"
        refresh_package host-qt6wayland "$recipe" "$style"
        ;;
    esac
    refresh_package "$package" "$recipe" "$features"
  done
  features=$(grep -E '^BR2_PACKAGE_(SEATD|SYSTEMD_LOGIND)' "$output_dir/.config")
  refresh_package seatd "$features"
  for package in weston wlroots; do
    grep -qx "BR2_PACKAGE_${package^^}=y" "$output_dir/.config" || continue
    features=$(grep -E "^BR2_PACKAGE_(${package^^}|MESA3D_VULKAN_DRIVER=|VULKAN_LOADER=)" "$output_dir/.config")
    refresh_package "$package" "$features"
  done

  # Track optional features selected indirectly by GTK and WebKit.
  for package in cairo harfbuzz libxml2 freetype libcurl ffmpeg; do
    case "$package" in
      cairo) features=CAIRO ;;
      harfbuzz|libxml2) features="${package^^}|ICU" ;;
      freetype) features='FREETYPE|BROTLI' ;;
      libcurl) features='LIBCURL|BROTLI|NGHTTP2|LIBPSL' ;;
      ffmpeg) features='FFMPEG|LIBVA=|LIBDRM=' ;;
    esac
    features=$(awk "/^BR2_PACKAGE_($features)/" "$output_dir/.config")
    refresh_package "$package" "$features"
  done
}
