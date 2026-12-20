#!/usr/bin/env python3
"""Verify X11 dtwm RandR output-DPI opt-in and live DPI rescaling.

Launches an isolated Xvfb server with RandR >= 1.2, starts the built dtwm
binary against it, and verifies:
  1. dtwm publishes _MOTIF_RANDR_OUTPUT_DPI = 1 (XA_CARDINAL, format 32) on
     the root window at startup.
  2. When a live RandR output "DPI" property changes (96 -> 192 -> 96), dtwm
     debounces and performs a seamless in-place restart that preserves open
     client windows, rescales window title bars / frame borders to match the
     new wmGD.dpiScale, and does not enter a restart loop.
"""
import argparse
import os
from pathlib import Path
import random
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

PROBE_C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>

static int check_opt_in(Display *dpy) {
    Window root = DefaultRootWindow(dpy);
    Atom wm_info = XInternAtom(dpy, "_MOTIF_WM_INFO", True);
    Atom opt_in = XInternAtom(dpy, "_MOTIF_RANDR_OUTPUT_DPI", True);
    if (wm_info == None) return 10;

    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *data = NULL;
    if (XGetWindowProperty(dpy, root, wm_info, 0, 2, False, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after,
                           &data) != Success || !data || nitems < 2) {
        if (data) XFree(data);
        return 11;
    }
    XFree(data);
    data = NULL;

    if (opt_in == None) {
        fprintf(stderr, "_MOTIF_RANDR_OUTPUT_DPI atom not interned\n");
        return 12;
    }
    if (XGetWindowProperty(dpy, root, opt_in, 0, 1, False, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after,
                           &data) != Success || !data) {
        fprintf(stderr, "_MOTIF_RANDR_OUTPUT_DPI missing on root window\n");
        return 13;
    }
    long val = (actual_format == 32 && nitems >= 1) ? ((const long *)data)[0] : -1;
    int ok = (actual_type == XA_CARDINAL && actual_format == 32 &&
              nitems == 1 && bytes_after == 0 && val == 1L);
    printf("type=%lu(CARDINAL=%lu) format=%d nitems=%lu bytes_after=%lu val=%ld\n",
           (unsigned long)actual_type, (unsigned long)XA_CARDINAL,
           actual_format, nitems, bytes_after, val);
    XFree(data);
    return ok ? 0 : 14;
}

static int set_randr_dpi(Display *dpy, long dpi) {
    Window root = DefaultRootWindow(dpy);
    int ev_base = 0, err_base = 0;
    if (!XRRQueryExtension(dpy, &ev_base, &err_base)) {
        fprintf(stderr, "RandR extension missing\n");
        return 20;
    }
    XRRScreenResources *res = XRRGetScreenResourcesCurrent(dpy, root);
    if (!res || res->noutput <= 0) {
        if (res) XRRFreeScreenResources(res);
        fprintf(stderr, "No RandR outputs\n");
        return 21;
    }
    Atom dpi_atom = XInternAtom(dpy, "DPI", False);
    RROutput out = XRRGetOutputPrimary(dpy, root);
    if (out == None) out = res->outputs[0];
    if (dpi <= 0) {
        XRRDeleteOutputProperty(dpy, out, dpi_atom);
    } else {
        XRRChangeOutputProperty(dpy, out, dpi_atom, XA_INTEGER, 32,
                                PropModeReplace, (const unsigned char *)&dpi, 1);
    }
    XSync(dpy, False);
    XRRFreeScreenResources(res);
    return 0;
}

static int get_client_frame_info(Display *dpy, Window client, Window *frame_out, int *top_out) {
    Window root = DefaultRootWindow(dpy);
    Window cur = client;
    Window parent = None;
    Window top_ancestor = None;
    Window *children = NULL;
    unsigned int nchildren = 0;

    for (int depth = 0; depth < 8; ++depth) {
        Window r = None;
        if (!XQueryTree(dpy, cur, &r, &parent, &children, &nchildren))
            return 0;
        if (children) XFree(children);
        if (parent == root) {
            top_ancestor = cur;
            break;
        }
        if (parent == None) return 0;
        cur = parent;
    }
    if (top_ancestor == None || top_ancestor == client)
        return 0;

    int tx = 0, ty = 0;
    Window child = None;
    if (!XTranslateCoordinates(dpy, client, top_ancestor, 0, 0, &tx, &ty, &child))
        return 0;

    *frame_out = top_ancestor;
    *top_out = ty;
    return 1;
}

static int get_icon_max_size(Display *dpy, int *max_w_out, int *max_h_out) {
    XIconSize *sizes = NULL;
    int count = 0;
    if (!XGetIconSizes(dpy, DefaultRootWindow(dpy), &sizes, &count) ||
        sizes == NULL || count <= 0) {
        return 0;
    }
    *max_w_out = sizes[0].max_width;
    *max_h_out = sizes[0].max_height;
    XFree(sizes);
    return 1;
}

static int find_desktop_icon_frame(Display *dpy, Window exclude_frame,
                                   int icon_max_w, int icon_max_h,
                                   int *w_out, int *h_out) {
    Window root = DefaultRootWindow(dpy);
    Window r = None, parent = None;
    Window *children = NULL;
    unsigned int nchildren = 0;
    if (!XQueryTree(dpy, root, &r, &parent, &children, &nchildren))
        return 0;

    int found = 0;
    for (unsigned int i = 0; i < nchildren; ++i) {
        Window w = children[i];
        if (w == exclude_frame)
            continue;
        XWindowAttributes attr;
        if (!XGetWindowAttributes(dpy, w, &attr))
            continue;
        if (attr.map_state != IsViewable)
            continue;
        if (attr.width >= icon_max_w && attr.width <= icon_max_w + 48 &&
            attr.height > icon_max_h && attr.height <= icon_max_h + 128) {
            *w_out = attr.width;
            *h_out = attr.height;
            found = 1;
            break;
        }
    }
    if (children) XFree(children);
    return found;
}

static int test_live_dpi_cycle(Display *dpy) {
    Window root = DefaultRootWindow(dpy);
    Window client = XCreateSimpleWindow(dpy, root, 100, 100, 240, 160, 0, 0, 0xffffff);
    XSelectInput(dpy, client, StructureNotifyMask);
    XStoreName(dpy, client, "RandR DPI Test Client");
    XMapWindow(dpy, client);

    Window iconic_client = XCreateSimpleWindow(dpy, root, 20, 20, 200, 120, 0, 0, 0xffffff);
    XStoreName(dpy, iconic_client, "One");
    XSetIconName(dpy, iconic_client, "One");
    XWMHints *wmhints = XAllocWMHints();
    if (wmhints) {
        wmhints->flags = StateHint;
        wmhints->initial_state = IconicState;
        XSetWMHints(dpy, iconic_client, wmhints);
        XFree(wmhints);
    }
    XMapWindow(dpy, iconic_client);
    XSync(dpy, False);

    Window frame_96 = None;
    int top_96 = 0;
    for (int i = 0; i < 80; ++i) {
        if (get_client_frame_info(dpy, client, &frame_96, &top_96) && top_96 > 0)
            break;
        usleep(50000);
    }
    if (frame_96 == None || top_96 <= 0) {
        fprintf(stderr, "Client was not framed at 96 DPI\n");
        return 30;
    }
    int icon_w_96 = 0, icon_h_96 = 0;
    if (!get_icon_max_size(dpy, &icon_w_96, &icon_h_96) || icon_w_96 <= 0) {
        fprintf(stderr, "WM_ICON_SIZE missing at 96 DPI\n");
        return 30;
    }
    int if_w_96 = 0, if_h_96 = 0;
    for (int i = 0; i < 60; ++i) {
        if (find_desktop_icon_frame(dpy, frame_96, icon_w_96, icon_h_96, &if_w_96, &if_h_96))
            break;
        usleep(50000);
    }
    if (if_h_96 <= icon_h_96) {
        fprintf(stderr, "Desktop icon frame not found at 96 DPI\n");
        return 30;
    }
    int label_extra_96 = if_h_96 - icon_h_96;
    printf("96dpi frame=0x%lx top=%d icon_max=%dx%d icon_frame=%dx%d label_extra=%d\n",
           (unsigned long)frame_96, top_96, icon_w_96, icon_h_96,
           if_w_96, if_h_96, label_extra_96);

    /* Switch RandR output DPI to 192 (2x) and wait for debounced restart */
    int rc = set_randr_dpi(dpy, 192);
    if (rc != 0) return rc;

    Window frame_192 = None;
    int top_192 = 0;
    Window last_f = None;
    int last_t = 0;
    for (int i = 0; i < 120; ++i) {
        Window f = None;
        int t = 0;
        if (get_client_frame_info(dpy, client, &f, &t)) {
            last_f = f;
            last_t = t;
            if (t > 0 && f != frame_96 && t >= (top_96 * 3) / 2) {
                frame_192 = f;
                top_192 = t;
                break;
            }
        }
        usleep(50000);
    }
    if (frame_192 == None || top_192 < (top_96 * 3) / 2) {
        fprintf(stderr, "dtwm did not rescale frame/titlebar at 192 DPI "
                "(frame_96=0x%lx top_96=%d, last_f=0x%lx last_t=%d)\n",
                (unsigned long)frame_96, top_96,
                (unsigned long)last_f, last_t);
        return 31;
    }
    int icon_w_192 = 0, icon_h_192 = 0;
    for (int i = 0; i < 40; ++i) {
        if (get_icon_max_size(dpy, &icon_w_192, &icon_h_192) &&
            icon_w_192 >= (icon_w_96 * 3) / 2 &&
            icon_h_192 >= (icon_h_96 * 3) / 2) {
            break;
        }
        usleep(50000);
    }
    if (icon_w_192 < (icon_w_96 * 3) / 2 || icon_h_192 < (icon_h_96 * 3) / 2) {
        fprintf(stderr, "dtwm did not rescale WM_ICON_SIZE at 192 DPI "
                "(96dpi=%dx%d, 192dpi=%dx%d)\n",
                icon_w_96, icon_h_96, icon_w_192, icon_h_192);
        return 31;
    }
    int if_w_192 = 0, if_h_192 = 0;
    for (int i = 0; i < 60; ++i) {
        if (find_desktop_icon_frame(dpy, frame_192, icon_w_192, icon_h_192, &if_w_192, &if_h_192))
            break;
        usleep(50000);
    }
    int label_extra_192 = if_h_192 - icon_h_192;
    if (if_h_192 < (if_h_96 * 3) / 2 || label_extra_192 < label_extra_96 + 8) {
        fprintf(stderr, "dtwm did not rescale desktop icon label height at 192 DPI "
                "(96dpi frame=%dx%d extra=%d, 192dpi frame=%dx%d extra=%d)\n",
                if_w_96, if_h_96, label_extra_96,
                if_w_192, if_h_192, label_extra_192);
        return 31;
    }
    printf("192dpi frame=0x%lx top=%d icon_max=%dx%d icon_frame=%dx%d label_extra=%d\n",
           (unsigned long)frame_192, top_192, icon_w_192, icon_h_192,
           if_w_192, if_h_192, label_extra_192);

    /* Drain any ReparentNotify from the 192 DPI restart, then ensure no
     * further restarts occur over a 500ms settle window. */
    {
        XEvent ev;
        XSync(dpy, False);
        while (XCheckTypedWindowEvent(dpy, client, ReparentNotify, &ev)) {}
        usleep(500000);
        XSync(dpy, False);
        if (XCheckTypedWindowEvent(dpy, client, ReparentNotify, &ev)) {
            fprintf(stderr, "dtwm restarted unexpectedly after settling at 192 DPI\n");
            return 32;
        }
    }

    /* Delete the RandR "DPI" property and verify dtwm falls back to 96 DPI */
    rc = set_randr_dpi(dpy, 0);
    if (rc != 0) return rc;

    Window frame_back = None;
    int top_back = 0;
    Window last_bf = None;
    int last_bt = 0;
    for (int i = 0; i < 120; ++i) {
        Window f = None;
        int t = 0;
        if (get_client_frame_info(dpy, client, &f, &t)) {
            last_bf = f;
            last_bt = t;
            if (t > 0 && f != frame_192 && t <= top_96 + 2) {
                frame_back = f;
                top_back = t;
                break;
            }
        }
        usleep(50000);
    }
    if (frame_back == None || top_back <= 0 || top_back > top_96 + 2) {
        fprintf(stderr, "dtwm did not fall back to 96 DPI after deleting DPI property "
                "(frame_192=0x%lx top_96=%d, last_bf=0x%lx last_bt=%d)\n",
                (unsigned long)frame_192, top_96,
                (unsigned long)last_bf, last_bt);
        return 33;
    }
    int icon_w_back = 0, icon_h_back = 0;
    for (int i = 0; i < 40; ++i) {
        if (get_icon_max_size(dpy, &icon_w_back, &icon_h_back) &&
            icon_w_back > 0 && icon_w_back <= icon_w_96 + 2 &&
            icon_h_back > 0 && icon_h_back <= icon_h_96 + 2) {
            break;
        }
        usleep(50000);
    }
    if (icon_w_back <= 0 || icon_w_back > icon_w_96 + 2 ||
        icon_h_back <= 0 || icon_h_back > icon_h_96 + 2) {
        fprintf(stderr, "dtwm did not restore WM_ICON_SIZE after deleting DPI property "
                "(96dpi=%dx%d, back=%dx%d)\n",
                icon_w_96, icon_h_96, icon_w_back, icon_h_back);
        return 33;
    }
    printf("deleted_dpi frame=0x%lx top=%d icon_max=%dx%d\n",
           (unsigned long)frame_back, top_back, icon_w_back, icon_h_back);

    XDestroyWindow(dpy, iconic_client);
    XDestroyWindow(dpy, client);
    XSync(dpy, False);
    return 0;
}

int main(int argc, char **argv) {
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "XOpenDisplay failed\n");
        return 2;
    }
    int rc;
    if (argc > 1 && strcmp(argv[1], "--live-dpi") == 0) {
        rc = test_live_dpi_cycle(dpy);
    } else {
        rc = check_opt_in(dpy);
    }
    XCloseDisplay(dpy);
    return rc;
}
"""


def find_free_display() -> str:
    for _ in range(40):
        num = random.randint(120, 240)
        if not Path(f"/tmp/.X{num}-lock").exists() and not Path(f"/tmp/.X11-unix/X{num}").exists():
            return f":{num}"
    raise RuntimeError("could not find a free Xvfb display number")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dtwm", default="./dtwm")
    args = ap.parse_args()

    if not shutil.which("Xvfb"):
        print("check-dtwm-x11-randr-dpi: Xvfb not available, skipping", file=sys.stderr)
        return 77

    dtwm_path = Path(args.dtwm).resolve()
    if not dtwm_path.exists():
        print(f"check-dtwm-x11-randr-dpi: missing dtwm binary {dtwm_path}", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR"), ignore_cleanup_errors=True) as tmp:
        tmp_path = Path(tmp)
        probe_c = tmp_path / "probe.c"
        probe_bin = tmp_path / "probe"
        probe_c.write_text(PROBE_C, encoding="utf-8")
        cc = shlex.split(os.environ.get("CC", "cc"))
        cmd = (cc + ["-O1", "-g", str(probe_c), "-o", str(probe_bin)]
               + shlex.split(os.environ.get("CPPFLAGS", ""))
               + shlex.split(os.environ.get("LDFLAGS", ""))
               + ["-lXrandr", "-lX11"])
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stderr)
            return 1

        disp = find_free_display()
        xvfb = None
        dtwm = None
        try:
            xvfb = subprocess.Popen(
                ["Xvfb", disp, "-screen", "0", "1024x768x24", "+extension", "RANDR", "-nolisten", "tcp"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )
            env = os.environ.copy()
            env["DISPLAY"] = disp
            env["HOME"] = str(tmp_path)
            env.pop("WAYLAND_DISPLAY", None)

            # Wait for Xvfb to accept connections
            ready = False
            for _ in range(50):
                if xvfb.poll() is not None:
                    err = xvfb.stderr.read().decode("utf-8", errors="replace")
                    print(f"check-dtwm-x11-randr-dpi: Xvfb exited early: {err}", file=sys.stderr)
                    return 1
                pr = subprocess.run([str(probe_bin)], env=env, capture_output=True, text=True)
                if pr.returncode != 2:
                    ready = True
                    break
                time.sleep(0.1)
            if not ready:
                print("check-dtwm-x11-randr-dpi: Xvfb did not become ready", file=sys.stderr)
                return 1

            dtwm = subprocess.Popen(
                [str(dtwm_path),
                 "-xrm", "Dtwm*useFrontPanel: False",
                 "-xrm", "Dtwm*icon*fontList: fixed"],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )

            last_out = ""
            last_err = ""
            last_rc = -1
            deadline = time.monotonic() + 10.0
            opt_in_ok = False
            while time.monotonic() < deadline:
                if dtwm.poll() is not None:
                    err = dtwm.stderr.read().decode("utf-8", errors="replace")
                    print(f"check-dtwm-x11-randr-dpi: dtwm exited early ({dtwm.returncode}): {err}", file=sys.stderr)
                    return 1
                pr = subprocess.run([str(probe_bin)], env=env, capture_output=True, text=True)
                last_rc = pr.returncode
                last_out = pr.stdout.strip()
                last_err = pr.stderr.strip()
                if last_rc == 0:
                    opt_in_ok = True
                    break
                if last_rc in (12, 13, 14):
                    break
                time.sleep(0.1)

            if not opt_in_ok:
                print(f"check-dtwm-x11-randr-dpi: FAIL opt-in rc={last_rc} out={last_out!r} err={last_err!r}",
                      file=sys.stderr)
                return 1

            live = subprocess.run([str(probe_bin), "--live-dpi"], env=env,
                                  capture_output=True, text=True, timeout=20)
            if live.returncode != 0:
                print(f"check-dtwm-x11-randr-dpi: FAIL live-dpi rc={live.returncode} "
                      f"out={live.stdout.strip()!r} err={live.stderr.strip()!r}",
                      file=sys.stderr)
                return 1

            if dtwm.poll() is not None:
                err = dtwm.stderr.read().decode("utf-8", errors="replace")
                print(f"check-dtwm-x11-randr-dpi: dtwm exited during live DPI test ({dtwm.returncode}): {err}",
                      file=sys.stderr)
                return 1

            print(f"check-dtwm-x11-randr-dpi: PASS ({last_out}; "
                  f"{' | '.join(live.stdout.strip().splitlines())})")
            return 0
        finally:
            for proc in (dtwm, xvfb):
                if proc and proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


if __name__ == "__main__":
    raise SystemExit(main())
