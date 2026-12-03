#!/usr/bin/env python3
"""Check that DtEditor shows its horizontal scroll bar only when needed.

XmCreateScrolledText() forces a static scroll bar display policy, so the
text editor used to show an empty horizontal scroll bar even when every line
fit, and even with word wrap on.  DtEditor now manages the bar itself.

The probe (check-editor-hscrollbar.c) is linked against the freshly built
libDtWidget and run under a private Xvfb.  It must report the bar hidden for
an empty or short document and with word wrap on, shown for a line wider
than the edit area, and absent for an editor created without horizontal
scrolling (dtmail's compose window); destroying an editor with a check
still pending must not crash.

Run from the libDtWidget build directory (make check does this).  Prints
SKIP and exits 0 when Xvfb or the built library is not available.
"""

from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

EXPECTED = {
    "empty": "hidden",
    "short": "hidden",
    "long": "shown",
    "long-wrap": "hidden",
    "long-nowrap": "shown",
    "short-again": "hidden",
    "plain-long": "none",
}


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

    with tempfile.TemporaryDirectory(prefix="dtwidget-edhsb-",
                                     dir=os.environ.get("TMPDIR")) as td:
        exe = Path(td) / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
                       + incs + cppflags
                       + [str(here / "check-editor-hscrollbar.c"), "-o", str(exe)]
                       + ldflags + link
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama",
                          "-lXinerama", "-lXm", "-lXt", "-lX11"],
                       check=True)

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(wfd), "-screen", "0",
                                 "1024x768x24", "-nolisten", "tcp"],
                                pass_fds=(wfd,), stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            env = dict(os.environ, DISPLAY=display, HOME=td)
            out = subprocess.run([str(exe)], env=env, capture_output=True,
                                 text=True, timeout=60)
            print(out.stdout, end="")
            if out.returncode:
                sys.stderr.write(out.stderr)
                print(f"FAIL: probe exited {out.returncode}")
                return 1
            got = dict(line.split(None, 1) for line in out.stdout.splitlines()
                       if line and not line.startswith("destroyed"))
            bad = {k: (got.get(k), v) for k, v in EXPECTED.items()
                   if got.get(k) != v}
            if bad or "destroyed ok" not in out.stdout:
                for k, (g, w) in bad.items():
                    print(f"FAIL: {k}: scroll bar {g}, want {w}")
                if "destroyed ok" not in out.stdout:
                    print("FAIL: probe did not survive destroy")
                return 1
            print("PASS: horizontal scroll bar appears only when a line overflows")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
