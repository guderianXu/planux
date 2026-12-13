"""Emit the same logical-pixel window metrics for each desktop adapter."""
import argparse
import json
from pathlib import Path
from string import Template


def render(target, values):
    if target == "qml":
        yield "pragma Singleton\nimport QtQuick\n\nQtObject {"
        for key, value in values.items():
            kind = {int: "int", float: "real", str: "color"}[type(value)]
            yield f"    readonly property {kind} {key}: {json.dumps(value)}"
        yield "    property bool reduceMotion: false"
        yield "    readonly property int transition: reduceMotion ? 0 : focusDuration"
        yield "}"
    elif target == "cpp":
        yield "#pragma once\nnamespace PlanuxFrame {"
        for key, value in values.items():
            literal = value.replace("#", "0x") if isinstance(value, str) else value
            yield f"inline constexpr auto {key} = {literal};"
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("qml", "cpp", "gtk", "gtk-dark", "web"))
    args = parser.parse_args()
    metrics = json.loads(Path(__file__).with_name("metrics.json").read_text(encoding="utf-8"))
    print("\n".join(render(args.target, metrics)))
