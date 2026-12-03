#!/usr/bin/env python3
"""Check dtcalc keypad layout and key label contrast on every shipped palette.

Builds tests/check-keypad.c with keypad.c under UBSan (ASan when available)
and runs it over cde/programs/palettes/*.dp, then checks that the motif.c
glue still routes key creation through the layout and colour helpers.
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def _ck_sanitize_list(cc: list[str]) -> str:
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src = os.path.join(d, "p.c")
        exe = os.path.join(d, "p")
        Path(src).write_text("int main(void) { return 0; }\n", encoding="utf-8")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return "undefined"


def check_glue(dtcalc_dir: Path) -> list[str]:
    """Static checks on motif.c for the behaviour the helpers exist for."""
    src = (dtcalc_dir / "motif.c").read_text(encoding="utf-8", errors="replace")
    errors = []
    if "calc_keypad_cell(row, column, &cell)" not in src:
        errors.append("button_create no longer places keys with calc_keypad_cell")
    if "XmNfractionBase,\n" not in src or "CALC_KEYPAD_FRACTION_BASE" not in src:
        errors.append("keypad form does not use CALC_KEYPAD_FRACTION_BASE")
    if not re.search(r"XmNcursorPositionVisible,\s*FALSE", src):
        errors.append("display text shows a text cursor")
    if "readable_label(pixels[6].bg, pixels[6].fg)" not in src:
        errors.append("display foreground is not contrast-checked")
    if src.count("style_key_label(") < 6:
        errors.append("key label colours are not applied on all colour paths")
    if "XtSetSensitive(X->kbuttons" in src:
        errors.append("keys must be (de)activated through set_key_enabled")
    if "Ctrl<Key>q" not in src:
        errors.append("Options > Exit lost its Ctrl+Q accelerator")
    return errors


def main() -> int:
    here = Path(__file__).resolve().parent
    dtcalc_dir = here.parent
    cde_dir = dtcalc_dir.parent.parent
    palettes = sorted((cde_dir / "programs" / "palettes").glob("*.dp"))
    if not palettes:
        print("check-keypad: no palettes found", file=sys.stderr)
        return 1

    errors = check_glue(dtcalc_dir)
    for e in errors:
        print(f"FAIL motif.c: {e}", file=sys.stderr)

    cc = shlex.split(os.environ.get("CC", "cc"))
    san = _ck_sanitize_list(cc)
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        binary = Path(tmp) / "check-keypad"
        cmd = cc + [
            "-std=gnu23",
            "-O2",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-fsanitize={san}",
            "-fno-sanitize-recover=all",
            f"-I{dtcalc_dir}",
            str(here / "check-keypad.c"),
            str(dtcalc_dir / "keypad.c"),
            "-lm",
            "-o",
            str(binary),
        ]
        subprocess.run(cmd, check=True)
        env = dict(
            os.environ,
            ASAN_OPTIONS="halt_on_error=1:abort_on_error=0:detect_leaks=0",
            UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1",
        )
        res = subprocess.run([str(binary)] + [str(p) for p in palettes],
                             env=env, capture_output=True, text=True)
        sys.stdout.write(res.stdout)
        sys.stderr.write(res.stderr)
        if res.returncode != 0:
            return res.returncode
    return 1 if errors else 0


if __name__ == "__main__":
    raise SystemExit(main())
