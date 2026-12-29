#!/usr/bin/env bash
# No real lid, compositor, RTC, swap, sysfs writes or suspend privileges.
set -euo pipefail
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir -p sys/class/dmi/id sys/bus/pci/drivers/nvidia/{0000:01:00.0,0000:02:00.0}
mkdir -p sys/class/wakeup/wakeup{7,8} sys/bus/pci/devices/0000:01:00.0/power
mkdir -p var/log proc/sys/kernel/random
chmod 700 var/log
mkdir -p run proc dev/input sys/power/suspend_stats sys/class/power_supply/{BAT0,mouse}
mkdir -p proc/acpi/button/lid/LID0 sys/module/button/parameters
mkdir -p sys/module/nvidia/parameters
mkdir -p sys/class/input/event0/device/device/firmware_node
echo 'ignore open [method] disabled' > sys/module/button/parameters/lid_init_state
echo 'state:      closed' > proc/acpi/button/lid/LID0/state
printf '%s\n' '\_SB_.PC00.LPCB.LID0' > sys/class/input/event0/device/device/firmware_node/path
mkdir -p sys/bus/usb/devices/3-2/power spare/power sys/class/drm/{card0-eDP-1,card1-DP-2}
mkdir -p sys/class/net/{wifi,lan,other,bridge}/device/power sys/class/net/wifi/device/ieee80211
mkdir -p sys/class/net/wifi-guest
ln -s ../wifi/device sys/class/net/wifi-guest/device
mkdir -p sys/class/power_supply/ADP0 sys/bus/usb/devices/{3-10,3-11}/power
mkdir -p sys/devices/system/cpu/cpu0/cpuidle/state3/s2idle
mkdir -p sys/firmware/acpi sys/devices/system/cpu/{cpuidle,intel_pstate,cpufreq/policy0}
echo balanced > sys/firmware/acpi/platform_profile
echo active > sys/devices/system/cpu/intel_pstate/status
echo balance_performance > sys/devices/system/cpu/cpufreq/policy0/energy_performance_preference
echo Mains > sys/class/power_supply/ADP0/type
echo 0 > sys/class/power_supply/ADP0/online
echo 0x028000 > sys/class/net/wifi/device/class
echo 0x020000 > sys/class/net/lan/device/class
echo 0x028000 > sys/class/net/other/device/class
echo 0x060400 > sys/class/net/bridge/device/class
for dev in sys/class/net/*/device; do echo enabled > "$dev/power/wakeup"; done
bt=sys/bus/usb/devices/3-10
echo e0 > "$bt/bDeviceClass"
echo 01 > "$bt/bDeviceSubClass"
echo 01 > "$bt/bDeviceProtocol"
echo fixed > "$bt/removable"
echo enabled > "$bt/power/wakeup"
echo 09 > sys/bus/usb/devices/3-11/bDeviceClass
echo enabled > sys/bus/usb/devices/3-11/power/wakeup
for port in 3-4 3-5 3-6; do
    dev="sys/bus/usb/devices/$port"
    interface="$dev/$port:1.0"
    mkdir -p "$dev/power" "$interface"
    echo enabled > "$dev/power/wakeup"
    echo 00 > "$dev/bDeviceClass"
    echo ' 1' > "$dev/bNumInterfaces"
    echo 1 > "$dev/bConfigurationValue"
    echo 03 > "$interface/bInterfaceClass"
    echo 01 > "$interface/bInterfaceSubClass"
    echo 02 > "$interface/bInterfaceProtocol"
done
echo 01 > sys/bus/usb/devices/3-5/3-5:1.0/bInterfaceProtocol
echo ' 2' > sys/bus/usb/devices/3-6/bNumInterfaces
mkdir -p sys/bus/acpi/devices/PNP0C0{C,D}:00/physical_node/power
echo connected > sys/class/drm/card0-eDP-1/status
echo disconnected > sys/class/drm/card1-DP-2/status
for button in sys/bus/acpi/devices/*/physical_node/power; do echo enabled > "$button/wakeup"; done
mouse=sys/bus/usb/devices/3-2
echo 00 > "$mouse/bDeviceClass"
echo ' 3' > "$mouse/bNumInterfaces"
echo 3554 > "$mouse/idVendor"
echo f58e > "$mouse/idProduct"
echo 'VXE Mouse 1K Dongle' > "$mouse/product"
echo enabled > "$mouse/power/wakeup"
echo disabled > spare/power/wakeup
touch dev/input/event0
echo 'quiet planux.hibernate_after=7200' > proc/cmdline
echo '/dev/mock partition 1000 0 -1' > proc/swaps
echo 0 > sys/power/resume_offset
echo 42 > sys/power/wakeup_count
echo '[s2idle] deep' > sys/power/mem_sleep
echo 9 > sys/power/pm_wakeup_irq
mkdir -p sys/kernel/irq/143
echo xhci_hcd > sys/kernel/irq/143/actions
echo 'freeze mem disk' > sys/power/state
echo '[platform] shutdown reboot suspend test_resume' > sys/power/disk
echo Battery > sys/class/power_supply/BAT0/type
echo Discharging > sys/class/power_supply/BAT0/status
echo Battery > sys/class/power_supply/mouse/type
echo Device > sys/class/power_supply/mouse/scope
echo 1 > sys/class/power_supply/mouse/capacity
wrappers=()
for name in open openat write rename unlink fopen stat glob clock_gettime timerfd_create timerfd_settime poll ioctl connect; do
    wrappers+=("-Wl,--wrap=$name")
done
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -ffunction-sections -Wl,--gc-sections \
    "$root/tests/lid-sleep.c" "${wrappers[@]}" -o check
timeout 15 ./check

# Consume the actual C writer's fixture, including empty wake and IRQ columns.
PYTHONPATH="$root/tools" python3 -B - <<'PY'
from pathlib import Path
from lid_compare import history

rows = list(history(Path('run/planux-lid-history.tsv')))
assert len(rows) == 32
assert rows[0]['lid'] == Path('run/planux-last-lid').read_text().strip()
assert rows[0]['wake'] == Path('run/planux-last-wake').read_text().strip()
assert rows[0]['memory_requests'] > 0
assert any(row['error'] and not row['wake'] for row in rows)
print('C to Python lid history format and failure evidence passed')
PY
