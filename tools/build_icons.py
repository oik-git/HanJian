"""Render the checked-in geometric icon. For artwork changes only, install Pillow >= 9.1."""
import io
from pathlib import Path
import struct
import xml.etree.ElementTree as ET

from PIL import Image, ImageDraw


ASSETS = Path(__file__).resolve().parents[1] / "assets"
NS = {"svg": "http://www.w3.org/2000/svg"}


def render(source):
    svg = ET.parse(source).getroot()
    # The SVG uses a rounded rectangle and round-ended polylines in a 64-unit
    # viewBox. Render at 2048 pixels once, then filter for each display size.
    scale = 32
    image = Image.new("RGBA", (64 * scale, 64 * scale))
    draw = ImageDraw.Draw(image)
    box = svg.find("svg:rect", NS)
    x, y, width, height, radius = (float(box.get(k)) * scale for k in ("x", "y", "width", "height", "rx"))
    draw.rounded_rectangle((x, y, x + width, y + height), radius=radius, fill=box.get("fill"))
    strokes = svg.find("svg:g", NS)
    pen = round(float(strokes.get("stroke-width")) * scale)
    ink = strokes.get("stroke")
    for path in strokes.findall("svg:polyline", NS):
        points = [tuple(float(v) * scale for v in p.split(",")) for p in path.get("points").split()]
        draw.line(points, fill=ink, width=pen)
        for x, y in points:
            r = pen / 2
            draw.ellipse((x - r, y - r, x + r, y + r), fill=ink)
    return image


def png(image, size):
    out = io.BytesIO()
    image.resize((size, size), Image.Resampling.LANCZOS).save(out, format="PNG", optimize=True)
    return out.getvalue()


def main():
    image = render(ASSETS / "hanjian.svg")
    types = {16: b"icp4", 32: b"icp5", 64: b"icp6", 128: b"ic07",
             256: b"ic08", 512: b"ic09", 1024: b"ic10"}
    win_sizes = (16, 24, 32, 48, 64, 128, 256)
    frames = {s: png(image, s) for s in sorted(set(win_sizes) | set(types))}
    table = bytearray(struct.pack("<HHH", 0, 1, len(win_sizes)))
    data = bytearray()
    offset = 6 + len(win_sizes) * 16
    for size in win_sizes:
        frame = frames[size]
        table += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(frame), offset + len(data))
        data += frame
    (ASSETS / "hanjian.ico").write_bytes(table + data)
    chunks = b"".join(struct.pack(">4sI", kind, 8 + len(frames[size])) + frames[size]
                      for size, kind in types.items())
    (ASSETS / "hanjian.icns").write_bytes(struct.pack(">4sI", b"icns", 8 + len(chunks)) + chunks)


if __name__ == "__main__":
    main()
