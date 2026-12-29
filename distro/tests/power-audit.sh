#!/usr/bin/env bash
# No host hardware access: run the same reporter against a private sysfs/proc tree.
set -euo pipefail
src=$(cd "$(dirname "$0")/../src" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -I"$src" -x c - "$src/power.c" -o audit <<'C'
#include "doctor.c"
int main(void) { report_power_audit("."); return 0; }
C
./audit > missing
grep -Fqx 'PCI inventory unavailable' missing
pci=sys/bus/pci/devices
gpu=$pci/0000:01:00.0
audio=$pci/0000:01:00.1
ssd=$pci/0000:02:00.0
nv=$ssd/nvme/nvme4
proc=proc/driver/nvidia/gpus/0000:01:00.0
mkdir -p "$gpu/link" "$audio/power" "$ssd/link" "$nv/power" "$proc"
echo 0x030000 > "$gpu/class"
echo 0x10de > "$gpu/vendor"
echo 0x040300 > "$audio/class"
echo active > "$audio/power/runtime_status"
echo 0x010802 > "$ssd/class"
echo 1 > "$ssd/link/l1_aspm"
echo 0 > "$ssd/link/l1_1_aspm"
echo 2 > "$ssd/link/l1_2_aspm"
echo 1 > "$ssd/link/l1_2_pcipm"
echo live > "$nv/state"
echo 0 > "$nv/power/pm_qos_latency_tolerance_us"
cat > "$proc/power" <<'DATA'
Runtime D3 status: Enabled (fine-grained)
S0ix Power Management:
 Platform Support: Supported
 Status: Disabled
Other Feature:
 Status: Enabled
DATA
./audit > output
grep -Fq 'S0ix-platform=Supported; S0ix-status=Disabled' output
grep -Eq '^pci 0000:01:00.1 .*runtime=active ' output
grep -Fq 'ASPM[L1=on L1.1=off L1.2=unknown] PCI-PM[L1.1=unknown L1.2=on]' output
grep -Fq 'nvme 0000:02:00.0 nvme4: state=live latency_tolerance_us=0 APST=unverified' output
rm "$proc/power" "$nv/power/pm_qos_latency_tolerance_us"
./audit > partial
grep -Fq 'runtime-D3=unknown' partial
grep -Fq 'latency_tolerance_us=unavailable' partial
echo 'Power audit: missing data, GPU sections, audio, PCIe substates and NVMe mapping passed'
