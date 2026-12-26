#!/usr/bin/env bash
# Never expose the test broker or its synthetic desktop endpoint to the host.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
if [[ ! -f /usr/include/security/pam_appl.h ]]; then
    source "$root/distro/tools/desktop-paths.sh"
    cp -r "${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/staging/usr/include/security" .
fi
gcc -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -Wl,--gc-sections \
    -I. -I"$root/distro/src" "$root/distro/tests/greeter-sleep.c" -o check
cp check foreign
touch isolated
timeout 20 bwrap --die-with-parent --unshare-user --uid 0 --gid 0 --unshare-pid --unshare-net \
    --ro-bind / / --dev /dev --proc /proc --tmpfs /run --ro-bind "$work/isolated" /run/planux-test-only \
    --ro-bind "$work/check" /usr/libexec/planux-greeter-broker \
    --ro-bind "$work/check" /sbin/planux-powerd --chdir "$work" ./check
