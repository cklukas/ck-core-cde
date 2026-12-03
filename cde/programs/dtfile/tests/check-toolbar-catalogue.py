#!/usr/bin/env python3
"""Check the File Manager toolbar catalogue (Toolbar.c) against its icons,
message catalogue, rules, dispatch and app-defaults, then run the
toolkit-free sensitivity rules (ToolbarRules.h) in check-toolbar-rules.c."""
import argparse
import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
src = here.parent
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--icon-dir", type=Path, default=src.parent / "icons" / "toolbar",
                help="toolbar icon tree with <N>x<N>/<name>.png (default: the source tree's)")
icons = ap.parse_args().icon_dir
cc = shlex.split(os.environ.get("CC", "cc"))
failures = []


def fail(msg):
    failures.append(msg)
    print("FAIL", msg)


toolbar_c = (src / "Toolbar.c").read_text()
rules_h = (src / "ToolbarRules.h").read_text()
msg = (src / "dtfile.msg").read_text()
appdefaults = (src / "Dtfile").read_text()

# -- catalogue table -------------------------------------------------------
table = toolbar_c[toolbar_c.index("static const DtfileToolbarDef tb_defs[] = {"):]
table = table[:table.index("};")]
entry_re = re.compile(
    r'\{\s*"([^"]+)",\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]+)",\s*'
    r'(TB_GROUP_\w+),\s*(DtTOOLBAR_\w+),\s*(NULL|"[^"]*"),\s*(TB_CMD_\w+)\s*\}')
entries = entry_re.findall(table)
if len(entries) != table.count('{ "'):
    fail("could not parse every catalogue entry")
ids = [e[0] for e in entries]
if len(ids) != 25:
    fail(f"expected 25 catalogue items, found {len(ids)}")
if len(set(ids)) != len(ids):
    fail("duplicate catalogue ids")
for ident, label, tip, icon, group, kind, radio, cmd in entries:
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_.-]{0,62}", ident):
        fail(f"invalid id {ident}")
    if ident in ("separator", "space"):
        fail(f"reserved id {ident} in the catalogue")
    if not label or label[0] != label[0].upper():
        fail(f"{ident}: label {label!r} is not Title Case")
    if not tip[:1].isupper() or " " not in tip or tip.endswith("."):
        fail(f"{ident}: tooltip {tip!r} is not a sentence without a full stop")
    if (kind == "DtTOOLBAR_RADIO") != (radio != "NULL"):
        fail(f"{ident}: radio group and kind disagree")
    for size in (16, 24, 32, 48):
        png = icons / f"{size}x{size}" / f"{icon}.png"
        if not png.is_file():
            fail(f"{ident}: missing icon {png.relative_to(icons)}")
    if not re.search(r"case\s+%s\s*:" % cmd, toolbar_c):
        fail(f"{ident}: {cmd} is not dispatched in toolbar_activate")
    if f'"{ident}"' not in rules_h:
        fail(f"{ident}: no rule in ToolbarRules.h")

# -- default layout --------------------------------------------------------
layout_src = toolbar_c[toolbar_c.index("tb_default_layout[] = {"):]
layout_src = layout_src[:layout_src.index("};")]
layout = []
for tok in re.findall(r'"([^"]+)"|(DtTOOLBAR_SEPARATOR|DtTOOLBAR_FLEXIBLE_SPACE)', layout_src):
    layout.append(tok[0] or {"DtTOOLBAR_SEPARATOR": "separator",
                             "DtTOOLBAR_FLEXIBLE_SPACE": "space"}[tok[1]])
expected_layout = ["navBack", "navForward", "navUp", "navHome", "separator",
                   "newFolder", "separator", "cut", "copy", "paste", "rename",
                   "moveToTrash", "separator", "viewIcons", "viewList", "space",
                   "search", "openTerminal"]
if layout != expected_layout:
    fail(f"default layout is {layout}")
for ident in layout:
    if ident not in ids and ident not in ("separator", "space"):
        fail(f"default layout names unknown id {ident}")
m = re.search(r"Dtfile\.toolbar\.browser\.defaultItems:\s*(.*)", appdefaults)
if not m or [s.strip() for s in m.group(1).split(",")] != expected_layout:
    fail("Dtfile documents a different default layout")
m = re.search(r"Item ids:(.*?), plus", appdefaults, re.S)
documented = re.findall(r"[A-Za-z]+", m.group(1).replace("!#", "")) if m else []
if documented != ids:
    fail("Dtfile lists different item ids than the catalogue")

# -- message catalogue set 43 ----------------------------------------------
set43 = msg[msg.index("$set 43"):]
set43 = set43[:set43.index("\n$set ", 1)]
messages = dict((int(n), t) for n, t in re.findall(r"^(\d+) (.*)$", set43, re.M))
for k, (ident, label, tip, *_rest) in enumerate(entries, 1):
    if messages.get(2 * k - 1) != label:
        fail(f"{ident}: dtfile.msg 43/{2 * k - 1} is {messages.get(2 * k - 1)!r}, not {label!r}")
    if messages.get(2 * k) != tip:
        fail(f"{ident}: dtfile.msg 43/{2 * k} differs from the tooltip")
for n, text in ((51, "Navigation"), (52, "Organize"), (53, "View"), (54, "Tools"),
                (55, "File Manager"), (56, "Undo: %s (Ctrl+Z)")):
    if messages.get(n) != text:
        fail(f"dtfile.msg 43/{n} is {messages.get(n)!r}, want {text!r}")
    if f'"{text}"' not in toolbar_c:
        fail(f"Toolbar.c lacks the in-code default {text!r}")

# -- shortcuts: tooltips, app-defaults and the window key handler agree ----
tips = {e[0]: e[2] for e in entries}
if "Shift+F4" not in tips["openTerminal"] or \
        not re.search(r"openTerminal\.accelerator:\s*Shift<Key>F4", appdefaults):
    fail("Open Terminal is not on Shift+F4")
if re.search(r"openTerminal\.accelerator:.*Ctrl<Key>t", appdefaults):
    fail("Open Terminal still takes Ctrl+T from New Tab")
if not re.search(r"showHiddenObjects\.acceleratorText:\s*Ctrl\+H", appdefaults) or \
        re.search(r"showHiddenObjects\.accelerator:", appdefaults):
    fail("Show Hidden Objects must show Ctrl+H (handled by the key handler)")
if re.search(r"fileMenu\.find\.accelerator", appdefaults):
    fail("File > Find... still claims Ctrl+F")
ergo = (src / "BrowserErgonomics.c").read_text()
for ident, key in (("newTab", "XK_t"), ("search", "XK_f"), ("showHidden", "XK_h"),
                   ("rename", "XK_F2"), ("goLocation", "XK_l"), ("cut", "XK_x"),
                   ("paste", "XK_v"), ("undo", "XK_z")):
    if key not in ergo:
        fail(f"{ident}: the key handler does not handle {key}")

# -- the old navigation buttons are gone --------------------------------------
for path in sorted(src.glob("*.[ch]")):
    text = path.read_text(errors="replace")
    for stale in ("nav_box", "nav_back_btn", "dtfile_select_toolbar_px", "TabBackBtnCB"):
        if stale in text:
            fail(f"{path.name} still refers to {stale}")

# -- rules ----------------------------------------------------------------------
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    exe = os.path.join(d, "check-toolbar-rules")
    cmd = cc + ["-O2", "-Wall", "-Wextra", "-Werror", str(here / "check-toolbar-rules.c"), "-o", exe]
    subprocess.run(cmd, check=True)
    r = subprocess.run([exe])
    if r.returncode != 0:
        fail("check-toolbar-rules failed")

if failures:
    print(f"{len(failures)} toolbar catalogue check(s) failed")
    sys.exit(1)
print(f"toolbar catalogue: {len(ids)} items, {len(layout)} default entries, all checks passed")
