#!/usr/bin/env bash
# Build the WSL service separately from Buildroot's system image targets.
set -euo pipefail
if [[ $# != 2 ]]; then
    echo "Usage: $0 CONFIGURED_BUILDROOT_OUTPUT WORK_DIRECTORY" >&2
    exit 2
fi
out=$(realpath "$1")
mkdir -p "$2"
dir=$(realpath "$2")
cd "$dir"
version=10.6p2
archive=openssh-$version.tar.gz
if [[ ! -f "$archive" ]]; then
    curl --fail --location --retry 3 "https://cdn.openbsd.org/pub/OpenBSD/OpenSSH/portable/$archive" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
# OpenSSH release signature verified against 7168B983815A5EEF59A4ADFD2A3F414E736060BA.
echo "9ae44872090cf2f06b3cf9ff147e7f16f309671340763ed2f99248398ae29d5b  $archive" | sha256sum -c -
export PATH="$out/host/bin:/usr/bin:/bin"
cc=("$out"/host/bin/x86_64-buildroot-linux-*-gcc)
[[ ${#cc[@]} == 1 && -x ${cc[0]} ]]
host=$("${cc[0]}" -dumpmachine)
build=$(mktemp -d "$dir/$host.XXXXXX")
tar -xf "$archive" --strip-components=1 -C "$build"
cd "$build"
export CC="${cc[0]}" LD="${cc[0]}" AR="$host-ar" RANLIB="$host-ranlib"
./configure --host="$host" --build="$(./config.guess)" --prefix=/usr --sysconfdir=/etc/ssh \
    --libexecdir=/usr/libexec --with-pid-dir=/run --with-privsep-path=/var/empty \
    --with-default-path=/usr/local/bin:/usr/bin:/bin --with-sandbox --without-pam \
    --without-ssl-engine --without-selinux --without-audit --disable-lastlog \
    --disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx --disable-strip
make -j8 sshd sshd-auth sshd-session sftp-server
dest="$dir/$host"
mkdir -p "$dest"
for name in sshd sshd-auth sshd-session sftp-server; do
    "$host-strip" --strip-unneeded -o "$dest/$name" "$name"
done
install -m 0644 LICENCE "$dest/LICENCE"
echo "Built $dest"
