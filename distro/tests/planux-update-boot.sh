#!/usr/bin/env bash
# Run the real slot init as PID 1 without access to EFI variables, disks,
# the user's home or the host PID namespace. The second init is a test probe.
set -euo pipefail
test "$(id -u)" != 0
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
id=1234567890abcdef
slot="$tmp/slots/$id"
mkdir -p "$slot/system"/{bin,lib,libexec,sbin,usr,etc} "$tmp"/{etc,var,home}
install -m 0700 "$src/tools/planux-system-update" "$slot/boot"
echo 'root:x:0:0:root:/:/bin/sh' > "$tmp/etc/passwd"
echo 'planux:x:108:114:Planux:/home/planux:/bin/sh' >> "$tmp/etc/passwd"
printf 'root:x:0:\nplanux:x:114:\n' > "$tmp/etc/group"
cp "$tmp/etc/"{passwd,group} "$slot/system/etc/"
echo original > "$tmp/var/database"
echo local > "$tmp/etc/local"
echo original > "$tmp/home/work"
printf '{"phase":"trial","previous":"","kernel":"%s","identities":[[[0,0],[108,108]],[[0,0],[114,114]]]}\n' \
    "$(uname -r)" > "$slot/meta.json"
cat > "$slot/system/sbin/init" <<'PROBE'
#!/bin/sh
set -eu
test "$$" = 1
test "$(cat /etc/local)" = local
test "$(cat /var/database)" = original
test "$(cat /home/work)" = original
echo new > /var/database
echo changed > /etc/local
echo post-upgrade > /home/work
echo "slot init PID $$"
PROBE
chmod +x "$slot/system/sbin/init"
args=(--unshare-user --uid 0 --gid 0 --unshare-pid --unshare-net --unshare-ipc
      --as-pid-1 --cap-add CAP_SYS_ADMIN --die-with-parent --proc /proc --dev /dev
      --tmpfs /tmp --dir /sbin --symlink lib /lib64
      --ro-bind "$tmp/etc" /etc --ro-bind "$tmp/var" /var --bind "$tmp/home" /home
      --bind "$tmp/slots" /.planux-updates)
# An upgraded host has a locked /usr/local submount inside a user namespace.
# Use a plain fixture for the new /usr, just like an extracted slot.
mkdir -p "$slot/system/usr/local"
for d in bin lib lib64 share; do
    ln -s "/runtime-usr/$d" "$slot/system/usr/$d"
done
args+=(--ro-bind /usr /usr --ro-bind /usr /runtime-usr)
for d in bin lib libexec; do
    args+=(--ro-bind "/$d" "/$d" --ro-bind "/$d" "/.planux-updates/$id/system/$d")
done
timeout -k 3 45 bwrap "${args[@]}" --clearenv --setenv PATH /usr/bin:/bin -- "/.planux-updates/$id/boot"
test "$(cat "$tmp/etc/local")" = local
test "$(cat "$tmp/var/database")" = original
test "$(cat "$tmp/home/work")" = post-upgrade
test "$(cat "$slot/state/etc/local")" = changed
test "$(cat "$slot/state/var/database")" = new
echo "PID 1 slot handoff and isolation passed"
