#!/bin/bash
set -eu
src=$(cd "$(dirname "$0")/../src" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/mounts" <<'MOUNTS'
/dev/root / ntfs3 rw 0 0
/dev/a /run/media/user/files ext4 rw 0 0
/dev/b /run/media-old/user/test ntfs3 rw 0 0
/dev/c /run/media/user/My\040Passport ntfs3 rw 0 0
/dev/d /media/backup ntfs3 ro 0 0
MOUNTS
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I"$src" \
    "$src/power.c" "$src/proxy.c" -x c - -o "$tmp/check" <<'C'
#include <assert.h>
#define main planux_init
#define umount2 mock_unmount
#define usleep mock_sleep
#include "init.c"
#undef main
static int tries, waits, backup, always_busy;
int mock_sleep(useconds_t usec) {
    assert(usec == 100000);
    ++waits;
    return 0;
}
int mock_unmount(const char *path, int flags) {
    assert(flags == UMOUNT_NOFOLLOW);
    if (!strcmp(path, "/media/backup")) {
        ++backup;
        errno = EINVAL; // already gone
        return -1;
    }
    assert(!strcmp(path, "/run/media/user/My Passport"));
    ++tries;
    errno = EBUSY;
    return always_busy || tries == 1 ? -1 : 0;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    unmount_ntfs_media(argv[1]);
    assert(tries == 2 && waits == 1 && backup == 2);
    tries = waits = 0;
    always_busy = 1;
    unmount_ntfs_media(argv[1]);
    assert(tries == 31 && waits == 30);
}
C
"$tmp/check" "$tmp/mounts" 2>"$tmp/log"
grep -Fq 'cannot unmount /run/media/user/My Passport:' "$tmp/log"
