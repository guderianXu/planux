#!/usr/bin/env bash
set -euo pipefail
umask 077

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
release_dir="${source_dir}/release/0.2"
vm_dir=${PLANUX_CODEX_VM_DIR:-"${HOME}/.cache/planux-dist/codex-vm"}
data_disk="${vm_dir}/data.ext4"
ca_file="${PLANUX_CODEX_CA_FILE:-/etc/ssl/certs/ca-certificates.crt}"
profile_dir=${PLANUX_PROXY_BUNDLE:-}
if [[ -z ${profile_dir} && -z ${PLANUX_CODEX_VM_DIR:-} ]]; then
  profile_dir="${HOME}/.cache/planux-dist/private-proxy"
fi

[[ -f "${release_dir}/bzImage" && -f "${release_dir}/rootfs.ext4" ]] || {
  echo 'Build Planux first: bash distro/build.sh' >&2
  exit 1
}
exec 9>"${source_dir}/release/.image.lock"
flock -n 9 || { echo 'Another Planux VM or image publish is active.' >&2; exit 1; }
mkdir -p -- "${vm_dir}"
exec 8>"${vm_dir}/.lock"
flock -n 8 || { echo 'Another Codex debug VM is active.' >&2; exit 1; }

runtime=$(mktemp -d "${TMPDIR:-/tmp}/planux-codex-run.XXXXXX")
image_stage=
trap 'rm -rf -- "${runtime}"; if [[ -n ${image_stage} ]]; then rm -f -- "${image_stage}"; fi' EXIT
if [[ ! -f ${data_disk} ]]; then
  codex_path=$(command -v codex) || {
    echo 'Install the standalone Linux Codex CLI in WSL first.' >&2
    exit 1
  }
  codex_dir=$(dirname -- "$(dirname -- "$(readlink -f -- "${codex_path}")")")
  [[ -x ${codex_dir}/bin/codex && -x ${codex_dir}/codex-resources/bwrap &&
     -d ${codex_dir}/codex-path && -r ${codex_dir}/codex-package.json &&
     -s ${ca_file} ]] || {
    echo 'A standalone Linux Codex bundle and a CA certificate bundle are required.' >&2
    exit 1
  }
  payload="${runtime}/payload"
  mkdir -m 0755 -- "${payload}" "${payload}/codex-dist"
  mkdir -m 0700 -- "${payload}/.codex"
  cp -a -- "${codex_dir}/"{bin,codex-resources,codex-path,codex-package.json} "${payload}/codex-dist/"
  chmod -R a+rX -- "${payload}/codex-dist"
  cp -- "${ca_file}" "${payload}/ca-certificates.crt"
  chmod 0644 -- "${payload}/ca-certificates.crt"
  image_stage=$(mktemp "${vm_dir}/.data.XXXXXX")
  truncate -s 2G "${image_stage}"
  mkfs.ext4 -F -q -L planux-codex -E root_owner=0:0 -d "${payload}" "${image_stage}"
  mv -T -- "${image_stage}" "${data_disk}"
  image_stage=
fi

proxy_port=${PLANUX_CODEX_PROXY_PORT:-}
if [[ -z ${proxy_port} ]]; then
  proxy_port=$(python3 - <<'PY'
import os
from urllib.parse import urlsplit

try:
    proxy = urlsplit(os.environ.get("https_proxy") or os.environ.get("HTTPS_PROXY") or "")
    if (proxy.scheme == "http" and proxy.hostname in ("127.0.0.1", "localhost")
            and proxy.username is None and proxy.password is None):
        print(proxy.port or 80)
except ValueError:
    pass
PY
)
fi
boot_args='root=/dev/vda rw console=ttyS0,115200 ip=dhcp planux.codex=1'
if [[ -n ${proxy_port} ]]; then
  [[ ${proxy_port} =~ ^[1-9][0-9]{0,4}$ ]] && (( proxy_port <= 65535 )) || {
    echo 'PLANUX_CODEX_PROXY_PORT must be a TCP port from 1 to 65535.' >&2
    exit 2
  }
  boot_args+=" planux.codex_proxy_port=${proxy_port}"
fi

runtime_disk="${runtime}/rootfs.qcow2"
qemu-img create -q -f qcow2 -F raw -b "${release_dir}/rootfs.ext4" "${runtime_disk}"
profile_drive=()
if [[ -n ${profile_dir} && -d ${profile_dir} ]]; then
  [[ -x ${profile_dir}/mihomo && -s ${profile_dir}/subscription.url ]] || {
    echo 'Private proxy bundle is incomplete.' >&2
    exit 1
  }
  profile_payload="${runtime}/proxy-settings"
  mkdir -m 0700 -- "${profile_payload}"
  install -m 0700 -- "${profile_dir}/mihomo" "${profile_payload}/mihomo"
  install -m 0600 -- "${profile_dir}/subscription.url" "${profile_payload}/subscription.url"
  profile_disk="${runtime}/proxy.ext4"
  truncate -s 128M "${profile_disk}"
  mkfs.ext4 -F -q -L planux-proxy -E root_owner=0:0 -d "${profile_payload}" "${profile_disk}"
  profile_drive=(-drive "file=${profile_disk},if=virtio,format=raw,readonly=on")
  boot_args+=" planux.proxy_seed=1"
fi
qemu-system-x86_64 \
  -enable-kvm -machine pc -cpu host -m 2048 -smp 2 \
  -kernel "${release_dir}/bzImage" -append "${boot_args}" \
  -drive "file=${runtime_disk},if=virtio,format=qcow2" \
  -drive "file=${data_disk},if=virtio,format=raw" \
  "${profile_drive[@]}" \
  -netdev user,id=codexnet -device virtio-net-pci,netdev=codexnet \
  -nographic -no-reboot
