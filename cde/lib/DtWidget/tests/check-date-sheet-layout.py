#!/usr/bin/env python3
"""Check the calendar sheet date layout (Front Panel date control, dtcm icon).

Both the Front Panel "Date" control (image FpCM) and dtcm's minimized icon
(IcCM) draw the month above the day number on a tear-off sheet through
_DtDateSheetLayoutCreate/_DtDateSheetLayoutDraw in libDtWidget.

The probe (check-date-sheet-layout.c) is linked against the freshly built
libDtWidget and run under a private Xvfb for the 48 and 32 pixel sheets at
scale 1 and 2.  For every month and every day of the month it draws the
date and checks the drawn ink: inside the paper and clear of the curled
corner, equal top and bottom margins, centred lines, one day size all month.

This driver also checks the layout's paper area against the stock images
in programs/icons: at scale 1 the box minus the curled corner must be plain
paper in FpCM and IcCM, so a redrawn image cannot silently move the text
onto the rings, the sheet edge or the curl.

Run from the libDtWidget build directory (make check does this).  Prints
SKIP and exits 0 when Xvfb or the built library is not available.
"""

from __future__ import annotations

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def xpm_pixels(path: Path) -> list[str]:
    text = path.read_text(encoding="latin-1")
    strings = re.findall(r'"((?:[^"\\]|\\.)*)"', text)
    w, h, ncolors, cpp = (int(v) for v in strings[0].split()[:4])
    assert cpp == 1, path
    rows = strings[1 + ncolors:1 + ncolors + h]
    assert len(rows) == h and all(len(r) == w for r in rows), path
    return rows


def check_paper(icons: Path, base: int, box: list[int], curl: list[int]) -> list[str]:
    suffix = {48: "l", 32: "m"}[base]
    errors = []
    bx, by, bw, bh = box
    cx, cy = curl[0], curl[1]
    for name in ("FpCM", "IcCM"):
        path = icons / f"{name}.{suffix}.pm"
        if not path.exists():
            continue
        rows = xpm_pixels(path)
        paper = rows[by][bx]
        for y in range(by, by + bh):
            for x in range(bx, bx + bw):
                if x >= cx and y >= cy:
                    continue
                if rows[y][x] != paper:
                    errors.append(f"{path.name}: ({x},{y}) is not paper")
                    break
        # The curl must really be there, or the box is too small.
        if all(rows[y][x] == paper for y in range(cy, by + bh)
               for x in range(cx, bx + bw)):
            errors.append(f"{path.name}: no curled corner at ({cx},{cy})")
    return errors


def main() -> int:
    here = Path(__file__).resolve().parent
    build = Path(os.environ.get("DTWIDGET_BUILDDIR", ".")).resolve()
    libdirs = [build / ".libs", build.parent / "DtSvc" / ".libs",
               build.parent / "tt" / "lib" / ".libs",
               build.parent / "DtXinerama" / ".libs"]
    if not (libdirs[0] / "libDtWidget.so").exists():
        print(f"SKIP: no built libDtWidget.so in {libdirs[0]}")
        return 0
    try:
        subprocess.run(["Xvfb", "-help"], capture_output=True, check=False)
    except FileNotFoundError:
        print("SKIP: Xvfb not available")
        return 0

    srcdir = here.parent
    icons = srcdir.parent.parent / "programs" / "icons"
    incs = [f"-I{srcdir.parent.parent / 'include'}",
            f"-I{build.parent.parent / 'include'}"]
    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    link = []
    for d in libdirs:
        link += [f"-L{d}", f"-Wl,-rpath,{d}", f"-Wl,-rpath-link,{d}"]

    with tempfile.TemporaryDirectory(prefix="dtwidget-datesheet-",
                                     dir=os.environ.get("TMPDIR")) as td:
        exe = Path(td) / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
                       + incs + cppflags
                       + [str(here / "check-date-sheet-layout.c"),
                          "-o", str(exe)] + ldflags + link
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama",
                          "-lXinerama", "-lXm", "-lXt", "-lX11"],
                       check=True)

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(wfd), "-screen", "0",
                                 "640x480x24", "-nolisten", "tcp"],
                                pass_fds=(wfd,), stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            env = dict(os.environ, DISPLAY=display, LANG="C.UTF-8",
                       LC_ALL="C.UTF-8")
            failed = False
            for base in (48, 32):
                for scale in (1, 2):
                    out = subprocess.run([str(exe), str(base), str(scale)],
                                         env=env, capture_output=True,
                                         text=True, timeout=300)
                    sys.stderr.write(out.stderr)
                    lines = out.stdout.splitlines()
                    fails = [l for l in lines if l.startswith("FAIL")]
                    dec = [l for l in lines if l.startswith("Dec:")]
                    print(f"{base}px x{scale}: {dec[0] if dec else '?'}"
                          f" ({len(fails)} failures)")
                    for l in fails[:20]:
                        print("  " + l)
                    if out.returncode or fails:
                        failed = True
                    for l in lines:
                        if l.startswith("geometry"):
                            v = l.split()
                            errs = check_paper(icons, base,
                                               [int(x) for x in v[3:7]],
                                               [int(x) for x in v[8:12]])
                            for e in errs:
                                print("  FAIL image: " + e)
                            failed |= bool(errs)
            if failed:
                print("FAIL: calendar sheet date layout")
                return 1
            print("PASS: month and day sit evenly on the calendar sheet")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
