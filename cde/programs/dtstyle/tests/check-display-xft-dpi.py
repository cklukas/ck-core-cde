#!/usr/bin/env python3
"""Verify dtstyle Display.c Xft.dpi RESOURCE_MANAGER update logic.

Extracts rewrite_resource_manager_xft_dpi() and
sync_x11_resource_manager_xft_dpi() verbatim from Display.c and runs
check-display-xft-dpi.c under AddressSanitizer/UndefinedBehaviorSanitizer.
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
DISPLAY_C = HERE.parent / "Display.c"


def sanitizers(cc, tmp):
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    with tempfile.TemporaryDirectory(dir=tmp) as d:
        src, exe = Path(d) / "p.c", Path(d) / "p"
        src.write_text("int main(void) { return 0; }\n", encoding="utf-8")
        for san in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={san}", str(src), "-o", str(exe)],
                               capture_output=True)
            if r.returncode == 0 and subprocess.run([str(exe)]).returncode == 0:
                return san
    return "undefined"


def extract(text, anchor):
    if text.count(anchor) != 1:
        raise SystemExit(f"expected anchor {anchor!r} once, found {text.count(anchor)}")
    start = text.index(anchor)
    i = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[start:i] + "\n\n"


def main() -> int:
    src_text = DISPLAY_C.read_text(encoding="utf-8")
    extracted = (
        extract(src_text, "static char *\nrewrite_resource_manager_xft_dpi(")
        + extract(src_text, "static void\nsync_x11_resource_manager_xft_dpi(")
    )
    test_c = (HERE / "check-display-xft-dpi.c").read_text(encoding="utf-8")
    test_c = test_c.replace("/* @@EXTRACTED@@ */", extracted)

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        cc = shlex.split(os.environ.get("CC", "cc"))
        src, exe = Path(tmp) / "t.c", Path(tmp) / "t"
        src.write_text(test_c, encoding="utf-8")
        cmd = (cc + ["-std=c23", "-g", "-O1", f"-fsanitize={sanitizers(cc, tmp)}",
                     "-fno-sanitize-recover=all"]
               + shlex.split(os.environ.get("CPPFLAGS", "")) + [str(src), "-o", str(exe)]
               + shlex.split(os.environ.get("LDFLAGS", "")))
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stderr)
            return 1
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"})
        sys.stdout.write(r.stdout)
        if r.returncode != 0:
            sys.stderr.write(r.stderr)
            return r.returncode
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
