#!/usr/bin/env bash
# Standalone host test. All builds, reports and synthetic counters stay in tmp.
set -euo pipefail
src=$(cd "$(dirname "$0")/../src" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp "$src"/{Makefile,bench.c,power.c,power.h,hibernate.h,lid-wake.h,lid-devices.h} "$work"
cd "$work"
make -s planux-bench
./planux-bench idle 1 > live
grep -Eq '^system_cpu_pct=[0-9]+\.[0-9]+$' live
./planux-bench compare live live > same
grep -Eq '^system_cpu_pct .* 0\.0000$' same
for bad in 0 -1 1.5 86401 1s; do
    if ./planux-bench idle "$bad" 2>/dev/null; then exit 1; fi
done

# Use a fixed elapsed time so timing jitter cannot change the expected delta.
mkdir -p proc/{40,41} sys/class/power_supply/{BAT0,mouse} run/planux-session
ln -s /usr/bin/plaos-desktop-shell proc/40/exe
ln -s /usr/bin/plaos-desktop-compositor proc/41/exe
for pid in 40 41; do
    printf '%s (test ) name) S 0 0 0 0 0 0 0 0 0 0 10 5 0 0 0 0 0 0 123\n' "$pid" > "proc/$pid/stat"
    printf 'Rss: 8192 kB\nPss: 2048 kB\n' > "proc/$pid/smaps_rollup"
done
printf 'cpu  100 0 0 800 100 0 0 0 50 0\nctxt 100\n' > proc/stat
printf 'MemAvailable: 16384 kB\n' > proc/meminfo
printf 'compositor=vulkan\nshell=vulkan\n' > run/planux-session/renderer.status
echo Battery > sys/class/power_supply/BAT0/type
echo Discharging > sys/class/power_supply/BAT0/status
echo 20000000 > sys/class/power_supply/BAT0/energy_now
echo Battery > sys/class/power_supply/mouse/type
echo Device > sys/class/power_supply/mouse/scope
cat > fixture.c <<'EOF'
#define BENCH_ROOT "."
#define main bench_main
#include "bench.c"
#undef main
#include <assert.h>

int main(int argc, char **argv)
{
    (void)argv;
    struct sample a = {0};
    assert(snapshot(&a) == 0);
    assert(a.busy == 100 && a.total == 1000 && a.shell.start == 123 && a.shell.ticks == 15);
    assert(a.shell.pid == 40 && a.wm.pid == 41 && a.wm.pss == 2048);
    assert(a.energy == 20000000 && !strcmp(a.renderer, "vulkan") && !strcmp(a.wm_renderer, "vulkan"));
    struct sample b = a;
    b.time += 60;
    b.boot_time += 60;
    b.total += 100;
    b.busy += 25;
    b.switches += 120;
    b.shell.ticks += 30 * sysconf(_SC_CLK_TCK);
    b.shell.pss += 1024;
    b.wm.start++; // PID reused between snapshots
    if (argc > 1) {
        b.energy -= 100000;
        b.busy -= 10;
    }
    assert(report(&a, &b, 60) == 0);
    b.boot_time += 20;
    assert(report(&a, &b, 60) != 0);
    return 0;
}
EOF
cc -O2 -Wall -Wextra -Werror -std=c11 fixture.c power.o -o fixture
./fixture > before
./fixture after > after
grep -qx 'shell_cpu_pct=50.0000' after
grep -qx 'shell_pss_delta_mib=1.0000' after
grep -qx 'compositor_cpu_pct=NA' after
grep -qx 'context_switches_per_s=2.0000' after
grep -qx 'battery_w=6.0000' after
grep -qx 'battery_w=NA' before
./planux-bench compare before after > diff
grep -Eq '^system_cpu_pct .* -10\.0000$' diff
grep -Eq '^battery_w .* NA$' diff
sed 's/renderer=vulkan/renderer=software/' after > other
head -n 5 after > short
sed 's/battery_w=.*/battery_w=invalid/' after > malformed
for invalid in other short malformed; do
    if ./planux-bench compare before "$invalid" 2>/dev/null; then exit 1; fi
done
echo 'Planux benchmark sampling, process identity, power and comparison passed'
