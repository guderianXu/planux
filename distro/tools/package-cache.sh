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
  local base agent_core agent_core_tree package
  base=$(input_digest "$source_dir/package/planux-base" "$source_dir"/src/{Makefile,LICENSE,*.c,*.h})
  agent_core=$(input_digest "$source_dir/package/planux-plaagent-core")
  local core="${PLANUX_PLAAGENT_SOURCE_DIR:-$source_dir/../3rdparty/plaagent}/plaagent-core"
  [[ -f "$core/main.cpp" && -f "$core/CMakeLists.txt" ]] || { echo "Missing PlaAgent C++ sources in $core" >&2; return 1; }
  agent_core_tree=$(input_digest "$core") || return 1
  refresh_package planux-base "$base" "$(grep -E '^BR2_PACKAGE_(PLANUX_DESKTOP_PREVIEW|COREUTILS)=' "$output_dir/.config")"
  for package in coreutils p7zip; do
    grep -qx "BR2_PACKAGE_${package^^}=y" "$output_dir/.config" || continue
    refresh_package "$package" "$(input_digest "$source_dir/tools/command-tools.mk")"
  done
  refresh_package planux-plaagent-core "$agent_core" "$agent_core_tree"
  refresh_package planux-btop "$(input_digest "$source_dir/package/planux-btop")"
  refresh_package planux-gh "$(input_digest "$source_dir/package/planux-gh")"
}

refresh_plafox() {
  local pkg="$source_dir/package/planux-plafox" version build stamp="$output_dir/.planux-plafox-cache"
  local recipe install previous= action tree result archive toolchain
  version=$(awk '$1=="PLANUX_PLAFOX_VERSION" {print $3}' "$pkg/planux-plafox.mk")
  [[ $version =~ ^[0-9][A-Za-z0-9.-]+$ ]] || return 1
  build="$output_dir/build/planux-plafox-$version"
  export PLANUX_PLAFOX_SNAPSHOT="$output_dir/planux-plafox-source.tar"
  archive=$PLANUX_PLAFOX_SNAPSHOT
  install=$(input_digest "$pkg/plafox" "$pkg/plafox.desktop" "$pkg/planux-prefs.js" "$pkg/gtk-wayland.immodules")
  recipe=$(find "$pkg" -type f ! -name plafox ! -name plafox.desktop ! -name planux-prefs.js ! -name gtk-wayland.immodules \
    ! -name '*.pyc' -print0 | sort -z | xargs -0 sha256sum | sha256sum)
  toolchain=$(awk '/^BR2_(TOOLCHAIN_|GCC_VERSION|RUST_|TARGET_OPTIMIZATION|PACKAGE_(HOST_RUST|LIBGTK3|ICU))/' "$output_dir/.config")
  recipe=$(printf '%s\n' "$recipe" "$1" "$toolchain" "${PLANUX_PLAFOX_LLVM_DIR:-}" \
    "${PLANUX_PLAFOX_GCC_RESOURCE_DIR:-}" "${PLANUX_PLAFOX_PYTHON:-}" "${PLANUX_PLAFOX_TOOLS_PATH:-}" | sha256sum)
  if [[ -f $stamp && $(head -1 "$stamp") == "$recipe" && -f $build/.stamp_built &&
        -s $build/obj/dist/bin/libxul.so && -f $build/obj/faster/Makefile && -f $build/.planux-tree &&
        ! -e $build/.planux-build-mode ]]; then
    previous=$(<"$build/.planux-tree")
  fi
  result=$(bash "$pkg/snapshot.sh" "$source_dir/../3rdparty/plafox" "$archive" "$previous") || return 1
  read -r action tree <<< "$result"
  [[ $tree =~ ^[a-f0-9]{40,64}$ ]] || return 1
  # An independent re-extraction must never consume the older full archive.
  if [[ $action != full && ( ! -s $archive || ! -f $archive.tree || $(<"$archive.tree") != "$tree" ) ]]; then
    unset PLANUX_PLAFOX_SNAPSHOT
  fi
  case $action in
    cached)
      if [[ $(tail -1 "$stamp") != "$install" ]]; then
        "${br[@]}" planux-plafox-clean-for-reinstall || return 1
      fi ;;
    faster|build)
      "${br[@]}" planux-plafox-clean-for-rebuild || return 1
      printf '%s\n' "$action" > "$build/.planux-build-mode" || return 1
      tar -mxf "$archive.delta" -C "$build" || return 1
      if tar -tf "$archive.delta" | grep -Fx 'browser/themes/linux/browser.css' >/dev/null; then
        python3 "$source_dir/window-style/generate.py" web >> "$build/browser/themes/linux/browser.css" || return 1
      fi
      printf '%s\n' "$tree" > "$build/.planux-tree" || return 1 ;;
    full)
      if [[ ! -f $stamp || $(head -1 "$stamp") != "$recipe" || ! -f $archive.base ||
            $(<"$archive.base") != "$tree" || -e $build/.stamp_built || -e $build/.planux-build-mode ||
            ( -f $build/.planux-tree && $(<"$build/.planux-tree") != "$tree" ) ]]; then
        "${br[@]}" planux-plafox-dirclean || return 1
      fi ;;
    *) return 1 ;;
  esac
  if [[ $action != cached ]]; then
    mv -f "$archive.next" "$archive.files" || return 1
    printf '%s\n' "$tree" > "$archive.base" || return 1
  fi
  printf '%s\n' "$recipe" "$install" > "$stamp"
}

refresh_desktop() {
  local style qt packages package recipe features development symbol
  refresh_base
  refresh_package planux-llama "$(input_digest "$source_dir/package/planux-llama")"
  if grep -qx 'BR2_PACKAGE_LINUX_FIRMWARE=y' "$output_dir/.config"; then
    refresh_package linux-firmware "$(grep '^BR2_PACKAGE_LINUX_FIRMWARE_' "$output_dir/.config")" \
      "$(grep '^LINUX_FIRMWARE_FILES' "$source_dir/external.mk")"
  fi
  refresh_package tzdata "$(grep '^BR2_TARGET_\(LOCALTIME\|TZ_\)' "$output_dir/.config")"
  # Reinstall tables removed by a previous target-finalize locale purge.
  refresh_package xlib_libX11 "$(grep '^BR2_ENABLE_LOCALE_\(PURGE\|WHITELIST\)=' "$output_dir/.config" || :)"
  style=$(input_digest "$source_dir/window-style")
  refresh_plafox "$style" || return 1
  qt=$(grep -E '^BR2_PACKAGE_QT6(BASE|WAYLAND)' "$output_dir/.config")
  # Enabling Qt Test also requires a matching host Test library and qmltestrunner.
  features=$(awk '/^BR2_PACKAGE_HOST_QT6BASE/ {print}' "$output_dir/.config")
  refresh_package host-qt6base "$features"
  refresh_package host-qt6declarative "$features"
  development=$(input_digest "$source_dir/tools/desktop-development.mk")
  refresh_package cmake "$development"
  refresh_package libinput "$development" "$(grep '^BR2_PACKAGE_LIBINPUT' "$output_dir/.config" || :)"
  for package in qt6declarative qt6shadertools qt6svg; do
    refresh_package "$package" "$development" "$qt"
  done
  packages=(planux-remote-desktop planux-clash-verge planux-desktop-preview planux-refind planux-portal planux-plaagent-desktop planux-webengine planux-placode planux-dbusmenu planux-librime planux-rime-data
            planux-session planux-greeter planux-desktop-menu planux-cjk-font planux-inter planux-player
            planux-nvidia planux-cuda planux-ninja python-nvidia-ml-py python-nvitop)
  for package in ncurses python3 util-linux libopenssl sqlite openssh; do
    symbol=${package^^}
    features=$(grep "^BR2_PACKAGE_${symbol//-/_}" "$output_dir/.config")
    refresh_package "$package" "$features"
  done
  local freerdp_inputs keychain_inputs
  freerdp_inputs=$(input_digest "$source_dir/package/planux-freerdp3")
  keychain_inputs=$(input_digest "$source_dir/package/planux-qtkeychain")
  refresh_package planux-freerdp3 "$freerdp_inputs"
  refresh_package planux-qtkeychain "$keychain_inputs" "$qt"
  refresh_package planux-pladesk "$(input_digest "$source_dir/package/planux-pladesk")" \
    "$pladesk_ref" "$freerdp_inputs" "$qt" "$(input_digest "$source_dir/qt-common")"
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
      planux-clash-verge) refresh_package "$package" "$recipe" "$(input_digest "$source_dir/src/plaverge")" "$qt" "$(input_digest "$source_dir/qt-common")" ;;
      planux-desktop-preview) refresh_package "$package" "$recipe" "$desktop_ref" "$style" "$qt" "$placv_ref" "$placv_inputs" \
        "$(input_digest "$source_dir/qt-common")" "$(input_digest "$source_dir/package/planux-portal/plaos-portals.conf")" \
        "$(input_digest "$source_dir/tools/plaos-wsl-gpu-probe.c")" "$(input_digest "$source_dir/tools/plaos-wsl-vulkan-probe.c")" ;;
      planux-plaagent-desktop) refresh_package "$package" "$recipe" "$plaagent_ref" "$(input_digest "$PLANUX_PLAAGENT_SOURCE_DIR")" "$desktop_ref" "$qt" "$(input_digest "$source_dir/qt-common" "$source_dir/../3rdparty/plafox/browser/fonts/TwemojiMozilla.ttf")" ;;
      planux-player) refresh_package "$package" "$recipe" "$qt" "$(input_digest "$source_dir/qt-common")" ;;
      planux-refind) refresh_package "$package" "$recipe" \
        "$(input_digest "$source_dir/package/planux-desktop-preview/assets/moonveil/Moonveil-OnDark.svg")" ;;
      planux-greeter) refresh_package "$package" "$recipe" "$style" \
        "$(input_digest "$source_dir/src/sleep-peer.h")" \
        "$(input_digest "$source_dir/../3rdparty/plaos/linux-desktop/greeter-compositor")" \
        "$(input_digest "$source_dir/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg")" ;;
      planux-remote-desktop) refresh_package "$package" "$recipe" "$freerdp_inputs" "$qt" \
        "$(grep -E '^BR2_PACKAGE_(LIBOPENH264|INTEL_MEDIADRIVER|PULSEAUDIO|FFMPEG)' "$output_dir/.config" || :)" ;;
      planux-placode) refresh_package "$package" "$recipe" "$placode_ref" "$qt" \
        "$(input_digest "$source_dir/qt-common" "$source_dir/package/planux-webengine")" ;;
      *) refresh_package "$package" "$recipe" ;;
    esac
  done

  for package in libgtk3 qt6base qt6wayland udisks; do
    recipe=$(input_digest "$source_dir/patches-desktop/$package")
    case "$package" in
      libgtk3) features=$(grep '^BR2_PACKAGE_LIBGTK3' "$output_dir/.config") ;;
      udisks) features=$(grep -E '^BR2_PACKAGE_(UDISKS|LIBBLOCKDEV)' "$output_dir/.config") ;;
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

  # Track optional features selected indirectly by desktop applications.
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
