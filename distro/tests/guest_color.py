#!/usr/bin/env python3
"""Boot the published Planux image and verify ANSI color on its serial console."""

import os
import pty
import select
import signal
import subprocess
import time
from pathlib import Path


RUN = Path(__file__).resolve().parents[1] / "run.sh"
PROMPT = b"[planux /data]# "


def read_until(fd, marker, timeout):
    output = bytearray()
    deadline = time.monotonic() + timeout
    while marker not in output:
        if time.monotonic() >= deadline:
            raise TimeoutError(f"waiting for {marker!r}; tail={bytes(output[-300:])!r}")
        if select.select([fd], [], [], 0.5)[0]:
            try:
                chunk = os.read(fd, 65536)
            except OSError as error:
                raise RuntimeError(f"console closed: {error}") from error
            if not chunk:
                raise RuntimeError("console closed before expected output")
            output.extend(chunk)
    return bytes(output)


def main():
    master, slave = pty.openpty()
    proc = subprocess.Popen(
        ["bash", str(RUN)], stdin=slave, stdout=slave, stderr=slave,
        start_new_session=True,
    )
    os.close(slave)
    try:
        read_until(master, PROMPT, 90)
        cases = [
            (b"echo -e '\\033[31mRED\\033[0m'\n", b"\x1b[31mRED\x1b[0m"),
            (b"printf '\\033[32m%s\\033[0m\\n' GREEN\n", b"\x1b[32mGREEN\x1b[0m"),
            (b"ls --color=always /bin/sh\n", b"\x1b[1;36m/bin/sh\x1b[0m"),
            (b"ls /bin/sh\n", b"\x1b[1;36m/bin/sh\x1b[0m"),
        ]
        for command, expected in cases:
            os.write(master, command)
            output = read_until(master, PROMPT, 15)
            if expected not in output:
                raise AssertionError(f"{command!r}: missing {expected!r}; output={output!r}")
        os.write(master, b"poweroff\n")
        proc.wait(timeout=30)
        if proc.returncode:
            raise RuntimeError(f"QEMU exited with {proc.returncode}")
        print("Planux guest color tests passed")
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(timeout=10)
        os.close(master)


if __name__ == "__main__":
    main()
