# Sourced by the Vulkan probes. Always test the Qt library that will actually
# run, whether installed on Planux or supplied by a staged desktop SDK.
source "$root/distro/tools/desktop-paths.sh"
build=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output
qt_exec=()
if [[ ${PLANUX_TEST_NATIVE_QT:-auto} == 1 ]] ||
   { [[ ${PLANUX_TEST_NATIVE_QT:-auto} == auto ]] && grep -qx 'ID=planux' /etc/os-release; }; then
    pkg-config --exact-version=6.12.0 Qt6Quick Qt6Gui
    inc=$(pkg-config --variable=includedir Qt6Gui)
    cxx=${CXX:-g++}
    qsb="$(qmake6 -query QT_INSTALL_BINS)/qsb"
    rcc="$(qmake6 -query QT_INSTALL_LIBEXECS)/rcc"
    export QT_PLUGIN_PATH="$(qmake6 -query QT_INSTALL_PLUGINS)"
    export QML_IMPORT_PATH="$(qmake6 -query QT_INSTALL_QML)"
    echo 'Testing installed Qt 6.12.0 on Planux'
else
    stage=$(realpath "$build/staging")
    inc=$stage/usr/include
    cxx=$build/host/bin/x86_64-buildroot-linux-gnu-g++
    qsb=$build/host/bin/qsb
    rcc=$build/host/libexec/rcc
    export QT_PLUGIN_PATH="$stage/usr/lib/qt6/plugins" QML_IMPORT_PATH="$stage/usr/lib/qt6/qml"
    libs=$stage/lib:$stage/usr/lib:${LD_LIBRARY_PATH:+$LD_LIBRARY_PATH:}/usr/lib/x86_64-linux-gnu
    qt_exec=("$stage/lib/ld-linux-x86-64.so.2" --library-path "$libs")
    echo "Testing staged Qt from $stage"
fi
if [[ ! -d $inc/QtQuick/6.12.0 ]] || ! grep -q '^#define QT_FEATURE_vulkan 1' "$inc/QtGui/qtgui-config.h"; then
    echo 'Vulkan-enabled Qt 6.12.0 development files are required' >&2
    exit 1
fi
flags=(-std=c++20 -O2 -fPIC)
for mod in QtCore QtGui QtQml QtQmlModels QtQuick QtNetwork QtQmlIntegration; do
    flags+=("-I$inc/$mod" "-I$inc/$mod/6.12.0" "-I$inc/$mod/6.12.0/$mod")
done
