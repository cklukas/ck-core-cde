#!/usr/bin/env python3
"""Check that cde-color-sync --daemon can always be stopped and never piles up.

Runs against a private session bus (dbus-daemon --session), with no display:
  1. A daemon started with SIGTERM and SIGINT blocked (as when it is started
     from a shutdown path) still owns org.cde.Appearance1 and exits on SIGTERM.
  2. A second daemon takes org.cde.Appearance1 over and the first one exits,
     so a new login or an auto-started daemon never leaves an old one behind.
  3. SIGHUP stops the daemon too.
  4. --apply hands the scheme to a running daemon instead of starting another.
  5. --apply never replaces a daemon that owns the name but does not answer
     yet (stopped here with SIGSTOP): a daemon it started would be untracked.
  6. With no daemon, --apply starts exactly one, with an empty signal mask
     even when --apply itself ran with SIGTERM blocked.
Exits 77 (skip) when dbus-daemon or dbus-send is not installed.
"""
from __future__ import annotations

import argparse
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

NAME = "org.cde.Appearance1"


def owner(env: dict[str, str]) -> str | None:
    r = subprocess.run(
        ["dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.DBus",
         "/org/freedesktop/DBus", "org.freedesktop.DBus.GetNameOwner", f"string:{NAME}"],
        env=env, capture_output=True, text=True, timeout=5)
    if r.returncode != 0:
        return None
    for tok in r.stdout.split():
        if tok.startswith('":'):
            return tok.strip('"')
    return None


def owner_pid(env: dict[str, str]) -> int | None:
    r = subprocess.run(
        ["dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.DBus",
         "/org/freedesktop/DBus", "org.freedesktop.DBus.GetConnectionUnixProcessID", f"string:{NAME}"],
        env=env, capture_output=True, text=True, timeout=5)
    if r.returncode != 0:
        return None
    for tok in r.stdout.split():
        if tok.isdigit():
            return int(tok)
    return None


def sig_blocked(pid: int) -> int:
    with open(f"/proc/{pid}/status") as f:
        for line in f:
            if line.startswith("SigBlk:"):
                return int(line.split()[1], 16)
    return -1


def apply(tool: str, env: dict[str, str], mode: str, block: bool) -> int:
    def pre() -> None:
        if block:
            signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    return subprocess.run([tool, "--apply", mode], env=env, preexec_fn=pre,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60).returncode


def wait_until(pred, timeout: float = 5.0) -> bool:
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if pred():
            return True
        time.sleep(0.05)
    return pred()


def start_daemon(tool: str, env: dict[str, str], block: bool) -> subprocess.Popen:
    def pre() -> None:
        os.setsid()
        if block:
            signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    return subprocess.Popen([tool, "--daemon", "light"], env=env, preexec_fn=pre,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", default="./cde-color-sync")
    args = ap.parse_args()
    tool = os.path.abspath(args.tool)
    if not shutil.which("dbus-daemon") or not shutil.which("dbus-send"):
        print("skip: dbus-daemon/dbus-send not installed")
        return 77

    failures = 0

    def check(ok: bool, what: str) -> None:
        nonlocal failures
        print(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            failures += 1

    with tempfile.TemporaryDirectory(prefix="color-sync-life-") as td:
        bus = subprocess.Popen(
            ["dbus-daemon", "--session", "--nofork", "--print-address=1",
             f"--address=unix:path={td}/bus"],
            stdout=subprocess.PIPE, text=True)
        addr = bus.stdout.readline().strip()
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
        env["DBUS_SESSION_BUS_ADDRESS"] = addr
        env["HOME"] = td
        env["XDG_CONFIG_HOME"] = os.path.join(td, "config")
        procs: list[subprocess.Popen] = []
        try:
            a = start_daemon(tool, env, block=True)
            procs.append(a)
            check(wait_until(lambda: owner(env) is not None), "first daemon owns org.cde.Appearance1")
            first_owner = owner(env)
            a.send_signal(signal.SIGTERM)
            try:
                a.wait(timeout=5)
                check(True, "daemon started with SIGTERM blocked exits on SIGTERM")
            except subprocess.TimeoutExpired:
                check(False, "daemon started with SIGTERM blocked exits on SIGTERM")

            b = start_daemon(tool, env, block=False)
            procs.append(b)
            check(wait_until(lambda: owner(env) is not None), "second daemon owns the name")
            b_owner = owner(env)
            check(b_owner is not None and b_owner != first_owner, "... on a new connection")
            c = start_daemon(tool, env, block=False)
            procs.append(c)
            check(wait_until(lambda: owner(env) not in (None, b_owner)), "a newer daemon takes the name over")
            try:
                b.wait(timeout=5)
                check(True, "the daemon that lost the name exits")
            except subprocess.TimeoutExpired:
                check(False, "the daemon that lost the name exits")
            check(c.poll() is None, "the newer daemon keeps running")

            c_owner = owner(env)
            rc = apply(tool, env, "dark", block=False)
            check(rc == 0 and owner(env) == c_owner and c.poll() is None,
                  "--apply hands the scheme to the running daemon")

            c.send_signal(signal.SIGSTOP)
            apply(tool, env, "light", block=False)
            check(owner(env) == c_owner, "--apply does not replace a daemon that is not answering yet")
            c.send_signal(signal.SIGCONT)

            c.send_signal(signal.SIGHUP)
            try:
                c.wait(timeout=5)
                check(True, "SIGHUP stops the daemon")
            except subprocess.TimeoutExpired:
                check(False, "SIGHUP stops the daemon")

            check(wait_until(lambda: owner(env) is None), "no daemon owns the name")
            rc = apply(tool, env, "light", block=True)
            check(rc == 0, "--apply with no daemon starts one and hands it the scheme")
            spawned = owner_pid(env)
            check(spawned is not None, "... and that daemon owns the name")
            if spawned:
                check(sig_blocked(spawned) & ((1 << (signal.SIGTERM - 1)) | (1 << (signal.SIGINT - 1))) == 0,
                      "... with SIGTERM and SIGINT not blocked")
                rc = apply(tool, env, "dark", block=False)
                check(rc == 0 and owner_pid(env) == spawned, "a second --apply reuses it")
                os.kill(spawned, signal.SIGTERM)
                check(wait_until(lambda: owner(env) is None), "it stops on SIGTERM")
        finally:
            for p in procs:
                if p.poll() is None:
                    p.kill()
                    p.wait()
            bus.terminate()
            bus.wait()

    print("all checks passed" if failures == 0 else f"{failures} check(s) failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
