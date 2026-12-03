#!/usr/bin/env python3
"""Static check of the Icon Editor toolbar catalogue (toolbar.c).

Reads the icon_entries table and icon_default_layout from toolbar.c and
asserts that
  - ids are unique, valid DtToolbar ids and not reserved;
  - kinds are known, only the Magnification menu button has no icon, and
    the output-format radio group has at least two members;
  - every push button is wired to a menu item (menu_item() in toolbar.c),
    so it shares that item's command and sensitivity;
  - the default layout uses only catalogue ids, separators and spaces,
    has no command twice and no leading/trailing/adjacent separators;
  - every icon exists in programs/icons/toolbar at 16, 24, 32 and 48 px;
    the icons of PENDING_ICONS may still be missing altogether (the button
    then shows its label), but one that exists must exist at every size;
  - message numbers are unique and set 20 of dticon.msg carries exactly
    the in-code label and tooltip of every item, every group heading and
    every GETSTR/GETXMSTR(20, ...) default used in the sources;
  - the commented defaultItems resource in the Dticon app-defaults file
    matches the compiled default layout.

Usage: check-toolbar-catalogue.py [dticon source dir]
CK_TOOLBAR_ICON_DIR, when set, replaces ../icons/toolbar as the icon tree
(the same override the toolbar library honours at run time).
"""
import os
import re
import sys
from pathlib import Path

ID_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_.-]{0,62}$")
RESERVED = {"separator", "space"}
SIZES = (16, 24, 32, 48)
KINDS = {"DtTOOLBAR_PUSH", "DtTOOLBAR_TOGGLE", "DtTOOLBAR_RADIO", "DtTOOLBAR_MENU"}
MSG_SET = 20

# Icons drawn for the Icon Editor's catalogue-only and new items.  Until
# they are in the icon tree the buttons fall back to their labels.
PENDING_ICONS = {
    "view-grid", "object-rotate-left", "object-rotate-right",
    "object-flip-horizontal", "object-flip-vertical", "transform-scale",
    "image-resize", "crosshairs", "crosshairs-delete",
    "applets-screenshooter", "image-x-xpixmap", "image-x-xbitmap",
}


def c_string(s):
    return s.encode().decode("unicode_escape")


def parse_entries(src):
    body = re.search(r"icon_entries\[\]\s*=\s*\{(.*?)\n\};", src, re.S)
    if not body:
        raise SystemExit("FAIL: icon_entries table not found")
    entries = []
    pat = re.compile(
        r'\{\s*"([^"]*)"\s*,\s*(\d+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*'
        r'"((?:[^"\\]|\\.)*)"\s*,\s*(?:"([^"]*)"|NULL)\s*,\s*(\d+)\s*,\s*'
        r'(DtTOOLBAR_[A-Z]+)\s*,\s*(CMD_[A-Z_]+)\s*\}', re.S)
    for m in pat.finditer(body.group(1)):
        entries.append({
            "id": m.group(1), "msg": int(m.group(2)),
            "label": c_string(m.group(3)), "tooltip": c_string(m.group(4)),
            "icon": m.group(5), "group": int(m.group(6)),
            "kind": m.group(7), "cmd": m.group(8),
        })
    n_rows = body.group(1).count('{ "')
    if n_rows != len(entries):
        raise SystemExit(f"FAIL: parsed {len(entries)} of {n_rows} catalogue rows")
    return entries


def parse_layout(src):
    body = re.search(r"icon_default_layout\[\]\s*=\s*\{(.*?)\};", src, re.S)
    if not body:
        raise SystemExit("FAIL: icon_default_layout not found")
    out = []
    for tok in re.findall(r'"[^"]*"|DtTOOLBAR_SEPARATOR|DtTOOLBAR_FLEXIBLE_SPACE|NULL',
                          body.group(1)):
        if tok == "NULL":
            break
        if tok == "DtTOOLBAR_SEPARATOR":
            out.append("separator")
        elif tok == "DtTOOLBAR_FLEXIBLE_SPACE":
            out.append("space")
        else:
            out.append(tok.strip('"'))
    return out


def parse_msg_set(msg_text, set_no):
    m = re.search(r"^\$set %d\b(.*?)(?=^\$set |\Z)" % set_no, msg_text, re.S | re.M)
    if not m:
        return None
    out = {}
    for line in m.group(1).splitlines():
        mm = re.match(r'^(\d+)\s+(.*?)\s*$', line)
        if mm:
            out[int(mm.group(1))] = c_string(mm.group(2))
    return out


def main():
    srcdir = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent.parent).resolve()
    icondir = Path(os.environ.get("CK_TOOLBAR_ICON_DIR") or srcdir.parent / "icons" / "toolbar")
    src = (srcdir / "toolbar.c").read_text()
    errors = []
    pending_missing = []

    entries = parse_entries(src)
    layout = parse_layout(src)
    ids = [e["id"] for e in entries]

    if len(entries) < 10:
        errors.append(f"only {len(entries)} catalogue entries parsed")
    seen = set()
    for i in ids:
        if not ID_RE.match(i):
            errors.append(f"invalid id {i!r}")
        if i in RESERVED:
            errors.append(f"reserved id {i!r} in catalogue")
        if i in seen:
            errors.append(f"duplicate id {i!r}")
        seen.add(i)

    menu_fn = re.search(r"\nmenu_item\(int cmd\)\s*\{(.*?)\n\}", src, re.S)
    wired = set(re.findall(r"case (CMD_[A-Z_]+):\s*return \w+;", menu_fn.group(1))) \
        if menu_fn else set()
    if not menu_fn:
        errors.append("menu_item() not found in toolbar.c")

    msgs = []
    radio = []
    for e in entries:
        msgs += [e["msg"], e["msg"] + 1]
        if e["kind"] not in KINDS:
            errors.append(f"{e['id']}: unexpected kind {e['kind']}")
        if e["kind"] == "DtTOOLBAR_RADIO":
            radio.append(e["id"])
        if e["kind"] == "DtTOOLBAR_PUSH" and e["cmd"] not in wired:
            errors.append(f"{e['id']}: {e['cmd']} has no menu item in menu_item()")
        if not e["label"] or len(e["label"]) > 20:
            errors.append(f"{e['id']}: label {e['label']!r} empty or too long")
        if not e["tooltip"] or e["tooltip"][0].islower():
            errors.append(f"{e['id']}: tooltip must be a sentence")
        if e["icon"] is None:
            if e["kind"] != "DtTOOLBAR_MENU":
                errors.append(f"{e['id']}: only the menu button may go without an icon")
            continue
        have = [s for s in SIZES
                if (icondir / f"{s}x{s}" / f"{e['icon']}.png").is_file()]
        if not have and e["icon"] in PENDING_ICONS:
            pending_missing.append(e["icon"])
            continue
        for s in SIZES:
            if s not in have:
                errors.append(f"{e['id']}: icon {icondir}/{s}x{s}/{e['icon']}.png missing")
    if len(radio) == 1:
        errors.append(f"radio group with a single member: {radio}")
    if len(msgs) != len(set(msgs)):
        errors.append("message numbers of labels/tooltips overlap")
    if max(msgs) >= 80:
        errors.append("label/tooltip messages run into the group headings (80..)")
    if len({e["cmd"] for e in entries}) != len(entries):
        errors.append("two catalogue entries share one command")

    if not layout:
        errors.append("empty default layout")
    used = set()
    prev = None
    for n, item in enumerate(layout):
        if item not in RESERVED and item not in seen:
            errors.append(f"default layout names unknown id {item!r}")
        if item not in RESERVED:
            if item in used:
                errors.append(f"default layout repeats {item!r}")
            used.add(item)
        if item == "separator" and (n == 0 or n == len(layout) - 1 or prev in RESERVED):
            errors.append(f"misplaced separator at position {n}")
        prev = item

    msg_set = parse_msg_set((srcdir / "dticon.msg").read_text(errors="replace"), MSG_SET)
    if msg_set is None:
        errors.append(f"dticon.msg has no $set {MSG_SET}")
    else:
        for e in entries:
            for num, text in ((e["msg"], e["label"]), (e["msg"] + 1, e["tooltip"])):
                if msg_set.get(num) != text:
                    errors.append(f"dticon.msg {MSG_SET}/{num} is {msg_set.get(num)!r}, "
                                  f"code says {text!r}")
        groups = re.search(r"group_text\[\]\s*=\s*\{(.*?)\};", src, re.S)
        group_names = re.findall(r'"([^"]*)"', groups.group(1) if groups else "")
        if len(group_names) <= max(e["group"] for e in entries):
            errors.append("an entry names a group heading that does not exist")
        for g, text in enumerate(group_names):
            if msg_set.get(80 + g) != text:
                errors.append(f"dticon.msg {MSG_SET}/{80 + g} is {msg_set.get(80 + g)!r}, "
                              f"code says {text!r}")
        # Every other use of the set in the sources (title, menu items,
        # mnemonics, accelerator texts) carries the catalogue text as default.
        calls = 0
        for path in sorted(srcdir.glob("*.c")):
            for m in re.finditer(r'GET(?:XM)?STR\s*\(\s*%d\s*,\s*(\d+)\s*,\s*"((?:[^"\\]|\\.)*)"'
                                 % MSG_SET, path.read_text(errors="replace")):
                calls += 1
                num, text = int(m.group(1)), c_string(m.group(2))
                if msg_set.get(num) != text:
                    errors.append(f"{path.name}: message {MSG_SET}/{num} default {text!r} "
                                  f"differs from dticon.msg {msg_set.get(num)!r}")
        if calls < 8:
            errors.append(f"only {calls} GETSTR({MSG_SET}, ...) uses found")
        if msg_set.get(90) != "Icon Editor":
            errors.append(f"dticon.msg {MSG_SET}/90 must name the Icon Editor")

    ad = (srcdir / "Dticon").read_text(errors="replace")
    m = re.search(r"^!?Dticon\.toolbar\.editor\.defaultItems:\s*(.*)$", ad, re.M)
    if not m:
        errors.append("Dticon app-defaults lack the toolbar defaultItems example")
    elif [x.strip() for x in m.group(1).split(",")] != layout:
        errors.append("Dticon defaultItems example differs from icon_default_layout")
    if re.search(r"^Dticon\*editMenu\.selectAll\.accelerator", ad, re.M):
        errors.append("Select All must not take an accelerator (Ctrl+A is Save As)")

    for e in errors:
        print("FAIL:", e)
    if errors:
        return 1
    if pending_missing:
        print("NOTE: icons not drawn yet, buttons show their labels: "
              + ", ".join(sorted(set(pending_missing))))
    print(f"PASS: dticon toolbar catalogue ({len(entries)} items, "
          f"{len(layout)} default layout entries)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
