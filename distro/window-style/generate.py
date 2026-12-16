"""Emit the same logical-pixel window metrics for each desktop adapter."""
import argparse
import json
from pathlib import Path
from string import Template


def render(target, values):
    motion = json.loads(Path(__file__).with_name("motion.json").read_text(encoding="utf-8"))
    durations = motion["durations"]
    if not all(type(value) is int and value > 0 for value in durations.values()):
        raise ValueError("Motion durations must be positive integer milliseconds")
    values = {**values, **durations}
    if target == "qml":
        yield "pragma Singleton\nimport QtQuick\n\nQtObject {"
        for key, value in values.items():
            kind = {int: "int", float: "real", str: "color"}[type(value)]
            prefix = "reduceMotion ? 0 : " if key in durations else ""
            yield f"    readonly property {kind} {key}: {prefix}{json.dumps(value)}"
        for key, curve in motion["curves"].items():
            yield f"    readonly property int {key}: Easing.{curve}"
        for key, value in motion["spring"].items():
            yield f"    readonly property real {key}: {value}"
        yield "    readonly property bool platformReducedMotion: !!Application.styleHints.accessibility"
        yield "        && Application.styleHints.accessibility.motionPreference === Qt.MotionPreference.ReducedMotion"
        yield "    property bool reduceMotion: platformReducedMotion"
        yield "    readonly property int transition: focusDuration"
        yield "    function remaining(duration, start, end) {"
        yield "        return reduceMotion ? 0 : Math.round(duration * Math.min(1, Math.abs(end - start)))"
        yield "    }"
        yield "}"
    elif target == "cpp":
        yield "#pragma once\n#include <QEasingCurve>\nnamespace PlanuxFrame {"
        for key, value in {**values, **motion["spring"]}.items():
            literal = value.replace("#", "0x") if isinstance(value, str) else value
            yield f"inline constexpr auto {key} = {literal};"
        for key, curve in motion["curves"].items():
            yield f"inline constexpr auto {key} = QEasingCurve::{curve};"
        yield "}"
    elif target in ("gtk", "gtk-dark"):
        # GTK 3's title button box adds its own spacing between hit areas.
        template = Path(__file__).with_name("gtk.css.in").read_text(encoding="utf-8")
        suffix = "Dark" if target == "gtk-dark" else "Light"
        yield Template(template).substitute(
            values, header=values["header" + suffix], text=values["text" + suffix],
            edge="255, 255, 255" if suffix == "Dark" else "0, 0, 0",
            gtkHit=values["buttonPitch"] - 6,
            gtkInset=values["buttonInset"] - (values["buttonPitch"] - 6 - values["buttonDiameter"]) // 2,
            shadowBlur=values["shadowExtent"] - values["shadowOffset"])
    elif target == "web":
        yield ":root {"
        for key, value in values.items():
            unit = "ms" if key.endswith("Duration") else (
                "px" if isinstance(value, int) and key != "titleWeight" else "")
            yield f"  --planux-{key}: {value}{unit};"
        yield "}"
        yield "@media (prefers-reduced-motion: reduce) { :root {"
        for key in durations:
            yield f"  --planux-{key}: 0ms;"
        yield "} }"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("qml", "cpp", "gtk", "gtk-dark", "web"))
    args = parser.parse_args()
    metrics = json.loads(Path(__file__).with_name("metrics.json").read_text(encoding="utf-8"))
    print("\n".join(render(args.target, metrics)))
