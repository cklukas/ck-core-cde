#!/usr/bin/env python3
"""Check the shared DtToolbar in a real Motif window.

The probe (check-toolbar-layout.c) is linked against the freshly built
libDtWidget and run under a private Xvfb at scale 2
(CK_TOOLBAR_ICON_SCALE=2, the owner's 192-DPI desktop) with the icons of
the source tree.  It must report:

  - 60 x 60 px icon buttons (48 px icons plus 2 x 3 pt margins), a 72 px
    row and the 2 px rule under it;
  - the label as text when an icon is missing, IMPORTANT items with the
    label beside the icon, one height for every button;
  - flexible space pushing the following items to the right edge;
  - SetState without callbacks and exclusive radio items, the update
    procedure coalesced to one call;
  - hide/show re-attaching the follower while the shell keeps its size,
    the View-menu toggle following, the settings file written;
  - labels mode (label under the icon, >= 1.6 x icon width);
  - overflow in a narrow window keeping KEEP_VISIBLE items;
  - the context menu's Remove "Up" from Toolbar, persisted;
  - disabled buttons drawing their text, as a text fallback and as a
    label under the icon (pixels read back from the window);
  - Customize: live changes, Restore Defaults, Cancel restoring the
    snapshot, Add after the selection, OK persisting; a save from outside
    the dialog during the session writing the snapshot, not the
    uncommitted edits; the dialog surviving the window that opened it and
    a destroyed dialog acting as Cancel;
  - catalogue destroy removing only the library's own callbacks;
  - reload after another process wrote the file, unknown ids kept in
    place, Restore Defaults dropping the items= line, unavailable items.

Run from the libDtWidget build directory (make check does this).  Prints
SKIP and exits 0 when Xvfb or the built library is not available.
"""

from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

EXPECTED = {
    "button": "60x60",
    "row_h": "72",
    "container_h": "74",
    "fallback_string": "yes",
    "important_beside": "yes",
    "uniform_height": "yes",
    "right_aligned": "yes",
    "space_fills": "yes",
    "setstate_callbacks": "0",
    "radio": "01",
    "insensitive": "yes",
    "insensitive_text": "yes",
    "radio_click": "1 10",
    "update_calls": "1",
    "hidden": "yes yes yes yes",
    "hide_shell_same": "yes",
    "conf_visible_false": "yes",
    "shown": "yes yes yes",
    "show_shell_same": "yes",
    "work_restored": "yes",
    "labels": "yes yes yes yes",
    "conf_labels_true": "yes",
    "state_kept": "yes",
    "insensitive_label": "yes",
    "overflow": "yes yes yes",
    "overflow_gone": "yes",
    "popup_remove_label": 'Remove "Up" from Toolbar',
    "removed": "yes yes",
    "customize_live": "yes",
    "customize_restore": "yes yes",
    "customize_cancel": "yes yes yes",
    "customize_add": "yes yes",
    "customize_ok": "yes yes",
    "session_save": "yes yes yes",
    "session_cancel": "yes yes yes",
    "dialog_survives": "yes yes",
    "dialog_destroy_cancels": "yes yes",
    "catalog_destroy": "yes 1",
    "reload": "yes yes",
    "unknown_kept": "yes",
    "defaults_back": "yes",
    "unavailable": "yes",
    "destroyed": "ok",
}


def main() -> int:
    here = Path(__file__).resolve().parent
    build = Path(os.environ.get("DTWIDGET_BUILDDIR", ".")).resolve()
    libdirs = [build / ".libs", build.parent / "DtSvc" / ".libs",
               build.parent / "tt" / "lib" / ".libs",
               build.parent / "DtXinerama" / ".libs"]
    if not (libdirs[0] / "libDtWidget.so").exists():
        print(f"SKIP: no built libDtWidget.so in {libdirs[0]}")
        return 0
    try:
        subprocess.run(["Xvfb", "-help"], capture_output=True, check=False)
    except FileNotFoundError:
        print("SKIP: Xvfb not available")
        return 0

    srcdir = here.parent
    icons = srcdir.parent.parent / "programs" / "icons" / "toolbar"
    incs = [f"-I{srcdir.parent.parent / 'include'}",
            f"-I{build.parent.parent / 'include'}"]
    cc = shlex.split(os.environ.get("CC", "cc"))
    cppflags = shlex.split(os.environ.get("CPPFLAGS", ""))
    ldflags = shlex.split(os.environ.get("LDFLAGS", ""))
    link = []
    for d in libdirs:
        link += [f"-L{d}", f"-Wl,-rpath,{d}", f"-Wl,-rpath-link,{d}"]

    with tempfile.TemporaryDirectory(prefix="dtwidget-tblayout-",
                                     dir=os.environ.get("TMPDIR")) as td:
        exe = Path(td) / "probe"
        subprocess.run(cc + ["-std=gnu23", "-Wall", "-Werror", "-g", "-O1"]
                       + incs + cppflags
                       + [str(here / "check-toolbar-layout.c"), "-o", str(exe)]
                       + ldflags + link
                       + ["-lDtWidget", "-lDtSvc", "-ltt", "-lDtXinerama",
                          "-lXinerama", "-lXm", "-lXt", "-lX11", "-lm"],
                       check=True)

        rfd, wfd = os.pipe()
        xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(wfd), "-screen", "0",
                                 "2560x1600x24", "-nolisten", "tcp"],
                                pass_fds=(wfd,), stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        os.close(wfd)
        try:
            with os.fdopen(rfd) as f:
                display = ":" + f.readline().strip()
            home = Path(td) / "home"
            home.mkdir()
            env = dict(os.environ, DISPLAY=display, HOME=str(home), LANG="C",
                       CK_TOOLBAR_ICON_SCALE="2", CK_TOOLBAR_ICON_DIR=str(icons))
            out = subprocess.run([str(exe)], env=env, capture_output=True,
                                 text=True, timeout=120)
            print(out.stdout, end="")
            if out.returncode:
                sys.stderr.write(out.stderr)
                print(f"FAIL: probe exited {out.returncode}")
                return 1
            got = {}
            for line in out.stdout.splitlines():
                if line and not line.startswith("#"):
                    key, _, value = line.partition(" ")
                    got[key] = value
            bad = {k: (got.get(k), v) for k, v in EXPECTED.items() if got.get(k) != v}
            if bad:
                for k, (g, w) in bad.items():
                    print(f"FAIL: {k}: got {g!r}, want {w!r}")
                sys.stderr.write(out.stderr)
                return 1
            conf = home / ".dt" / "toolbars" / "probe.conf"
            mode = conf.stat().st_mode & 0o777
            dmode = conf.parent.stat().st_mode & 0o777
            if mode != 0o600 or dmode != 0o700:
                print(f"FAIL: settings file mode {mode:o}, directory {dmode:o}")
                return 1
            print("PASS: toolbar metrics, modes, overflow, followers, persistence "
                  "and Customize")
            return 0
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=10)


if __name__ == "__main__":
    raise SystemExit(main())
