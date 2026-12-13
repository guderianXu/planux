import QtQuick

QtObject {
    id: style
    property var options: bridge.appearanceSettings()
    property string error: ""
    readonly property var presets: [
        { name:"Planux", light:["#ffffff","#222733","#2b50c6"], dark:["#191b20","#f0f2f7","#94b3ff"] },
        { name:"石墨", light:["#ffffff","#202020","#242424"], dark:["#181818","#ffffff","#ffffff"] },
        { name:"松林", light:["#f6faf7","#213933","#117459"], dark:["#12211e","#e2f4eb","#6fdcb3"] },
        { name:"暖砂", light:["#fffaf2","#3d3029","#994817"], dark:["#241e1a","#faf0e1","#ffb47a"] }
    ]
    readonly property int preset: options.preset || 0
    readonly property string mode: options.mode || "system"
    readonly property SystemPalette systemColors: SystemPalette {}
    property bool systemDark: bridge.systemScheme === "prefer-dark" ||
        (bridge.systemScheme !== "prefer-light" && (Application.styleHints.colorScheme === undefined ||
         !Application.styleHints.colorScheme ? systemColors.window.hslLightness < 0.5 : Application.styleHints.colorScheme === Qt.Dark))
    readonly property bool dark: mode === "system" ? systemDark : mode === "dark"
    readonly property string variant: dark ? "dark" : "light"
    readonly property var base: (presets[preset] || presets[0])[variant]
    readonly property color bg: options[variant+"Bg"] || base[0]
    readonly property color fg: options[variant+"Fg"] || base[1]
    readonly property color accent: options[variant+"Accent"] || base[2]
    readonly property color accentText: luminance(accent) > 0.179 ? "#000000" : "#ffffff"
    readonly property color sidebar: blend(fg, dark ? 0.045 : 0.038)
    readonly property color field: blend(fg, 0.028)
    readonly property color hover: blend(fg, 0.08)
    readonly property color line: blend(fg, 0.14)
    readonly property color muted: blend(fg, 0.71)
    readonly property color tint: blend(accent, 0.13)
    readonly property color subtle: blend(accent, 0.055)
    readonly property color warning: dark ? "#ff9884" : "#b03826"
    readonly property color success: dark ? "#69dab1" : "#117557"
    readonly property color violet: dark ? "#c19bff" : "#8051be"
    readonly property string family: options.family || Qt.application.font.family
    readonly property int uiSize: 14
    readonly property int captionSize: 12
    readonly property int chatSize: options.chatSize || 16
    readonly property int codeSize: options.codeSize || 13

    function blend(ink, alpha) {
        return Qt.tint(bg, Qt.rgba(ink.r, ink.g, ink.b, alpha))
    }
    function luminance(color) {
        const rgb = typeof color === "string" ? Qt.tint(color, "transparent") : color
        function channel(c) {
            return c <= 0.04045 ? c/12.92 : Math.pow((c+0.055)/1.055,2.4)
        }
        return 0.2126*channel(rgb.r) + 0.7152*channel(rgb.g) + 0.0722*channel(rgb.b)
    }
    function save(next) {
        error = bridge.saveAppearance(next) ? "" : "外观设置保存失败，请检查配置目录是否可写。"
        if (!error) options = next
    }
    function set(key, value) {
        const next = Object.assign({},options)
        if (key === "preset") {
            for (const name of ["light","dark"])
                for (const role of ["Bg","Fg","Accent"]) delete next[name+role]
        }
        next[key] = value
        save(next)
    }
    function setColor(role, value) {
        value = value.trim().toLowerCase()
        if (!/^#[0-9a-f]{6}$/.test(value)) {
            error = "请输入六位十六进制颜色，例如 #4285F4。"
            return
        }
        const b = luminance(role === "Bg" ? value : bg)
        const f = luminance(role === "Fg" ? value : fg)
        const a = luminance(role === "Accent" ? value : accent)
        const contrast = (x,y) => (Math.max(x,y)+0.05)/(Math.min(x,y)+0.05)
        if (contrast(b,f) < 4.5 || contrast(b,a) < 3) {
            error = "颜色对比度不足，请换一个更容易辨认的颜色。"
            return
        }
        set(variant+role,value)
    }
}
