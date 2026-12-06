#!/usr/bin/env python3
"""Static check of Calendar's toolbar catalogue (toolbar.c).

Checks, without building or running dtcm:
  - catalogue ids are unique, valid settings-file ids and not reserved;
  - every item has a label, a tooltip and an icon that exists in every
    size of programs/icons/toolbar;
  - message numbers are unique and the English text in dtcm.msg set 3
    matches the defaults compiled into toolbar.c;
  - every command of the catalogue is dispatched in tb_activate;
  - the default layout uses only catalogue ids, the reserved separator and
    space, has no duplicate commands and no separator at either end;
  - the example layout in the app-defaults files equals the default layout;
  - no source still uses the widgets of the old hand-built toolbar.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DTCM = os.path.dirname(HERE)
CDE = os.path.abspath(os.path.join(DTCM, "..", "..", ".."))
# The source tree's icons, or the runtime override when it is set (for a
# tree whose icon directory is not current).
ICONS = os.environ.get("CK_TOOLBAR_ICON_DIR") or os.path.join(
    CDE, "programs", "icons", "toolbar")
ID_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_.-]{0,62}$")
RESERVED = {"separator", "space"}

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def c_string_args(text):
    """Split a C argument list on top-level commas, joining adjacent
    string literals."""
    args, cur, depth, i = [], "", 0, 0
    while i < len(text):
        ch = text[i]
        if ch == '"':
            j = i + 1
            while text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            cur += text[i:j + 1]
            i = j + 1
            continue
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
        else:
            cur += ch
        i += 1
    if cur.strip():
        args.append(cur.strip())
    return args


def literal(arg):
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', arg)
    return "".join(parts)


def main():
    src = open(os.path.join(DTCM, "toolbar.c"), encoding="utf-8").read()

    # --- catalogue table -------------------------------------------------
    table = src[src.index("static const TbDef tb_defs[] = {"):]
    table = table[:table.index("\n};")]
    items = []
    for m in re.finditer(r"TB_ITEM\(", table):
        start = m.end()
        depth, j = 1, start
        while depth:
            if table[j] == '"':
                j += 1
                while table[j] != '"':
                    j += 2 if table[j] == "\\" else 1
            elif table[j] == "(":
                depth += 1
            elif table[j] == ")":
                depth -= 1
            j += 1
        a = c_string_args(table[start:j - 1])
        check(len(a) == 10, "TB_ITEM with %d arguments: %s" % (len(a), a[:1]))
        if len(a) != 10:
            continue
        items.append({
            "id": literal(a[0]), "label_msg": int(a[1]), "label": literal(a[2]),
            "tip_msg": int(a[3]), "tip": literal(a[4]), "icon": literal(a[5]),
            "group": a[6], "kind": a[7], "flags": a[8], "cmd": a[9],
        })
    check(len(items) >= 15, "catalogue has only %d items" % len(items))

    ids = [it["id"] for it in items]
    check(len(ids) == len(set(ids)), "duplicate catalogue ids")
    msgs = []
    for it in items:
        check(ID_RE.match(it["id"]) is not None, "invalid id %r" % it["id"])
        check(it["id"] not in RESERVED, "reserved id %r used" % it["id"])
        check(it["label"] and it["tip"], "%s: empty label or tooltip" % it["id"])
        check(it["kind"].startswith("DtTOOLBAR_"), "%s: bad kind" % it["id"])
        msgs += [it["label_msg"], it["tip_msg"]]
        for size in (16, 24, 32, 48):
            path = os.path.join(ICONS, "%dx%d" % (size, size), it["icon"] + ".png")
            check(os.path.isfile(path), "%s: icon %s missing at %d px"
                  % (it["id"], it["icon"], size))
    check(len(msgs) == len(set(msgs)), "duplicate message numbers")

    # --- every command is dispatched ---------------------------------
    act = src[src.index("tb_activate(DtToolbarCallbackStruct"):]
    act = act[:act.index("\n}\n")]
    cmds = [it["cmd"] for it in items]
    check(len(cmds) == len(set(cmds)), "two items share a command")
    for cmd in cmds:
        check(("case %s:" % cmd) in act or ("case %s: {" % cmd) in act,
              "command %s is not dispatched in tb_activate" % cmd)

    radio = [it["id"] for it in items if it["kind"] == "DtTOOLBAR_RADIO"]
    check(radio == ["viewDay", "viewWorkWeek", "viewWeek", "viewMonth", "viewYear", "viewAgenda"],
          "unexpected radio items %s" % radio)
    for rid in radio:
        check(('dtcm_toolbar_sync_view(c, "%s")' % rid) in "".join(
            open(os.path.join(DTCM, f), encoding="utf-8").read()
            for f in ("dayglance.c", "weekglance.c", "monthglance.c",
                      "yearglance.c", "agenda_ui.c")),
              "view %s is never synchronised from its view code" % rid)

    # --- default layout ------------------------------------------------
    lay = src[src.index("tb_default_layout[] = {"):]
    lay = lay[lay.index("{") + 1:lay.index("};")]
    layout = []
    for tok in c_string_args(lay):
        if tok == "nullptr":
            break
        if tok == "DtTOOLBAR_SEPARATOR":
            layout.append("separator")
        elif tok == "DtTOOLBAR_FLEXIBLE_SPACE":
            layout.append("space")
        else:
            layout.append(literal(tok))
    for lid in layout:
        check(lid in RESERVED or lid in ids, "layout id %r not in catalogue" % lid)
    cmds_in_layout = [x for x in layout if x not in RESERVED]
    check(len(cmds_in_layout) == len(set(cmds_in_layout)), "duplicate layout ids")
    check(layout and layout[0] != "separator" and layout[-1] != "separator",
          "layout starts or ends with a separator")
    check(layout == ["newAppointment", "newTodo", "separator", "goPrevious",
                     "goToday", "goNext", "space", "viewDay", "viewWorkWeek",
                     "viewWeek", "viewMonth", "viewYear", "viewAgenda", "space",
                     "find", "print"], "default layout differs from the approved one")

    for ad, app in (("Dtcm.ad", "Dtcm"), ("DtCalendar.ad", "DtCalendar")):
        text = open(os.path.join(DTCM, ad), encoding="latin-1").read()
        m = re.search(r"^! %s\.toolbar\.main\.defaultItems: (.*)$" % app, text, re.M)
        check(m is not None, "%s: no defaultItems example" % ad)
        if m:
            check([x.strip() for x in m.group(1).split(",")] == layout,
                  "%s: defaultItems example differs from the default layout" % ad)
        check("labelPixmap" not in text, "%s: old toolbar pixmap resources" % ad)

    # --- message catalogue -------------------------------------------
    cat = open(os.path.join(DTCM, "dtcm.msg"), encoding="latin-1").read()
    set3 = cat[cat.index("$set 3"):]
    nxt = re.search(r"^\$set\s", set3[6:], re.M)
    if nxt:
        set3 = set3[:6 + nxt.start()]
    entries = {int(n): t for n, t in
               re.findall(r'^(\d+)\s+"((?:[^"\\]|\\.)*)"\s*$', set3, re.M)}
    for it in items:
        check(entries.get(it["label_msg"]) == it["label"],
              "dtcm.msg 3/%d differs from %r" % (it["label_msg"], it["label"]))
        check(entries.get(it["tip_msg"]) == it["tip"],
              "dtcm.msg 3/%d differs from %r" % (it["tip_msg"], it["tip"]))
    for n, text in re.findall(r'\{ (\d+), "([^"]*)" \}', src):
        check(entries.get(int(n)) == text, "dtcm.msg 3/%s differs from %r" % (n, text))
    check(entries.get(100) == "Calendar", "dtcm.msg 3/100 (toolbar title) missing")

    # --- the old toolbar widgets are gone ------------------------------
    old = re.compile(r"->(day|week|month|year|agenda)_scope\b|->appt_btn\b|"
                     r"->todo_btn\b|->radio\b|center_today_button|make_buttons")
    for f in sorted(os.listdir(DTCM)):
        if f.endswith((".c", ".h")):
            for n, line in enumerate(open(os.path.join(DTCM, f),
                                          encoding="latin-1"), 1):
                check(not old.search(line), "%s:%d still uses the old toolbar: %s"
                      % (f, n, line.strip()))

    if failures:
        for f in failures:
            print("FAIL  " + f)
        return 1
    print("ok    toolbar-catalogue (%d items, %d layout entries)"
          % (len(items), len(layout)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
