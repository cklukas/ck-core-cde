#!/usr/bin/env python3
"""Check that the Wayland Front Panel recalls a running client instead of starting another.

dtwm-wayland publishes the app IDs of its mapped windows in the root property
_DT_WAYLAND_CLIENT_IDS.  Over Xwayland the panel reads it as a STRING property;
without Xwayland (dtwm-wayland --no-xwayland, the default CDE Wayland session)
Motif's IPC client stores the copy it receives as UTF8_STRING.  A panel that asks
for STRING only gets the actual type and no data back, decides there is no
registry, and starts a second Calendar instead of restoring the minimized one.

F_Push_Recall() is extracted verbatim from wayland/WmFpWayland.c (the working
tree, or another revision with --source-revision REV) and compiled with C
stand-ins for Xlib that behave like a real server: XGetWindowProperty with a
requested type that differs from the stored one returns the stored type, format
and length but no data.  Each case checks whether the panel asks dtwm-wayland to
recall the client (f.recall_client) or falls back to running the action.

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
relative = "cde/programs/dtwm/wayland/WmFpWayland.c"

ap = argparse.ArgumentParser()
ap.add_argument("--source-revision", help="git revision of WmFpWayland.c to use as a negative control")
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

anchor = "Boolean F_Push_Recall(String args, ClientData *pCD, XEvent *event) {"
if text.count(anchor) != 1:
    sys.exit(f"anchor {anchor!r} found {text.count(anchor)} times in {relative}, expected 1")
start = text.index(anchor)
end = text.index("\n}\n", start) + 3
production = text[start:end]

PROLOGUE = r"""
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define nullptr NULL
typedef char *String;
typedef int Boolean;
typedef void *XtPointer;
typedef unsigned long Window, Atom;
typedef struct { int unused; } Display;
typedef struct _ClientData ClientData;
typedef union { int type; struct { int type; unsigned long serial; int send_event;
    Display *display; Window window; Atom message_type; int format;
    union { long l[5]; } data; } xclient; long pad[24]; } XEvent;
typedef struct { char *res_name, *res_class; } XClassHint;
typedef struct { int override_redirect; } XWindowAttributes;
typedef Boolean (*WmFunction)(String, ClientData *, XEvent *);
typedef struct { int ixReg; WmFunction wmFunc; void *pArgs; } WmPushRecallArg;
typedef struct { String pchResName; } WmFpPushRecallClientData, *WmFpPushRecallClientList;

#define True 1
#define False 0
#define None 0UL
#define Success 0
#define CurrentTime 0L
#define ClientMessage 33
#define AnyPropertyType 0UL
#define XA_STRING 31UL
#define SubstructureNotifyMask (1L << 19)
#define SubstructureRedirectMask (1L << 20)

static Display g_dpy;
static struct { Display *display; } wmGD = { &g_dpy };
static struct { void *shell; XtPointer push_recall_list; int push_recall_count; } panel;

/* Atoms: 31 is STRING; others are interned on demand. */
static const char *g_atom_names[16] = { 0 };
static int g_natoms;
static Atom XInternAtom(Display *d, const char *name, Boolean only_if_exists)
{
    (void)d;
    if (!strcmp(name, "STRING")) return XA_STRING;
    for (int i = 0; i < g_natoms; i++)
        if (!strcmp(g_atom_names[i], name)) return 100 + i;
    if (only_if_exists) return None;
    g_atom_names[g_natoms] = name;
    return 100 + g_natoms++;
}

/* The root property as Motif's in-process X server holds it. */
static Atom g_prop_type;
static const char *g_prop_data;
static unsigned long g_prop_len;
static int XGetWindowProperty(Display *d, Window w, Atom prop, long off, long len, Boolean del,
                              Atom req_type, Atom *act_type, int *act_fmt, unsigned long *nitems,
                              unsigned long *rem, unsigned char **data)
{
    (void)d; (void)w; (void)off; (void)len; (void)del;
    *data = NULL; *nitems = 0; *rem = 0;
    if (g_prop_type == None || prop != XInternAtom(&g_dpy, "_DT_WAYLAND_CLIENT_IDS", True)) {
        *act_type = None; *act_fmt = 0;
        return Success;
    }
    *act_type = g_prop_type; *act_fmt = 8;
    if (req_type != AnyPropertyType && req_type != g_prop_type) {
        *rem = g_prop_len;            /* type mismatch: no data, like a real server */
        return Success;
    }
    *data = malloc(g_prop_len + 1);
    memcpy(*data, g_prop_data, g_prop_len);
    (*data)[g_prop_len] = 0;
    *nitems = g_prop_len;
    return Success;
}
static int XFree(void *p) { free(p); return 0; }
static int XFlush(Display *d) { (void)d; return 0; }
static Window DefaultRootWindow(Display *d) { (void)d; return 1; }
static Boolean XtIsRealized(void *w) { (void)w; return False; }
static Window XtWindow(void *w) { (void)w; return 0; }
/* No X11 client windows: the in-process root of a --no-xwayland panel has none. */
static int XQueryTree(Display *d, Window w, Window *r, Window *p, Window **c, unsigned int *n)
{ (void)d; (void)w; *r = 1; *p = 0; *c = NULL; *n = 0; return 1; }
static int XGetClassHint(Display *d, Window w, XClassHint *h) { (void)d; (void)w; (void)h; return 0; }
static int XGetWindowAttributes(Display *d, Window w, XWindowAttributes *a) { (void)d; (void)w; (void)a; return 0; }
static bool window_has_managed_wm_state(Display *d, Window w, Atom a) { (void)d; (void)w; (void)a; return false; }
static int XSendEvent(Display *d, Window w, Boolean p, long m, XEvent *e)
{ (void)d; (void)w; (void)p; (void)m; (void)e; return 1; }

static char g_request[256];
static int g_requests, g_launches;
static void send_dt_wm_request(Display *d, const char *req)
{ (void)d; g_requests++; snprintf(g_request, sizeof g_request, "%s", req); }
static Boolean launch_action(String a, ClientData *c, XEvent *e)
{ (void)a; (void)c; (void)e; g_launches++; return True; }
"""

BODY = r"""
static int failures;

static void run_case(const char *name, Atom type, const char *ids, unsigned long len,
                     bool expect_recall)
{
    static WmFpPushRecallClientData list[1] = { { "dtcm" } };
    static int shell;
    panel.shell = &shell;
    panel.push_recall_list = list;
    panel.push_recall_count = 1;
    g_prop_type = type; g_prop_data = ids; g_prop_len = len;
    g_requests = g_launches = 0; g_request[0] = 0;

    WmPushRecallArg arg = { 0, launch_action, "Dtcm" };
    F_Push_Recall((String)&arg, NULL, NULL);

    bool recalled = g_requests == 1 && !strcmp(g_request, "f.recall_client dtcm") && g_launches == 0;
    bool launched = g_requests == 0 && g_launches == 1;
    if (expect_recall ? recalled : launched) {
        printf("ok: %s\n", name);
    } else {
        fprintf(stderr, "FAIL %s: expected %s, got %d recall request(s) [%s] and %d launch(es)\n",
                name, expect_recall ? "a recall of the running client" : "a new launch",
                g_requests, g_request, g_launches);
        failures++;
    }
}

int main(void)
{
    /* Interning order matches a session: the registry atom exists before the click. */
    Atom utf8 = XInternAtom(&g_dpy, "UTF8_STRING", False);
    (void)XInternAtom(&g_dpy, "_DT_WAYLAND_CLIENT_IDS", False);
    static const char ids[] = "dtmail\0dtcm\0dtstyle";
    static const char others[] = "dtmail\0dtstyle";

    run_case("running client, registry from native IPC (UTF8_STRING)", utf8, ids, sizeof ids, true);
    run_case("running client, registry from Xwayland (STRING)", XA_STRING, ids, sizeof ids, true);
    run_case("client not running, registry from native IPC", utf8, others, sizeof others, false);
    run_case("no registry at all", None, NULL, 0, false);
    return failures ? 1 : 0;
}
"""

cc = shlex.split(os.environ.get("CC", "cc"))
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    tag = "control" if args.source_revision else "fixed"
    src, binary = Path(d) / f"panel-recall-{tag}.c", Path(d) / f"panel-recall-{tag}"
    src.write_text(PROLOGUE + "\n" + production + "\n" + BODY)
    subprocess.run(cc + ["-std=gnu2x", "-Wall", "-Wno-unused-function", "-g",
                         str(src), "-o", str(binary)], check=True)
    run = subprocess.run([str(binary)], capture_output=True, text=True)

sys.stdout.write(run.stdout)
if args.source_revision:
    tail = "\n".join(run.stderr.strip().splitlines()[:6])
    if run.returncode == 0:
        print(f"NEGATIVE CONTROL FAILED: {label} passed the test", file=sys.stderr)
        sys.exit(1)
    print(f"negative control ({label}): fails as expected, exit {run.returncode}\n{tail}")
else:
    if run.returncode:
        sys.stderr.write(run.stderr)
        print(f"FAIL ({label}): exit {run.returncode}", file=sys.stderr)
        sys.exit(1)
    print(f"PASS ({label})")
