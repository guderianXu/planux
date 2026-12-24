"""Sample an existing workload. Default: read only. --trial: 30s CPU fan trial.

Run the same sustained workload for both intervals. No power limit changes.
Use only with the stock performance curve and no other fan controller.
"""
import argparse
import os
from pathlib import Path
import signal
import time
import subprocess
import sys
from contextlib import ExitStack


# Fixed-duration arithmetic load. Count complete batches, not CPU frequency.
WORKER = """
import os, sys, time
os.sched_setaffinity(0, {int(sys.argv[1])})
end = float(sys.argv[2])
time.sleep(max(0, end - 30 - time.monotonic()))
batches = 0
while time.monotonic() < end:
    sum(range(100000))
    batches += 1
print(batches)
"""


def cleanup(worker):
    if worker.poll() is None:
        worker.kill()
    worker.wait()
    worker.stdout.close()


SYS = Path('/sys')
STOCK = (2, 17, 30, 48, 76, 104, 130, 255)
# ASUS WMI floors PWM*100/255 on write. Round up even the unchanged
# factory percentages (1, 7, 12) so they are never reduced on re-encoding.
TRIAL = tuple((pct * 255 + 99) // 100 for pct in (1, 7, 12, 22, 40, 60, 90, 100))


def read(path):
    return path.read_text().strip()


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def find(pattern, key, name):
    matches = [p for p in SYS.glob(pattern) if read(p / key) == name]
    require(len(matches) == 1, f'Expected one {name}')
    return matches[0].resolve()


class Cooling:
    def __init__(self):
        require(read(SYS / 'class/dmi/id/board_name') == 'FX507VV', 'Unexpected board')
        self.curve = find('class/hwmon/hwmon*', 'name', 'asus_custom_fan_curve')
        self.fans = find('class/hwmon/hwmon*', 'name', 'asus')
        self.zone = find('class/thermal/thermal_zone*', 'type', 'x86_pkg_temp')
        self.enable = self.curve / 'pwm1_enable'
        self.points = [self.curve / f'pwm1_auto_point{i}_pwm' for i in range(1, 9)]
        self.throttle = SYS / 'devices/system/cpu/cpu0/thermal_throttle/package_throttle_total_time_ms'

    def check(self, active=False):
        require(read(SYS / 'firmware/acpi/platform_profile') == 'performance' and
                read(SYS / 'class/power_supply/ADP0/online') == '1', 'Need AC and performance')
        require(read(self.fans / 'fan1_label') == 'cpu_fan', 'Unexpected CPU fan')
        require(read(self.curve / 'pwm2_enable') == '2' and
                read(self.enable) == ('1' if active else '2'), 'Unexpected fan mode')
        temps = tuple(int(read(self.curve / f'pwm1_auto_point{i}_temp')) for i in range(1, 9))
        require(temps == (50, 65, 69, 73, 77, 81, 96, 97), 'Unexpected temperature points')
        require(tuple(int(read(p)) for p in self.points) == (TRIAL if active else STOCK),
                'Unexpected curve')

    def sample(self, active):
        self.check(active)
        temp = int(read(self.zone / 'temp'))
        rpm = int(read(self.fans / 'fan1_input'))
        require(0 < temp < 99000 and rpm >= 1500, f'Stop: {temp} mC, {rpm} RPM')
        ticks = list(map(int, read(Path('/proc/stat')).splitlines()[0].split()[1:9]))
        return temp / 1000, rpm, int(read(self.throttle)), sum(ticks), ticks[3] + ticks[4]

    benchmark = False

    def measure(self, active):
        if not self.benchmark:
            return self.monitor(active)
        self.sample(active)
        with ExitStack() as stack:
            workers = []
            end = time.monotonic() + 30.5
            privileges = dict(user=65534, group=65534, extra_groups=[]) if os.geteuid() == 0 else {}
            for cpu in (0, 2):
                worker = subprocess.Popen([sys.executable, '-I', '-S', '-c', WORKER, str(cpu), str(end)],
                                          stdout=subprocess.PIPE, cwd='/', **privileges)
                stack.callback(cleanup, worker)
                workers.append(worker)
            time.sleep(max(0, end - 30 - time.monotonic()))
            self.monitor(active)
            require(all(w.wait(timeout=1) == 0 for w in workers), 'Benchmark worker failed')
            print('batches/s=%.1f' % (sum(int(w.stdout.read()) for w in workers) / 30), flush=True)

    def monitor(self, active):
        start = time.monotonic()
        rows = [self.sample(active)]
        for _ in range(30):
            time.sleep(1)
            rows.append(self.sample(active))
        elapsed = time.monotonic() - start
        temp, rpm, throttle, total, idle = zip(*rows)
        busy = 1 - (idle[-1] - idle[0]) / (total[-1] - total[0])
        print('trial' if active else 'stock', f'{elapsed:.1f}s busy={busy:.1%}',
              f'mean={sum(temp)/len(temp):.1f}C peak={max(temp):.1f}C',
              f'mean={sum(rpm)/len(rpm):.0f}RPM throttle={throttle[-1]-throttle[0]}ms', flush=True)

    def trial(self):
        self.sample(False)
        try:
            for path, value in zip(self.points, TRIAL):
                path.write_text(f'{value}\n')
                require(int(read(path)) == value, 'Fan staging failed')
            self.enable.write_text('1\n')
            self.measure(True)
        finally:
            # Disable the custom profile before restoring cached point values.
            mask = signal.pthread_sigmask(signal.SIG_BLOCK, STOP)
            try:
                self.enable.write_text('2\n')
                require(read(self.enable) == '2', 'Check fan control: automatic mode failed')
                for path, value in zip(self.points, STOCK):
                    path.write_text(f'{value}\n')
                require(tuple(int(read(p)) for p in self.points) == STOCK, 'Curve restore failed')
                print('CPU fan returned to automatic mode', flush=True)
            finally:
                signal.pthread_sigmask(signal.SIG_SETMASK, mask)


STOP = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


def stop(signum, frame):
    raise SystemExit(128 + signum)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--trial', action='store_true', help='temporarily enable faster CPU fan after baseline')
    parser.add_argument('--benchmark', action='store_true', help='use two pinned arithmetic workers')
    args = parser.parse_args()
    if args.trial and os.geteuid() != 0:
        parser.error('Trial requires administrator access')
    for sig in STOP:
        signal.signal(sig, stop)
    cooling = Cooling()
    cooling.benchmark = args.benchmark
    if args.benchmark:
        baseline = cooling.sample(False)
    cooling.measure(False)
    if args.trial:
        if args.benchmark:
            for _ in range(60):
                time.sleep(1)
                temp, rpm, *_ = cooling.sample(False)
                if temp <= baseline[0] + 3 and abs(rpm - baseline[1]) <= 300:
                    break
            else:
                raise RuntimeError('No comparable starting conditions; skipping trial')
        cooling.trial()
