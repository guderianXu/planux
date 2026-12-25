#!/bin/dash
# Run inside a fresh Planux desktop installation.
set -eu
export LC_ALL=C

expect_output() {
    expected=$1
    shift
    actual=$("$@")
    case "$actual" in
        *"$expected"*) printf '%s OK\n' "$1" ;;
        *) printf '%s returned unexpected output: %s\n' "$1" "$actual" >&2; exit 1 ;;
    esac
}

expect_output 'plaagent-core' plaagent-cli --version
test -x /bin/bash
test -r /etc/profile.d/planux-prompt.sh
HOME=/nonexistent /bin/bash -lic '[[ $PS1 == *"\w"* ]]' 2>/dev/null
# Readline's default complete binding must include Ctrl-I (Tab).
INPUTRC=/dev/null /bin/bash --norc --noprofile -ic 'bind -q complete' 2>/dev/null | grep -Fq '\C-i'
test -x /usr/libexec/plaagent-core
test -x /usr/bin/plaagent
test -x /usr/libexec/plaagent
test -x /usr/bin/pladesk
test -x /usr/libexec/pladesk
test -r /usr/share/applications/io.remote.rdp.desktop
test -r /usr/share/icons/hicolor/scalable/apps/io.remote.rdp.svg
QT_QPA_PLATFORM=offscreen expect_output 'PlaDesk RDP client' pladesk --help
test -x /usr/libexec/planux-qt-run
test -x /usr/libexec/planux-app-run
test -x /usr/libexec/planux-app-watch
test -x /usr/bin/planux-runtime
test -x /usr/sbin/sshd
test -x /usr/libexec/sshd-auth
test -x /usr/libexec/sshd-session
test -x /usr/libexec/planux-sshd
test -r /etc/ssh/sshd_config.desktop
test -r /usr/share/planux/runtime/applications/plaverge.conf
test -r /usr/lib/qt6/plugins/platformthemes/libqxdgdesktopportal.so
test -r /usr/share/dbus-1/services/org.freedesktop.portal.Desktop.service
test -r /usr/share/xdg-desktop-portal/portals/plaos-filechooser.portal
test -r /usr/lib/plafox/distribution/policies.json
test -r /usr/lib/libbd_fs.so.3
test -x /usr/libexec/udisks2/udisksd
if [ "${XDG_CURRENT_DESKTOP:-}" = Plaos ]; then
    test -S /run/dbus/system_bus_socket
    udisksctl status >/dev/null
    expect_output 'true' gdbus call --system --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner org.freedesktop.UDisks2
fi
python3 - <<'PY'
import configparser
config = configparser.ConfigParser()
config.read("/usr/share/xdg-desktop-portal/plaos-portals.conf")
assert config["preferred"]["org.freedesktop.impl.portal.FileChooser"] == "plaos-filechooser"
PY
if [ "${XDG_CURRENT_DESKTOP:-}" = Plaos ] && [ -n "${DBUS_SESSION_BUS_ADDRESS:-}" ]; then
    # Directory selection requires at least version 3 of the public FileChooser.
    version=$(gdbus call --session --dest org.freedesktop.portal.Desktop \
        --object-path /org/freedesktop/portal/desktop --method org.freedesktop.DBus.Properties.Get \
        org.freedesktop.portal.FileChooser version)
    version=${version#*uint32 }
    test "${version%%>*}" -ge 3
fi
test -r /usr/share/applications/plaagent.desktop
test -r /usr/share/icons/hicolor/scalable/apps/plaagent.svg
test -x /usr/libexec/plaos-computer-view
test -x /usr/libexec/plaos-computer
expect_output '/usr/libexec/plaos-computer' plaagent-computer mcp list
# Ask the shipped loader to discover the skill without opening an application.
python3 - <<'PY'
import json
import signal
import subprocess

requests = [
    {"id": 1, "method": "initialize", "params": {"clientInfo": {"name": "planux_test", "version": "1"}}},
    {"method": "initialized", "params": {}},
    {"id": 2, "method": "skills/list", "params": {"forceReload": True}},
]
signal.alarm(20)
with subprocess.Popen(["plaagent-computer", "app-server", "--listen", "stdio://"],
                      stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8") as server:
    for request in requests:
        print(json.dumps(request), file=server.stdin, flush=True)
        if "id" in request:
            for line in server.stdout:
                reply = json.loads(line)
                if reply.get("id") == request["id"]:
                    break
            else:
                raise SystemExit("PlaAgent closed before answering " + request["method"])
    server.stdin.close()
signal.alarm(0)
name = "plaos-computer-use"
matches = [skill for entry in reply["result"]["data"] for skill in entry["skills"]
           if skill["name"] == name and skill["scope"] == "admin"]
if (len(matches) != 1 or not matches[0]["enabled"]
        or matches[0]["path"] != f"/etc/plaagent/skills/{name}/SKILL.md"
        or "$" + name not in matches[0]["interface"]["defaultPrompt"]):
    raise SystemExit("Plaos Computer Use skill discovery failed")
print("Plaos Computer Use skill OK")
PY
expect_output 'bubblewrap' bwrap --version
expect_output '1.4.8' btop --version
expect_output 'gh version 2.108.0' /usr/bin/gh --version
expect_output 'Planux Plafox 153.8.0esr' plafox --version
expect_output ': plafox.desktop' gio mime x-scheme-handler/https
expect_output 'Mihomo' verge-mihomo -v
test ! -e /usr/bin/verge-mihomo-alpha
test ! -L /usr/bin/verge-mihomo-alpha
test -x /usr/bin/clash-verge
test -x /usr/libexec/plaverge
test -f /usr/lib/plaagent-webengine/qml/QtWebEngine/qmldir
test ! -e /usr/share/planux/runtime/defaults/webkitgtk.conf
for library in /usr/lib/libwebkit*gtk*.so*; do
    test ! -e "$library" || { echo "Unexpected WebKitGTK: $library" >&2; exit 1; }
done
test -x /usr/bin/plaverge
test -x /usr/libexec/plaverge-tun
grep -qx 'Name=PlaVerge' /usr/share/applications/plaverge.desktop
grep -qx 'Exec=/usr/bin/plaverge' /usr/share/applications/plaverge.desktop
test -r /usr/lib/plaverge/resources/geosite.dat
test -x /usr/bin/nvidia-smi
expect_output 'nvitop 1.7.2' nvitop --version

# Read the system defaults independently of the desktop user's preferences.
export GSETTINGS_BACKEND=memory
expect_output "'Planux'" gsettings get org.gnome.desktop.interface gtk-theme
expect_output "'close,minimize,maximize:'" gsettings get org.gnome.desktop.wm.preferences button-layout
echo 'Planux desktop application checks passed'
