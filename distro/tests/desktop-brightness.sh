#!/usr/bin/env bash
# Exercise the real broker request parser and writer without privileged hardware access.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
menu=$root/distro/package/planux-desktop-menu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
sed 's@/sys/class/backlight/@./backlight/@g' "$menu/desktop-control.c" > control.c
cat > check.c <<'EOF'
#define main desktop_main
#include "control.c"
#undef main
int main(int argc, char **argv) {
    struct request request = {0};
    char output[OUTPUT_LIMIT] = {0};
    if (!parse_command(argc, argv, &request) ||
        (request.operation != OP_BRIGHTNESS_CHECK && request.operation != OP_BRIGHTNESS_SET))
        return 2;
    return dispatch(&request, output) == 0 ? 0 : 1;
}
EOF
cc -std=gnu11 -Wall -Wextra -Werror -I"$root/distro/src" -I"$menu" check.c "$menu/power-profile.c" -o check
device=nvidia_wmi_ec_backlight
dir=backlight/$device
mkdir -p "$dir"
echo 255 > "$dir/max_brightness"
echo 100 > "$dir/brightness"
./check brightness-check "$device"
test "$(cat "$dir/brightness")" = 100
./check brightness-set "$device" 50
test "$(cat "$dir/brightness")" = 128
./check brightness-set "$device" 100
test "$(cat "$dir/brightness")" = 255
for number in '' 0 9 101 -1 +15 20.5 010 1e2 2147483648; do
    if ./check brightness-set "$device" "$number"; then exit 1; fi
done
for invalid in . .. ../outside "$device/../$device" missing; do
    if ./check brightness-set "$invalid" 50; then exit 1; fi
done
test "$(cat "$dir/brightness")" = 255
echo 0 > "$dir/max_brightness"
if ./check brightness-check "$device"; then exit 1; fi
echo 1 > "$dir/max_brightness"
: > "$dir/brightness"
./check brightness-set "$device" 10
test "$(cat "$dir/brightness")" = 1
echo 'Backlight validation and conversion passed'
