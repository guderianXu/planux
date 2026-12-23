#!/usr/bin/env bash
# Run on Planux. Use a private server and synthetic devices, never the user's streams.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
audio=$root/distro/package/planux-desktop-preview/audio
source=$root/3rdparty/plaos/linux-desktop/qml/MacosDesktop
tmp=$(mktemp -d)
trap 'if [[ -n ${pid:-} ]]; then kill "$pid" 2>/dev/null || :; wait "$pid" || :; fi; rm -rf -- "$tmp"' EXIT
cd "$tmp"
export LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export HOME=$tmp XDG_RUNTIME_DIR=$tmp PULSE_RUNTIME_PATH=$tmp PULSE_SERVER=unix:$tmp/native
unset DBUS_SESSION_BUS_ADDRESS DISPLAY WAYLAND_DISPLAY PULSE_COOKIE PULSE_SINK PULSE_SOURCE
mkdir -p PlaosDesktop/WindowControls
cp "$audio/AudioMixerPane.qml" .
for file in SettingsLayout ThemeTokens; do
    sed 's/MacosDesktop/PlaosDesktop/g' "$source/$file.qml" > "PlaosDesktop/$file.qml"
    echo "singleton $file 1.0 $file.qml" >> PlaosDesktop/qmldir
done
python3 "$root/distro/window-style/generate.py" qml > PlaosDesktop/WindowControls/WindowStyle.qml
echo 'singleton WindowStyle 1.0 WindowStyle.qml' > PlaosDesktop/WindowControls/qmldir
moc "$audio/audio_mixer.h" -o moc.cpp
g++ -std=c++17 -Wall -Wextra -Werror -fPIC -I"$audio" "$root/distro/tests/audio-mixer.cpp" \
    "$audio/audio_mixer.cpp" moc.cpp $(pkg-config --cflags --libs Qt6Quick Qt6Test libpulse) -o check
pulseaudio --daemonize=no -n --exit-idle-time=-1 --use-pid-file=no --log-level=error \
    -L "module-native-protocol-unix socket=$tmp/native" -L "module-null-sink sink_name=test_out" \
    -L "module-null-source source_name=test_mic" -L "module-null-source source_name=usb_mic" &
pid=$!
for n in {1..100}; do [[ -S native ]] && break; sleep 0.05; done
[[ -S native ]]
./check
