#!/usr/bin/env bash
# Verify the pinned source and desktop entry without opening a connection.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg=$root/distro/package/planux-pladesk
ref=$(git -C "$root" rev-parse --verify :3rdparty/pladesk)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/src"
git -C "$root/3rdparty/pladesk" archive "$ref" | tar -xf - -C "$work/src"
patch --batch --fuzz=0 -d "$work/src" -p1 < "$pkg/planux.patch"
cp "$pkg/main.cpp" "$work/src/src/planux-main.cpp"
test -s "$work/src/assets/icons/io.remote.rdp.svg"
grep -Fq 'qt_add_executable(pladesk MANUAL_FINALIZATION)' "$work/src/CMakeLists.txt"
grep -Fq 'URI PlaDesk' "$work/src/CMakeLists.txt"
grep -Fq 'qrc:/PlaDesk/qml/Main.qml' "$work/src/src/planux-main.cpp"
grep -Fxq 'Exec=/usr/bin/pladesk' "$pkg/io.remote.rdp.desktop"
grep -Fxq 'TryExec=/usr/bin/pladesk' "$pkg/io.remote.rdp.desktop"
grep -Fxq 'Icon=io.remote.rdp' "$pkg/io.remote.rdp.desktop"
grep -Fq 'currentIndex: sessionController.sessionVisible ? 1 : 0' "$work/src/qml/Main.qml"
grep -Fq 'text: "3389"' "$work/src/qml/Main.qml"
if grep -Eq 'ConnectionModeSwitch|AgentDashboard|connectionMode' "$work/src/qml/Main.qml"; then
    echo 'Unexpected Agent switch in the RDP form' >&2
    exit 1
fi

# Substitute only the runner so arguments and the exit status are observable.
sed 's|/usr/libexec/planux-qt-run|bash "$runner"|' "$pkg/pladesk" > "$work/launch"
cat > "$work/runner" <<'EOF'
[[ $# == 3 && $1 == /usr/libexec/pladesk && $2 == "two words" && $3 == "" ]] || exit 1
exit 42
EOF
status=0
runner="$work/runner" bash "$work/launch" "two words" "" || status=$?
test "$status" = 42
echo "PlaDesk source, RDP form and launcher checks passed"

if [[ ${1:-} == --with-build ]]; then
    cmake -S "$work/src" -B "$work/build" -G Ninja \
        -DPLANUX_QT_COMMON_DIR="$root/distro/qt-common" \
        -DREMOTE_BUILD_TESTS=ON -DREMOTE_ENABLE_AGENT_TRANSPORT=OFF
    cmake --build "$work/build" --target pladesk remote_tests remote_profile_tests
    ctest --test-dir "$work/build" --output-on-failure --no-tests=error \
        -R '^remote_(tests|profile_tests)$'
    QT_QPA_PLATFORM=offscreen "$work/build/pladesk" --help | grep -F 'PlaDesk RDP client'
fi
