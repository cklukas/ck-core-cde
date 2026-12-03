#!/usr/bin/env python3
"""Static and unit checks of the Mailer's toolbar catalogues.

* MailToolbar.C: ids are valid, unique, not reserved, and the two
  catalogues do not share ids (they share ~/.dt/toolbars/dtmail.conf);
  default layouts use only catalogue ids and are already normalised;
  every icon exists in each size under programs/icons/toolbar; the
  message numbers are unique and DtMail.msg set 28 holds the same texts.
* RoamMenuWindow.C / SendMsgDialog.C: every item has a dispatch path.
* MailToolbarImport.h: the one-time ~/.mailrc toolbarcommands import,
  compiled with the sanitizers.
"""

import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
dtmail = here.parent / "dtmail"
icons = here.parents[1] / "icons" / "toolbar"

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def ok(name):
    print(f"ok    {name}")


src = (dtmail / "MailToolbar.C").read_text(encoding="utf-8")


def section(start, end):
    i = src.index(start)
    return src[i:src.index(end, i)]


ITEM_RE = re.compile(
    r'DTMAIL_TB_ITEM\("([^"]+)", (\d+), "([^"]*)", (\d+), "([^"]*)", '
    r'"([^"]+)", (\w+), (DtTOOLBAR_\w+), ([\w|]+)\)')


def items_of(text):
    return [dict(id=m[0], lm=int(m[1]), label=m[2], tm=int(m[3]), tip=m[4],
                 icon=m[5], group=m[6], kind=m[7], flags=m[8])
            for m in ITEM_RE.findall(text)]


def layout_of(text):
    out = []
    for tok in re.findall(r'"([^"]+)"|(DtTOOLBAR_SEPARATOR)|(DtTOOLBAR_FLEXIBLE_SPACE)', text):
        out.append(tok[0] or ("separator" if tok[1] else "space"))
    return out


main_items = items_of(section("main_specs[] = {", "};"))
compose_items = items_of(section("compose_specs[] = {", "};"))
main_layout = layout_of(section("main_layout[] = {", "};"))
compose_layout = layout_of(section("compose_layout[] = {", "};"))

check(len(main_items) == 20, f"main catalogue has {len(main_items)} items, expected 20")
check(len(compose_items) == 11, f"compose catalogue has {len(compose_items)} items, expected 11")

ID_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_.-]{0,62}$")
for name, items in (("main", main_items), ("compose", compose_items)):
    ids = [it["id"] for it in items]
    check(len(ids) == len(set(ids)), f"{name}: duplicate ids")
    for it in items:
        check(ID_RE.match(it["id"]) is not None, f"{name}: invalid id {it['id']}")
        check(it["id"] not in ("separator", "space"), f"{name}: reserved id {it['id']}")
        check(it["label"] and it["tip"], f"{name}: {it['id']} lacks label or tooltip")
        check(it["label"][0].isupper(), f"{name}: label of {it['id']} not Title Case")
check(not ({i["id"] for i in main_items} & {i["id"] for i in compose_items}),
      "main and compose catalogues share ids")
ok("catalogue-ids")


def check_layout(name, layout, items):
    ids = {it["id"] for it in items}
    seen = set()
    prev = None
    for i, e in enumerate(layout):
        if e in ("separator", "space"):
            check(i not in (0, len(layout) - 1) or e == "space",
                  f"{name}: layout starts or ends with a separator")
            check(not (e == "separator" and prev in ("separator", "space")),
                  f"{name}: separator next to separator/space at {i}")
        else:
            check(e in ids, f"{name}: layout id {e} not in catalogue")
            check(e not in seen, f"{name}: layout repeats {e}")
            seen.add(e)
        prev = e


check_layout("main", main_layout, main_items)
check_layout("compose", compose_layout, compose_items)
check(main_layout == ["compose", "getMail", "separator", "reply", "replyAll",
                      "forward", "separator", "archive", "star", "junk",
                      "delete", "separator", "moveTo", "space", "search"],
      f"main default layout changed: {main_layout}")
check(compose_layout == ["composeSend", "composeAttach", "separator",
                         "composeUndo", "composeCut", "composeCopy",
                         "composePaste", "separator", "composeFindChange",
                         "composeSpell", "separator", "composeTemplates"],
      f"compose default layout changed: {compose_layout}")
ok("default-layouts")

for it in main_items + compose_items:
    for size in (16, 24, 32, 48):
        p = icons / f"{size}x{size}" / f"{it['icon']}.png"
        check(p.is_file(), f"icon missing: {p}")
ok("icons-exist")

# Message catalogue set 28 matches the in-code defaults.
texts = {}
for m in re.finditer(r'\{ (\d+), "([^"]*)" \}', src):
    texts.setdefault(int(m.group(1)), []).append(m.group(2))
for it in main_items + compose_items:
    texts.setdefault(it["lm"], []).append(it["label"])
    texts.setdefault(it["tm"], []).append(it["tip"])
dups = {k: v for k, v in texts.items() if len(v) > 1}
check(not dups, f"message numbers used twice: {dups}")

msg = (dtmail / "DtMail.msg").read_text(encoding="latin-1")
set28 = {}
cur = None
for line in msg.splitlines():
    m = re.match(r"^\$set\s+(\d+)", line)
    if m:
        cur = int(m.group(1))
        continue
    m = re.match(r'^(\d+)\s+"(.*)"\s*$', line)
    if m and cur == 28:
        set28[int(m.group(1))] = m.group(2)
for k, v in texts.items():
    check(set28.get(k) == v[0], f"DtMail.msg set 28 #{k}: {set28.get(k)!r} != {v[0]!r}")
check(set(set28) == set(texts), "DtMail.msg set 28 has extra or missing numbers")
hdr = (dtmail / "MailToolbar.h").read_text(encoding="utf-8")
check("DTMAIL_TOOLBAR_MSG_SET  28" in hdr, "MailToolbar.h does not use set 28")
ok("message-catalogue")

# Every item reaches a command.
rmw = (dtmail / "RoamMenuWindow.C").read_text(encoding="latin-1")
smd = (dtmail / "SendMsgDialog.C").read_text(encoding="latin-1")
cmd_start = rmw.index("dtmail_toolbar_cmd_ids[] = {")
cmd_ids = re.findall(r'"(\w+)"', rmw[cmd_start:rmw.index("};", cmd_start)])
act = rmw[rmw.index("RoamMenuWindow::toolbarActivate("):rmw.index("RoamMenuWindow::toolbarUpdate(")]
for it in main_items:
    i = it["id"]
    if it["kind"] == "DtTOOLBAR_MENU":
        check(f'"{i}"' in src, f"main: menu item {i} has no menu proc")
        continue
    check(i in cmd_ids or f'"{i}"' in act, f"main: {i} is not dispatched")
    if i in cmd_ids:
        check(f'strcmp(id, "{i}") == 0) return _' in rmw, f"main: {i} has no Cmd mapping")
cact = smd[smd.index("SendMsgDialog::createToolbarCmdInterfaces()"):
           smd.index("SendMsgDialog::toolbarUpdate()")]
for it in compose_items:
    i = it["id"]
    if it["kind"] == "DtTOOLBAR_MENU":
        check(f'"{i}"' in src, f"compose: menu item {i} has no menu proc")
        continue
    check(f'"{i}"' in cact, f"compose: {i} is not dispatched")
check("_toolbar_cis[i]->setGate(has_sel)" in rmw, "reply items are not gated on the selection")
ok("dispatch")


# ~/.mailrc import, compiled with the sanitizers.
def sanitize_list():
    cxx = shlex.split(os.environ.get("CXX", "c++"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        srcf, exe = os.path.join(d, "p.cc"), os.path.join(d, "p")
        Path(srcf).write_text("int main() { return 0; }\n")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cxx + [f"-fsanitize={s}", srcf, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return None


TEST = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "MailToolbarImport.h"

static int same(const char **got, int n, const char *const *want)
{
    int i = 0;
    for (; want[i]; i++)
        if (i >= n || strcmp(got[i], want[i]) != 0) return 0;
    return i == n;
}

int main(void)
{
    const char *out[16];
    int n;

    n = dtmail_toolbar_import_commands(
        "compose reply replyall bogus forward separator delete undelete print", out, 16);
    static const char *const a[] = { "compose", "reply", "replyAll", "forward",
        "separator", "delete", "undelete", "print", NULL };
    assert(same(out, n, a));

    n = dtmail_toolbar_import_commands(" \"Next,Previous\";REPLY:reply ", out, 16);
    static const char *const b[] = { "nextMessage", "previousMessage", "reply", NULL };
    assert(same(out, n, b));

    n = dtmail_toolbar_import_commands("separator separator delete separator separator", out, 16);
    static const char *const c[] = { "delete", NULL };
    assert(same(out, n, c));

    assert(dtmail_toolbar_import_commands("", out, 16) == 0);
    assert(dtmail_toolbar_import_commands("bogus", out, 16) == 0);
    assert(dtmail_toolbar_import_commands(NULL, out, 16) == 0);
    assert(dtmail_toolbar_import_commands("reply forward delete", out, 2) == 2);

    char longword[200];
    memset(longword, 'x', sizeof(longword) - 1);
    longword[sizeof(longword) - 1] = '\0';
    assert(dtmail_toolbar_import_commands(longword, out, 16) == 0);
    assert(dtmail_toolbar_import_name("ReplyAll") != NULL);
    assert(dtmail_toolbar_import_name("replyal") == NULL);
    puts("ok    mailrc-import");
    return 0;
}
"""

san = sanitize_list()
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    t = Path(d) / "t.cc"
    t.write_text(TEST)
    exe = Path(d) / "t"
    cmd = shlex.split(os.environ.get("CXX", "c++")) + [
        "-std=c++11", "-Wall", "-Wextra", "-Werror", "-g", f"-I{dtmail}", str(t), "-o", str(exe)]
    if san:
        cmd[1:1] = [f"-fsanitize={san}", "-fno-sanitize-recover=all"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        failures.append("import test does not compile:\n" + r.stderr)
    else:
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        if r.returncode != 0:
            failures.append("import test failed:\n" + r.stderr)

if failures:
    for f in failures:
        print("FAIL  " + f)
    sys.exit(1)
print("check-toolbar-catalogue: all checks passed")
