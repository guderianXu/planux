#!/usr/bin/env bash
# Native Planux integration test. Keep shadow, PAM and RDP records in a
# private mount namespace, including for the real installed server worker.
set -euo pipefail
test "$(id -u)" = 0
ulimit -c 0
dir=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d /run/rdp-password.XXXXXX)
trap 'rmdir "$work"' EXIT
unshare --mount --net --propagation private bash -eu -c '
    work=$1
    dir=$2
    ip link set lo up
    ip address add 192.0.2.1/32 dev lo
    mount -t tmpfs -o mode=700,nosuid,nodev tmpfs "$work"
    mkdir "$work/etc"
    cp -a /etc/. "$work/etc/"
    chmod 755 "$work/etc"
    mount --bind "$work/etc" /etc
    test "$(stat -c %d /etc)" = "$(stat -c %d "$work")"
    mkdir -p /etc/default
    echo CREATE_MAIL_SPOOL=no > /etc/default/useradd
    cc -std=gnu11 -Wall -Wextra -Werror -Wno-deprecated-declarations "$dir/remote-password-client.c" \
        $(pkg-config --cflags --libs freerdp3 winpr3) -o "$work/client"
    HOME=$work WLOG_LEVEL=ERROR python3 -I "$dir/remote-password-sync.py" "$work/client"
' bash "$work" "$dir"
