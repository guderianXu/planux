#!/usr/bin/env bash
# Pass the patched linux-desktop source directory. No radio or DHCP changes.
set -euo pipefail
desktop=$(realpath "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
menu="$root/package/planux-desktop-menu"
src="$desktop/src/linux_adapters"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
for file in WifiSettingsPane WifiStatusPopup; do
    qmlcachegen -o "$file.qmlc" "$desktop/qml/PlaosDesktop/$file.qml"
done
sed 's@"/sbin/wifi"@"./worker"@' "$menu/desktop-control.c" > control.c
cat > broker.c <<'EOF'
#define main desktop_main
#include "control.c"
#undef main
int main(int argc, char **argv) {
    struct request r = {0};
    char output[OUTPUT_LIMIT] = {0};
    if (!parse_command(argc, argv, &r) || r.operation != OP_WIFI_CONNECT) return 2;
    return dispatch(&r, output);
}
EOF
cc -std=gnu11 -Wall -Wextra -Werror -I"$root/src" -I"$menu" broker.c "$menu/power-profile.c" -o broker
cat > worker <<'EOF'
#!/bin/sh
echo "$@" > args
[ "$5" = --hidden ] || exit 2
[ "$6" = --open ] && exit 0
read -r key && [ "$key" = test-only ]
EOF
cat > ctl <<'EOF'
#!/bin/sh
echo "$1" >> calls
case "$1" in
wifi-radio) echo enabled ;;
wifi-devices) echo "${TEST_IFACE:-lo}" ;;
wifi-status) echo wpa_state=INACTIVE ;;
wifi-scan) exit 0 ;;
wifi-connect) exec ./broker "$@" ;;
*) exit 1 ;;
esac
EOF
chmod +x ctl worker
sed "s@/usr/bin/planux-desktopctl@$work/ctl@" "$src/wifi_service.cpp" > service.cpp
grep -q "$work/ctl" service.cpp
cat > check.cpp <<'EOF'
#include "wifi_service.h"
#include <QCoreApplication>
#include <QFile>
#include <QTimer>
#include <cassert>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    WifiService wifi;
    auto wait = [&] {
        QTimer timer;
        timer.setSingleShot(true);
        timer.start(4000);
        while (wifi.busy() && timer.isActive())
            app.processEvents(QEventLoop::WaitForMoreEvents);
        assert(!wifi.busy() && wifi.connectingSsid().isEmpty());
    };
    wifi.refresh();
    wait();
    assert(wifi.available() && wifi.wifiEnabled());
    for (QString mode : {"wpa2", "wpa3", "open"}) {
        const QString name = "隐藏 WiFi " + mode;
        wifi.connectToNetwork(name, mode == "open" ? "" : "test-only", mode);
        assert(wifi.busy() && wifi.connectingSsid() == name);
        wait();
        assert(wifi.state() == "connected" && wifi.connectedSsid() == name);
        assert(wifi.connectionDetails("other").isEmpty());
        const auto info = wifi.connectionDetails(name);
        assert(!info["ipv4"].toString().isEmpty());
        if (qEnvironmentVariableIsSet("TEST_GATEWAY"))
            assert(info["gateway"].toString() == qEnvironmentVariable("TEST_GATEWAY"));
        if (qEnvironmentVariableIsSet("TEST_IFACE"))
            qInfo() << info["ipv4"] << info["ipv6"] << info["gateway"] << info["dns"];
        QFile args("args");
        assert(args.open(QIODevice::ReadOnly));
        const auto flags = args.readAll().trimmed();
        assert(flags.endsWith(mode == "open" ? "--hidden --open" : mode == "wpa3"
                              ? "--hidden --wpa3 --password-stdin" : "--hidden --password-stdin"));
    }
    wifi.connectToNetwork("bad", "short", "wpa2");
    wait();
    assert(wifi.state() == "error");
    wifi.connectToNetwork(QString(11, QChar(0x4e2d)), "test-only", "wpa2");
    assert(!wifi.busy() && wifi.state() == "error");
}
EOF
for unit in wifi_service wifi_profiles; do moc "$src/$unit.h" -o "moc_$unit.cpp"; done
c++ -std=c++20 -fPIC -I"$src" check.cpp service.cpp "$src/wifi_parser.cpp" "$src/wifi_profiles.cpp" \
    moc_*.cpp $(pkg-config --cflags --libs Qt6Core Qt6Gui Qt6Network) -o check
PLANUX_DESKTOP_MENU=1 ./check
test "$(grep -c '^wifi-scan$' calls)" = 1
echo "Wi-Fi target feedback, hidden modes, address lookup and single scan passed"
