#!/usr/bin/env python3
"""Checks for the Print Manager toolbar (UI/DtToolbarState.C, DtToolbarUI.C).

- Builds tests/check-toolbar-state.C with UI/DtToolbarState.C and runs it:
  availability per window kind, sensitivity per selection, job owners.
- Static catalogue checks: ids are unique and valid, the default layout uses
  only catalogue ids (plus separator/space), every icon exists in each size
  of programs/icons/toolbar, and every message DtToolbarUI.C uses is defined
  in dtprintinfo.msg.src.
- Wiring: the selection reaches the toolbar, View has Refresh and the shared
  toolbar entries, and the -edit window gets no toolbar.
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
app = here.parent
# CK_TOOLBAR_ICON_DIR (the library's icon override) points at another tree.
icons = Path(os.environ.get("CK_TOOLBAR_ICON_DIR") or app.parent / "icons" / "toolbar")
failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


cxx = shlex.split(os.environ.get("CXX", "").strip() or "c++")
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    exe = os.path.join(d, "check-toolbar-state")
    cmd = cxx + ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-I", str(app / "UI"),
                 str(here / "check-toolbar-state.C"), str(app / "UI" / "DtToolbarState.C"),
                 "-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit("FAIL: check-toolbar-state does not build")
    r = subprocess.run([exe], capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    check(r.returncode == 0, "check-toolbar-state failed")
    dump = subprocess.run([exe, "--dump"], capture_output=True, text=True, check=True).stdout

items = [l.split()[1:] for l in dump.splitlines() if l.startswith("item ")]
layout = [l.split()[1] for l in dump.splitlines() if l.startswith("layout ")]
ids = [i for i, _ in items]

check(len(ids) == len(set(ids)), f"duplicate ids: {ids}")
for i in ids:
    check(re.fullmatch(r"[A-Za-z][A-Za-z0-9_.-]{0,62}", i) is not None, f"invalid id {i}")
    check(i not in ("separator", "space"), f"reserved id {i}")
for entry in layout:
    check(entry in ids or entry in ("separator", "space"), f"layout entry {entry} unknown")
check(layout and layout[0] not in ("separator", "space"), "layout starts with a separator")
check(len([e for e in layout if e not in ("separator", "space")]) ==
      len(set(e for e in layout if e not in ("separator", "space"))), "layout repeats an id")
for i, icon in items:
    for size in ("16x16", "24x24", "32x32", "48x48"):
        check((icons / size / f"{icon}.png").is_file(), f"{i}: icon {size}/{icon}.png missing")

ui = (app / "UI" / "DtToolbarUI.C").read_text(encoding="utf-8")
msgs = set(re.findall(r"^(\w+)\s+\"", (app / "dtprintinfo.msg.src").read_text(encoding="utf-8"), re.M))
used = set(re.findall(r"MESSAGE\((\w+)\)", ui))
for m in sorted(used):
    check(m in msgs, f"message {m} used by DtToolbarUI.C is not in dtprintinfo.msg.src")
check(len(re.findall(r"MESSAGE\(Toolbar\w+TipL\)", ui)) == len(ids), "one tooltip per item")
check(len(re.findall(r"MESSAGE\(Toolbar(?!Group)\w+(?<!Tip)L\)", ui)) == len(ids), "one label per item")

work = (app / "UI" / "DtWorkArea.C").read_text(encoding="utf-8")
check("ToolbarSelection(" in work, "DtWorkArea::NotifySelected does not update the toolbar")
check("DtTOOLBAR_MENU_SHOW_TOOLBAR" in ui and "DtTOOLBAR_MENU_CUSTOMIZE" in ui,
      "View menu lacks Show Toolbar / Customize Toolbar")
check("RefreshChoiceL" in ui, "Refresh has no menu item")
check("CONFIG_PRINTERS" in ui, "the Desktop Printers window must not get a toolbar")
dtapp = (app / "UI" / "DtApp.C").read_text(encoding="utf-8")
check("DtPrintToolbar::Create(" in dtapp, "DtApp does not create the toolbar")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print(f"check-toolbar-catalogue: ok ({len(ids)} items, {len(layout)} layout entries)")
