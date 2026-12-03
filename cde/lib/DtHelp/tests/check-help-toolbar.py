#!/usr/bin/env python3
"""Check the help dialog toolbar: catalogue, messages, icons and the rules
that decide which navigation commands apply.

* HelpToolbar.c: unique ids, a default layout that uses only catalogue ids
  (plus separator/space), and every icon present in each size of
  programs/icons/toolbar.
* Every TBMSG / _DTGETMESSAGE(12, ...) default string equals the matching
  line of DtHelp.msg set 12, so the catalogue and the code cannot drift.
* The old button column beside the topic tree is gone, and no code still
  sets the sensitivity of a btnBox* button (those fields are NULL now).
* Every toolbar item is also reachable from a menu.
* tests/check-help-toolbar.c compiles HelpNavI.h and checks its rules.
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
LIB = HERE.parent
# CK_TOOLBAR_ICON_DIR (the runtime override) may point at another copy of
# programs/icons/toolbar, e.g. in a build tree whose sources lag behind.
ICONS = Path(os.environ.get("CK_TOOLBAR_ICON_DIR") or
             LIB.parent.parent / "programs" / "icons" / "toolbar")

failures = []


def fail(msg):
    failures.append(msg)


toolbar_c = (LIB / "HelpToolbar.c").read_text(encoding="utf-8")
toolbar_h = (LIB / "HelpToolbarI.h").read_text(encoding="utf-8")
dialog_c = (LIB / "HelpDialog.c").read_text(encoding="utf-8")
patharea_c = (LIB / "PathArea.c").read_text(encoding="utf-8")
history_c = (LIB / "History.c").read_text(encoding="utf-8")
msg = (LIB / "DtHelp.msg").read_text(encoding="utf-8", errors="replace")

# --- catalogue ---------------------------------------------------------
defines = dict(re.findall(r'#define\s+(DtHELP_TB_\w+)\s+"([^"]+)"', toolbar_h))
items = re.findall(r'\.id\s*=\s*(DtHELP_TB_\w+),.*?\.icon\s*=\s*"([^"]+)"',
                   toolbar_c, re.S)
ids = [defines.get(sym) for sym, _ in items]
if len(items) != 8:
    fail(f"expected 8 catalogue items, found {len(items)}")
if None in ids:
    fail("catalogue uses an undefined DtHELP_TB_* id")
if len(set(ids)) != len(ids):
    fail(f"duplicate catalogue ids: {ids}")
for i in ids:
    if i and not re.fullmatch(r"[A-Za-z][A-Za-z0-9_.-]{0,62}", i):
        fail(f"invalid toolbar id {i!r}")

layout_src = re.search(r"tbDefaultLayout\[\]\s*=\s*\{(.*?)\};", toolbar_c, re.S)
layout = []
if not layout_src:
    fail("default layout not found")
else:
    for tok in re.findall(r"\b(DtHELP_TB_\w+|DtTOOLBAR_SEPARATOR|"
                          r"DtTOOLBAR_FLEXIBLE_SPACE)\b", layout_src.group(1)):
        layout.append({"DtTOOLBAR_SEPARATOR": "separator",
                       "DtTOOLBAR_FLEXIBLE_SPACE": "space"}.get(tok, defines.get(tok)))
expected_layout = ["backtrack", "homeTopic", "topLevel", "separator",
                   "history", "index", "space", "print"]
if layout != expected_layout:
    fail(f"default layout {layout} != {expected_layout}")
for i in layout:
    if i not in ("separator", "space") and i not in ids:
        fail(f"default layout uses unknown id {i!r}")

for _, icon in items:
    for size in ("16x16", "24x24", "32x32", "48x48"):
        if not (ICONS / size / f"{icon}.png").is_file():
            fail(f"icon {size}/{icon}.png missing")
    if not (ICONS / "scalable" / f"{icon}.svg").is_file():
        fail(f"icon scalable/{icon}.svg missing")

# --- message catalogue -------------------------------------------------
m = re.search(r"^\$set 12\b(.*?)^\$set ", msg, re.S | re.M)
set12 = {}
if not m:
    fail("DtHelp.msg has no set 12")
else:
    for line in m.group(1).splitlines():
        mm = re.match(r"^(\d+) (.*)$", line)
        if mm:
            set12[int(mm.group(1))] = mm.group(2)
uses = re.findall(r'TBMSG\((\d+),\s*"([^"]*)"\)', toolbar_c)
uses += re.findall(r'_DTGETMESSAGE\(12,\s*(\d+),\s*"([^"]*)"\)', dialog_c)
if len(uses) < 20:
    fail(f"expected at least 20 set-12 messages in the code, found {len(uses)}")
seen = {}
for n, text in uses:
    n = int(n)
    if set12.get(n) != text:
        fail(f"set 12 message {n}: code {text!r} != catalogue {set12.get(n)!r}")
    if n in seen and seen[n] != text:
        fail(f"set 12 message {n} used with two texts")
    seen[n] = text

# --- migration ---------------------------------------------------------
if "BtnBox" in re.sub(r"/\*.*?\*/", "", patharea_c, flags=re.S):
    fail("PathArea.c still creates the BtnBox button column")
for name, src in (("HelpDialog.c", dialog_c), ("History.c", history_c),
                  ("PathArea.c", patharea_c)):
    if re.search(r"XtSetSensitive\s*\([^;]*btnBox", src):
        fail(f"{name} still sets the sensitivity of a btnBox button")
if "XmATTACH_WIDGET" in re.search(r"tocFrame\s*=.*?;", patharea_c, re.S).group(0) and \
        "XmNrightAttachment, XmATTACH_FORM" not in patharea_c:
    fail("the topic tree frame no longer spans the full width")
if "_DtHelpToolbarCreate(hw)" not in dialog_c:
    fail("HelpDialog.c does not create the toolbar")
if "toolbarArea" not in dialog_c.split("_DtHelpDialogWidgetGeoMatrixCreate(", 2)[-1][:3000]:
    fail("the geometry matrix does not lay out the toolbar row")
if "DtToolbarCreateMenuEntries" not in dialog_c:
    fail("the View menu has no toolbar entries")

# Every item has a menu path (keyboard access).
menu_callbacks = {
    "back": "_DtHelpDisplayBackCB", "homeTopic": "DisplayTopLevelCB",
    "topLevel": "_DtHelpDisplayBrowserHomeCB", "history": "_DtHelpDisplayHistoryCB",
    "index": "_DtHelpDisplayIndexCB", "print": "DisplayPrintCB",
    "copy": "CopyTextCB", "newWindow": "_DtHelpDuplicateWindowCB",
}
menus = dialog_c.split("static Widget SetupHelpDialogMenus(", 2)[-1]
menus = menus.split("End SetupHelpDialogMenus", 1)[0]
for field, cb in menu_callbacks.items():
    if f"toolbarProcs.{field}" not in menus:
        fail(f"toolbar proc {field} not set")
    if not re.search(r"XmNactivateCallback,\s*\n?\s*" + re.escape(cb), menus):
        fail(f"no menu item runs {cb} (toolbar item {field})")

# --- label font -------------------------------------------------------
# The toolbar labels use the desktop UI font (*systemFont, else the CDE
# "system" interface font), not the help dialog's reading render table,
# which outside a Style Manager session is fixed-width.
create = toolbar_c.split("_DtHelpToolbarCreate(DtHelpDialogWidget hw)", 1)[-1]
if not re.search(r"XtSetArg\(args\[n\],\s*XmNbuttonRenderTable,\s*rt\)", create):
    fail("toolbar container does not get the UI font as buttonRenderTable")
if not re.search(r"DtToolbarCreate\([^;]*args,\s*n\)", create):
    fail("DtToolbarCreate does not receive the render table arguments")
if ".systemFont" not in toolbar_c or "dt-interface system-" not in toolbar_c:
    fail("toolbar font does not follow *systemFont / dt-interface system")

# --- navigation rules (C) ----------------------------------------------
cc = shlex.split(os.environ.get("CC", "cc"))
with tempfile.TemporaryDirectory(prefix="help-toolbar-",
                                 dir=os.environ.get("TMPDIR")) as work:
    exe = Path(work) / "check-help-toolbar"
    r = subprocess.run(cc + ["-std=gnu23", "-Wall", "-Wextra", "-Werror",
                             "-I", str(LIB), str(HERE / "check-help-toolbar.c"),
                             "-o", str(exe)], capture_output=True, text=True)
    if r.returncode != 0:
        fail("compiling check-help-toolbar.c failed:\n" + r.stderr)
    else:
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        if r.returncode != 0:
            fail("navigation rules:\n" + r.stderr)

if failures:
    for f in failures:
        print("FAIL:", f, file=sys.stderr)
    sys.exit(1)
print(f"check-help-toolbar: {len(ids)} items, {len(uses)} messages, layout ok")
