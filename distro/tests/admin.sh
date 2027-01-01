#!/bin/bash
# Does not invoke the host sudo. Validate the action registry and privileged reader.
set -euo pipefail
distro=$(cd "$(dirname "$0")/.." && pwd)
session=$distro/package/planux-session
ui=$distro/package/planux-desktop-preview/authorization
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/actions" "$work/details"
sed -e "s|/usr/libexec/planux-actions|$work/actions|g" \
    -e "s|/usr/share/planux/actions|$work/details|g" \
    -e "s|/usr/bin/sudo|$work/stub|g" "$session/planux-admin" > "$work/admin"
cat >"$work/stub" <<'STUB'
#!/bin/dash
set -eu
[ "$SUDO_ASKPASS" = /usr/libexec/planux-askpass ]
[ "$#" -eq 6 ] && [ "$*" = "-A -k -p planux -- $ACTION" ]
STUB
chmod 755 "$work/stub"
export ACTION="$work/actions/system-space"
touch "$ACTION";chmod 755 "$ACTION"
reject() {
    local rc=0
    dash "$work/admin" "$@" || rc=$?
    [[ $rc == 64 ]]
}
reject system-space
cp "$ui/system-space.txt" "$work/details/"
reject
reject ../system-space
reject not-registered
reject system-space /etc
reject '-s'
dash "$work/admin" system-space
c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$ui" "$distro/tests/sudo-request.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o "$work/sudo-request"
"$work/sudo-request"
c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$ui" "$distro/tests/agent-admin.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -pthread -o "$work/agent-admin"
"$work/agent-admin"
grep -q 'timestamp_type=tty, timestamp_timeout=5' "$session/sudoers-planux"
! grep -Eq 'NOPASSWD|!authenticate' "$session/sudoers-planux"
! grep -qw nullok "$session/sudo.pam"
c++ -std=c++17 -Wall -Wextra -Werror "$ui/system-space.cpp" -o "$work/measure"
if "$work/measure" /etc; then exit 1; fi
if (( EUID != 0 )) && "$work/measure"; then exit 1; fi
c++ -std=c++17 -Wall -Wextra -Werror -I"$ui" "$distro/tests/system-log-reader.cpp" -o "$work/log-reader"
(cd "$work" && ./log-reader)
python3 -I "$distro/tests/agent-policy.py"
python3 -I "$distro/tests/plaagent-update.py"
echo "Planux authorization checks passed"
