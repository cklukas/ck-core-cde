#!/usr/bin/env python3
"""Check DtToolbar icon lookup, the size rule and pixel-exact scaling.

The toolbar icons are pixel art with a one-pixel checkerboard dither and
binary alpha.  The library therefore picks the file by an integer size
rule, decodes the PNG itself and scales only by whole nearest-neighbour
factors.  This driver writes a fixture tree of PNG files (every PNG colour
type the decoder supports, all five row filters, stored and compressed
zlib data), compiles check-toolbar-icons.c with ToolbarModel.c and
ToolbarPng.c (no X needed) and checks:

  - the size-rule table for 16, 24, 30, 32, 36, 48, 64, 72 and 96 px;
  - the search-path order (first root holding the icon wins);
  - the -rtl variant and the go-previous/go-next mirror;
  - a missing icon is reported as not found (the text fallback itself is
    checked by check-toolbar-layout);
  - nearest-neighbour scaling preserves a one-pixel checkerboard, output
    pixel by output pixel, and padding stays transparent;
  - compositing on the background and the insensitive variant.

Run from the libDtWidget build directory (make check does this).
"""

from __future__ import annotations

import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile
import zlib


def paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def png(width: int, height: int, ctype: int, depth: int, rows: list[bytes],
        palette: bytes | None = None, trns: bytes | None = None,
        level: int = 9) -> bytes:
    """Encode raw (unfiltered) rows; row y uses filter y % 5."""
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, channels * depth // 8)
    raw = bytearray()
    prev = bytes(len(rows[0]))
    for y, row in enumerate(rows):
        f = y % 5
        out = bytearray()
        for i, x in enumerate(row):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][f]
            out.append((x - pred) & 0xFF)
        raw.append(f)
        raw += out
        prev = row

    def chunk(kind: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(kind + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", crc)

    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, ctype, 0, 0, 0))
    if palette is not None:
        data += chunk(b"PLTE", palette)
    if trns is not None:
        data += chunk(b"tRNS", trns)
    data += chunk(b"tEXt", b"Comment\x00fixture")
    data += chunk(b"IDAT", zlib.compress(bytes(raw), level))
    data += chunk(b"IEND", b"")
    return data


def checker(x: int, y: int) -> str:
    """Pattern of every fixture: (0,0) transparent, else 1-px checkerboard."""
    if x == 0 and y == 0:
        return "t"
    return "w" if (x + y) % 2 else "k"


def rgba_rows(n: int, depth: int = 8) -> list[bytes]:
    rows = []
    for y in range(n):
        row = bytearray()
        for x in range(n):
            c = checker(x, y)
            v = {"t": (0, 0, 0, 0), "w": (255, 255, 255, 255), "k": (0, 0, 0, 255)}[c]
            for ch in v:
                row += bytes([ch]) if depth == 8 else bytes([ch, ch])
        rows.append(bytes(row))
    return rows


def palette_rows(n: int) -> list[bytes]:
    rows = []
    for y in range(n):
        idx = [{"t": 0, "k": 1, "w": 2}[checker(x, y)] for x in range(n)]
        row = bytearray()
        for i in range(0, n, 2):  # 4-bit packing
            hi = idx[i]
            lo = idx[i + 1] if i + 1 < n else 0
            row.append((hi << 4) | lo)
        rows.append(bytes(row))
    return rows


def gray_rows(n: int) -> list[bytes]:
    return [bytes(255 if checker(x, y) == "w" else 0 for x in range(n)) for y in range(n)]


def write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def main() -> int:
    here = Path(__file__).resolve().parent
    srcdir = here.parent
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="dtwidget-tbicons-",
                                     dir=os.environ.get("TMPDIR")) as td:
        fx = Path(td) / "fx"
        a, b = fx / "a", fx / "b"
        rgba16 = png(16, 16, 6, 8, rgba_rows(16))
        write(a / "24x24" / "both.png", png(24, 24, 6, 8, rgba_rows(24)))
        write(b / "48x48" / "both.png", png(48, 48, 6, 8, rgba_rows(48)))
        write(b / "16x16" / "only-b.png", rgba16)
        write(a / "24x24" / "arrow.png", png(24, 24, 6, 8, rgba_rows(24)))
        write(b / "24x24" / "arrow-rtl.png", png(24, 24, 6, 8, rgba_rows(24)))
        write(a / "24x24" / "go-previous.png", png(24, 24, 6, 8, rgba_rows(24)))
        write(a / "24x24" / "go-next.png", png(24, 24, 6, 8, rgba_rows(24)))
        for size in (16, 24, 32, 48):
            write(a / f"{size}x{size}" / "full.png", png(size, size, 6, 8, rgba_rows(size)))
        write(a / "36x36" / "exact.png", png(36, 36, 6, 8, rgba_rows(36)))
        write(a / "16x16" / "exact.png", rgba16)
        # decoder fixtures
        dec = fx / "decode"
        write(dec / "rgba8.png", rgba16)
        write(dec / "rgba8-stored.png", png(16, 16, 6, 8, rgba_rows(16), level=0))
        write(dec / "rgba16.png", png(16, 16, 6, 16, rgba_rows(16, 16)))
        write(dec / "palette4.png",
              png(16, 16, 3, 4, palette_rows(16), palette=bytes([9, 9, 9, 0, 0, 0, 255, 255, 255]),
                  trns=bytes([0])))
        write(dec / "gray8.png", png(16, 16, 0, 8, gray_rows(16)))
        write(dec / "truncated.png", rgba16[: len(rgba16) // 2])
        write(dec / "notpng.png", b"GIF89a not a png at all")

        exe = Path(td) / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Wextra", "-Werror",
                             "-Wno-unused-parameter", "-g", "-O1",
                             f"-I{srcdir}",
                             str(here / "check-toolbar-icons.c"),
                             str(srcdir / "ToolbarModel.c"),
                             str(srcdir / "ToolbarPng.c"),
                             "-o", str(exe)], check=True)
        env = dict(os.environ, HOME=str(Path(td) / "home"), LANG="C")
        env.pop("CK_TOOLBAR_ICON_DIR", None)
        out = subprocess.run([str(exe), str(fx)], capture_output=True, text=True,
                             timeout=60, env=env)
        print(out.stdout, end="")
        if out.returncode:
            sys.stderr.write(out.stderr)
            print("FAIL: toolbar icon checks failed")
            return 1
        print("PASS: toolbar icon size rule, search path and pixel-exact scaling")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
