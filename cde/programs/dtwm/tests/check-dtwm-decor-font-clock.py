#!/usr/bin/env python3
"""Regression checks for window-manager text fonts and Front Panel clock hands.

1. dtwm-wayland decorations (titles, menus, icon labels) follow the desktop UI
   font: the Style Manager's *systemFont, or a more specific Dtwm*fontList /
   Dtwm*client*fontList / Dtwm*client*title*fontList, mapped the way CK Core
   Motif's Wayland font engine maps a core XLFD (sans-serif, CDE size class).
   Titles are never Serif any more.
2. The DtClock hand colour keeps the configured (classic top shadow) colour
   only when it contrasts with the clock face; otherwise a palette colour or
   black/white with at least 3:1 contrast is used.  The minute hand is
   narrower than the hour hand.

Compiles the pure headers cde_ui_font.h and ClockContrast.h into a small test
program and also checks that the sources no longer hard-code Serif fonts.
"""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
DTWM = HERE.parent

TEST_C = r"""
#include "cde_ui_font.h"
#include "ClockContrast.h"
#include <math.h>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static DtwmUiFontSpec from(const char *res) {
    DtwmUiFontSpec s;
    dtwm_ui_font_spec_from_resources(res, strlen(res), &s);
    return s;
}

static int near(double a, double b) { return fabs(a - b) < 0.01; }

int main(void) {
    DtwmUiFontSpec s;

    s = from("");
    CHECK(!strcmp(s.family, "sans-serif") && near(s.px96, 14.0) && !s.bold,
          "default %s %.2f", s.family, s.px96);

    s = from("Xft.dpi:\t192\n*systemFont:\t-dt-interface system-medium-r-normal-s*-*-*-*-*-*-*-*-*:\n");
    CHECK(!strcmp(s.family, "sans-serif") && near(s.px96, 12.0), "s class %s %.2f", s.family, s.px96);

    s = from("*systemFont: -dt-interface system-medium-r-normal-xxl*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 22.0), "xxl %.2f", s.px96);
    CHECK(near(dtwm_ui_font_frame_px96(&s), 16.0), "frame cap %.2f", dtwm_ui_font_frame_px96(&s));
    CHECK(near(dtwm_ui_font_icon_px96(&s), 14.0), "icon %.2f", dtwm_ui_font_icon_px96(&s));

    /* *FontList is a fallback; *systemFont outranks it regardless of order. */
    s = from("*systemFont: -dt-interface system-medium-r-normal-l*-*-*-*-*-*-*-*-*:\n"
             "*FontList: -dt-interface system-medium-r-normal-xs*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 16.0), "systemFont over FontList %.2f", s.px96);
    s = from("*FontList: -dt-interface system-medium-r-normal-xs*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 10.0), "FontList fallback %.2f", s.px96);

    /* Client- and component-specific resources must not leak into titles. */
    s = from("*XmText*FontList: -dt-interface user-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n"
             "*textFontList: -dt-interface user-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n"
             "Dtstyle*systemFont: -dt-interface system-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n"
             "Dtwm*icon*fontList: -dt-interface system-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n"
             "Dtwm*feedback*fontList: -dt-interface system-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n"
             "DtHelpDialog*fontList: -dt-interface user-medium-r-normal-xl*-*-*-*-*-*-*-*-*:\n");
    CHECK(!strcmp(s.family, "sans-serif") && near(s.px96, 14.0),
          "unrelated keys leaked: %s %.2f", s.family, s.px96);

    /* Dtwm precedence: title > client > Dtwm > systemFont. */
    s = from("*systemFont: -dt-interface system-medium-r-normal-s*-*-*-*-*-*-*-*-*:\n"
             "Dtwm*fontList: -dt-interface system-medium-r-normal-m*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 14.0), "Dtwm*fontList %.2f", s.px96);
    s = from("Dtwm*client*fontList: -dt-interface system-bold-r-normal-l*-*-*-*-*-*-*-*-*:\n"
             "Dtwm*fontList: -dt-interface system-medium-r-normal-m*-*-*-*-*-*-*-*-*:\n"
             "*systemFont: -dt-interface system-medium-r-normal-s*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 16.0) && s.bold, "Dtwm*client*fontList %.2f bold=%d", s.px96, s.bold);
    s = from("Dtwm.client.title.fontList: -dt-interface system-medium-r-normal-xs*-*-*-*-*-*-*-*-*:\n"
             "Dtwm*client*fontList: -dt-interface system-bold-r-normal-l*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 10.0) && !s.bold, "Dtwm.client.title.fontList %.2f", s.px96);
    s = from("Dtwm*0*client*fontList: -dt-interface system-medium-r-normal-l*-*-*-*-*-*-*-*-*:\n");
    CHECK(near(s.px96, 16.0), "screen-qualified client fontList %.2f", s.px96);

    /* XLFD details: mono, explicit pixel / point sizes, pre-scaled resolution. */
    CHECK(dtwm_ui_font_spec_parse("-dt-interface user-medium-r-normal-m*-*-*-*-*-*-*-*-*:", &s) &&
          !strcmp(s.family, "monospace"), "interface user -> %s", s.family);
    CHECK(dtwm_ui_font_spec_parse("-adobe-helvetica-bold-r-normal--20-*-192-192-p-*-iso8859-1", &s) &&
          !strcmp(s.family, "sans-serif") && near(s.px96, 10.0) && s.bold,
          "prescaled px %s %.2f %d", s.family, s.px96, s.bold);
    CHECK(dtwm_ui_font_spec_parse("-misc-fixed-medium-r-normal--*-120-*-*-c-*-iso8859-1", &s) &&
          !strcmp(s.family, "monospace") && near(s.px96, 16.0), "pt field %s %.2f", s.family, s.px96);
    CHECK(dtwm_ui_font_spec_parse("-dt-interface system-medium-r-normal-m*-*-*-*-*-*-*-*-*=tag,other", &s) &&
          near(s.px96, 14.0), "font list tag");

    /* fontconfig / Pango style names. */
    CHECK(dtwm_ui_font_spec_parse("xft:DejaVu Sans-12:bold", &s) && !strcmp(s.family, "DejaVu Sans") &&
          near(s.px96, 16.0) && s.bold, "fc name %s %.2f %d", s.family, s.px96, s.bold);
    CHECK(dtwm_ui_font_spec_parse("Sans:pixelsize=15", &s) && !strcmp(s.family, "sans-serif") &&
          near(s.px96, 15.0), "fc pixelsize %s %.2f", s.family, s.px96);
    CHECK(dtwm_ui_font_spec_parse("Sans 9", &s) && !strcmp(s.family, "sans-serif") && near(s.px96, 12.0),
          "pango name %s %.2f", s.family, s.px96);
    CHECK(!dtwm_ui_font_spec_parse("   ", &s), "blank accepted");
    CHECK(!dtwm_ui_font_spec_parse("-bad", &s), "short xlfd accepted");

    /* Clock: warm-grey palette (face = select colour, classic hands = top shadow). */
    {
        double face = DtClockLuminance(0xa8a8, 0x9898, 0x9090);   /* select colour */
        double cand[6] = {
            DtClockLuminance(0xe0e0, 0xd4d4, 0xd0d0),  /* top shadow (classic) */
            DtClockLuminance(0, 0, 0),                 /* palette foreground   */
            DtClockLuminance(0x5050, 0x4444, 0x4040),  /* bottom shadow        */
            DtClockLuminance(0xe0e0, 0xd4d4, 0xd0d0),
            DtClockLuminance(0, 0, 0),
            DtClockLuminance(0xffff, 0xffff, 0xffff),
        };
        int pick = DtClockPickHandColor(face, cand, 6, DT_CLOCK_MIN_HAND_CONTRAST);
        CHECK(pick == 1, "light face picked %d (classic contrast %.2f)", pick,
              DtClockContrastRatio(face, cand[0]));
        CHECK(DtClockContrastRatio(face, cand[pick]) >= 3.0, "picked contrast too low");
    }
    /* Dark face: the classic light hands are readable and kept. */
    {
        double face = DtClockLuminance(0x3030, 0x3a3a, 0x4a4a);
        double cand[3] = {
            DtClockLuminance(0xd0d0, 0xd8d8, 0xe0e0),
            DtClockLuminance(0, 0, 0),
            DtClockLuminance(0xffff, 0xffff, 0xffff),
        };
        CHECK(DtClockPickHandColor(face, cand, 3, DT_CLOCK_MIN_HAND_CONTRAST) == 0, "classic not kept");
    }
    /* No candidate reaches the threshold: best one wins. */
    {
        double face = DtClockLuminance(0x8080, 0x8080, 0x8080);
        double cand[2] = { DtClockLuminance(0x9090, 0x9090, 0x9090), DtClockLuminance(0x2020, 0x2020, 0x2020) };
        CHECK(DtClockPickHandColor(face, cand, 2, 7.0) == 1, "best fallback");
    }
    CHECK(near(DtClockContrastRatio(1.0, 0.0), 21.0), "contrast ratio");
    for (unsigned int hw = 1; hw <= 40; ++hw) {
        unsigned int mw = DtClockMinuteHalfWidth(hw);
        CHECK(mw >= 1, "minute width zero for %u", hw);
        CHECK(hw == 1 ? mw == 1 : mw < hw, "minute %u not narrower than hour %u", mw, hw);
    }

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("decor font / clock contrast: all checks passed\n");
    return 0;
}
"""


def check_sources() -> list[str]:
    errors = []
    for name in ("wayland/cde_bevel.c", "wayland/cde_icons.c"):
        text = (DTWM / name).read_text(encoding="utf-8", errors="replace")
        if '"Serif' in text:
            errors.append(f"{name} still hard-codes a Serif font")
        if "pango_font_description_from_string(" in text:
            errors.append(f"{name} builds fonts from literal strings instead of dtwm_ui_font_desc()")
    ws = (DTWM / "wayland/cde_workspace.c").read_text(encoding="utf-8", errors="replace")
    if "dtwm_ui_font_spec_from_resources" not in ws:
        errors.append("cde_workspace.c does not follow the resource font")
    clock = (DTWM / "Clock.c").read_text(encoding="utf-8", errors="replace")
    for needle in ("ClockHandPixel", "DtClockMinuteHalfWidth", "ClockFacePixel"):
        if needle not in clock:
            errors.append(f"Clock.c lacks {needle}")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.parse_args()
    errors = check_sources()
    for e in errors:
        print("FAIL:", e, file=sys.stderr)
    cc = shlex.split(os.environ.get("CC", "cc") or "cc")
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src = Path(d) / "t.c"
        exe = Path(d) / "t"
        src.write_text(TEST_C, encoding="utf-8")
        cmd = cc + ["-std=c11", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", "-I", str(DTWM / "wayland"),
                    "-I", str(DTWM), str(src), "-o", str(exe), "-lm"]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(res.stdout + res.stderr, file=sys.stderr)
            print("FAIL: test program did not compile", file=sys.stderr)
            return 1
        res = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(res.stdout)
        sys.stderr.write(res.stderr)
        if res.returncode != 0:
            return 1
    if errors:
        return 1
    print("PASS: check-dtwm-decor-font-clock")
    return 0


if __name__ == "__main__":
    sys.exit(main())
