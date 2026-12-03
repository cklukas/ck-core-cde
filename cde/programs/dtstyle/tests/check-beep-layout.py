#!/usr/bin/env python3
"""Check the Style Manager Beep dialog's grid layout.

The probe (check-beep-layout.c) includes Audio.c, builds the real Beep
dialog against the freshly built libDtWidget and libDtSvc, maps it on a
private Xvfb and checks that the icon and the top buttons do not overlap,
that the setting names are right-aligned in one column, and that the
option menus and the Volume, Tone and Duration sliders share the same left
and right edges, at the natural size, widened and narrowed again.

It runs twice: with the default fonts at 96 DPI and with a large Xft font
at 144 DPI (the high-DPI, large-font case in which the old layout put the
icon under the buttons and let the slider edges drift apart).

Run from the dtstyle build directory (make check does this).  Prints SKIP
and exits 0 when Xvfb or the built libraries are not available.
"""

from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

LARGE_FONT = "\n".join(
    line
    for res in ("renderTable", "labelRenderTable", "buttonRenderTable")
    for line in (f"*{res}: variable",
                 f"*{res}.variable.fontType: FONT_IS_XFT",
                 f"*{res}.variable.fontName: DejaVu Sans",
                 f"*{res}.variable.fontSize: 14"))

CONFIGS = (
    ("scale 1", "Xft.dpi: 96\n"),
    ("144 DPI, large Xft font", "Xft.dpi: 144\n" + LARGE_FONT + "\n"),
)


def main() -> int:
    here = Path(__file__).resolve().parent
    srcdir = here.parent
    build = Path(os.environ.get("DTSTYLE_BUILDDIR", ".")).resolve()
    libroot = build.parent.parent / "lib"
    libdirs = [libroot / "DtWidget" / ".libs", libroot / "DtSvc" / ".libs",
               libroot / "tt" / "lib" / ".libs", libroot / "DtXinerama" / ".libs"]
    if not (libdirs[0] / "libDtWidget.so").exists():
        print(f"SKIP: no built libDtWidget.so in {libdirs[0]}")
        return 0
    try:
        subprocess.run(["Xvfb", "-help"], capture_output=True, check=False)
    except FileNotFoundError:
        print("SKIP: Xvfb not available")
        return 0

    top_src = srcdir.parent.parent
    incs = [f"-I{srcdir}", f"-I{top_src / 'include'}", f"-I{top_src / 'include' / 'Dt'}",
            f"-I{build.parent.parent / 'include'}", f"-I{build.parent.parent / 'include' / 'Dt'}",
            f"-I{build.parent / 'dthelp'}",
            '-DCDE_CONFIGURATION_TOP="/etc/dt"', '-DCDE_INSTALLATION_TOP="/usr/dt"']
    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    link = []
    for d in libdirs:
        link += [f"-L{d}", f"-Wl,-rpath,{d}", f"-Wl,-rpath-link,{d}"]

    with tempfile.TemporaryDirectory(prefix="dtstyle-beep-layout-",
                                     dir=os.environ.get("TMPDIR")) as td:
        work = Path(td)
        exe = work / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-Wno-unused-function",
                             "-g", "-O1"] + incs + cppflags
                       + [str(here / "check-beep-layout.c"), "-o", str(exe)] + ldflags + link
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama", "-lXinerama",
                          "-lXm", "-lXt", "-lX11", "-lm"],
                       check=True)
        # The Sound & MIDI... button appears only when ck-sound is found.
        bindir = work / "bin"
        bindir.mkdir()
        cksound = bindir / "ck-sound"
        cksound.write_text("#!/bin/sh\nexit 0\n", encoding="ascii")
        cksound.chmod(0o755)
        home = work / "home"
        home.mkdir()

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(wfd), "-screen", "0",
                                 "1600x1200x24", "-nolisten", "tcp"],
                                pass_fds=(wfd,), stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            failed = False
            for name, resources in CONFIGS:
                res = work / "resources"
                res.write_text(resources, encoding="ascii")
                env = dict(os.environ, DISPLAY=display, HOME=str(home),
                           XENVIRONMENT=str(res), XAPPLRESDIR=str(work),
                           PATH=f"{bindir}:{os.environ.get('PATH', '/usr/bin:/bin')}")
                out = subprocess.run([str(exe)], env=env, capture_output=True,
                                     text=True, timeout=120)
                print(f"-- {name}")
                sys.stdout.write(out.stdout)
                if out.returncode:
                    sys.stderr.write(out.stderr)
                    failed = True
            if failed:
                print("FAIL: Beep dialog grid is broken")
                return 1
            print("PASS: Beep dialog keeps one grid at scale 1 and with a large font")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
