#!/usr/bin/env python3
"""Static check of the Text Editor toolbar catalogue (padToolbar.c).

Reads the pad_entries table and pad_default_layout from padToolbar.c and
asserts that
  - ids are unique, valid DtToolbar ids and not reserved;
  - the default layout uses only catalogue ids, separators and spaces,
    has no command twice and no leading/trailing/adjacent separators;
  - every icon exists in programs/icons/toolbar at 16, 24, 32 and 48 px;
  - message numbers are unique and set 16 of dtpad.msg carries exactly
    the in-code label and tooltip for each of them;
  - the commented defaultItems resource in the Dtpad app-defaults file
    matches the compiled default layout.

Usage: check-toolbar-catalogue.py [dtpad source dir]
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


def c_string(s):
    return s.encode().decode("unicode_escape")


def parse_entries(src):
    body = re.search(r"pad_entries\[\]\s*=\s*\{(.*?)\n\};", src, re.S)
    if not body:
        raise SystemExit("FAIL: pad_entries table not found")
    entries = []
    pat = re.compile(
        r'\{\s*"([^"]*)"\s*,\s*(\d+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*'
        r'"((?:[^"\\]|\\.)*)"\s*,\s*"([^"]*)"\s*,\s*(\d+)\s*,\s*'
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
    body = re.search(r"pad_default_layout\[\]\s*=\s*\{(.*?)\};", src, re.S)
    if not body:
        raise SystemExit("FAIL: pad_default_layout not found")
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
        mm = re.match(r'^(\d+)\s+"((?:[^"\\]|\\.)*)"\s*$', line)
        if mm:
            out[int(mm.group(1))] = c_string(mm.group(2))
    return out


def main():
    srcdir = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent.parent).resolve()
    icondir = Path(os.environ.get("CK_TOOLBAR_ICON_DIR") or srcdir.parent / "icons" / "toolbar")
    src = (srcdir / "padToolbar.c").read_text()
    errors = []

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

    msgs = []
    for e in entries:
        msgs += [e["msg"], e["msg"] + 1]
        if e["kind"] not in ("DtTOOLBAR_PUSH", "DtTOOLBAR_TOGGLE"):
            errors.append(f"{e['id']}: unexpected kind {e['kind']}")
        if not e["label"] or len(e["label"]) > 20:
            errors.append(f"{e['id']}: label {e['label']!r} empty or too long")
        if not e["tooltip"] or e["tooltip"][0].islower():
            errors.append(f"{e['id']}: tooltip must be a sentence")
        for s in SIZES:
            p = icondir / f"{s}x{s}" / f"{e['icon']}.png"
            if not p.is_file():
                errors.append(f"{e['id']}: icon {p} missing")
    if len(msgs) != len(set(msgs)):
        errors.append("message numbers of labels/tooltips overlap")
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

    msg_set = parse_msg_set((srcdir / "dtpad.msg").read_text(errors="replace"), 16)
    if msg_set is None:
        errors.append("dtpad.msg has no $set 16")
    else:
        for e in entries:
            for num, text in ((e["msg"], e["label"]), (e["msg"] + 1, e["tooltip"])):
                if msg_set.get(num) != text:
                    errors.append(f"dtpad.msg 16/{num} is {msg_set.get(num)!r}, code says {text!r}")
        groups = re.search(r"group_text\[\]\s*=\s*\{(.*?)\};", src, re.S)
        for g, text in enumerate(re.findall(r'"([^"]*)"', groups.group(1) if groups else "")):
            if msg_set.get(40 + g) != text:
                errors.append(f"dtpad.msg 16/{40 + g} is {msg_set.get(40 + g)!r}, code says {text!r}")
        if msg_set.get(50) != "Text Editor":
            errors.append("dtpad.msg 16/50 must name the Text Editor")

    ad = (srcdir / "Dtpad").read_text(errors="replace")
    m = re.search(r"^!?Dtpad\.toolbar\.editor\.defaultItems:\s*(.*)$", ad, re.M)
    if not m:
        errors.append("Dtpad app-defaults lack the toolbar defaultItems example")
    elif [x.strip() for x in m.group(1).split(",")] != layout:
        errors.append("Dtpad defaultItems example differs from pad_default_layout")

    for e in errors:
        print("FAIL:", e)
    if errors:
        return 1
    print(f"PASS: dtpad toolbar catalogue ({len(entries)} items, "
          f"{len(layout)} default layout entries)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
