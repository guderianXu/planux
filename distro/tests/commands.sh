#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../src" && pwd)
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/planux-c-test.XXXXXX")
trap 'rm -rf -- "${test_dir}"' EXIT
make -s -C "${source_dir}" CC=gcc all
make -s -C "${source_dir}" DESTDIR="${test_dir}/root" install
mkdir -p "${test_dir}/root/etc"
printf 'root:x:0:0:root:/root:/bin/sh\n' > "${test_dir}/root/etc/passwd"
"${source_dir}/../board/x86_64/post-build-c.sh" "${test_dir}/root"
bin="${test_dir}/root/bin"

"${bin}/mkdir" -p "${test_dir}/work/one/two"
[[ -d "${test_dir}/work/one/two" ]]
printf 'hello\n' > "${test_dir}/work/input"
"${bin}/cp" "${test_dir}/work/input" "${test_dir}/work/output"
[[ "$(/usr/bin/cat "${test_dir}/work/output")" == hello ]]
if "${bin}/cp" "${test_dir}/work/input" "${test_dir}/work/input" 2>/dev/null; then
  echo 'cp accepted the same file' >&2; exit 1
fi
[[ "$(/usr/bin/cat "${test_dir}/work/input")" == hello ]]
if "${bin}/cp" -r "${test_dir}/work/one" "${test_dir}/work/one/child" 2>/dev/null; then
  echo 'cp accepted a directory inside itself' >&2; exit 1
fi
"${bin}/cp" -r "${test_dir}/work/one" "${test_dir}/work/copied"
[[ -d "${test_dir}/work/copied/two" ]]
ln -s "${test_dir}/work/input" "${test_dir}/work/one/link"
"${bin}/rm" -r "${test_dir}/work/one"
[[ -f "${test_dir}/work/input" ]]
[[ "$("${bin}/ls" -a "${test_dir}/work" | /usr/bin/grep -c '^input$')" == 1 ]]

"${bin}/echo" -e '\033[31mred\033[0m' > "${test_dir}/work/actual-color"
/usr/bin/printf '\033[31mred\033[0m\n' > "${test_dir}/work/expected-color"
/usr/bin/cmp "${test_dir}/work/actual-color" "${test_dir}/work/expected-color"
"${bin}/printf" '\033[32m%s\033[0m\n' green > "${test_dir}/work/actual-color"
/usr/bin/printf '\033[32mgreen\033[0m\n' > "${test_dir}/work/expected-color"
/usr/bin/cmp "${test_dir}/work/actual-color" "${test_dir}/work/expected-color"
"${bin}/ls" --color=always "${bin}/planux-cmd" > "${test_dir}/work/color-ls"
/usr/bin/grep -q $'\033' "${test_dir}/work/color-ls"
"${bin}/ls" "${bin}/planux-cmd" > "${test_dir}/work/plain-ls"
if /usr/bin/grep -q $'\033' "${test_dir}/work/plain-ls"; then
  echo 'ls emitted color into redirected output' >&2; exit 1
fi

export PATH="${bin}"
"${bin}/sh" -c 'doctor' > "${test_dir}/work/doctor"
for field in 'Kernel:' 'CPU core types:' 'CPU idle driver:' 'CPU frequency policies:' \
    'Network interfaces:' 'Sleep states:' 'Resume swap:' 'Last wake IRQ:'; do
  if ! /usr/bin/grep -Fq "${field}" "${test_dir}/work/doctor"; then
    echo "doctor report missing ${field}" >&2; exit 1
  fi
done
"${bin}/doctor" --help | /usr/bin/grep -Fq 'Usage: doctor'
if "${bin}/doctor" --unknown 2>/dev/null; then
  echo 'doctor accepted an unknown option' >&2; exit 1
fi

"${bin}/sh" -c "echo 'two words' | cat > ${test_dir}/work/pipe"
[[ "$(/usr/bin/cat "${test_dir}/work/pipe")" == 'two words' ]]
"${bin}/sh" -c "export PLANUX_TEST=ready; echo \"\$PLANUX_TEST\" >> ${test_dir}/work/pipe"
[[ "$(/usr/bin/tail -n 1 "${test_dir}/work/pipe")" == ready ]]
"${bin}/sh" -c "cd ${test_dir}/work; pwd > location"
[[ "$(/usr/bin/cat "${test_dir}/work/location")" == "${test_dir}/work" ]]
if "${bin}/sh" -c "echo 'unfinished" 2>/dev/null; then
  echo 'sh accepted an unfinished quote' >&2; exit 1
fi
if "${bin}/sh" -c "cat <" 2>/dev/null; then
  echo 'sh accepted a missing redirection target' >&2; exit 1
fi

echo 'Planux C command tests passed'
