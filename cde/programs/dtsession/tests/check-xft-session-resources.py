#!/usr/bin/env python3
"""Verify default CDE session resources use scalable FONT_IS_XFT render tables.

Checks both the preprocessed sys.resources / sys.font artifacts in the build
directory (when present) and their .src templates across all three display
resolution branches (WIDTH > 1175, 851..1175, WIDTH < 851):

  1. UI render tables (*renderTable, *buttonRenderTable, *labelRenderTable)
     specify FONT_IS_XFT with sans-serif and resolution-appropriate point sizes.
  2. Monospace text/editor render tables (*textRenderTable, *XmText*renderTable,
     *XmTextField*renderTable, *DtEditor*textRenderTable,
     *DtEditor*XmText*renderTable) specify FONT_IS_XFT with monospace.
  3. No legacy core X11 XLFD *FontList / *systemFont / *userFont / *FontSet
     overrides are emitted that would block Xft rendering or live Motif DPI
     rescaling.
  4. Legacy non-Motif *Font (and xterm*Font in sys.resources) remain present.
  5. When Xvfb, xrdb, and libXm are available, load sys.resources into a
     private Xvfb via xrdb and verify real Motif widgets resolve XmFONT_IS_XFT
     fonts that scale when Xft.dpi increases from 96 to 144.
"""

from __future__ import annotations

import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
SRCDIR = HERE.parent

UI_TABLES = ("*renderTable", "*buttonRenderTable", "*labelRenderTable")
MONO_TABLES = (
    "*textRenderTable",
    "*XmText*renderTable",
    "*XmTextField*renderTable",
    "*DtEditor*textRenderTable",
    "*DtEditor*XmText*renderTable",
)
FORBIDDEN_KEYS = {
    "*FontList",
    "*fontList",
    "*buttonFontList",
    "*labelFontList",
    "*textFontList",
    "*XmText*FontList",
    "*XmTextField*FontList",
    "*DtEditor*textFontList",
    "*systemFont",
    "*userFont",
    "*FontSet",
}

PROBE_C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Xm/Xm.h>
#include <Xm/Label.h>
#include <Xm/PushB.h>
#include <Xm/Text.h>
#include <Xm/TextF.h>
#include <Xm/RowColumn.h>
#include <X11/Xft/Xft.h>

static int inspect_widget(Widget w, const char *label, const char *expect_name)
{
    XmRenderTable rt = NULL;
    XtVaGetValues(w, XmNrenderTable, &rt, NULL);
    if (!rt) {
        fprintf(stderr, "%s: NULL XmNrenderTable\n", label);
        return -1;
    }
    XmStringTag *tags = NULL;
    int ntags = XmRenderTableGetTags(rt, &tags);
    if (ntags <= 0 || !tags) {
        fprintf(stderr, "%s: renderTable has no tags\n", label);
        return -1;
    }
    int found_height = -1;
    for (int i = 0; i < ntags; i++) {
        XmRendition r = XmRenderTableGetRendition(rt, tags[i]);
        if (r) {
            XmFontType ftype = XmFONT_IS_FONT;
            String fname = NULL;
            XftFont *xft = NULL;
            Arg args[3];
            XtSetArg(args[0], XmNfontType, &ftype);
            XtSetArg(args[1], XmNfontName, &fname);
            XtSetArg(args[2], XmNxftFont, &xft);
            XmRenditionRetrieve(r, args, 3);
            if (ftype == XmFONT_IS_XFT) {
                if (!fname || strcmp(fname, expect_name) != 0) {
                    fprintf(stderr, "%s: expected fontName=%s, got %s\n",
                            label, expect_name, fname ? fname : "(null)");
                    XmRenditionFree(r);
                    XtFree(tags[i]);
                    XtFree((char *)tags);
                    return -1;
                }
                if (xft != NULL) {
                    found_height = xft->ascent + xft->descent;
                } else {
                    XmString sample = XmStringCreateLocalized("Ag");
                    found_height = (int)XmStringHeight(rt, sample);
                    XmStringFree(sample);
                }
            }
            XmRenditionFree(r);
        }
        XtFree(tags[i]);
    }
    XtFree((char *)tags);
    if (found_height <= 0) {
        fprintf(stderr, "%s: no active XmFONT_IS_XFT rendition found\n", label);
        return -1;
    }
    printf("%s height=%d\n", label, found_height);
    return found_height;
}

int main(int argc, char **argv)
{
    XtAppContext app;
    Widget shell = XtVaAppInitialize(&app, "XftSessionCheck", NULL, 0,
                                     &argc, argv, NULL, NULL);
    Widget rc = XtVaCreateManagedWidget("rc", xmRowColumnWidgetClass, shell, NULL);
    Widget lbl = XtVaCreateManagedWidget("lbl", xmLabelWidgetClass, rc, NULL);
    Widget btn = XtVaCreateManagedWidget("btn", xmPushButtonWidgetClass, rc, NULL);
    Widget txt = XtVaCreateManagedWidget("txt", xmTextWidgetClass, rc, NULL);
    Widget tf  = XtVaCreateManagedWidget("tf",  xmTextFieldWidgetClass, rc, NULL);
    XtRealizeWidget(shell);

    int h_lbl = inspect_widget(lbl, "XmLabel", "sans-serif");
    int h_btn = inspect_widget(btn, "XmPushButton", "sans-serif");
    int h_txt = inspect_widget(txt, "XmText", "monospace");
    int h_tf  = inspect_widget(tf,  "XmTextField", "monospace");
    if (h_lbl <= 0 || h_btn <= 0 || h_txt <= 0 || h_tf <= 0)
        return 1;
    return 0;
}
"""


def preprocess_width(path: Path, width: int) -> dict[str, str]:
    text = path.read_text(encoding="utf-8")
    # Convert XCOMM directives if inspecting a raw .src template.
    text = re.sub(r"^XCOMM\s*", "#", text, flags=re.M)
    # Strip xrdb '!' comments so cpp does not choke on apostrophes inside comments.
    cleaned = "\n".join(
        line for line in text.splitlines() if not line.lstrip().startswith("!")
    ) + "\n"
    cpp = shutil.which("cpp")
    if not cpp:
        raise RuntimeError("cpp not found in PATH")
    res = subprocess.run(
        [cpp, "-P", "-traditional-cpp", f"-DWIDTH={width}"],
        input=cleaned,
        text=True,
        capture_output=True,
        check=True,
    )
    parsed: dict[str, str] = {}
    for raw in res.stdout.splitlines():
        line = raw.strip()
        if not line or line.startswith("!"):
            continue
        if ":" not in line:
            continue
        key, val = line.split(":", 1)
        parsed[key.strip()] = val.strip()
    return parsed


def check_resource_file(path: Path, require_xterm: bool) -> None:
    branches = (
        ("high-res", 1920, "10"),
        ("med-res", 1024, "9"),
        ("low-res", 640, "8"),
    )
    for label, width, expect_size in branches:
        kv = preprocess_width(path, width)
        for forbidden in FORBIDDEN_KEYS:
            if forbidden in kv:
                raise AssertionError(
                    f"{path.name} ({label}, WIDTH={width}): forbidden legacy key "
                    f"{forbidden!r} = {kv[forbidden]!r}"
                )
        for k, v in kv.items():
            if "-dt-interface system-" in v:
                raise AssertionError(
                    f"{path.name} ({label}): legacy core XLFD system font in {k}: {v}"
                )
        for res in UI_TABLES:
            if kv.get(res) != "variable":
                raise AssertionError(f"{path.name} ({label}): {res} != 'variable' (got {kv.get(res)!r})")
            if kv.get(f"{res}.variable.fontType") != "FONT_IS_XFT":
                raise AssertionError(f"{path.name} ({label}): {res}.variable.fontType != FONT_IS_XFT")
            if kv.get(f"{res}.variable.fontName") != "sans-serif":
                raise AssertionError(f"{path.name} ({label}): {res}.variable.fontName != sans-serif")
            if kv.get(f"{res}.variable.fontSize") != expect_size:
                raise AssertionError(
                    f"{path.name} ({label}): {res}.variable.fontSize != {expect_size} "
                    f"(got {kv.get(f'{res}.variable.fontSize')!r})"
                )
        for res in MONO_TABLES:
            if kv.get(res) != "fixed":
                raise AssertionError(f"{path.name} ({label}): {res} != 'fixed' (got {kv.get(res)!r})")
            if kv.get(f"{res}.fixed.fontType") != "FONT_IS_XFT":
                raise AssertionError(f"{path.name} ({label}): {res}.fixed.fontType != FONT_IS_XFT")
            if kv.get(f"{res}.fixed.fontName") != "monospace":
                raise AssertionError(f"{path.name} ({label}): {res}.fixed.fontName != monospace")
            if kv.get(f"{res}.fixed.fontSize") != expect_size:
                raise AssertionError(
                    f"{path.name} ({label}): {res}.fixed.fontSize != {expect_size} "
                    f"(got {kv.get(f'{res}.fixed.fontSize')!r})"
                )
        if not kv.get("*Font"):
            raise AssertionError(f"{path.name} ({label}): missing legacy *Font fallback")
        if require_xterm and not kv.get("xterm*Font"):
            raise AssertionError(f"{path.name} ({label}): missing legacy xterm*Font")


def run_xvfb_motif_check(sys_resources: Path) -> None:
    if not shutil.which("Xvfb") or not shutil.which("xrdb"):
        print("NOTE: Xvfb or xrdb unavailable; skipping live Motif Xft probe")
        return

    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))

    with tempfile.TemporaryDirectory(prefix="dtsession-xft-res-", dir=os.environ.get("TMPDIR")) as td:
        work = Path(td)
        src = work / "probe.c"
        exe = work / "probe"
        src.write_text(PROBE_C, encoding="utf-8")
        compile_res = subprocess.run(
            cc + ["-O1", "-g"] + cppflags + [str(src), "-o", str(exe)]
            + ldflags + ["-lXm", "-lXt", "-lXft", "-lX11"],
            capture_output=True,
            text=True,
        )
        if compile_res.returncode != 0:
            print("NOTE: could not link Motif Xft probe; skipping live Xvfb check:")
            sys.stderr.write(compile_res.stderr)
            return

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(
            ["Xvfb", "-displayfd", str(wfd), "-noreset", "-screen", "0", "1600x1200x24", "-nolisten", "tcp"],
            pass_fds=(wfd,),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            env = dict(os.environ, DISPLAY=display)
            heights: dict[int, dict[str, int]] = {}
            for dpi in (96, 144):
                subprocess.run(
                    ["xrdb", "-load", str(sys_resources)],
                    env=env,
                    check=True,
                )
                subprocess.run(
                    ["xrdb", "-merge"],
                    input=f"Xft.dpi: {dpi}\n",
                    text=True,
                    env=env,
                    check=True,
                )
                out = subprocess.run(
                    [str(exe)],
                    env=env,
                    capture_output=True,
                    text=True,
                    timeout=30,
                )
                if out.returncode != 0:
                    sys.stderr.write(out.stderr)
                    raise AssertionError(f"Motif Xft probe failed at {dpi} DPI")
                parsed = {}
                for line in out.stdout.splitlines():
                    m = re.match(r"^(\S+)\s+height=(\d+)$", line.strip())
                    if m:
                        parsed[m.group(1)] = int(m.group(2))
                heights[dpi] = parsed
            for widget in ("XmLabel", "XmPushButton", "XmText", "XmTextField"):
                h96 = heights[96][widget]
                h144 = heights[144][widget]
                if h144 <= h96:
                    raise AssertionError(
                        f"{widget} did not scale with Xft.dpi: 96 DPI={h96}px, 144 DPI={h144}px"
                    )
            print(
                "PASS: live Motif Xft probe verified XmFONT_IS_XFT and DPI scaling "
                f"(96 DPI={heights[96]}, 144 DPI={heights[144]})"
            )
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


def main() -> int:
    builddir = Path(os.environ.get("DTSESSION_BUILDDIR", ".")).resolve()
    checked = []

    for name, require_xterm in (("sys.resources", True), ("sys.font", False)):
        built = builddir / name
        src = SRCDIR / f"{name}.src"
        if built.exists():
            check_resource_file(built, require_xterm=require_xterm)
            checked.append(str(built))
        check_resource_file(src, require_xterm=require_xterm)
        checked.append(str(src))

    built_sys_res = builddir / "sys.resources"
    if built_sys_res.exists():
        run_xvfb_motif_check(built_sys_res)

    print(f"PASS: Xft session resources verified ({len(checked)} files checked across 3 resolution branches)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
