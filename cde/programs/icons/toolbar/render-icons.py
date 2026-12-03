#!/usr/bin/env python3
"""Render the CDE toolbar icons from their SVG sources (see README.md).

    render-icons.py [-s SRCDIR] [-o OUTDIR] [NAME ...]

For every NAME (default: every scalable/*.svg) the 24-unit source
scalable/NAME.svg is rendered to 24x24/ and 48x48/ and the 16-unit source
scalable/compact/NAME.svg to 16x16/ and 32x32/.  SRCDIR and OUTDIR default
to the directory of this script.  Needs rsvg-convert and Python 3 with Pillow.

Every top-level element of a source is one *part*, painted in document
order.  rsvg-convert only supplies each part's hard-edged silhouette (a pixel
belongs to it when at least half of it is covered); colour, keyline, depth
and dithering are added here, so every pixel of the result is one of the 16
CDE icon palette colours or transparent.  Optional attributes on a part:

  data-fill   part colour; default: its fill, else its stroke.  Must be a
              palette colour or the blend (per-channel mean, rounded down)
              of two palette colours, which becomes a one-pixel checkerboard.
  data-key    "1"/"0": draw a black keyline round the silhouette, 1 px at
              16/24 px and 2 px at 32/48 px.  Default: "1" when the part
              (or a child) is stroked black.
  data-depth  "raised" (light top/left, dark bottom/right inner edge),
              "sunken" (the reverse) or "flat".  Default: raised with a
              keyline, flat without.
  data-shadow "1": cast a dithered shadow down and to the right onto the
              parts painted before it (never onto keylines or outside).
"""

import os
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from PIL import Image

SVGNS = "http://www.w3.org/2000/svg"
ET.register_namespace("", SVGNS)

PALETTE = {
    "black": (0, 0, 0), "white": (255, 255, 255), "red": (255, 0, 0),
    "green": (0, 255, 0), "blue": (0, 0, 255), "yellow": (255, 255, 0),
    "cyan": (0, 255, 255), "magenta": (255, 0, 255),
    "gray1": (0xde,) * 3, "gray2": (0xbd,) * 3, "gray3": (0xad,) * 3,
    "gray4": (0x94,) * 3, "gray5": (0x73,) * 3, "gray6": (0x63,) * 3,
    "gray7": (0x42,) * 3, "gray8": (0x21,) * 3,
}
LUMA = {n: 299 * c[0] + 587 * c[1] + 114 * c[2] for n, c in PALETTE.items()}

# Darker partner of a colour, for dark edges and shadows.
DARK = {
    "white": "gray2", "gray1": "gray3", "gray2": "gray4", "gray3": "gray5",
    "gray4": "gray6", "gray5": "gray7", "gray6": "gray8", "gray7": "gray8",
    "gray8": "black", "black": "black", "cyan": "blue", "yellow": "gray4",
    "green": "gray5", "red": "gray6", "magenta": "gray6", "blue": "gray8",
}
# Darker partner of the light half of a checkerboard.
DARK_IN_DITHER = dict(DARK, white="gray4", gray1="gray5", gray2="gray6",
                      gray3="gray6", cyan="blue")


def hexcolor(rgb):
    return "#%02x%02x%02x" % rgb


def build_colors():
    table = {hexcolor(c): (n,) for n, c in PALETTE.items()}
    names = list(PALETTE)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            ca, cb = PALETTE[a], PALETTE[b]
            mix = tuple((x + y) // 2 for x, y in zip(ca, cb))
            # The darker colour sits on even pixels ((x + y) % 2 == 0).
            pair = (a, b) if LUMA[a] <= LUMA[b] else (b, a)
            table.setdefault(hexcolor(mix), pair)
    return table


COLORS = build_colors()


def material(value, where):
    v = value.strip().lower()
    if len(v) == 4 and v.startswith("#"):
        v = "#" + "".join(ch * 2 for ch in v[1:])
    if v not in COLORS:
        sys.exit("%s: colour %s is not a palette colour or a blend of two"
                 % (where, value))
    return COLORS[v]


def strokes_black(el):
    for e in el.iter():
        if (e.get("stroke") or "").lower() in ("#000000", "#000", "black"):
            return True
    return False


def part_color(el):
    """The last non-black fill or stroke of the part, else black."""
    found = None
    painted = False
    for e in el.iter():
        for attr in ("fill", "stroke"):
            v = (e.get(attr) or "").lower()
            if v and v != "none":
                painted = True
                if v not in ("#000000", "#000", "black"):
                    found = v
    if found is None and painted:
        found = "#000000"
    return found


def silhouette(root, part, size, tmpdir):
    doc = ET.Element(root.tag, root.attrib)
    for child in root:
        if child.tag == "{%s}defs" % SVGNS:
            doc.append(child)
    doc.append(part)
    src = os.path.join(tmpdir, "part.svg")
    png = os.path.join(tmpdir, "part.png")
    ET.ElementTree(doc).write(src)
    subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size),
                    "-o", png, src], check=True)
    alpha = Image.open(png).convert("RGBA").getchannel("A")
    return {(x, y) for y in range(size) for x in range(size)
            if alpha.getpixel((x, y)) >= 128}


def border(sil, k):
    """Pixels of sil within k 4-neighbour steps of the outside."""
    inner = set(sil)
    for _ in range(k):
        inner = {(x, y) for (x, y) in inner
                 if (x - 1, y) in inner and (x + 1, y) in inner
                 and (x, y - 1) in inner and (x, y + 1) in inner}
    return sil - inner


def base_color(mat, x, y):
    if len(mat) == 1:
        return mat[0]
    return mat[0] if (x + y) % 2 == 0 else mat[1]


def darkened(mat, x, y):
    """Dark edge or shadow colour: the light half of a checkerboard (or
    every other pixel of a solid colour) takes the darker partner."""
    if len(mat) == 1:
        if (x + y) % 2 == 0:
            return mat[0]
        return DARK[mat[0]]
    if (x + y) % 2 == 0:
        return mat[0]
    return DARK_IN_DITHER[mat[1]]


def darkened_edge(mat, x, y):
    if len(mat) == 1:
        return DARK[mat[0]]
    return darkened(mat, x, y)


def render(svg_path, size, k, tmpdir):
    root = ET.parse(svg_path).getroot()
    color = {}   # (x, y) -> palette name
    mats = {}    # (x, y) -> material of the interior pixel there
    for part in list(root):
        tag = part.tag.split("}")[-1]
        if tag in ("title", "desc", "metadata", "defs"):
            continue
        where = "%s: <%s>" % (svg_path, tag)
        fill = part.get("data-fill") or part_color(part)
        if not fill:
            sys.exit("%s: part without data-fill/fill/stroke" % where)
        mat = material(fill, where)
        key = part.get("data-key")
        key = strokes_black(part) if key is None else key == "1"
        depth = part.get("data-depth") or ("raised" if key else "flat")
        sil = silhouette(root, part, size, tmpdir)
        keyline = border(sil, k) if key else set()
        inner = sil - keyline
        if part.get("data-shadow") == "1":
            for (x, y) in sil:
                for d in range(1, k + 1):
                    p = (x + d, y + d)
                    if p in sil or p not in mats:
                        continue
                    color[p] = darkened(mats[p], *p)
        for p in keyline:
            color[p] = "black"
            mats.pop(p, None)
        for (x, y) in inner:
            c = base_color(mat, x, y)
            if depth != "flat":
                lt = any((x - d, y) not in inner or (x, y - d) not in inner
                         for d in range(1, k + 1))
                dk = any((x + d, y) not in inner or (x, y + d) not in inner
                         for d in range(1, k + 1))
                if depth == "sunken":
                    lt, dk = dk, lt
                if lt and not dk:
                    c = "white"
                elif dk and not lt:
                    c = darkened_edge(mat, x, y)
            color[(x, y)] = c
            mats[(x, y)] = mat
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    for (x, y), c in color.items():
        img.putpixel((x, y), PALETTE[c] + (255,))
    return img


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    out = src_root = here
    while len(argv) >= 2 and argv[0] in ("-o", "-s"):
        if argv[0] == "-o":
            out = argv[1]
        else:
            src_root = argv[1]
        argv = argv[2:]
    here = src_root
    names = argv or sorted(f[:-4] for f in os.listdir(
        os.path.join(here, "scalable")) if f.endswith(".svg"))
    with tempfile.TemporaryDirectory() as tmpdir:
        for name in names:
            for sub, sizes in (("scalable", (24, 48)),
                               ("scalable/compact", (16, 32))):
                src = os.path.join(here, sub, name + ".svg")
                for size in sizes:
                    img = render(src, size, 1 if size <= 24 else 2, tmpdir)
                    d = os.path.join(out, "%dx%d" % (size, size))
                    os.makedirs(d, exist_ok=True)
                    img.save(os.path.join(d, name + ".png"), optimize=True)


if __name__ == "__main__":
    main(sys.argv[1:])
