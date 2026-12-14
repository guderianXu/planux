#!/bin/dash
set -eu
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export LC_ALL=C.UTF-8
root=
if [ "${1:-}" = --check-root ]; then
    root=${2:?missing target directory}
fi
for name in env grep sed awk find xargs dirname basename chmod mv ln df du stat \
    tar gzip gunzip zip unzip xz bzip2 zstd 7z tree file rsync diff cmp md5sum \
    sha1sum sha256sum sha512sum clear reset stty tty less more nano vi vim ip \
    ping ss hostname getent nslookup whoami groups printenv which lscpu lsblk \
    blkid findmnt mountpoint mount umount unshare sfdisk mke2fs mkfs.fat efibootmgr udevadm \
    lspci lsusb dmesg lsof nice renice nohup timeout \
    wget xdg-open xdg-mime qmake qmake6 qtpaths qtpaths6; do
    if [ -n "$root" ]; then
        for directory in usr/bin bin usr/sbin sbin; do
            if [ -x "$root/$directory/$name" ]; then continue 2; fi
        done
    elif command -v "$name" >/dev/null; then
        continue
    fi
    echo "Missing $name" >&2
    exit 1
done
if [ -n "$root" ]; then
    test -x "$root/usr/bin/coreutils"
    test -x "$root/usr/bin/env"
    test -x "$root/usr/libexec/gio-launch-desktop"
    for name in ls cp rm cat touch sleep printf; do
        test "$root/bin/$name" -ef "$root/bin/planux-cmd"
    done
    exit 0
fi
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
/usr/bin/env python3 -c 'print("ready")' | grep -qx ready
mkdir original
printf 'one\ntwo\n' > original/input
ln -s input original/link
touch -d '2020-01-01 00:00:00 UTC' original/input
cp -av original copy >/dev/null
test -L copy/link
test "$(stat -c %Y copy/input)" = 1577836800
touch -t 202101010000 copy/input
touch -r copy/input reference
test "$(stat -c %Y reference)" = "$(stat -c %Y copy/input)"
ls -lhRtS copy >/dev/null
test "$(ls -d copy)" = copy
cat -n copy/input | grep -q '2.*two'
cat -A copy/input | grep -Fqx 'one$'
test "$(/bin/printf '%06d %.2f' 12 2.5)" = '000012 2.50'
sleep 0.001s
sleep 0.001
printf 'no\n' | cp -i original/input reference 2>/dev/null || test ! -s reference
test ! -s reference
cp -pf original/input reference
printf 'no\n' | rm -i reference 2>/dev/null
test -f reference
rm -v reference >/dev/null
tar -czf archive.tar.gz copy
tar -tzf archive.tar.gz | grep -qx copy/input
7z a -bd archive.7z copy/input >/dev/null
7z t archive.7z >/dev/null
test "$(xdg-mime query filetype archive.tar.gz)" != ""
export XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
mkdir -p "$XDG_DATA_HOME/applications" "$XDG_CONFIG_HOME"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Planux test' \
    'Exec=/bin/true %f' 'MimeType=text/plain;' > "$XDG_DATA_HOME/applications/planux-test.desktop"
xdg-mime default planux-test.desktop text/plain
test "$(xdg-mime query default text/plain)" = planux-test.desktop
xdg-open --version
qmake -v
qtpaths --qt-version
test "$(qmake6 -query QT_HOST_PREFIX)" = /usr
test "$(qtpaths6 --query QT_INSTALL_PREFIX)" = /usr
echo 'Planux command checks passed'
