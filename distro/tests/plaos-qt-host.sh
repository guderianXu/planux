# Sourced by native tests. Keep host qmake/moc and libraries together without
# adding Buildroot's cross pkg-config wrapper to PATH.
source "$root/distro/tools/desktop-paths.sh"
cache=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
qt_candidates=("$cache/$desktop_output/host" "$cache/output-desktop/host")
if [[ -n ${PLANUX_QT_HOST:-} ]]; then qt_candidates=("$PLANUX_QT_HOST"); fi
qt_qmake=qmake6
for prefix in "${qt_candidates[@]}"; do
    [[ -x $prefix/bin/qmake6 && -f $prefix/lib/pkgconfig/Qt6Core.pc ]] || continue
    [[ $("$prefix/bin/qmake6" -query QT_VERSION) == 6.12.0 ]] || continue
    qt_qmake="$prefix/bin/qmake6"
    export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export LD_LIBRARY_PATH="$prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    break
done
if [[ -n ${PLANUX_QT_HOST:-} && $qt_qmake == qmake6 ]]; then
    echo "PLANUX_QT_HOST must point to a Qt 6.12.0 host prefix with qmake6 and pkg-config files" >&2
    exit 1
fi
qt_version=$(pkg-config --modversion Qt6Core)
if [[ $qt_version == 6.12.0 ]]; then
    echo "Native host tests using Qt $qt_version"
else
    echo "Compatibility test only with host Qt $qt_version. Native Plaos targets Qt 6.12.0." >&2
fi
plaos_host_moc() {
    local libexec
    [[ $("$qt_qmake" -query QT_VERSION) == "$qt_version" ]] || {
        echo "qmake6 and Qt6Core versions differ" >&2; return 1;
    }
    libexec=$("$qt_qmake" -query QT_INSTALL_LIBEXECS)
    "$libexec/moc" "$@"
}
