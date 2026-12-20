"""Read Linux process-tree proportional set size in MiB."""

from pathlib import Path


def memory(pid):
    children = {}
    for stat in Path("/proc").glob("[0-9]*/stat"):
        try:
            parent = int(stat.read_bytes().rsplit(b") ", 1)[1].split()[1])
            children.setdefault(parent, []).append(int(stat.parent.name))
        except (FileNotFoundError, ProcessLookupError):
            continue
    pids = [pid]
    total = 0
    for child in pids:
        pids.extend(children.get(child, []))
        try:
            lines = Path(f"/proc/{child}/smaps_rollup").read_text().splitlines()
            total += int(next(line for line in lines if line.startswith("Pss:")).split()[1])
        except (FileNotFoundError, ProcessLookupError):
            continue
    return total / 1024, len(pids)
