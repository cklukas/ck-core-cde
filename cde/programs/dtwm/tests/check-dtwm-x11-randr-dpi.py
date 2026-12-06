#!/usr/bin/env python3
"""Verify that X11 dtwm publishes _MOTIF_RANDR_OUTPUT_DPI = 1 on startup.

Launches an isolated Xvfb server with RandR >= 1.2, starts the built dtwm
binary against it, waits for dtwm to publish _MOTIF_WM_INFO on the root
window, and verifies via a small libX11 probe that _MOTIF_RANDR_OUTPUT_DPI
is set on the root window as XA_CARDINAL (format 32, nitems 1, value 1).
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
#include <X11/Xlib.h>
#include <X11/Xatom.h>

int main(void) {
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "XOpenDisplay failed\n");
        return 2;
    }
    Window root = DefaultRootWindow(dpy);
    Atom wm_info = XInternAtom(dpy, "_MOTIF_WM_INFO", True);
    Atom opt_in = XInternAtom(dpy, "_MOTIF_RANDR_OUTPUT_DPI", True);
    if (wm_info == None) {
        XCloseDisplay(dpy);
        return 10;
    }
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *data = NULL;
    if (XGetWindowProperty(dpy, root, wm_info, 0, 2, False, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after,
                           &data) != Success || !data || nitems < 2) {
        if (data) XFree(data);
        XCloseDisplay(dpy);
        return 11;
    }
    XFree(data);
    data = NULL;

    if (opt_in == None) {
        fprintf(stderr, "_MOTIF_RANDR_OUTPUT_DPI atom not interned\n");
        XCloseDisplay(dpy);
        return 12;
    }
    if (XGetWindowProperty(dpy, root, opt_in, 0, 1, False, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after,
                           &data) != Success || !data) {
        fprintf(stderr, "_MOTIF_RANDR_OUTPUT_DPI missing on root window\n");
        XCloseDisplay(dpy);
        return 13;
    }
    long val = (actual_format == 32 && nitems >= 1) ? ((const long *)data)[0] : -1;
    int ok = (actual_type == XA_CARDINAL && actual_format == 32 &&
              nitems == 1 && bytes_after == 0 && val == 1L);
    printf("type=%lu(CARDINAL=%lu) format=%d nitems=%lu bytes_after=%lu val=%ld\n",
           (unsigned long)actual_type, (unsigned long)XA_CARDINAL,
           actual_format, nitems, bytes_after, val);
    XFree(data);
    XCloseDisplay(dpy);
    return ok ? 0 : 14;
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

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        tmp_path = Path(tmp)
        probe_c = tmp_path / "probe.c"
        probe_bin = tmp_path / "probe"
        probe_c.write_text(PROBE_C, encoding="utf-8")
        cc = shlex.split(os.environ.get("CC", "cc"))
        cmd = (cc + ["-O1", "-g", str(probe_c), "-o", str(probe_bin)]
               + shlex.split(os.environ.get("CPPFLAGS", ""))
               + shlex.split(os.environ.get("LDFLAGS", ""))
               + ["-lX11"])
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
                [str(dtwm_path), "-xrm", "Dtwm*useFrontPanel: False"],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )

            last_out = ""
            last_err = ""
            last_rc = -1
            deadline = time.monotonic() + 10.0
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
                    print(f"check-dtwm-x11-randr-dpi: PASS ({last_out})")
                    return 0
                if last_rc in (12, 13, 14):
                    # _MOTIF_WM_INFO is up, so dtwm finished startup, but opt-in failed!
                    break
                time.sleep(0.1)

            print(f"check-dtwm-x11-randr-dpi: FAIL rc={last_rc} out={last_out!r} err={last_err!r}",
                  file=sys.stderr)
            return 1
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
