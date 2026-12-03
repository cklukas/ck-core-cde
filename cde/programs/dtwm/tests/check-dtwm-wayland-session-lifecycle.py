#!/usr/bin/env python3
"""Check that a native Wayland session leaves no processes behind.

check-dtwm-wayland-session-lifecycle.py --compositor PATH [--ttsession PATH]

Boots `dtwm-wayland --no-xwayland` headless in a private XDG_RUNTIME_DIR and
HOME, as the desktop session does, and checks the processes it starts:
  - the Front Panel (dtwm-panel) runs as a child of the compositor; when it
    exits on its own (it is killed here, as a crash or a replacement would
    end it), the compositor reaps it instead of keeping a zombie
    `[dtwm-panel] <defunct>` for the rest of the session, and keeps running;
  - the compositor starts its ToolTalk session with `ttsession -p -W <pid>`
    and publishes it in the status file; when the compositor ends, even when
    it is killed, that ttsession ends too instead of staying behind (every
    login and every test run used to leave one, and about a hundred of them
    use up the transient RPC program numbers ttsession can register, after
    which no new session gets ToolTalk at all).

The compositor starts the ttsession of the installation; --ttsession names
another one to check instead (it must be the one the compositor runs, for
example bind-mounted over it in a private mount namespace).  The ttsession
check is skipped when that ttsession does not know -W yet.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

failures: list[str] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    print("%-5s %s" % ("ok" if ok else "FAIL", name))
    if not ok:
        failures.append(name)
        for line in detail.splitlines()[:8]:
            print("      " + line)


def wait_until(pred, timeout: float, step: float = 0.1):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        val = pred()
        if val:
            return val
        time.sleep(step)
    return pred()


def proc_state(pid: int) -> str | None:
    """The state letter of a process (Z for a zombie), None when it is gone."""
    try:
        with open(f"/proc/{pid}/stat", encoding="utf-8", errors="replace") as f:
            return f.read().rsplit(")", 1)[1].split()[0]
    except OSError:
        return None


def proc_ppid(pid: int) -> int | None:
    try:
        with open(f"/proc/{pid}/stat", encoding="utf-8", errors="replace") as f:
            return int(f.read().rsplit(")", 1)[1].split()[1])
    except (OSError, ValueError, IndexError):
        return None


def children(pid: int) -> list[int]:
    out = []
    for entry in Path("/proc").iterdir():
        if entry.name.isdigit() and proc_ppid(int(entry.name)) == pid:
            out.append(int(entry.name))
    return out


def comm(pid: int) -> str:
    try:
        return Path(f"/proc/{pid}/comm").read_text().strip()
    except OSError:
        return ""


def build_ld_library_path(build_root: Path) -> str:
    dirs = []
    for pfx in (os.environ.get("MOTIF_PREFIX"), "/var/tmp/ck-wayland-build/wp00/motif-prefix",
                "/var/tmp/ck-wayland-build/wp00/fs-prefix"):
        if pfx and (Path(pfx) / "lib").is_dir():
            dirs.append(str(Path(pfx) / "lib"))
    for sub in ("DtWidget", "DtSvc", "DtHelp", "DtPrint", "DtTerm", "DtSearch", "DtMrm",
                "DtXinerama", "csa", "tt/lib"):
        p = build_root / "lib" / sub / ".libs"
        if p.is_dir():
            dirs.append(str(p))
    if os.environ.get("LD_LIBRARY_PATH"):
        dirs.append(os.environ["LD_LIBRARY_PATH"])
    return ":".join(dirs)


def knows_owner_option(ttsession: Path) -> bool:
    """A ttsession that knows -W refuses an owner that does not exist as such;
    an older one prints its usage (the usage text may come from an older
    message catalog, so it is no proof either way)."""
    r = subprocess.run([str(ttsession), "-S", "-p", "-W", "2147483646"], capture_output=True,
                       text=True, timeout=10)
    return "no such process" in (r.stdout + r.stderr)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--compositor", required=True, type=Path)
    ap.add_argument("--ttsession", type=Path, default=Path("/usr/dt/bin/ttsession"))
    args = ap.parse_args()

    comp_bin = args.compositor.resolve()
    build_root = comp_bin.parents[3] if comp_bin.parent.name == ".libs" else comp_bin.parents[2]

    with tempfile.TemporaryDirectory(prefix="dtwm-lifecycle-",
                                     dir=os.environ.get("TMPDIR", "/var/tmp")) as base_s:
        base = Path(base_s)
        rt_dir = base / "rt"
        home = base / "home"
        rt_dir.mkdir(mode=0o700)
        (home / ".dt").mkdir(parents=True)
        status_file = base / "status.env"
        env = {k: v for k, v in os.environ.items()
               if k not in ("DISPLAY", "WAYLAND_DISPLAY", "TT_SESSION", "_SUN_TT_SESSION")}
        env.update({
            "XDG_RUNTIME_DIR": str(rt_dir), "HOME": str(home), "TMPDIR": str(base),
            "LD_LIBRARY_PATH": build_ld_library_path(build_root),
            "WLR_BACKENDS": "headless", "WLR_RENDERER": "pixman", "WLR_HEADLESS_OUTPUTS": "1",
            "WLR_LIBINPUT_NO_DEVICES": "1", "LANG": "C.UTF-8",
        })
        log = (base / "compositor.log").open("wb")
        comp = subprocess.Popen([str(comp_bin), "--no-xwayland", "--status-file", str(status_file)],
                                env=env, stdout=log, stderr=subprocess.STDOUT)
        tt_pid = None
        try:
            wait_until(lambda: status_file.is_file() and status_file.stat().st_size > 0, 15)
            status = {}
            if status_file.is_file():
                for line in status_file.read_text().splitlines():
                    if "=" in line:
                        k, v = line.split("=", 1)
                        status[k] = v
            check("the compositor starts and writes its status file", bool(status.get("WAYLAND_DISPLAY")),
                  (base / "compositor.log").read_text(errors="replace"))
            if failures:
                return 1

            sid = status.get("TT_SESSION", "").split()
            if len(sid) >= 8 and sid[1].isdigit():
                tt_pid = int(sid[1])

            # 1. the Front Panel is reaped when it exits on its own
            panel = wait_until(lambda: next((c for c in children(comp.pid)
                                             if comm(c).startswith("dtwm-panel")), None), 15)
            check("the Front Panel runs as a child of the compositor", panel is not None,
                  (base / "compositor.log").read_text(errors="replace"))
            if panel is not None:
                os.kill(panel, signal.SIGKILL)
                gone = wait_until(lambda: proc_state(panel) is None, 5)
                check("a Front Panel that exits is reaped, not left a zombie", gone,
                      "state %r" % proc_state(panel))
                check("... and the compositor keeps running", comp.poll() is None)
                zombies = [c for c in children(comp.pid) if proc_state(c) == "Z"]
                check("the compositor has no zombie children", not zombies,
                      " ".join("%d:%s" % (z, comm(z)) for z in zombies))

            # 2. the ToolTalk session ends with the compositor, even a killed one
            if not args.ttsession.is_file() or not knows_owner_option(args.ttsession):
                print("skip  %s does not know -W: the session would outlive the compositor"
                      % args.ttsession)
            else:
                check("the compositor publishes its ToolTalk session", tt_pid is not None
                      and proc_state(tt_pid) not in (None, "Z"), "status %r" % status)
                if tt_pid is not None:
                    comp.kill()
                    comp.wait(timeout=10)
                    check("the ToolTalk session of a killed compositor ends",
                          wait_until(lambda: proc_state(tt_pid) in (None, "Z"), 10),
                          "ttsession %d is still %r" % (tt_pid, proc_state(tt_pid)))
        finally:
            if comp.poll() is None:
                comp.terminate()
                try:
                    comp.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    comp.kill()
                    comp.wait()
            log.close()
            # whatever this run started and left behind (the check above
            # reports it): its environment names the private runtime dir
            for entry in Path("/proc").iterdir():
                if not entry.name.isdigit():
                    continue
                try:
                    raw = (entry / "environ").read_bytes()
                except OSError:
                    continue
                if f"XDG_RUNTIME_DIR={rt_dir}".encode() in raw.split(b"\0"):
                    try:
                        os.kill(int(entry.name), signal.SIGTERM)
                    except OSError:
                        pass
            if tt_pid is not None and proc_state(tt_pid) not in (None, "Z"):
                try:
                    os.kill(tt_pid, signal.SIGTERM)
                except OSError:
                    pass

    print("%d checks failed" % len(failures) if failures else "all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
