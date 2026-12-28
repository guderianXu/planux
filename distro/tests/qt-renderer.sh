#!/bin/bash
# Test application policy with isolated fake capabilities. No display or GPU needed.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sed -e "s|/usr/share/planux/runtime|$tmp/runtime|g" -e "s@/usr/lib/plaos-wsl/gpu@$tmp@g" -e "s@/usr/libexec/@$tmp/@g" \
  "$src/package/planux-desktop-preview/qt-render/planux-app-run" > "$tmp/planux-app-run"
chmod +x "$tmp/planux-app-run"
sed "s@/usr/libexec/@$tmp/@g" "$src/package/planux-desktop-preview/qt-render/planux-qt-run" > "$tmp/run"
cd "$tmp"
touch dzn_icd.json 50_mesa.json
cat > probe-vulkan <<'EOF'
#!/bin/dash
echo vk >> attempts
[ -z "${FAIL_VK:-}" ] || exit 1
echo "2 uuid Fixture GPU"
EOF
cat > probe <<'EOF'
#!/bin/dash
echo gl >> attempts
[ -z "${FAIL_GL:-}" ] || exit 1
echo "Fixture EGL"
EOF
cat > app <<'EOF'
#!/bin/dash
[ "$#" = 2 ] && [ "$1" = 'directory with spaces' ] && [ "$2" = '--flag' ] || exit 42
echo app >> attempts
printf '%s|%s|%s\n' "${QSG_RHI_BACKEND:-}" "${QT_QUICK_BACKEND:-}" "${QT_VK_PHYSICAL_DEVICE_INDEX:-}"
exit "${APP_EXIT:-0}"
EOF
chmod +x probe-vulkan probe app
ln -s probe-vulkan planux-qt-probe-vulkan
ln -s probe planux-qt-probe-egl
entry=(/bin/dash ./run "$tmp/app")
run() {
    : > attempts
    env -i PATH=/usr/bin:/bin PLANUX_DESKTOP=plaos-wsl WAYLAND_DISPLAY=wayland-test "$@" \
        "${entry[@]}" 'directory with spaces' --flag
}
check() {
    local expected=$1 sequence=$2
    shift 2
    local actual
    actual=$(run "$@")
    [[ $actual == "$expected" && $(paste -sd, attempts) == "$sequence" ]]
}
check 'vulkan||2' vk,app
check 'vulkan||2' vk,app PLANUX_DESKTOP=plaos
check 'opengl||' vk,gl,app FAIL_VK=1
check '|software|' vk,gl,app FAIL_VK=1 FAIL_GL=1
check '|software|' app PLANUX_QT_RENDERER=software QSG_RHI_BACKEND=vulkan
check 'vulkan||2' vk,app PLANUX_QT_RENDERER=vulkan QT_QUICK_BACKEND=software
check '|software|' app QT_QUICK_BACKEND=software
check '||' app QT_QPA_PLATFORM=offscreen
check '||' app DISPLAY=:1 PLANUX_APP_DISPLAY=xwayland QSG_RHI_BACKEND=vulkan QT_VK_PHYSICAL_DEVICE_INDEX=9
check 'opengl||' app DISPLAY=:1 PLANUX_APP_DISPLAY=xwayland PLANUX_APP_RENDERER=opengl
check '|software|' app PLANUX_APP_RENDERER=software QT_VK_PHYSICAL_DEVICE_INDEX=9
check '|software|' app PLANUX_RENDERER_REQUESTED=software
rc=0
run PLANUX_QT_RENDERER=vulkan FAIL_VK=1 2>/dev/null || rc=$?
[[ $rc == 69 && $(cat attempts) == vk ]]
rc=0
run APP_EXIT=7 >/dev/null || rc=$?
[[ $rc == 7 && $(paste -sd, attempts) == vk,app ]]

# Run the installed PlaAgent entry layout against the same isolated probes.
plaagent="$src/../3rdparty/plaagent/packaging/linux"
grep -Fxq 'MimeType=x-scheme-handler/plaagent;' "$plaagent/planux-plaagent.desktop"
grep -Fxq 'Exec=/usr/bin/plaagent %u' "$plaagent/planux-plaagent.desktop"
grep -Fxq 'TryExec=/usr/bin/plaagent' "$plaagent/planux-plaagent.desktop"
sed -e "s|/usr/share/planux/runtime|$tmp/runtime|g" -e "s@/usr/libexec/planux-qt-run@$tmp/run@g" -e "s@/usr/libexec/plaagent@$tmp/app@g" \
    "$plaagent/planux-plaagent-launch" > planux-plaagent
chmod +x run planux-plaagent
entry=("$tmp/planux-plaagent")
check 'vulkan||2' vk,app
check 'vulkan||2' vk,app QSG_RHI_BACKEND=vulkan
check 'opengl||' vk,gl,app FAIL_VK=1
check '|software|' vk,gl,app FAIL_VK=1 FAIL_GL=1
check '|software|' app QT_QUICK_BACKEND=software
rc=0
run APP_EXIT=7 >/dev/null || rc=$?
[[ $rc == 7 && $(paste -sd, attempts) == vk,app ]]
: > attempts
cat > app <<'EOF'
#!/bin/dash
[ "$#" = 4 ] && [ "$1" = --web ] && [ "$2" = 8090 ] && [ "$3" = 'cert path' ] && [ "$4" = 'key path' ] || exit 42
echo web >> attempts
EOF
env -i PATH=/usr/bin:/bin PLANUX_DESKTOP=plaos-wsl WAYLAND_DISPLAY=wayland-test \
    ./planux-plaagent --web 8090 'cert path' 'key path'
[[ $(cat attempts) == web ]]
echo 'Qt renderer policy passed'
