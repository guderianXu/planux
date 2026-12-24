#!/usr/bin/env bash
# Redirect all sysfs access, including writes and rollback, to a temporary tree.
set -euo pipefail
menu=$(cd "$(dirname "$0")/../package/planux-desktop-menu" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
sed 's@"/sys/@"./sys/@g' "$menu/power-profile.c" > profile.c
cat >> profile.c <<'C'
int main(int argc, char **argv) {
    char out[256] = {0};
    if (desktop_power_profile(argv[1], argc > 2 ? argv[2] : "", out, sizeof(out))) return 1;
    fputs(out, stdout);
    return 0;
}
C
cc -std=gnu11 -Wall -Wextra -Werror -I"$menu" profile.c -o check
fw=sys/firmware/acpi/platform_profile
cpu=sys/devices/system/cpu/cpufreq
mkdir -p "${fw%/*}"
echo 'quiet balanced performance' > "${fw}_choices"
echo balanced > "$fw"
for dir in "$cpu"/policy{0,1}; do
    mkdir -p "$dir"
    echo performance > "$dir/scaling_governor"
    echo 'powersave performance' > "$dir/scaling_available_governors"
    echo intel_pstate > "$dir/scaling_driver"
done
test "$(./check get)" = balanced
test "$(./check list)" = $'power-saver:\nbalanced:\nperformance:'
for mode in power-saver performance balanced; do
    ./check set "$mode"
    test "$(./check get)" = "$mode"
    expected=powersave
    if [[ $mode == performance ]]; then expected=performance; fi
    for file in "$cpu"/*/scaling_governor; do test "$(cat "$file")" = "$expected"; done
done
chmod 444 "$cpu/policy1/scaling_governor"
if [[ ! -w $cpu/policy1/scaling_governor ]]; then
    if ./check set performance 2>/dev/null; then exit 1; fi
    test "$(cat "$fw")" = balanced
    test "$(cat "$cpu/policy0/scaling_governor")" = powersave
fi
chmod 644 "$cpu/policy1/scaling_governor"
echo 'quiet low-power balanced performance' > "${fw}_choices"
./check set power-saver
test "$(cat "$fw")" = low-power
rm "$fw"
./check set performance
test "$(./check get)" = performance
