import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    property string name
    property color ink: look.muted
    property real weight: 1.65
    implicitWidth: 18
    implicitHeight: width
    readonly property var paths: ({
        cube: "M12 2L21 7V17L12 22L3 17V7Z M3 7L12 12L21 7 M12 12V22 M7.5 4.5L16.5 9.5",
        shield: "M12 2L21 6V12Q21 18 12 22Q3 18 3 12V6Z M8 12L11 15L16 9",
        warning: "M12 2L21 6V12Q21 18 12 22Q3 18 3 12V6Z M12 7V12 M12 16V16.5",
        gauge: "M4 18A10 10 0 1 1 20 18 M12 14L18 8 M14 14A2 2 0 1 1 10 14A2 2 0 1 1 14 14",
        image: "M5 3H19Q21 3 21 5V19Q21 21 19 21H5Q3 21 3 19V5Q3 3 5 3 M3 16L9 10L20 21 M14 8A2 2 0 1 0 18 8A2 2 0 1 0 14 8",
        minus: "M5 12H19", expand: "M14 4H20V10M14 10L20 4M4 14V20H10M10 14L4 20",
        fit: "M3 9V4H8 M16 4H21V9 M21 15V20H16 M8 20H3V15 M7 9H17V15H7Z",
        appearance: "M12 2A10 10 0 1 1 12 22A10 10 0 1 1 12 2 M12 2V22 M15 6V18 M18 9V15",
        bolt: "M14 2L4 14H11L10 22L20 10H13Z",
        download: "M12 3V15M7 10L12 15L17 10M4 15V20H20V15",
        pin: "M14 3L21 10L17 11L13 16L13 20L4 11L8 11L13 7Z M8 16L3 21",
        archive: "M3 4H21V9H3Z M5 9V20H19V9 M10 13H14",
        back: "M20 12H4M11 5L4 12L11 19",
        globe: "M22 12A10 10 0 1 1 2 12A10 10 0 1 1 22 12 M2 12H22 M12 2C6 7 6 17 12 22C18 17 18 7 12 2Z",
        key: "M14 14A6.5 6.5 0 1 0 10 10L2 18V22H7V19H10V17L14 14Z M16.5 7.5L17 7",
        lock: "M5 10H19V21H5Z M8 10V7A4 4 0 0 1 16 7V10 M12 14V17",
        server: "M3 4H21V10H3Z M3 14H21V20H3Z M6 7H7 M6 17H7",
        external: "M13 4H20V11 M20 4L10 14 M9 5H4V20H19V15",
        settings: "M4 6H8M12 6H20M4 12H13M17 12H20M4 18H8M12 18H20 M12 6A2 2 0 1 1 8 6A2 2 0 1 1 12 6 M17 12A2 2 0 1 1 13 12A2 2 0 1 1 17 12 M12 18A2 2 0 1 1 8 18A2 2 0 1 1 12 18",
        cloud: "M7 19H17A5 5 0 0 0 18 9A7 7 0 0 0 5 10A4.6 4.6 0 0 0 7 19Z",
        edit: "M13 4H6Q3 4 3 7V18Q3 21 6 21H17Q20 21 20 18V12 M8 16L9 12L18 3Q19 2 20 3L21 4Q22 5 21 6L12 15Z M16 5L19 8",
        side: "M5 4H19Q22 4 22 7V17Q22 20 19 20H5Q2 20 2 17V7Q2 4 5 4Z M9 4V20",
        search: "M17.5 10.5A7 7 0 1 1 3.5 10.5A7 7 0 1 1 17.5 10.5 M16 16L21 21",
        folder: "M2 7Q2 5 4 5H9L11 7H20Q22 7 22 9V17Q22 20 19 20H5Q2 20 2 17Z M3 10H21",
        monitor: "M5 4H19Q22 4 22 7V14Q22 17 19 17H5Q2 17 2 14V7Q2 4 5 4Z M12 17V21M8 21H16",
        down: "M7 10L12 15L17 10", right: "M10 7L15 12L10 17", up: "M12 20V4 M5 11L12 4L19 11",
        close: "M6 6L18 18M6 18L18 6", copy: "M8 8H20V21H8Z M15 5V3H3V15H5",
        plus: "M4 12H20M12 4V20", code: "M7 6L2 12L7 18M17 6L22 12L17 18M14 4L10 20",
        terminal: "M4 6L10 12L4 18M12 18H20",
        branch: "M6 3V15M9 18A3 3 0 1 1 3 18A3 3 0 1 1 9 18M21 6A3 3 0 1 1 15 6A3 3 0 1 1 21 6M18 9Q18 16 9 17",
        chat: "M21 11Q21 19 12 19Q10 19 8 18L3 20L4 15Q3 13 3 11Q3 4 12 4Q21 4 21 11Z",
        person: "M16 8A4 4 0 1 1 8 8A4 4 0 1 1 16 8M4 21Q5 15 12 15Q19 15 20 21",
        refresh: "M21 9A9 9 0 1 0 20 16M21 3V9H15",
        check: "M4 12L9 17L20 6", layers: "M2 8L12 3L22 8L12 13Z M2 12L12 17L22 12M2 16L12 21L22 16",
        file: "M5 3H14L19 8V21H5Z M14 3V8H19 M9 12H15M9 16H15"
    })
    Shape {
        width: 24; height: 24
        scale: icon.width/24
        transformOrigin: Item.TopLeft
        ShapePath {
            fillColor: "transparent"
            strokeColor: icon.ink
            strokeWidth: icon.weight
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: icon.paths[icon.name] || "" }
        }
    }
}
