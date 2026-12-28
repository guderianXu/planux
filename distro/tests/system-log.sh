#!/bin/bash
set -euo pipefail
src=$(cd "$(dirname "$0")/../src" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -I"$src" -x c - -o check <<'C'
#define main logger_main
#include "logd.c"
#undef main
#include <assert.h>
int main(int argc, char **argv)
{
    if (argc == 2) return collect(!strcmp(argv[1], "rdp"));
    boot();
    sample();
    char error[] = "3,45,123,-;NVRM: Xid: test\n DEVICE=hidden";
    char command[] = "4,46,124,-;Kernel command line: secret";
    kernel_record(error, 10);
    kernel_record(command, 10);
    for (int n = 0; n < 210; n++) {
        char flood[] = "4,47,125,-;flood";
        kernel_record(flood, 10);
    }
    char critical[] = "3,48,126,-;critical";
    kernel_record(critical, 11);
    char next[] = "5,49,127,-;planux-init: desktop signal=11";
    kernel_record(next, 21);
    close_log();
    assert(!rename(base, "events"));
    char *data = calloc(1, LIMIT);
    assert(data);
    for (int i = 0; i < 12; i++) {
        data[0] = 'A'+i;
        append(data, LIMIT);
    }
    free(data);
    close_log();
    expire(base, time(NULL) + KEEP * DAY - 10);
    assert(!access(base, F_OK));
    return 0;
}
C
./check
for value in 'boot=' 'sample up=' 'Xid: test' 'critical' '11 dropped' 'desktop signal=11'; do
    grep -q "$value" events
done
! grep -Eq 'hidden|secret' events || exit 1
python3 - <<'PY'
from pathlib import Path
import os, subprocess, time
files = sorted(Path('.').glob('planux-system.log*'))
assert len(files) == 8
for i, path in enumerate(files):
    assert path.stat().st_size == 2*1024*1024
    assert path.stat().st_mode & 0o777 == 0o600
    with path.open('rb') as fp:
        assert fp.read(1)[0] == ord('L')-i
    os.utime(path, (1, 1))
rdp = Path('planux-rdp.log')
rdp.write_bytes(b'x' * (3*1024*1024) + b'last')
subprocess.run(['./check','rdp'],input=b'new',check=True)
assert rdp.read_bytes() == b'new'
archive = Path('planux-rdp.log.1')
assert archive.stat().st_size == 2*1024*1024 and archive.read_bytes().endswith(b'last')
os.utime(archive, (1, 1))
# Read-only kernel ring on hosts that allow it. All output stays under mktemp.
p = subprocess.Popen(['./check','system'])
try:
    for _ in range(100):
        if files[0].exists() and b'sample up=' in files[0].read_bytes(): break
        time.sleep(.05)
    assert p.poll() is None and b'sample up=' in files[0].read_bytes()
    assert not any(f.exists() for f in files[1:]) and not archive.exists()
    assert rdp.read_bytes() == b'new' and Path('events').exists()
    time.sleep(.2)
    print('Live kernel records:', files[0].read_bytes().count(b' kernel '))
finally:
    p.terminate()
    p.wait()
rdp.unlink()
rdp.symlink_to('events')
original = Path('events').read_bytes()
subprocess.run(['./check','rdp'],input=b'blocked',check=True)
assert Path('events').read_bytes() == original
PY
echo 'System log collection, filtering, rotation, expiry and RDP migration passed'
