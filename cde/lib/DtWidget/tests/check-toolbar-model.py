#!/usr/bin/env python3
"""Check the toolkit-free rules of the shared DtToolbar.

check-toolbar-model.c is compiled together with ToolbarModel.c (no X,
Xt or Motif) and run in a private scratch directory.  It covers id
validation and layout normalisation, the ~/.dt/toolbars/<app>.conf
settings file (good, corrupt, binary, oversized and future-version files,
preservation of unknown ids, keys, sections and comments on rewrite,
items absent versus empty, the atomic write with 0600/0700 modes and no
temporary file left behind, byte-stable round trips) and the layout pass
(flexible spaces, centring, overflow order with radio groups and
KEEP_VISIBLE).

Run from the libDtWidget build directory (make check does this).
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
    srcdir = here.parent
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="dtwidget-tbmodel-",
                                     dir=os.environ.get("TMPDIR")) as td:
        exe = Path(td) / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Wextra", "-Werror",
                             "-Wno-unused-parameter", "-g", "-O1",
                             f"-I{srcdir}",
                             str(here / "check-toolbar-model.c"),
                             str(srcdir / "ToolbarModel.c"),
                             "-o", str(exe)], check=True)
        scratch = Path(td) / "scratch"
        scratch.mkdir()
        out = subprocess.run([str(exe), str(scratch)], capture_output=True,
                             text=True, timeout=60)
        print(out.stdout, end="")
        if out.returncode:
            sys.stderr.write(out.stderr)
            print("FAIL: toolbar model checks failed")
            return 1
        print("PASS: toolbar ids, settings file and layout pass")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
