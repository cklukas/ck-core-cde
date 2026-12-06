#!/usr/bin/env python3
"""Verify DtIconGadget rescales Xft fonts and geometry live on DPI change.

Compiles and runs check-icon-live-scale.c against the freshly built
libDtWidget under a private Xvfb, checking both normal DtCreateIcon and
_DtDuplicateIcon (used by dtfile) across 1.0 -> 2.0 -> 1.0 live scale
transitions.
"""

from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile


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
    incs = [f"-I{srcdir.parent.parent / 'include'}",
            f"-I{build.parent.parent / 'include'}"]
    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    link = []
    for d in libdirs:
        link += [f"-L{d}", f"-Wl,-rpath,{d}", f"-Wl,-rpath-link,{d}"]

    with tempfile.TemporaryDirectory(prefix="dtwidget-iconscale-",
                                     dir=os.environ.get("TMPDIR")) as td:
        work = Path(td)
        xpm_path = work / "test_icon.xpm"
        rows = ['"................",' for _ in range(16)]
        xpm_path.write_text(
            "/* XPM */\nstatic char *test_icon_xpm[] = {\n"
            "\"16 16 2 1\",\n"
            "\". c #224488\",\n"
            "\"# c #ffffff\",\n"
            + "\n".join(rows) + "\n};\n",
            encoding="utf-8",
        )
        exe = work / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
                       + incs + cppflags + [str(here / "check-icon-live-scale.c"),
                       "-o", str(exe)] + link + ldflags
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama", "-lXinerama", "-lXm", "-lXt", "-lX11"],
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
            env = dict(os.environ, DISPLAY=display)
            out = subprocess.run([str(exe), str(xpm_path)], env=env,
                                 capture_output=True, text=True, timeout=60)
            sys.stdout.write(out.stdout)
            if out.returncode != 0:
                sys.stderr.write(out.stderr)
                print(f"FAIL: check-icon-live-scale probe exited {out.returncode}")
                return 1
            print("PASS: DtIconGadget rescales Xft font list and geometry live")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
