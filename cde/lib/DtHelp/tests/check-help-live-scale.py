#!/usr/bin/env python3
"""Verify DtHelpDialog and DtHelpDispAreaStruct rescale Xft fonts live on DPI change.

Compiles and runs check-help-live-scale.c against the freshly built libDtHelp
under a private Xvfb, checking 1.0 -> 2.0 -> 1.0 live scale transitions and
clean unregister/destroy behavior.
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
    build = Path(os.environ.get("DTHELP_BUILDDIR", ".")).resolve()
    libdirs = [
        build / ".libs",
        build.parent / "DtWidget" / ".libs",
        build.parent / "DtSvc" / ".libs",
        build.parent / "tt" / "lib" / ".libs",
        build.parent / "DtXinerama" / ".libs",
    ]
    if not (libdirs[0] / "libDtHelp.so").exists():
        print(f"SKIP: no built libDtHelp.so in {libdirs[0]}")
        return 0
    try:
        subprocess.run(["Xvfb", "-help"], capture_output=True, check=False)
    except FileNotFoundError:
        print("SKIP: Xvfb not available")
        return 0

    srcdir = here.parent
    incs = [
        f"-I{srcdir}",
        f"-I{srcdir.parent.parent / 'include'}",
        f"-I{srcdir.parent.parent / 'include' / 'Dt'}",
        f"-I{srcdir.parent.parent / 'include' / 'DtI'}",
        f"-I{build.parent.parent / 'include'}",
    ]
    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    link = []
    for d in libdirs:
        link += [f"-L{d}", f"-Wl,-rpath,{d}", f"-Wl,-rpath-link,{d}"]

    with tempfile.TemporaryDirectory(prefix="dthelp-livescale-",
                                     dir=os.environ.get("TMPDIR")) as td:
        work = Path(td)
        exe = work / "probe"
        subprocess.run(
            cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
            + incs + cppflags + [str(here / "check-help-live-scale.c"), "-o", str(exe)]
            + link + ldflags
            + ["-lDtHelp", "-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama",
               "-lXinerama", "-lXm", "-lXt", "-lXpm", "-lX11"],
            check=True,
        )

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(
            ["Xvfb", "-displayfd", str(wfd), "-screen", "0", "800x600x24",
             "-nolisten", "tcp"],
            pass_fds=(wfd,),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            env = dict(os.environ, DISPLAY=display)
            out = subprocess.run(
                [str(exe)], env=env, stdin=subprocess.DEVNULL,
                capture_output=True, text=True, timeout=30,
            )
            sys.stdout.write(out.stdout)
            if out.returncode != 0:
                sys.stderr.write(out.stderr)
                print(f"FAIL: check-help-live-scale probe exited {out.returncode}")
                return 1
            print("PASS: DtHelp rescales Xft body/heading fonts and media_resolution live")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
