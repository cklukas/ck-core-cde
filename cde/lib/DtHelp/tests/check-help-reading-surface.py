#!/usr/bin/env python3
"""Verify the Help Viewer reading surface (HiDPI graphics, text-slot colors, UTF-8 fonts).

Extracts HelpMediaResolutionForScale() and SeedTextSlotColor() from
XUICreate.c and the FontResources table from Font.c, then exercises them
against real Xrm databases (libX11, no display needed).  Also checks that
_DtHelpProcessGraphic() asks the image converters for media-resolution
sizing instead of passing uninitialized dimensions.
"""

from __future__ import annotations

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def extract_c_function(text: str, start_anchor: str) -> str:
    count = text.count(start_anchor)
    if count != 1:
        sys.exit(f"expected anchor {start_anchor!r} once, found {count}")
    start = text.index(start_anchor)
    brace = text.index("{", start)
    depth = 1
    idx = brace + 1
    while idx < len(text) and depth > 0:
        if text[idx] == "{":
            depth += 1
        elif text[idx] == "}":
            depth -= 1
        idx += 1
    return text[start:idx] + "\n\n"


def extract_font_table(text: str) -> str:
    start = text.index("static  const char    *FontResources[] =")
    start = text.index("{", start) + 1
    end = text.index("    nullptr,\n  };", start)
    return text[start:end]


def check_graphics(here: Path) -> None:
    src = (here.parent / "Graphics.c").read_text(encoding="utf-8")
    body = extract_c_function(src, "\n_DtHelpProcessGraphic(")
    if not re.search(r"Dimension\s+pWidth\s*=\s*0\s*,\s*pHeight\s*=\s*0\s*;", body):
        sys.exit("_DtHelpProcessGraphic must pass 0x0 in/out sizes to _DtGrLoad "
                 "so graphics are scaled for the display resolution")


def main() -> int:
    here = Path(__file__).resolve().parent
    check_graphics(here)

    xui = (here.parent / "XUICreate.c").read_text(encoding="utf-8")
    font = (here.parent / "Font.c").read_text(encoding="utf-8")

    extracted = "".join(
        [
            extract_c_function(xui, "static unsigned short\nHelpMediaResolutionForScale("),
            extract_c_function(xui, "static Boolean\nSeedTextSlotColor("),
        ]
    )

    template = (here / "check-help-reading-surface.c").read_text(encoding="utf-8")
    body = (
        template.split("/* @@PROLOGUE@@ */", 1)[1]
        .replace("/* @@EXTRACTED@@ */", extracted)
        .replace("/* @@FONTS@@ */", extract_font_table(font))
    )

    cc_cmd = shlex.split(os.environ.get("CC", "cc"))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    tmp_base = os.environ.get("TMPDIR")
    san = os.environ.get("CK_SANITIZE_LIST", "address,undefined")

    with tempfile.TemporaryDirectory(prefix="dthelp-reading-", dir=tmp_base) as work_s:
        work = Path(work_s)
        c_file = work / "check_reading_surface.c"
        exe_file = work / "check_reading_surface"
        c_file.write_text(body, encoding="utf-8")
        base = cc_cmd + ["-std=gnu23", "-Wall", "-Wextra", "-Werror", "-g", "-O1",
                         str(c_file), "-o", str(exe_file)] + ldflags + ["-lX11", "-lm"]
        r = subprocess.run(base[:1] + [f"-fsanitize={san}", "-fno-sanitize-recover=all"] + base[1:])
        if r.returncode != 0:
            subprocess.run(base, check=True)
        env = dict(os.environ)
        env.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=1")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
        subprocess.run([str(exe_file)], check=True, env=env)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
