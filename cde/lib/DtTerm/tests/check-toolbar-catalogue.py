#!/usr/bin/env python3
"""Static checks of the dtterm toolbar catalogue (TermView/TermViewToolbar.c).

- item ids are unique, valid and not the reserved layout ids;
- the default layout uses only catalogue ids, separators and spaces;
- every icon exists in programs/icons/toolbar at 16, 24, 32 and 48 px;
- every message the toolbar fetches exists in dtterm.msg set 8 with the
  same English text as the in-code default;
- the catalogue is hidden by default and its commands run through the menu
  code (TermViewMenu.c), so no command exists only on the toolbar;
- the toolbar toggle sits in the Options menu next to Scroll Bar.
"""
from pathlib import Path
import re
import sys

here = Path(__file__).resolve().parent
dtterm_lib = here.parent
cde = dtterm_lib.parent.parent
tb_src = (dtterm_lib / "TermView" / "TermViewToolbar.c").read_text(encoding="utf-8")
menu_src = (dtterm_lib / "TermView" / "TermViewMenu.c").read_text(encoding="utf-8")
msg_src = (cde / "programs" / "dtterm" / "dtterm.msg").read_text(encoding="utf-8")
icon_root = cde / "programs" / "icons" / "toolbar"

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


# --- items -------------------------------------------------------------
MSG = r'GETMESSAGE\(NL_SETN_ViewMenu,\s*\d+,\s*"[^"]*"\)'
items = re.findall(r'ITEM\("([^"]+)",\s*' + MSG + r',\s*' + MSG + r',\s*'
                   r'"([^"]+)",\s*' + MSG + r',\s*([^,]+),\s*([A-Za-z_]+)\);',
                   tb_src)
ids = [i[0] for i in items]
check(len(items) >= 8, f"expected at least 8 ITEM entries, found {len(items)}")
check(len(ids) == len(set(ids)), f"duplicate ids: {ids}")
array = re.search(r"static DtToolbarItem items\[(\d+)\];", tb_src)
check(array is not None and int(array.group(1)) >= len(items),
      "items[] is smaller than the number of ITEM entries")
for i in ids:
    check(re.fullmatch(r"[A-Za-z][A-Za-z0-9_.-]{0,62}", i) is not None, f"invalid id {i}")
    check(i not in ("separator", "space"), f"reserved id {i}")

# --- default layout ------------------------------------------------------
m = re.search(r"static const char \*const layout\[\] = \{(.*?)\};", tb_src, re.S)
check(m is not None, "default layout not found")
layout = []
if m:
    for tok in re.findall(r'"([^"]+)"|(DtTOOLBAR_SEPARATOR|DtTOOLBAR_FLEXIBLE_SPACE)', m.group(1)):
        layout.append(tok[0] or {"DtTOOLBAR_SEPARATOR": "separator",
                                 "DtTOOLBAR_FLEXIBLE_SPACE": "space"}[tok[1]])
check(layout == ["newWindow", "separator", "copy", "paste", "separator",
                 "fontSmaller", "fontLarger", "space", "terminalOptions",
                 "globalOptions"], f"unexpected default layout {layout}")
for i in layout:
    check(i in ids or i in ("separator", "space"), f"layout id {i} not in the catalogue")

# --- icons -----------------------------------------------------------------
for _id, icon, _flags, _cmd in items:
    for size in (16, 24, 32, 48):
        p = icon_root / f"{size}x{size}" / f"{icon}.png"
        check(p.is_file(), f"missing icon {p.relative_to(cde)}")

# --- font steps repeat while held -------------------------------------------
flags = {i[0]: i[2].strip() for i in items}
check(flags.get("fontSmaller") == "DtTOOLBAR_AUTOREPEAT", "fontSmaller must autorepeat")
check(flags.get("fontLarger") == "DtTOOLBAR_AUTOREPEAT", "fontLarger must autorepeat")

# --- commands go through the menu code ---------------------------------------
cmds = {i[0]: i[3] for i in items}
menu_cases = {
    "_DtTermViewCmdNewWindow": "cloneCallback",
    "_DtTermViewCmdCopy": "copyClipboardCallback",
    "_DtTermViewCmdPaste": "pasteClipboardCallback",
    "_DtTermViewCmdSoftReset": "softResetCallback",
    "_DtTermViewCmdTerminalOptions": "terminalOptionsCallback",
    "_DtTermViewCmdGlobalOptions": "globalOptionsCallback",
}
run = re.search(r"\n_DtTermViewMenuRunCommand\n\(.*?\n\}\n", menu_src, re.S)
check(run is not None, "_DtTermViewMenuRunCommand not found")
for item_id, cmd in cmds.items():
    if cmd in ("TB_FONT_SMALLER", "TB_FONT_LARGER"):
        continue
    check(cmd in menu_cases, f"{item_id}: unknown command {cmd}")
    if run and cmd in menu_cases:
        case = re.search(r"case %s:(.*?)break;" % cmd, run.group(0), re.S)
        check(case is not None and menu_cases[cmd] in case.group(1),
              f"{item_id}: {cmd} does not call {menu_cases[cmd]}")
    # the menu item using the same callback must exist
    if cmd in menu_cases:
        check(re.search(r"nullptr, nullptr, %s, nullptr\)" % menu_cases[cmd], menu_src)
              or re.search(r"\n\s*%s, nullptr\);" % menu_cases[cmd], menu_src),
              f"{item_id}: no menu item calls {menu_cases[cmd]}")
check("fontChangeCallback(w, (XtPointer) (long) i1, (XtPointer) &cbs)" in menu_src,
      "font steps must go through fontChangeCallback and save the choice")

# --- hidden by default, options toggle -------------------------------------------
check("DtTOOLBAR_HIDDEN_BY_DEFAULT" in tb_src, "the terminal toolbar must be hidden by default")
check('DtToolbarCatalogCreate(shell, "dtterm", "terminal"' in tb_src,
      "catalogue must be dtterm/terminal")
opt = menu_src.find("scrollBarToggleCallback, nullptr);\n\n\t/* \"Toolbar\"")
check(opt >= 0, "Options > Toolbar toggle must follow the Scroll Bar toggle")
check("DtToolbarCreateShowToggle(cat, pulldown[pc]" in menu_src,
      "Options > Toolbar must use the shared show toggle")

# --- messages ---------------------------------------------------------------
set8 = re.search(r"^\$set 8\n(.*?)^\$set 9", msg_src, re.S | re.M)
check(set8 is not None, "dtterm.msg set 8 not found")
catalog = {}
if set8:
    for line in set8.group(1).splitlines():
        mm = re.match(r"^(\d+) (.*)$", line)
        if mm:
            catalog[int(mm.group(1))] = mm.group(2)
used = re.findall(r'GETMESSAGE\(NL_SETN_ViewMenu,\s*(\d+),\s*\n?\s*"([^"]*)"\)', tb_src + menu_src)
seen = {}
for num, text in used:
    num = int(num)
    if num < 100:
        continue
    check(seen.setdefault(num, text) == text, f"message {num} used with two texts")
    check(catalog.get(num) == text, f"dtterm.msg set 8 message {num}: {catalog.get(num)!r} != {text!r}")
check(len(seen) >= 23, f"expected messages 100-122, found {sorted(seen)}")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print(f"PASS: dtterm toolbar catalogue ({len(ids)} items, {len(layout)} layout entries, "
      f"{len(seen)} messages)")
