#!/usr/bin/env python3
"""Static check of the Information Manager's toolbar catalogues.

Reads Agents/InfoToolbar.hh and asserts, for the "booklist" and "reader"
catalogues:
  - ids are valid toolbar ids and unique within a catalogue;
  - every default-layout id is in its catalogue (or is a separator/space);
  - every icon exists in programs/icons/toolbar/<N>x<N>/ for 16, 24, 32, 48;
  - every label, tooltip and group message exists in Agents/Agent.msg with
    the same English text as the in-code default;
  - the helpcards of the old toolbar buttons are re-pathed to *toolbar.<id>;
  - no resource or source still names the removed "tool_bar" row.

Usage: check-toolbar-catalogue.py [AGENTS_SRCDIR]
"""
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
agents = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(here)
src = os.path.dirname(agents)
cde = os.path.abspath(os.path.join(src, "..", "..", "..", ".."))
icons = os.path.join(cde, "programs", "icons", "toolbar")

failures = []


def fail(msg):
    failures.append(msg)


hdr = open(os.path.join(agents, "InfoToolbar.hh")).read()
groups = {m.group(1): (int(m.group(2)), m.group(3)) for m in re.finditer(
    r'#define (INFO_TB_\w+)\s+(\d+),\s*"([^"]*)"', hdr)}


def c_strings(text):
    """Concatenate adjacent C string literals."""
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', text))


def specs(name):
    m = re.search(r'%s\[\] = \{(.*?)\n\};' % name, hdr, re.S)
    if not m:
        fail("table %s not found" % name)
        return []
    out = []
    for e in re.finditer(r'\{\s*"([^"]+)",\s*(\d+),\s*"([^"]*)",\s*(\d+),\s*'
                         r'((?:"(?:[^"\\]|\\.)*"\s*)+),\s*"([^"]+)",\s*'
                         r'(INFO_TB_\w+),\s*(DtTOOLBAR_\w+)\s*\}', m.group(1)):
        out.append(dict(id=e.group(1), label_msg=int(e.group(2)),
                        label=e.group(3), tip_msg=int(e.group(4)),
                        tip=c_strings(e.group(5)), icon=e.group(6),
                        group=e.group(7), kind=e.group(8)))
    n_entries = m.group(1).count('{ "')
    if n_entries != len(out):
        fail("%s: parsed %d of %d entries" % (name, len(out), n_entries))
    return out


def layout(name):
    m = re.search(r'%s\[\] = \{(.*?)\};' % name, hdr, re.S)
    if not m:
        fail("layout %s not found" % name)
        return []
    toks = re.findall(r'"([^"]+)"|(DtTOOLBAR_SEPARATOR|DtTOOLBAR_FLEXIBLE_SPACE|NULL)',
                      m.group(1))
    out = []
    for s, sym in toks:
        if s:
            out.append(s)
        elif sym == "DtTOOLBAR_SEPARATOR":
            out.append("separator")
        elif sym == "DtTOOLBAR_FLEXIBLE_SPACE":
            out.append("space")
        elif sym == "NULL":
            break
    return out


# Agent.msg: {set: {num: text}}
msgs = {}
cur = None
for line in open(os.path.join(agents, "Agent.msg"), encoding="latin-1"):
    m = re.match(r'\$set\s+(\w+)', line)
    if m:
        cur = msgs.setdefault(m.group(1), {})
        continue
    m = re.match(r'(\d+)\s+"(.*)"\s*$', line)
    if m and cur is not None:
        cur[int(m.group(1))] = m.group(2)


def check_msg(set_name, num, text, what):
    got = msgs.get(set_name, {}).get(num)
    if got is None:
        fail("%s: %s %d missing in Agent.msg" % (what, set_name, num))
    elif got != text:
        fail("%s: %s %d is %r, code default %r" % (what, set_name, num, got, text))


id_re = re.compile(r'^[A-Za-z][A-Za-z0-9_.-]{0,62}$')
expected = {"info_booklist": 8, "info_reader": 12}
for cat in ("info_booklist", "info_reader"):
    items = specs(cat + "_specs")
    ids = [i["id"] for i in items]
    if len(set(ids)) != len(ids):
        fail("%s: duplicate ids" % cat)
    for it in items:
        if not id_re.match(it["id"]) or it["id"] in ("separator", "space"):
            fail("%s: invalid id %r" % (cat, it["id"]))
        for px in (16, 24, 32, 48):
            p = os.path.join(icons, "%dx%d" % (px, px), it["icon"] + ".png")
            if not os.path.exists(p):
                fail("%s: icon %s missing at %d px" % (it["id"], it["icon"], px))
        check_msg("Set_AgentLabel", it["label_msg"], it["label"], it["id"] + " label")
        check_msg("Set_AgentQHelp", it["tip_msg"], it["tip"], it["id"] + " tooltip")
        if it["group"] not in groups:
            fail("%s: unknown group %s" % (it["id"], it["group"]))
        else:
            gnum, gtext = groups[it["group"]]
            check_msg("Set_AgentLabel", gnum, gtext, it["id"] + " group")
        if it["kind"] not in ("DtTOOLBAR_PUSH", "DtTOOLBAR_TOGGLE"):
            fail("%s: unexpected kind %s" % (it["id"], it["kind"]))
    lay = layout(cat + "_layout")
    cmds = [x for x in lay if x not in ("separator", "space")]
    for x in cmds:
        if x not in ids:
            fail("%s layout: %r not in catalogue" % (cat, x))
    if len(cmds) != expected[cat]:
        fail("%s layout has %d commands, expected %d" % (cat, len(cmds), expected[cat]))
    if lay and (lay[0] == "separator" or lay[-1] == "separator"):
        fail("%s layout starts or ends with a separator" % cat)

# The lock toggle is the only toggle and keeps its old id.
reader_ids = {i["id"]: i for i in specs("info_reader_specs")}
if reader_ids.get("lock", {}).get("kind") != "DtTOOLBAR_TOGGLE":
    fail("reader: lock must be a toggle")
for icon in ("object-locked", "object-unlocked"):
    if not os.path.exists(os.path.join(icons, "48x48", icon + ".png")):
        fail("icon %s missing" % icon)

# Help cards of the old reader buttons follow the new widget path.
help_res = open(os.path.join(src, "Help.res")).read()
for old in ("history_prev", "history_next", "section_prev", "section_next",
            "search_prev", "search_next", "print", "booklist",
            "graphical_map", "lock"):
    if not re.search(r'\*toolbar\.%s\.helpcard:' % old, help_res):
        fail("Help.res: no *toolbar.%s.helpcard" % old)

# Nothing may still name the removed tool_bar row.
for rel in ("Help.res", "Agents/LibraryAgent.res", "Agents/NodeWindowAgent.res",
            "Agents/LibraryAgentMotif.C", "Agents/NodeWindowAgentMotif.C"):
    text = open(os.path.join(src, rel), encoding="latin-1").read()
    if re.search(r'\btool_bar\b', text):
        fail("%s still names tool_bar" % rel)

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("check-toolbar-catalogue: booklist and reader catalogues OK")
