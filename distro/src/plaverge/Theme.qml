import QtQuick

QtObject {
    required property int mode
    readonly property bool dark: mode === 2 || (mode === 0 && Qt.styleHints.colorScheme === Qt.Dark)
    readonly property color canvas: dark ? "#15171d" : "#ededee"
    readonly property color rail: dark ? "#1b1e25" : "#f6f6f7"
    readonly property color surface: dark ? "#22262f" : "#ffffff"
    readonly property color inset: dark ? "#191d25" : "#f6f8fc"
    readonly property color line: dark ? "#363d4a" : "#e2e5eb"
    readonly property color ink: dark ? "#edf1fa" : "#151517"
    readonly property color muted: dark ? "#acb6c8" : "#666b76"
    readonly property color accent: dark ? "#82bbff" : "#0572e8"
    readonly property color primary: dark ? "#2266c9" : "#087cff"
    readonly property color selected: dark ? "#203e63" : "#d2e5fa"
    readonly property color hover: dark ? "#303947" : "#ecf3ff"
    readonly property color success: dark ? "#54d9b6" : "#078065"
    readonly property color warning: dark ? "#fabc68" : "#a15e00"
    readonly property color error: dark ? "#ff8886" : "#c33935"
    readonly property color upload: dark ? "#ffab91" : "#e97151"
    readonly property color violet: dark ? "#bc9aff" : "#7950c7"
}
