#!/usr/bin/env bash
# Regenerate the transparent lock-screen atlas when the Moonveil artwork changes.
# Only artwork maintenance needs Chrome. Qt Quick plays the bundled PNG offline.
set -euo pipefail
assets=$(cd "$(dirname "$0")/../package/planux-desktop-preview/assets/moonveil" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
{
    cat <<'HTML'
<!doctype html><meta charset="utf-8">
<style>
body { margin: 0; display: grid; grid-template-columns: repeat(12, 260px); }
iframe { width: 260px; height: 156px; border: none; }
</style>
<body><template id="source">
HTML
    cat "$assets/Moonveil-Loop.svg"
    cat <<'HTML'
</template>
<script>
// Each document has its own gradient and mask IDs. Freeze 4.8 s at 25 fps.
const source = document.querySelector("template").content.querySelector("svg");
for (let frame = 0; frame < 120; ++frame) {
    const cell = document.body.appendChild(document.createElement("iframe"));
    const doc = cell.contentDocument;
    doc.body.style.margin = "0";
    const svg = doc.body.appendChild(doc.importNode(source, true));
    svg.style.cssText = "width:100%;height:100%;display:block";
    svg.pauseAnimations();
    svg.setCurrentTime(frame / 25);
}
</script>
HTML
} > "$work/frames.html"
"${CHROME:-google-chrome}" --headless --user-data-dir="$work/profile" \
    --hide-scrollbars --default-background-color=00000000 --force-device-scale-factor=1 \
    --window-size=3120,1560 --screenshot="$work/frames.png" "file://$work/frames.html"
install -m 0644 "$work/frames.png" "$assets/Moonveil-Loop.png"
