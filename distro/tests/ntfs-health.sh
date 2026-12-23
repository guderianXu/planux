#!/usr/bin/env bash
# Disposable regular files only. Never pass a device to mkntfs or ntfsfix.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
storage="$root/distro/package/planux-desktop-preview/storage"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
cat > check.c <<'C'
#include "NtfsHealth.h"
#include <string.h>
int main(int argc, char **argv) {
    if (argc!=2) return 2;
    enum NtfsHealth result=inspectNtfs("fixture.ntfs");
    if (!strcmp(argv[1],"clean")) return result!=Healthy;
    if (!strcmp(argv[1],"dirty")) return result!=Dirty;
    if (!strcmp(argv[1],"invalid")) return result!=Unreadable;
    return 2;
}
C
"${CC:-cc}" -I"$storage" check.c "$storage/NtfsHealth.c" \
    $(pkg-config --cflags --libs libntfs-3g) -o check
truncate -s 48M fixture.ntfs
test -f fixture.ntfs && test ! -L fixture.ntfs
./check invalid 2>/dev/null
mkntfs --fast --force --quiet --label PlanuxTest fixture.ntfs
./check clean
# Without -d, ntfsfix schedules a Windows check on this disposable volume.
ntfsfix fixture.ntfs
sha256sum fixture.ntfs > before
./check dirty
ntfsfix -n fixture.ntfs
sha256sum -c before
exec 9<fixture.ntfs
ntfsfix -d "/proc/$$/fd/9"
./check clean
echo "NTFS invalid, clean, dirty, non-mutating diagnosis and repair checks passed"
