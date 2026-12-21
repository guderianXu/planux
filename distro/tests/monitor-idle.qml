import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    id: host
    width: 480
    height: 180
    property int ticks: 0
    property var windowModel: ({usageContext: {nativeActive: true, idleForMs: 0}})
    function cpuLoadClockMs() { return Date.now() }
    ActivityMonitorChart {
        id: chart
        anchors.fill: parent
        clock: host
        rollingWindowMs: 60000
        rolling: true
        history: [{monotonicMs: Date.now() - 30000, busy: 20}, {monotonicMs: Date.now(), busy: 50}]
        series: [{key: "busy", color: "#4499ee"}]
        onViewportEndMsChanged: host.ticks++
    }
    TestCase {
        name: "IdleChart"
        when: windowShown
        function test_cadence() {
            tryCompare(chart, "hasValues", true)
            const paints = chart.paintRevision
            host.ticks = 0
            wait(4000)
            console.log("viewport updates in 4s", host.ticks)
            verify(host.ticks > 0 && host.ticks <= 36)
            compare(chart.paintRevision, paints)
            host.windowModel = ({usageContext: {nativeActive: true, idleForMs: 15000}})
            tryCompare(chart, "idleDisplay", true)
            const idleTicks = host.ticks
            wait(500)
            compare(host.ticks, idleTicks)
            chart.history = chart.history.concat([{monotonicMs: Date.now(), busy: 32}])
            tryCompare(host, "ticks", idleTicks + 1)
            tryVerify(() => chart.paintRevision > paints)
            host.windowModel = ({usageContext: {nativeActive: true, idleForMs: 0}})
            tryVerify(() => host.ticks > idleTicks + 1)
            chart.renderingEnabled = false
            const stopped = host.ticks
            wait(400)
            compare(host.ticks, stopped)
        }
    }
}
