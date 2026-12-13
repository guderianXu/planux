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
  local base codex
  base=$(input_digest "$source_dir/package/planux-base" "$source_dir"/src/{Makefile,LICENSE,*.c,*.h})
  codex=$(input_digest "$source_dir/package/planux-codex")
  refresh_package planux-base "$base"
  refresh_package planux-codex "$codex"
  refresh_package planux-btop "$(input_digest "$source_dir/package/planux-btop")"
}

refresh_desktop() {
  local style qt packages package recipe features
  refresh_base
  style=$(input_digest "$source_dir/window-style")
  qt=$(grep -E '^BR2_PACKAGE_QT6(BASE|WAYLAND)' "$output_dir/.config")
  packages=(planux-clash-verge planux-desktop-preview planux-codex-desktop planux-firefox planux-librime planux-rime-data
            planux-session planux-greeter planux-desktop-menu planux-cjk-font planux-inter
            planux-nvidia planux-cuda python-nvidia-ml-py python-nvitop)
  if grep -qx 'BR2_PACKAGE_PLANUX_SWAY=y' "$output_dir/.config"; then
    packages+=(planux-sway)
  fi
  for package in ncurses python3; do
    features=$(grep "^BR2_PACKAGE_${package^^}" "$output_dir/.config")
    refresh_package "$package" "$features"
  done
  for package in "${packages[@]}"; do
    recipe=$(input_digest "$source_dir/package/$package")
    case "$package" in
      planux-clash-verge) refresh_package "$package" "$recipe" "$clash_ref" "$style" ;;
      planux-desktop-preview) refresh_package "$package" "$recipe" "$desktop_ref" "$style" "$qt" ;;
      planux-codex-desktop) refresh_package "$package" "$recipe" "$desktop_ref" "$qt" ;;
      planux-greeter) refresh_package "$package" "$recipe" "$style" \
        "$(input_digest "$source_dir/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg")" ;;
      planux-firefox) refresh_package "$package" "$recipe" "$style" ;;
      *) refresh_package "$package" "$recipe" ;;
    esac
  done

  for package in libgtk3 qt6base qt6wayland; do
    recipe=$(input_digest "$source_dir/patches-desktop/$package")
    case "$package" in
      libgtk3) features=$(grep '^BR2_PACKAGE_LIBGTK3' "$output_dir/.config") ;;
      qt6base) features=$(grep '^BR2_PACKAGE_QT6BASE' "$output_dir/.config") ;;
      qt6wayland)
        features="$qt $style"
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
