#!/bin/bash
# Exercise the packaged bindings without starting the full desktop session.
set -euo pipefail
qml=$1
runner=$2
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
grep -Fq 'merged.power = root.livePower' "$qml/AppRoot.qml"
{
    cat <<'QML'
import QtQuick
import QtTest
Item {
    id: root
    property var runtimeServiceSnapshot: ({power: {available: true, percent: 66, state: "Discharging"}})
    property QtObject desktopSettings: QtObject {
        property var batteryState: ({available: false})
        property int requests: 0
        function refreshDomain(domain) { if (domain === "battery") requests++ }
    }
    property bool pageActive: false
QML
    sed -n '/^    readonly property var livePower: {$/,/^    }$/p' "$qml/AppRoot.qml"
    sed -n '/^    onPageActiveChanged: {$/,/^    }$/p' "$qml/BatteryStatusPopup.qml"
    cat <<'QML'
    TestCase {
        name: "LiveBattery"
        function test_liveReading() {
            compare(root.livePower.percent, 66)
            root.desktopSettings.batteryState = {available: true, status: "Charging", percent: 68}
            compare(root.livePower.percent, 68)
            compare(root.livePower.state, "Charging")
            root.desktopSettings.batteryState = {available: true, status: "Not charging", percent: 100}
            root.runtimeServiceSnapshot = {power: {available: true, percent: 66}}
            compare(root.livePower.percent, 100)
            compare(root.livePower.batteries[0].percent, 100)
            compare(root.livePower.state, "Not charging")
            root.desktopSettings.batteryState = {available: false, status: "", percent: null}
            compare(root.livePower.available, false)
            compare(root.livePower.percent, null)
            root.desktopSettings.batteryState = {available: true, status: "Discharging", percent: 0}
            compare(root.livePower.percent, 0)
            root.pageActive = true
            root.pageActive = false
            compare(root.desktopSettings.requests, 1)
        }
    }
}
QML
} > "$dir/tst_live_battery.qml"
timeout 20 "$runner" -input "$dir/tst_live_battery.qml" -o -,txt
