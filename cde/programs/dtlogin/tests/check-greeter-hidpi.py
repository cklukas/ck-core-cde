#!/usr/bin/env python3
"""Verify dtlogin/dtgreet Xft font resources, HiDPI proportional scaling,
aspect-ratio preservation (including custom non-square logos), and 8-bit
PseudoColor core-X11 font fallback.
"""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = Path(__file__).resolve().parent
DTLOGIN_DIR = HERE.parent
CONFIG_DIR = DTLOGIN_DIR / "config"
ICONS_DIR = DTLOGIN_DIR.parent / "icons"

REQUIRED_XFT_TABLES = (
    ("Dtlogin*renderTable", "variable", "sans-serif"),
    ("Dtlogin*buttonRenderTable", "variable", "sans-serif"),
    ("Dtlogin*labelRenderTable", "variable", "sans-serif"),
    ("Dtlogin*textRenderTable", "fixed", "monospace"),
    ("Dtlogin*XmText*renderTable", "fixed", "monospace"),
    ("Dtlogin*XmTextField*renderTable", "fixed", "monospace"),
    ("Dtlogin*greeting.renderTable", "greeting", "sans-serif"),
)

FORBIDDEN_LEGACY_KEYS = {
    "Dtlogin*labelFont",
    "Dtlogin*textFont",
    "Dtlogin*greeting.fontList",
    "Dtlogin*MessageBox*labelFontList",
    "dtchooser*chlistFont",
    "*DtMenuButton*shadowThickness",
    "*enableThinThickness",
    "*highlightThickness",
}


def parse_xrm(text: str) -> dict[str, str]:
    kv: dict[str, str] = {}
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("!") or line.startswith("#"):
            continue
        if ":" not in line:
            continue
        k, v = line.split(":", 1)
        kv[k.strip()] = v.strip()
    return kv


def preprocess_template(src: Path, width: int) -> str:
    text = src.read_text(encoding="utf-8")
    # Convert XCOMM directives into # directives as Makefile.am does via GENCPP.
    text = re.sub(r"(?m)^XCOMM\b", "#", text)
    cpp = shutil.which("cpp")
    if cpp:
        proc = subprocess.run(
            [cpp, "-P", "-DCOLOR", f"-DWIDTH={width}", "-DHEIGHT=1200"],
            input=text,
            text=True,
            capture_output=True,
            check=True,
        )
        return proc.stdout
    return text


def check_resource_templates() -> None:
    xres_src = CONFIG_DIR / "Xresources.src"
    dtlogin_src = CONFIG_DIR / "Dtlogin.src"
    assert xres_src.is_file(), f"missing {xres_src}"
    assert dtlogin_src.is_file(), f"missing {dtlogin_src}"

    for width, expected_ui, expected_greet in ((800, "9", "14"), (1920, "10", "16")):
        rendered = preprocess_template(xres_src, width)
        kv = parse_xrm(rendered)
        for key in FORBIDDEN_LEGACY_KEYS:
            assert key not in kv, f"Xresources.src (WIDTH={width}) must not emit legacy key {key}"
        for tbl, tag, fam in REQUIRED_XFT_TABLES:
            assert kv.get(tbl) == tag, f"Xresources.src (WIDTH={width}): {tbl}={kv.get(tbl)!r}"
            assert kv.get(f"{tbl}.{tag}.fontType") == "FONT_IS_XFT", (
                f"Xresources.src (WIDTH={width}): {tbl}.{tag}.fontType != FONT_IS_XFT"
            )
            assert kv.get(f"{tbl}.{tag}.fontName") == fam, (
                f"Xresources.src (WIDTH={width}): {tbl}.{tag}.fontName != {fam}"
            )
            want_sz = expected_greet if tag == "greeting" else expected_ui
            assert kv.get(f"{tbl}.{tag}.fontSize") == want_sz, (
                f"Xresources.src (WIDTH={width}): {tbl}.{tag}.fontSize="
                f"{kv.get(f'{tbl}.{tag}.fontSize')!r} != {want_sz!r}"
            )
        for ctbl in ("dtchooser*chooser_list*renderTable", "dtchooser*list_head*renderTable"):
            assert kv.get(ctbl) == "fixed"
            assert kv.get(f"{ctbl}.fixed.fontType") == "FONT_IS_XFT"
            assert kv.get(f"{ctbl}.fixed.fontName") == "monospace"

    dtlogin_kv = parse_xrm(preprocess_template(dtlogin_src, 1920))
    for key in FORBIDDEN_LEGACY_KEYS:
        assert key not in dtlogin_kv, f"Dtlogin.src must not emit legacy key {key}"
    for tbl, tag, fam in REQUIRED_XFT_TABLES:
        assert dtlogin_kv.get(tbl) == tag, f"Dtlogin.src: {tbl}={dtlogin_kv.get(tbl)!r}"
        assert dtlogin_kv.get(f"{tbl}.{tag}.fontType") == "FONT_IS_XFT"
        assert dtlogin_kv.get(f"{tbl}.{tag}.fontName") == fam


def write_test_png(path: Path, width: int, height: int) -> None:
    """Write a minimal valid 24-bit RGB PNG without requiring PIL."""
    def chunk(ctype: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(ctype + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", crc)

    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for x in range(width):
            if ((x // 40) + (y // 40)) % 2 == 0:
                raw.extend((220, 140, 40))
            else:
                raw.extend((20, 45, 90))
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    data = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), level=6))
        + chunk(b"IEND", b"")
    )
    path.write_bytes(data)


def parse_ppm(ppm: bytes) -> tuple[int, int, bytes]:
    i = 0
    n = len(ppm)
    toks: list[bytes] = []
    while len(toks) < 4 and i < n:
        while i < n and ppm[i] in b" \t\r\n":
            i += 1
        if i < n and ppm[i] == ord("#"):
            while i < n and ppm[i] != ord("\n"):
                i += 1
            continue
        start = i
        while i < n and ppm[i] not in b" \t\r\n":
            i += 1
        toks.append(ppm[start:i])
    if len(toks) != 4 or toks[0] != b"P6":
        raise AssertionError(f"unexpected PNM format: {toks[:1]!r}")
    i += 1
    w, h, maxval = int(toks[1]), int(toks[2]), int(toks[3])
    if maxval > 255:
        need = w * h * 6
        raw = ppm[i : i + need]
        if len(raw) != need:
            raise AssertionError(f"truncated 16-bit PPM payload: got {len(raw)}, expected {need}")
        # Downconvert big-endian 16-bit samples to 8-bit RGB (high byte per channel).
        rgb = raw[0::2]
    else:
        need = w * h * 3
        rgb = ppm[i : i + need]
        if len(rgb) != need:
            raise AssertionError(f"truncated PPM payload: got {len(rgb)}, expected {need}")
    return w, h, rgb


def find_dialog_bbox_ppm(w: int, h: int, rgb: bytes) -> tuple[int, int, int, int]:
    row_stride = w * 3
    minx, miny, maxx, maxy = w, h, -1, -1
    for y in range(0, h, 2):
        row_off = y * row_stride
        for x in range(0, w, 2):
            off = row_off + x * 3
            if rgb[off] > 12 or rgb[off + 1] > 12 or rgb[off + 2] > 12:
                if x < minx:
                    minx = x
                if x > maxx:
                    maxx = x
                if y < miny:
                    miny = y
                if y > maxy:
                    maxy = y
    if maxx < minx:
        raise AssertionError("no visible dtgreet dialog found in capture")
    # Refine each edge to exact pixel
    for x in range(max(0, minx - 3), min(w, minx + 3)):
        if any(
            rgb[y * row_stride + x * 3] > 12
            or rgb[y * row_stride + x * 3 + 1] > 12
            or rgb[y * row_stride + x * 3 + 2] > 12
            for y in range(max(0, miny - 2), min(h, maxy + 3))
        ):
            minx = x
            break
    for x in range(min(w - 1, maxx + 3), max(0, maxx - 3) - 1, -1):
        if any(
            rgb[y * row_stride + x * 3] > 12
            or rgb[y * row_stride + x * 3 + 1] > 12
            or rgb[y * row_stride + x * 3 + 2] > 12
            for y in range(max(0, miny - 2), min(h, maxy + 3))
        ):
            maxx = x
            break
    for y in range(max(0, miny - 3), min(h, miny + 3)):
        row_off = y * row_stride
        if any(
            rgb[row_off + x * 3] > 12
            or rgb[row_off + x * 3 + 1] > 12
            or rgb[row_off + x * 3 + 2] > 12
            for x in range(max(0, minx - 2), min(w, maxx + 3))
        ):
            miny = y
            break
    for y in range(min(h - 1, maxy + 3), max(0, maxy - 3) - 1, -1):
        row_off = y * row_stride
        if any(
            rgb[row_off + x * 3] > 12
            or rgb[row_off + x * 3 + 1] > 12
            or rgb[row_off + x * 3 + 2] > 12
            for x in range(max(0, minx - 2), min(w, maxx + 3))
        ):
            maxy = y
            break
    return minx, miny, maxx + 1, maxy + 1


def find_free_display_nums(count: int) -> list[int]:
    nums: list[int] = []
    for cand in range(91, 180):
        sock = Path(f"/tmp/.X11-unix/X{cand}")
        lock = Path(f"/tmp/.X{cand}-lock")
        if not sock.exists() and not lock.exists():
            nums.append(cand)
            if len(nums) == count:
                return nums
    raise RuntimeError("unable to find free Xvfb display numbers")


def check_live_dtgreet() -> None:
    dtgreet_bin = Path.cwd() / "dtgreet"
    if not dtgreet_bin.is_file():
        dtgreet_bin = Path.cwd() / ".libs" / "dtgreet"
    if not dtgreet_bin.is_file():
        print("SKIP: live dtgreet HiDPI probe (dtgreet binary not in cwd)")
        return
    for tool in ("Xvfb", "xrdb", "xwd", "xwdtopnm"):
        if not shutil.which(tool):
            print(f"SKIP: live dtgreet HiDPI probe ({tool} not installed)")
            return

    xres_text = preprocess_template(CONFIG_DIR / "Xresources.src", 1920)
    # Strip any remaining %|nls-...| placeholders for standalone test loading
    xres_text = re.sub(r"%\|nls-\d+-#([^#]*)#\|", r"\1", xres_text)

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as td:
        tmp = Path(td)
        wide_png = tmp / "wide_banner.png"
        write_test_png(wide_png, 1200, 400)

        dpy_nums = find_free_display_nums(5)
        cases = [
            ("1x_96dpi", dpy_nums[0], "1920x1080x24", "Xft.dpi: 96\n"),
            ("2x_192dpi", dpy_nums[1], "2560x1440x24", "Xft.dpi: 192\n"),
            ("3x_288dpi", dpy_nums[2], "3840x2160x24", "Xft.dpi: 288\n"),
            (
                "2x_wide_banner",
                dpy_nums[3],
                "2560x1440x24",
                f"Xft.dpi: 192\nDtlogin*logo*bitmapFile: {wide_png}\n",
            ),
            ("8bit_pseudocolor", dpy_nums[4], "1280x1024x8", "Xft.dpi: 96\n"),
        ]

        def run_one(case: tuple[str, int, str, str]) -> tuple[str, int, int, int, int, bytes, int, int]:
            name, dnum, geom, extra = case
            dpy = f":{dnum}"
            xvfb = subprocess.Popen(
                ["Xvfb", dpy, "-screen", "0", geom, "-noreset"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            greet = None
            try:
                sock = Path(f"/tmp/.X11-unix/X{dnum}")
                for _ in range(60):
                    if sock.exists():
                        break
                    time.sleep(0.05)
                env = os.environ.copy()
                env["DISPLAY"] = dpy
                env["LANG"] = "en_US.UTF-8"
                env["LC_ALL"] = "en_US.UTF-8"
                env.pop("XENVIRONMENT", None)
                env["XMICONSEARCHPATH"] = (
                    f"{ICONS_DIR}/%B%M.png:{ICONS_DIR}/%B%M.pm:"
                    f"{ICONS_DIR}/%B%M.bm:{ICONS_DIR}/%B"
                )
                env["XMICONBMSEARCHPATH"] = (
                    f"{ICONS_DIR}/%B%M.bm:{ICONS_DIR}/%B%M.pm:{ICONS_DIR}/%B"
                )
                subprocess.run(
                    ["xrdb", "-nocpp", "-merge"],
                    input=xres_text + "\n" + extra,
                    text=True,
                    env=env,
                    check=True,
                )
                greet = subprocess.Popen(
                    [str(dtgreet_bin), "-nograb", "-display", dpy],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    env=env,
                )
                msg = b"Please enter your user name\x00"
                pkt = struct.pack("<BBHiHHH2x", 5, 0, 16 + len(msg), 1, 0, 16, 0) + msg
                assert greet.stdin is not None
                greet.stdin.write(pkt)
                greet.stdin.flush()
                time.sleep(6.6)
                xwd_out = subprocess.check_output(
                    ["xwd", "-root", "-silent", "-display", dpy]
                )
                ppm_out = subprocess.check_output(
                    ["xwdtopnm"], input=xwd_out, stderr=subprocess.DEVNULL
                )
                w, h, rgb = parse_ppm(ppm_out)
                x0, y0, x1, y1 = find_dialog_bbox_ppm(w, h, rgb)
                return name, x0, y0, x1 - x0, y1 - y0, rgb, w, h
            finally:
                if greet is not None:
                    greet.terminate()
                    try:
                        greet.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        greet.kill()
                xvfb.terminate()
                try:
                    xvfb.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    xvfb.kill()

        results: dict[str, tuple[int, int, int, int, bytes, int, int]] = {}
        with ThreadPoolExecutor(max_workers=5) as ex:
            for name, x0, y0, dw, dh, rgb, sw, sh in ex.map(run_one, cases):
                results[name] = (x0, y0, dw, dh, rgb, sw, sh)

        _, _, dw1, dh1, _, _, _ = results["1x_96dpi"]
        _, _, dw2, dh2, _, _, _ = results["2x_192dpi"]
        _, _, dw3, dh3, _, _, _ = results["3x_288dpi"]
        _, _, dww, dhw, _, _, _ = results["2x_wide_banner"]
        x0_8, y0_8, dw8, dh8, rgb8, sw8, _ = results["8bit_pseudocolor"]

        for label, dw, dh in (
            ("1x_96dpi", dw1, dh1),
            ("2x_192dpi", dw2, dh2),
            ("3x_288dpi", dw3, dh3),
            ("2x_wide_banner", dww, dhw),
            ("8bit_pseudocolor", dw8, dh8),
        ):
            ratio = dw / dh
            assert 2.70 <= ratio <= 3.05, (
                f"{label}: dialog {dw}x{dh} aspect ratio {ratio:.2f}:1 outside 2.70..3.05"
            )

        assert 1.90 <= (dw2 / dw1) <= 2.10 and 1.90 <= (dh2 / dh1) <= 2.10, (
            f"2x scaling out of range: 1x={dw1}x{dh1} 2x={dw2}x{dh2}"
        )
        assert 2.85 <= (dw3 / dw1) <= 3.15 and 2.85 <= (dh3 / dh1) <= 3.15, (
            f"3x scaling out of range: 1x={dw1}x{dh1} 3x={dw3}x{dh3}"
        )
        assert (dww, dhw) == (dw2, dh2), (
            f"wide banner distorted dialog size: wide={dww}x{dhw} vs default={dw2}x{dh2}"
        )

        # Verify 8-bit PseudoColor greeting band has legible glyphs rather than
        # a solid black rectangle (which happens if Xft/XRender fails on 8-bit).
        row_stride = sw8 * 3
        gx0 = x0_8 + int(dw8 * 0.10)
        gx1 = x0_8 + int(dw8 * 0.55)
        gy0 = y0_8 + int(dh8 * 0.10)
        gy1 = y0_8 + int(dh8 * 0.30)
        max_black_run = 0
        black_pixels = 0
        for y in range(gy0, gy1):
            run = 0
            roff = y * row_stride
            for x in range(gx0, gx1):
                off = roff + x * 3
                if rgb8[off] < 32 and rgb8[off + 1] < 32 and rgb8[off + 2] < 32:
                    black_pixels += 1
                    run += 1
                    if run > max_black_run:
                        max_black_run = run
                else:
                    run = 0
        assert black_pixels > 50, f"8-bit PseudoColor greeting text missing (black_pixels={black_pixels})"
        assert max_black_run < 40, (
            f"8-bit PseudoColor greeting rendered solid black bar (max_black_run={max_black_run})"
        )
        print(
            f"PASS: live dtgreet HiDPI verified "
            f"(1x={dw1}x{dh1}, 2x={dw2}x{dh2}, 3x={dw3}x{dh3}, "
            f"wide={dww}x{dhw}, 8bit={dw8}x{dh8} max_black_run={max_black_run})"
        )


def main() -> int:
    check_resource_templates()
    check_live_dtgreet()
    print("PASS: dtlogin HiDPI Xft resources and greeter aspect-ratio checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
