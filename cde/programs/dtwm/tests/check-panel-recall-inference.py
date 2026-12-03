#!/usr/bin/env python3
"""Check which Front Panel launchers recall a running client instead of starting another.

FpControlPushRecall() in WmFP.c decides this for both the X11 dtwm Front Panel
and the Wayland dtwm-panel.  An explicit PUSH_RECALL in the control wins.  Without
one, an icon control recalls the program its push action starts when the action,
followed through MAP actions, is a COMMAND whose EXEC_STRING is a bare program;
ToolTalk actions and commands with arguments (help volumes, status tabs, dialogs)
are left to the application.

The helper block is extracted verbatim from WmFP.c (the working tree, or another
revision with --source-revision REV) and compiled with a stand-in action database
holding the default actions the Front Panel uses.

Default: the test must pass.
With --source-revision REV: negative control; REV must FAIL the same test.
"""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[3]
relative = "cde/programs/dtwm/WmFP.c"

ap = argparse.ArgumentParser()
ap.add_argument("--source-revision", help="git revision of WmFP.c to use as a negative control")
ap.add_argument("--worktree", type=Path, default=root)
args = ap.parse_args()

if args.source_revision:
    text = subprocess.run(["git", "-C", str(args.worktree), "show",
                           f"{args.source_revision}:{relative}"],
                          check=True, capture_output=True, text=True).stdout
    label = args.source_revision
else:
    text = (args.worktree / relative).read_text()
    label = "working tree"

start_anchor = "#define FP_INFER_CACHE_SIZE"
end_anchor = "\n/************************************************************************\n *\n *  PushRecallRegister\n"


def negative(msg):
    if args.source_revision:
        print(f"negative control ({label}): fails as expected\n{msg}")
        sys.exit(0)
    sys.exit(f"FAIL ({label}): {msg}")


if text.count(start_anchor) != 1 or end_anchor not in text:
    negative("push recall inference helper not found in WmFP.c")
start = text.index(start_anchor)
production = text[start:text.index(end_anchor, start)]

PROLOGUE = r"""
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define nullptr NULL
typedef int Boolean;
typedef unsigned int Cardinal;
#define True 1
#define False 0
static char *XtMalloc(Cardinal n) { return malloc(n); }
static char *XtNewString(const char *s) { return strdup(s); }

/* Action database stand-in: records are NAME + field/value pairs. */
typedef int DtShmBoson;
typedef struct { DtShmBoson recordName; int index; } DtDtsMMRecord;
typedef struct { int recordCount; DtDtsMMRecord *recordList; } DtDtsMMDatabase;
#define _DtACTION_NAME "ACTION"
#define _DtACTION_TYPE "TYPE"
#define _DtACTION_MAP "MAP"
#define _DtACTION_COMMAND "COMMAND"
#define _DtACTION_MAP_ACTION "MAP_ACTION"
#define _DtACTION_EXEC_STRING "EXEC_STRING"
#define _DtACTION_ARG_COUNT "ARG_COUNT"

typedef struct { const char *name; const char *fields[12]; } FakeAction;
static const FakeAction g_actions[] = {
    { "Dtcm", { "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dtcm" } },
    { "Dtstyle", { "ARG_COUNT", "0", "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dtstyle" } },
    { "Dticon", { "ARG_COUNT", "0", "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dticon" } },
    { "Dticon", { "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dticon -file \"%(File)Arg_1%\"" } },
    { "DtPrint", { "ARG_TYPE", "*", "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dtaction Print \"%(File)Arg_1%\"" } },
    { "DtPrint", { "ARG_COUNT", "0", "TYPE", "MAP", "MAP_ACTION", "Dtprintinfo" } },
    { "Dtprintinfo", { "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dtprintinfo" } },
    { "Terminal", { "TYPE", "MAP", "MAP_ACTION", "Dtterm" } },
    { "Dtterm", { "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dtterm" } },
    { "Dtmail", { "TYPE", "TT_MSG" } },
    { "DtfileHome", { "ARG_COUNT", "0", "TYPE", "TT_MSG" } },
    { "CkPower", { "ARG_COUNT", "0", "TYPE", "COMMAND", "EXEC_STRING", "ck-status --tab power" } },
    { "FPHelp", { "ARG_COUNT", "0", "TYPE", "COMMAND", "EXEC_STRING", "/usr/dt/bin/dthelpview -helpVolume FPanel" } },
    { "Shell", { "TYPE", "COMMAND", "EXEC_STRING", "sh -c 'exec foo'" } },
    { "Loop1", { "TYPE", "MAP", "MAP_ACTION", "Loop2" } },
    { "Loop2", { "TYPE", "MAP", "MAP_ACTION", "Loop1" } },
};
#define NACT ((int)(sizeof g_actions / sizeof g_actions[0]))
static DtDtsMMRecord g_records[NACT];
static DtDtsMMDatabase g_db = { NACT, g_records };
static const char *g_names[64];
static int g_nnames;
static DtShmBoson _DtDtsMMStringToBoson(const char *s)
{
    for (int i = 0; i < g_nnames; i++) if (!strcmp(g_names[i], s)) return i + 1;
    return 0;
}
static DtDtsMMDatabase *_DtDtsMMGet(const char *n) { (void)n; return &g_db; }
static void *_DtDtsMMGetPtr(void *p) { return p; }
static const char *_DtDtsMMGetFieldByName(DtDtsMMRecord *rec, const char *f)
{
    const FakeAction *a = &g_actions[rec->index];
    for (int i = 0; i + 1 < 12 && a->fields[i]; i += 2)
        if (!strcmp(a->fields[i], f)) return a->fields[i + 1];
    return NULL;
}

/* Control records */
enum { CONTROL_TYPE, CONTROL_PUSH_RECALL, CONTROL_CLIENT_NAME, CONTROL_LABEL, CONTROL_PUSH_ACTION, NFIELDS };
enum { CONTROL_ICON = 1, CONTROL_DATE = 2 };
typedef struct { Boolean use_default; char *string_value; void *parsed_value; } ElementValue;
typedef struct { ElementValue *element_values; } ControlData;
typedef struct { char *action_name; char *action_label; void *aap; int count; } PanelActionData;
"""

BODY = r"""
static int failures;

static void check(const char *name, int type, int recall /* -1 unset */, const char *client,
                  const char *action, int expect, const char *expect_client)
{
    ElementValue ev[NFIELDS];
    memset(ev, 0, sizeof ev);
    for (int i = 0; i < NFIELDS; i++) ev[i].use_default = True;
    PanelActionData pa = { (char *)action, NULL, NULL, 0 };
    ev[CONTROL_TYPE].parsed_value = (void *)(intptr_t)type;
    ev[CONTROL_TYPE].use_default = False;
    if (recall >= 0) { ev[CONTROL_PUSH_RECALL].parsed_value = (void *)(intptr_t)recall; ev[CONTROL_PUSH_RECALL].use_default = False; }
    if (client) { ev[CONTROL_CLIENT_NAME].parsed_value = (void *)client; ev[CONTROL_CLIENT_NAME].use_default = False; }
    ev[CONTROL_LABEL].parsed_value = (void *)name;
    ev[CONTROL_PUSH_ACTION].parsed_value = action ? &pa : NULL;
    ControlData cd = { ev };
    char *got = NULL;
    Boolean r = FpControlPushRecall(&cd, &got);
    int ok = (r == expect) && (!expect || (got && !strcmp(got, expect_client)));
    if (ok) printf("ok: %-34s %s\n", name, r ? got : "(starts the action)");
    else {
        fprintf(stderr, "FAIL %s: got %s/%s, expected %s/%s\n", name, r ? "recall" : "launch",
                got ? got : "-", expect ? "recall" : "launch", expect_client ? expect_client : "-");
        failures++;
    }
}

int main(void)
{
    for (int i = 0; i < NACT; i++) {
        DtShmBoson b = 0;
        for (int j = 0; j < g_nnames; j++) if (!strcmp(g_names[j], g_actions[i].name)) b = j + 1;
        if (!b) { g_names[g_nnames++] = g_actions[i].name; b = g_nnames; }
        g_records[i].recordName = b;
        g_records[i].index = i;
    }
    check("Calendar (explicit recall)", CONTROL_DATE, 1, "dtcm", "Dtcm", 1, "dtcm");
    check("Style Manager (inferred)", CONTROL_ICON, -1, NULL, "Dtstyle", 1, "dtstyle");
    check("Icon Editor (0-arg record chosen)", CONTROL_ICON, -1, NULL, "Dticon", 1, "dticon");
    check("Printer (MAP to Dtprintinfo)", CONTROL_ICON, -1, NULL, "DtPrint", 1, "dtprintinfo");
    check("Terminal (explicit PUSH_RECALL False)", CONTROL_ICON, 0, NULL, "Terminal", 0, NULL);
    check("Terminal without the opt-out", CONTROL_ICON, -1, NULL, "Terminal", 1, "dtterm");
    check("Mail (explicit False, ToolTalk)", CONTROL_ICON, 0, "dtmail", "Dtmail", 0, NULL);
    check("Text Editor (explicit dtpad)", CONTROL_ICON, 1, "dtpad", "TextEditor", 1, "dtpad");
    check("Home (ToolTalk, left to dtfile)", CONTROL_ICON, -1, NULL, "DtfileHome", 0, NULL);
    check("Power (command with arguments)", CONTROL_ICON, -1, NULL, "CkPower", 0, NULL);
    check("Front Panel Help (help volume)", CONTROL_ICON, -1, NULL, "FPHelp", 0, NULL);
    check("Shell command", CONTROL_ICON, -1, NULL, "Shell", 0, NULL);
    check("MAP loop", CONTROL_ICON, -1, NULL, "Loop1", 0, NULL);
    check("Unknown action", CONTROL_ICON, -1, NULL, "NoSuchAction", 0, NULL);
    check("Date control without setting", CONTROL_DATE, -1, NULL, "Dtcm", 0, NULL);
    return failures ? 1 : 0;
}
"""

cc = shlex.split(os.environ.get("CC", "cc"))
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    src, binary = Path(d) / "panel-recall-inference.c", Path(d) / "panel-recall-inference"
    src.write_text(PROLOGUE + "\n" + production + "\n" + BODY)
    built = subprocess.run(cc + ["-std=gnu2x", "-Wall", "-Wno-unused-function", "-g",
                                 str(src), "-o", str(binary)], capture_output=True, text=True)
    if built.returncode:
        sys.stderr.write(built.stderr)
        negative("helper does not compile")
    run = subprocess.run([str(binary)], capture_output=True, text=True)

sys.stdout.write(run.stdout)
if args.source_revision:
    if run.returncode == 0:
        print(f"NEGATIVE CONTROL FAILED: {label} passed the test", file=sys.stderr)
        sys.exit(1)
    print(f"negative control ({label}): fails as expected\n{run.stderr.strip()[:400]}")
else:
    if run.returncode:
        sys.stderr.write(run.stderr)
        print(f"FAIL ({label}): exit {run.returncode}", file=sys.stderr)
        sys.exit(1)
    print(f"PASS ({label})")
