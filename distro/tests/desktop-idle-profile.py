"""Measure the QML test process only, after both full-size images are ready."""
from pathlib import Path
import statistics
import subprocess
import sys

samples = []
for run in range(3):
    pss = paints = None
    with subprocess.Popen(sys.argv[1:], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True) as child:
        for line in child.stdout:
            if "qml: sample-ready " in line:
                with Path(f"/proc/{child.pid}/smaps_rollup").open() as rollup:
                    pss = next(int(row.split()[1]) for row in rollup if row.startswith("Pss:")) / 1024
            elif "qml: offscreen-paints " in line:
                paints = int(line.split()[-1])
            elif "FAIL!" in line or "QWARN" in line:
                print(line.rstrip(), file=sys.stderr)
    if child.returncode or pss is None or paints is None:
        raise SystemExit("Missing or failed QML profile sample")
    samples.append((pss, paints))
    print(f"run={run + 1} pss_mib={pss:.2f} offscreen_paints_1s={paints}")
memory, frames = zip(*samples)
print(f"median_pss_mib={statistics.median(memory):.2f} "
      f"median_offscreen_paints_1s={statistics.median(frames)}")
