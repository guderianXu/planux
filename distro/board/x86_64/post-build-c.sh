#!/bin/sh
set -eu

target_dir=$1
test -x "${target_dir}/bin/planux-sh"
if [ -n "${BR2_CONFIG:-}" ] && grep -qx 'BR2_SYSTEM_BIN_SH_DASH=y' "$BR2_CONFIG"; then
    test -x "${target_dir}/bin/dash"
    ln -sfn dash "${target_dir}/bin/sh"
else
    ln -sfn planux-sh "${target_dir}/bin/sh"
fi
mkdir -p "${target_dir}/var"
# CUPS can install empty var/run/cups/certs before the runtime link exists.
# Refuse to replace a directory containing files or links.
if [ -d "${target_dir}/var/run" ] && [ ! -L "${target_dir}/var/run" ]; then
    find "${target_dir}/var/run" -depth -type d -exec rmdir -- {} +
fi
ln -sfnT ../run "${target_dir}/var/run"
# OpenSSH resolves its home directory from the account entry.
sed -i '/^root:/s|:/root:|:/data:|' "${target_dir}/etc/passwd"
test ! -e "${target_dir}/bin/busybox"
if [ -n "${BR2_CONFIG:-}" ] && grep -qx 'BR2_PACKAGE_BASH=y' "$BR2_CONFIG"; then
    test -x "${target_dir}/bin/bash"
else
    test ! -e "${target_dir}/bin/bash"
fi

# Buildroot's dirclean leaves files installed under the old application name.
# Only remove the discontinued client after verifying the PlaAgent launchers.
if [ -n "${BR2_CONFIG:-}" ] && grep -qx 'BR2_PACKAGE_PLANUX_PLAAGENT_DESKTOP=y' "$BR2_CONFIG"; then
    /usr/bin/python3 -I "$(dirname "$0")/../../tools/remove-legacy-agent.py" --target "$target_dir"
fi

# Buildroot removes headers and CMake packages during target-finalize.
if [ -n "${BR2_CONFIG:-}" ] && grep -qx 'BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW=y' "$BR2_CONFIG"; then
    # Exclude the synthetic traffic generator, retain diagnostic and client tools.
    rm -f "${target_dir}/usr/bin/dbus-test-tool" "${target_dir}/usr/libexec/planux-storage"
    /usr/bin/python3 "$(dirname "$0")/../../tools/install-desktop-development.py" \
        "$target_dir" "$STAGING_DIR" "$HOST_DIR"
    /usr/bin/python3 "$(dirname "$0")/../../tools/install-gcc.py" \
        "$target_dir" "$STAGING_DIR" "$HOST_DIR"
    install -D -m 0755 "$(dirname "$0")/../../tools/planux-dev" "$target_dir/usr/bin/planux-dev"
    install -D -m 0755 "$(dirname "$0")/../../tools/planux-dev-boot" "$target_dir/usr/sbin/planux-dev-boot"
    install -D -m 0755 "$(dirname "$0")/../../tools/planux-update" "$target_dir/usr/bin/planux-update"
    install -D -m 0755 "$(dirname "$0")/../../tools/planux-system-update" "$target_dir/usr/libexec/planux-system-update"
    /bin/sh "$(dirname "$0")/../../tests/command-tools.sh" --check-root "$target_dir"
fi
