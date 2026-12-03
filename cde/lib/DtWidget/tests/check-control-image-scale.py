#!/usr/bin/env python3
"""Check that a DtControl draws every image state at the same DPI scale.

The Front Panel busy light (CONTROL Busy: Fplite / FpliteY) is a DtControl
of type XmCONTROL_BUSY.  Its normal image is loaded through the Icon
gadget's scaled lookup, so it follows the display scale; the lit
(alternate) image and the push/drop animation frames must use the same
lookup, or the light shrinks to its unscaled size whenever it blinks.

The probe (check-control-image-scale.c) is linked against the freshly built
libDtWidget, run under a private Xvfb at scale 1 and 2, and must report the
same size for the normal, alternate and push-animation pixmaps, equal to
the source size times the scale.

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

SRC_W, SRC_H = 12, 3


def xpm(name: str, color: str) -> str:
    rows = "\n".join(f'"{"#" * SRC_W}",' for _ in range(SRC_H)).rstrip(",")
    return (f"/* XPM */\nstatic char *{name}[] = {{\n"
            f'"{SRC_W} {SRC_H} 1 1",\n"# c {color}",\n{rows}\n}};\n')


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

    with tempfile.TemporaryDirectory(prefix="dtwidget-ctlscale-",
                                     dir=os.environ.get("TMPDIR")) as td:
        work = Path(td)
        exe = work / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
                       + incs + cppflags + [str(here / "check-control-image-scale.c"),
                       "-o", str(exe)] + ldflags + link
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama", "-lXinerama", "-lXm", "-lXt", "-lX11"],
                       check=True)
        images = []
        for name, color in (("normal", "#606060"), ("alt", "#ffff00"),
                            ("push", "#00ff00")):
            p = work / f"{name}.pm"
            p.write_text(xpm(name, color), encoding="ascii")
            images.append(str(p))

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
            failed = False
            for scale in (1, 2):
                out = subprocess.run([str(exe), str(scale)] + images, env=env,
                                     capture_output=True, text=True, timeout=60)
                if out.returncode:
                    sys.stderr.write(out.stderr)
                    print(f"FAIL: probe exited {out.returncode} at scale {scale}")
                    return 1
                words = out.stdout.split()
                sizes = dict(zip(words[0::2], words[1::2]))
                want = f"{SRC_W * scale}x{SRC_H * scale}"
                print(f"scale {scale}: {out.stdout.strip()} (want {want})")
                if any(v != want for v in sizes.values()) or len(sizes) != 3:
                    failed = True
            if failed:
                print("FAIL: control image states differ in size")
                return 1
            print("PASS: normal, lit and animation images share the DPI scale")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
