#!/usr/bin/env python3
"""Verify CDE 3 login logo assets, search paths, display-tier selection, and HiDPI downscaling."""

from __future__ import annotations

import os
import re
import shlex
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def _ck_sanitize_list() -> str:
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    cc = shlex.split(os.environ.get("CC", "cc"))[:1] or ["cc"]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src, exe = os.path.join(d, "p.c"), os.path.join(d, "p")
        with open(src, "w", encoding="utf-8") as f:
            f.write("int main(void) { return 0; }\n")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return ""


def _parse_xpm_header(path: Path) -> tuple[int, int, int]:
    text = path.read_text(encoding="utf-8", errors="replace")
    if "/* XPM */" not in text[:128]:
        raise AssertionError(f"{path} missing /* XPM */ header")
    m = re.search(r'"\s*(\d+)\s+(\d+)\s+(\d+)\s+\d+\s*"', text)
    if not m:
        raise AssertionError(f"{path} missing XPM geometry string")
    return int(m.group(1)), int(m.group(2)), int(m.group(3))


def check_assets(dtlogin_dir: Path) -> None:
    icons_dir = dtlogin_dir.parent / "icons"

    # Legacy Dtlogo.pm must remain intact alongside the new CDE 3 logo.
    legacy = icons_dir / "Dtlogo.pm"
    assert legacy.is_file(), f"missing preserved legacy logo {legacy}"
    lw, lh, _ = _parse_xpm_header(legacy)
    assert (lw, lh) == (239, 239), f"unexpected Dtlogo.pm size {(lw, lh)}"

    # High-res TrueColor PNG master: 956x956 (4x of 239x239).
    png = icons_dir / "Dtlogo3.png"
    assert png.is_file(), f"missing {png}"
    data = png.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "Dtlogo3.png invalid PNG signature"
    assert data[12:16] == b"IHDR", "Dtlogo3.png missing IHDR chunk"
    pw, ph, bit_depth, color_type = struct.unpack(">IIBB", data[16:26])
    assert (pw, ph) == (956, 956), f"unexpected Dtlogo3.png dimensions {(pw, ph)}"
    assert bit_depth == 8 and color_type in (2, 6), (
        f"unexpected Dtlogo3.png format bit_depth={bit_depth} color_type={color_type}"
    )

    # Reduced-color XPM variants and 1-bit monochrome XBM variant.
    w128, h128, c128 = _parse_xpm_header(icons_dir / "Dtlogo3.pm")
    assert (w128, h128) == (239, 239) and 16 < c128 <= 128, (w128, h128, c128)

    w16, h16, c16 = _parse_xpm_header(icons_dir / "Dtlogo3.16.pm")
    assert (w16, h16) == (239, 239) and 2 < c16 <= 16, (w16, h16, c16)

    wg, hg, cg = _parse_xpm_header(icons_dir / "Dtlogo3.gray.pm")
    assert (wg, hg) == (239, 239) and 2 < cg <= 16, (wg, hg, cg)

    bm_text = (icons_dir / "Dtlogo3.bm").read_text(encoding="utf-8")
    assert "#define Dtlogo3_width 239" in bm_text, "Dtlogo3.bm width mismatch"
    assert "#define Dtlogo3_height 239" in bm_text, "Dtlogo3.bm height mismatch"

    icons_mk = (icons_dir / "Makefile.am").read_text(encoding="utf-8")
    for fname in ("Dtlogo.pm", "Dtlogo3.png", "Dtlogo3.pm", "Dtlogo3.16.pm", "Dtlogo3.gray.pm", "Dtlogo3.bm"):
        assert fname in icons_mk, f"{fname} missing from icons/Makefile.am"

    dtlogin_mk = (dtlogin_dir / "Makefile.am").read_text(encoding="utf-8")
    assert "%B%M.png" in dtlogin_mk, "DEF_PM_PATH in dtlogin/Makefile.am must include %B%M.png"

    vglogo_src = (dtlogin_dir / "vglogo.c").read_text(encoding="utf-8")
    assert '"Dtlogo3"' in vglogo_src, "vglogo.c must default bitmapFile to Dtlogo3"


C_TEST_HARNESS = r'''
#define VGLOGO_UNIT_TEST 1

#ifndef StaticGray
#define StaticGray  0
#define GrayScale   1
#define StaticColor 2
#define PseudoColor 3
#define TrueColor   4
#define DirectColor 5
#endif

#include "vglogo.c"
#include <assert.h>

typedef struct {
    unsigned int w;
    unsigned int h;
    unsigned long *pixels;
} TestBuf;

static unsigned long test_get_px(void *ctx, unsigned int x, unsigned int y)
{
    TestBuf *b = (TestBuf *)ctx;
    return b->pixels[y * b->w + x];
}

static void test_put_px(void *ctx, unsigned int x, unsigned int y, unsigned long px)
{
    TestBuf *b = (TestBuf *)ctx;
    b->pixels[y * b->w + x] = px;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *icons_dir = argv[1];

    /* 1. Display capability classification */
    assert(vg_logo_classify_display(32, TrueColor, 256, 0xFF0000UL, 0x00FF00UL, 0x0000FFUL) == VG_LOGO_TIER_TRUECOLOR);
    assert(vg_logo_classify_display(24, TrueColor, 256, 0xFF0000UL, 0x00FF00UL, 0x0000FFUL) == VG_LOGO_TIER_TRUECOLOR);
    assert(vg_logo_classify_display(16, TrueColor, 64, 0xF800UL, 0x07E0UL, 0x001FUL) == VG_LOGO_TIER_TRUECOLOR);
    assert(vg_logo_classify_display(24, DirectColor, 256, 0xFF0000UL, 0x00FF00UL, 0x0000FFUL) == VG_LOGO_TIER_TRUECOLOR);
    /* 15-bit TrueColor is unsupported by Motif's Png.c -> falls back to 8-bit XPM tier */
    assert(vg_logo_classify_display(15, TrueColor, 32, 0x7C00UL, 0x03E0UL, 0x001FUL) == VG_LOGO_TIER_COLOR_8BIT);
    assert(vg_logo_classify_display(8, PseudoColor, 256, 0UL, 0UL, 0UL) == VG_LOGO_TIER_COLOR_8BIT);
    assert(vg_logo_classify_display(8, StaticColor, 256, 0UL, 0UL, 0UL) == VG_LOGO_TIER_COLOR_8BIT);
    assert(vg_logo_classify_display(4, PseudoColor, 16, 0UL, 0UL, 0UL) == VG_LOGO_TIER_COLOR_4BIT);
    assert(vg_logo_classify_display(8, PseudoColor, 16, 0UL, 0UL, 0UL) == VG_LOGO_TIER_COLOR_4BIT);
    assert(vg_logo_classify_display(8, GrayScale, 256, 0UL, 0UL, 0UL) == VG_LOGO_TIER_GRAYSCALE);
    assert(vg_logo_classify_display(4, StaticGray, 16, 0UL, 0UL, 0UL) == VG_LOGO_TIER_GRAYSCALE);
    assert(vg_logo_classify_display(1, StaticGray, 2, 0UL, 0UL, 0UL) == VG_LOGO_TIER_MONO);
    assert(vg_logo_classify_display(2, StaticGray, 4, 0UL, 0UL, 0UL) == VG_LOGO_TIER_MONO);
    assert(vg_logo_classify_display(8, PseudoColor, 2, 0UL, 0UL, 0UL) == VG_LOGO_TIER_MONO);

    /* 2. Candidate ordering per tier */
    char cands[VG_LOGO_MAX_CANDIDATES][PATH_MAX];
    size_t n;

    n = vg_logo_build_candidates("  Dtlogo3  ", VG_LOGO_TIER_TRUECOLOR, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 5);
    assert(strcmp(cands[0], "Dtlogo3.png") == 0);
    assert(strcmp(cands[1], "Dtlogo3.pm") == 0);
    assert(strcmp(cands[2], "Dtlogo3") == 0);
    assert(strcmp(cands[3], "Dtlogo3.16.pm") == 0);

    n = vg_logo_build_candidates("Dtlogo3", VG_LOGO_TIER_COLOR_8BIT, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 4);
    assert(strcmp(cands[0], "Dtlogo3.pm") == 0);
    assert(strcmp(cands[1], "Dtlogo3.16.pm") == 0);
    for (size_t i = 0; i < n; i++)
        assert(!vg_logo_is_png_path(cands[i]));

    /* Explicit .png on 8-bit must still fall back cleanly to .pm / .16.pm */
    n = vg_logo_build_candidates("Dtlogo3.png", VG_LOGO_TIER_COLOR_8BIT, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 2);
    assert(strcmp(cands[0], "Dtlogo3.pm") == 0);
    assert(strcmp(cands[1], "Dtlogo3.16.pm") == 0);

    n = vg_logo_build_candidates("Dtlogo3", VG_LOGO_TIER_COLOR_4BIT, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 3);
    assert(strcmp(cands[0], "Dtlogo3.16.pm") == 0);

    n = vg_logo_build_candidates("Dtlogo3", VG_LOGO_TIER_GRAYSCALE, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 3);
    assert(strcmp(cands[0], "Dtlogo3.gray.pm") == 0);

    n = vg_logo_build_candidates("Dtlogo3", VG_LOGO_TIER_MONO, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 2);
    assert(strcmp(cands[0], "Dtlogo3.bm") == 0);

    /* Legacy Dtlogo still resolves Dtlogo.pm on TrueColor */
    n = vg_logo_build_candidates("Dtlogo", VG_LOGO_TIER_TRUECOLOR, cands, VG_LOGO_MAX_CANDIDATES);
    assert(n >= 2);
    assert(strcmp(cands[0], "Dtlogo.png") == 0);
    assert(strcmp(cands[1], "Dtlogo.pm") == 0);

    /* 3. Legacy pmSearchPath probe (without .png pattern or bare %B) finds Dtlogo3.png */
    char search_path[PATH_MAX];
    char resolved[PATH_MAX];
    snprintf(search_path, sizeof(search_path), "%s/%%B%%M.pm", icons_dir);
    assert(vg_logo_probe_search_path("Dtlogo3.png", search_path, "C",
                                     VG_LOGO_TIER_TRUECOLOR, resolved, sizeof(resolved)));
    assert(vg_logo_is_png_path(resolved));
    /* Must refuse PNG on 8-bit tier */
    assert(!vg_logo_probe_search_path("Dtlogo3.png", search_path, "C",
                                      VG_LOGO_TIER_COLOR_8BIT, resolved, sizeof(resolved)));
    assert(vg_logo_probe_search_path("Dtlogo3.pm", search_path, "C",
                                     VG_LOGO_TIER_COLOR_8BIT, resolved, sizeof(resolved)));
    assert(vg_logo_probe_search_path("Dtlogo3.16.pm", search_path, "C",
                                     VG_LOGO_TIER_COLOR_4BIT, resolved, sizeof(resolved)));
    assert(vg_logo_probe_search_path("Dtlogo3.gray.pm", search_path, "C",
                                     VG_LOGO_TIER_GRAYSCALE, resolved, sizeof(resolved)));
    assert(vg_logo_probe_search_path("Dtlogo3.bm", search_path, "C",
                                     VG_LOGO_TIER_MONO, resolved, sizeof(resolved)));

    /* 4. HiDPI target sizing & screen-bounded aspect-ratio clamping */
    unsigned int dw = 0, dh = 0;
    assert(vg_logo_compute_target_size(956, 956, 1.0, &dw, &dh) && dw == 239 && dh == 239);
    assert(vg_logo_compute_target_size(956, 956, 1.5, &dw, &dh) && dw == 359 && dh == 359);
    assert(vg_logo_compute_target_size(956, 956, 2.0, &dw, &dh) && dw == 478 && dh == 478);
    assert(vg_logo_compute_target_size(956, 956, 3.0, &dw, &dh) && dw == 717 && dh == 717);
    assert(!vg_logo_compute_target_size(956, 956, 4.0, &dw, &dh) && dw == 956 && dh == 956);
    assert(!vg_logo_compute_target_size(239, 239, 2.0, &dw, &dh) && dw == 239 && dh == 239);

    /* Unclamped on normal displays */
    assert(vg_logo_compute_box_limit(1.0, 1920, 1080) == 239);
    assert(vg_logo_compute_box_limit(1.5, 1920, 1080) == 359);
    assert(vg_logo_compute_box_limit(2.0, 2560, 1440) == 478);
    assert(vg_logo_compute_box_limit(3.0, 3840, 2160) == 717);
    assert(vg_logo_compute_box_limit(1.0, 800, 600) == 239);

    /* Smoothly bounded on tiny or tightly zoomed displays */
    assert(vg_logo_compute_box_limit(1.0, 640, 480) == 198);
    assert(vg_logo_compute_box_limit(3.0, 1920, 1080) == 595);

    /* Oversized non-square banner fits inside the DPI box preserving image aspect */
    assert(vg_logo_compute_target_size_bounded(1200, 400, 2.0, 2560, 1440, &dw, &dh));
    assert(dw == 478 && dh == 159);
    assert(vg_logo_compute_target_size_bounded(400, 1200, 2.0, 2560, 1440, &dw, &dh));
    assert(dw == 159 && dh == 478);

    /* 5. TrueColor 2D area-box downsampling (32-bit ARGB + 16-bit RGB565) */
    {
        unsigned long src_px[4] = {
            0x00FF0000UL, 0x00000000UL,
            0x00000000UL, 0x0000FF00UL
        };
        unsigned long dst_px[1] = {0};
        TestBuf s = {2, 2, src_px};
        TestBuf d = {1, 1, dst_px};
        assert(vg_logo_downsample_truecolor_generic(
            &s, 2, 2, test_get_px, &d, 1, 1, test_put_px,
            32, 0x00FF0000UL, 0x0000FF00UL, 0x000000FFUL));
        /* Average of (255,0,0), (0,0,0), (0,0,0), (0,255,0) = (64,64,0), alpha=0xFF */
        assert(dst_px[0] == 0xFF404000UL);
    }
    {
        /* 16-bit RGB565: 2x2 uniform pure white -> pure white */
        unsigned long src16[4] = {0xFFFFUL, 0xFFFFUL, 0xFFFFUL, 0xFFFFUL};
        unsigned long dst16[1] = {0};
        TestBuf s = {2, 2, src16};
        TestBuf d = {1, 1, dst16};
        assert(vg_logo_downsample_truecolor_generic(
            &s, 2, 2, test_get_px, &d, 1, 1, test_put_px,
            16, 0xF800UL, 0x07E0UL, 0x001FUL));
        assert(dst16[0] == 0xFFFFUL);
    }

    return 0;
}
'''


def run_c_unit_tests(dtlogin_dir: Path) -> None:
    icons_dir = dtlogin_dir.parent / "icons"
    cc = shlex.split(os.environ.get("CC", "cc")) or ["cc"]
    san = _ck_sanitize_list()

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        src = Path(tmp) / "test_vglogo.c"
        exe = Path(tmp) / "test_vglogo"
        src.write_text(C_TEST_HARNESS, encoding="utf-8")

        cmd = cc + [
            "-std=c23",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{dtlogin_dir}",
            str(src),
            "-o",
            str(exe),
            "-lm",
        ]
        if san:
            cmd.insert(len(cc), f"-fsanitize={san}")

        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            sys.stderr.write(f"compile failed: {' '.join(cmd)}\n{res.stderr}\n")
            raise SystemExit(1)

        run = subprocess.run([str(exe), str(icons_dir)], capture_output=True, text=True)
        if run.returncode != 0:
            sys.stderr.write(f"test_vglogo failed:\n{run.stdout}\n{run.stderr}\n")
            raise SystemExit(1)


def main() -> int:
    dtlogin_dir = Path(os.environ.get("DTLOGIN_SOURCE") or Path(__file__).resolve().parents[1])
    check_assets(dtlogin_dir)
    run_c_unit_tests(dtlogin_dir)
    print("check-logo: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
