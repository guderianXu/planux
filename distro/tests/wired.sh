#!/usr/bin/env bash
# Exercise the real startup loop without touching the host network or resolver.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
overlay="$root/distro/board/x86_64/overlay-desktop"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir -p net/{lo,br0,enp3s0,eth1,wlp0s20f3,wwan0,wlan1} run
for dev in net/*; do echo 1 > "$dev/type"; done
mkdir -p net/{enp3s0,eth1,wlp0s20f3,wwan0,wlan1}/device
mkdir -p net/wlp0s20f3/phy80211 net/wlan1/wireless
echo 65534 > net/wwan0/type
cat > dhcpcd <<'EOF'
#!/bin/dash
test -d run/planux-wifi || exit 1
echo "$*" >> requests
EOF
chmod +x dhcpcd
sed -e 's|/sys/class/net/|net/|g' -e 's|/sbin/dhcpcd|./dhcpcd|g' \
    -e 's|/run/planux-wifi|run/planux-wifi|g' "$overlay/usr/libexec/planux-wired" > wired
dash wired
for dev in enp3s0 eth1; do
    echo "-4 -b -L -t 0 -c /sbin/planux-dhcp-hook $dev"
done > expected
diff -u expected requests
test "$(stat -c %a run/planux-wifi)" = 700
echo 'Physical Ethernet DHCP selection passed'
