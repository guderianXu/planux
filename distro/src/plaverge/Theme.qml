import QtQuick

QtObject {
    required property int mode
    readonly property bool dark: mode === 2 || (mode === 0 && Qt.styleHints.colorScheme === Qt.Dark)
    readonly property color canvas: dark ? "#15171d" : "#f5f5f5"
    readonly property color rail: dark ? "#1b1e25" : "#fafafa"
    readonly property color surface: dark ? "#22262f" : "#ffffff"
    readonly property color inset: dark ? "#191d25" : "#f6f8fc"
    readonly property color line: dark ? "#363d4a" : "#e2e5eb"
    readonly property color ink: dark ? "#edf1fa" : "#212124"
    readonly property color muted: dark ? "#acb6c8" : "#666b76"
    readonly property color accent: dark ? "#82bbff" : "#0565cd"
    readonly property color primary: dark ? "#2266c9" : "#096ad9"
    readonly property color selected: dark ? "#203e63" : "#dcebff"
    readonly property color hover: dark ? "#303947" : "#ecf3ff"
    readonly property color success: dark ? "#54d9b6" : "#078065"
    readonly property color warning: dark ? "#fabc68" : "#a15e00"
    readonly property color error: dark ? "#ff8886" : "#c33935"
    readonly property color violet: dark ? "#bc9aff" : "#7950c7"
}
