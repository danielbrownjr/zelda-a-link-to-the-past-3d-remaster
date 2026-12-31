"""Compile the Whirlpool SVG into Android resources and a launcher preview.

Run with Python 3.13, resvg-py 0.2.6, Pillow 11.0.0 and DejaVu fonts.
Pass --check to compare all outputs without writing files. See README.md.
"""
import argparse
from io import BytesIO
from pathlib import Path
from xml.etree import ElementTree as ET

from PIL import Image
import resvg_py

HERE = Path(__file__).resolve().parent
RES = HERE.parent / "app/src/main/res"
SVG = "{http://www.w3.org/2000/svg}"
MASTER = ET.parse(HERE / "whirlpool.svg").getroot()
FOREST = MASTER.find(SVG + "path").get("fill")
DENSITIES = {"mdpi": 48, "hdpi": 72, "xhdpi": 96, "xxhdpi": 144, "xxxhdpi": 192}
ANDROID = 'xmlns:android="http://schemas.android.com/apk/res/android"'


def shapes(mono=False):
    # Only flat path groups, rotations and references are used by the editable master.
    for item in MASTER:
        rotation = 0
        if item.tag == SVG + "use":
            if item.get("transform") != "rotate(180 54 54)":
                raise ValueError("Expected a half turn")
            rotation = 180
            item = MASTER.find(f"./*[@id='{item.get('href')[1:]}']")
        if item.tag != SVG + "g":
            continue
        if item.get("transform"):
            if item.get("transform") != "rotate(90 54 54)":
                raise ValueError("Expected a quarter turn")
            rotation += 90
        paths = [(p.attrib["d"], p.attrib["fill"]) for p in item]
        yield rotation, paths[:1] if mono else paths


def vector(mono):
    lines = [f'<vector {ANDROID} android:width="108dp" android:height="108dp"',
             '    android:viewportWidth="108" android:viewportHeight="108">']
    for angle, paths in shapes(mono):
        lines.append(f'    <group android:pivotX="54" android:pivotY="54" android:rotation="{angle}">')
        for data, fill in paths:
            color = "#FFFFFF" if mono else fill
            lines.append(f'        <path android:fillColor="{color}" android:pathData="{data}" />')
        lines.append('    </group>')
    return "\n".join(lines + ["</vector>", ""])


def symbol(mono=False):
    return "".join(f'<path transform="rotate({angle} 54 54)" fill="{("#174F50" if mono else color)}" d="{d}"/>'
                   for angle, paths in shapes(mono) for d, color in paths)


def icon(mask, mono=False):
    background = "#E6EED9" if mono else FOREST
    return (f'<rect x="18" y="18" width="72" height="72" rx="{mask}" fill="{background}"/>'
            + symbol(mono))


def png(body, view, width, height):
    return resvg_py.svg_to_bytes(svg_string=f'<svg xmlns="http://www.w3.org/2000/svg" '
        f'width="{width}" height="{height}" viewBox="{view}">{body}</svg>')


def preview():
    def caption(x, y, text, size=18, fill="#DAE6DE", family="DejaVu Sans"):
        return f'<text x="{x}" y="{y}" font-family="{family}" fill="{fill}" font-size="{size}">{text}</text>'

    def tile(x, y, size, radius, mono=False):
        return f'<g transform="translate({x} {y}) scale({size/72}) translate(-18 -18)">{icon(radius, mono)}</g>'

    items = ['<rect width="1152" height="620" fill="#0b1e1c"/>',
             '<path stroke="#36524a" d="M56 136H1096M510 170V560M560 410H1096"/>',
             caption(56, 61, "P O C K E T   H Y R U L E", 17, "#E4C381"),
             caption(54, 111, "Whirlpool", 43, "#FFF1CB", "DejaVu Serif"),
             caption(882, 105, "ANDROID   /   ALPHA.2", 16, "#7DEBD2"),
             tile(80, 178, 380, 16)]
    for x, title, radius, mono in [(560, "Round", 36, False), (753, "Rounded", 16, False),
                                    (946, "Themed", 36, True)]:
        items.extend([tile(x, 193, 146, radius, mono), caption(x, 374, title)])
    for x, size in [(560, 48), (686, 72), (836, 96), (990, 112)]:
        items.extend([tile(x, 542-size, size, 16), caption(x, 573, f"{size} px", 15)])
    return png("".join(items), "0 0 1152 620", 1152, 620)


def outputs():
    yield RES / "drawable/whirlpool.xml", vector(False).encode()
    yield RES / "drawable/whirlpool_mono.xml", vector(True).encode()
    yield RES / "values/whirlpool.xml", (
        f'<resources>\n    <color name="whirlpool_forest">{FOREST}</color>\n</resources>\n').encode()
    for name, radius in (("ic_launcher", 16), ("ic_launcher_round", 36)):
        for version in (26, 33):
            mono = '    <monochrome android:drawable="@drawable/whirlpool_mono" />\n' if version == 33 else ''
            xml = (f'<adaptive-icon {ANDROID}>\n'
                   '    <background android:drawable="@color/whirlpool_forest" />\n'
                   '    <foreground android:drawable="@drawable/whirlpool" />\n'
                   f'{mono}</adaptive-icon>\n')
            yield RES / f"mipmap-anydpi-v{version}/{name}.xml", xml.encode()
        for density, size in DENSITIES.items():
            yield RES / f"mipmap-{density}/{name}.png", png(icon(radius), "18 18 72 72", size, size)
    yield HERE / "preview.png", preview()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    # Inspect the rasterized alpha of both adaptive layers at 4x, before any mask.
    for mono in (False, True):
        image = Image.open(BytesIO(png(symbol(mono), "0 0 108 108", 432, 432)))
        if any((x + .5 - 216)**2 + (y + .5 - 216)**2 > 132**2
               for y in range(432) for x in range(432) if image.getpixel((x, y))[3]):
            raise SystemExit("Artwork outside the centered 66 dp safe circle")
    for path, data in outputs():
        if args.check:
            if not path.exists() or path.read_bytes() != data:
                raise SystemExit(f"Regenerate {path.name}")
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    print("PASS Whirlpool safe area, adaptive and monochrome layers, legacy icons and preview")


if __name__ == "__main__":
    main()
