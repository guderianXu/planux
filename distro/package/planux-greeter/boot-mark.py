"""Extract Moonveil's finished vector paths without the browser-only SMIL timeline."""
import sys
from xml.etree import ElementTree as ET

ns = "http://www.w3.org/2000/svg"
ET.register_namespace("", ns)
intro = ET.parse(sys.argv[1]).getroot()
mark = ET.Element(f"{{{ns}}}svg", width="320", height="192", viewBox="0 0 320 192")
defs = ET.SubElement(mark, f"{{{ns}}}defs")
rest = intro.find("./{*}g[@id='rest']")
paths = rest.findall("{*}path")
if not paths:
    raise ValueError("Moonveil is missing the finished mark")
for gradient in intro.find("{*}defs"):
    if any(path.get("fill") == f"url(#{gradient.get('id')})" for path in paths):
        defs.append(gradient)
mark.extend(paths)
ET.ElementTree(mark).write(sys.argv[2], encoding="utf-8")
