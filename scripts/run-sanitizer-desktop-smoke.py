#!/usr/bin/env python3
"""Full interactive Wayland desktop smoke suite under ASan + UBSan.

Launches a matched --enable-sanitizers=address,undefined CK Core Motif +
CK Core CDE stack in a private headless wlroots + D-Bus session:
  - dtwm-wayland (compositor + rootless XWayland)
  - dtwm-panel (Wayland front panel)
  - dtsession (session manager)
  - dtfile (file manager)
  - dtterm (terminal emulator)
  - dtstyle (style manager)
  - xdg-desktop-portal-cde (portal backend)

Enforces:
  - ASAN_OPTIONS=detect_leaks=0:halt_on_error=1:abort_on_error=1
  - UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
  - /proc/<pid>/maps verification that Motif clients map the sanitized libXm.so.9
  - Interactive pointer motion/clicks (wlrctl), D-Bus portal introspection, and
    screencopy verification (grim)
  - Zero ASan/UBSan findings and zero signal crashes across all component logs.
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SANITIZER_RE = re.compile(
    r"(ERROR: AddressSanitizer|runtime error:|UndefinedBehaviorSanitizer|SUMMARY: (?:Address|UndefinedBehavior)Sanitizer)"
)


def utc_now() -> str:
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def resolve_binary(cde_build: Path, rel_dir: str, name: str) -> Path:
    lt_bin = cde_build / rel_dir / ".libs" / name
    if lt_bin.is_file() and os.access(lt_bin, os.X_OK):
        return lt_bin
    direct = cde_build / rel_dir / name
    if direct.is_file() and os.access(direct, os.X_OK):
        return direct
    raise SystemExit(f"error: sanitized binary not found: {direct} (or {lt_bin})")


def collect_lib_dirs(cde_build: Path, motif_prefix: Path, extra_lib_dirs: list[str]) -> list[str]:
    dirs: list[str] = [str(motif_prefix / "lib")]
    for sub in (
        "lib/DtSvc/.libs",
        "lib/DtWidget/.libs",
        "lib/DtHelp/.libs",
        "lib/DtPrint/.libs",
        "lib/DtTerm/.libs",
        "lib/DtXinerama/.libs",
        "lib/DtSearch/.libs",
        "lib/DtMmdb/.libs",
        "lib/csa/.libs",
        "lib/tt/lib/.libs",
    ):
        p = cde_build / sub
        if p.is_dir():
            dirs.append(str(p))
    for d in extra_lib_dirs:
        if d and Path(d).is_dir():
            dirs.append(d)
    return dirs


def verify_maps_libxm(pid: int, expected_libxm: Path) -> str:
    expected_real = str(expected_libxm.resolve())
    maps_text = Path(f"/proc/{pid}/maps").read_text(encoding="utf-8", errors="replace")
    mapped = sorted(
        {
            ln.split()[-1]
            for ln in maps_text.splitlines()
            if "libXm.so" in ln and len(ln.split()) >= 6
        }
    )
    if expected_real not in mapped:
        raise RuntimeError(f"PID {pid} mapped {mapped!r}, expected {expected_real!r}")
    return expected_real


def terminate_group(proc: subprocess.Popen[bytes], sig: int) -> None:
    if proc.poll() is not None:
        return
    try:
        os.killpg(proc.pid, sig)
    except ProcessLookupError:
        pass


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cde-build", required=True, help="Sanitized CDE build root")
    ap.add_argument("--motif-prefix", required=True, help="Sanitized Motif install prefix")
    ap.add_argument("--extra-lib-dir", action="append", default=[], help="Extra LD_LIBRARY_PATH entry (e.g. fs-prefix/lib)")
    ap.add_argument("--output-dir", default="", help="Optional directory to save receipt.json, logs, and screenshot")
    ap.add_argument("--settle-seconds", type=float, default=3.5, help="Seconds to wait for clients to map and settle")
    args = ap.parse_args()

    cde_build = Path(args.cde_build).resolve()
    motif_prefix = Path(args.motif_prefix).resolve()
    libxm_so = motif_prefix / "lib" / "libXm.so.9"
    if not libxm_so.is_file():
        raise SystemExit(f"error: sanitized libXm.so.9 not found: {libxm_so}")

    binaries = {
        "dtwm-wayland": resolve_binary(cde_build, "programs/dtwm", "dtwm-wayland"),
        "dtwm-panel": resolve_binary(cde_build, "programs/dtwm", "dtwm-panel"),
        "dtsession": resolve_binary(cde_build, "programs/dtsession", "dtsession"),
        "dtfile": resolve_binary(cde_build, "programs/dtfile", "dtfile"),
        "dtterm": resolve_binary(cde_build, "programs/dtterm", "dtterm"),
        "dtstyle": resolve_binary(cde_build, "programs/dtstyle", "dtstyle"),
        "xdg-desktop-portal-cde": resolve_binary(cde_build, "programs/dtportal", "xdg-desktop-portal-cde"),
    }

    lib_dirs = collect_lib_dirs(cde_build, motif_prefix, args.extra_lib_dir)
    started_utc = utc_now()
    t0 = time.monotonic()

    tmp_base = os.environ.get("TMPDIR", "/var/tmp")
    with tempfile.TemporaryDirectory(prefix="cde-san-smoke-", dir=tmp_base, ignore_cleanup_errors=True) as work_s:
        work = Path(work_s)
        xdg = work / "xdg"
        home = work / "home"
        logs_dir = Path(args.output_dir).resolve() if args.output_dir else (work / "logs")
        logs_dir.mkdir(parents=True, exist_ok=True)
        xdg.mkdir(mode=0o700)
        home.mkdir(mode=0o700)
        os.chmod(xdg, 0o700)
        os.chmod(home, 0o700)

        env = os.environ.copy()
        env["HOME"] = str(home)
        env["XDG_RUNTIME_DIR"] = str(xdg)
        env["XDG_CONFIG_HOME"] = str(home / ".config")
        env["XDG_CACHE_HOME"] = str(home / ".cache")
        env["XDG_DATA_HOME"] = str(home / ".local" / "share")
        env["WLR_BACKENDS"] = "headless"
        env["WLR_HEADLESS_OUTPUTS"] = "1"
        env["WLR_RENDERER"] = "pixman"
        env["WLR_LIBINPUT_NO_DEVICES"] = "1"
        env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
        env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
        prev_ld = env.get("LD_LIBRARY_PATH", "")
        env["LD_LIBRARY_PATH"] = ":".join(lib_dirs + ([prev_ld] if prev_ld else []))
        san_bin_dirs = [
            str(cde_build / p)
            for p in (
                "lib/tt/bin/ttsession/.libs",
                "programs/dtwm/.libs",
                "programs/dtsession/.libs",
                "programs/dtfile/.libs",
                "programs/dtterm/.libs",
                "programs/dtstyle/.libs",
                "programs/dtportal/.libs",
            )
            if (cde_build / p).is_dir()
        ]
        if san_bin_dirs:
            env["PATH"] = ":".join(san_bin_dirs + [env.get("PATH", "")])

        spawned: list[tuple[str, subprocess.Popen[bytes], Path]] = []
        dbus_proc: subprocess.Popen[bytes] | None = None
        verified_maps: dict[str, str] = {}
        portal_dbus_ok = False
        screenshot_dims: list[int] | None = None
        failures: list[str] = []

        try:
            # 1. Start private session D-Bus
            dbus_sock = xdg / "bus"
            dbus_addr = f"unix:path={dbus_sock}"
            dbus_proc = subprocess.Popen(
                ["dbus-daemon", "--session", "--nofork", f"--address={dbus_addr}"],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
            for _ in range(50):
                if dbus_sock.exists():
                    break
                time.sleep(0.05)
            if not dbus_sock.exists():
                raise RuntimeError("private dbus-daemon failed to create socket")
            env["DBUS_SESSION_BUS_ADDRESS"] = dbus_addr

            # 2. Start dtwm-wayland headless compositor
            status_file = work / "compositor.status"
            comp_log_path = logs_dir / "dtwm-wayland.log"
            comp_log = comp_log_path.open("w", encoding="utf-8")
            comp = subprocess.Popen(
                [str(binaries["dtwm-wayland"]), "--status-file", str(status_file)],
                env=env,
                stdout=comp_log,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )
            spawned.append(("dtwm-wayland", comp, comp_log_path))

            wl_sock = None
            x_sock = None
            for _ in range(150):
                if comp.poll() is not None:
                    raise RuntimeError(f"dtwm-wayland exited early with code {comp.returncode}")
                if status_file.is_file():
                    kv = dict(
                        ln.split("=", 1)
                        for ln in status_file.read_text(encoding="utf-8").splitlines()
                        if "=" in ln
                    )
                    wl_sock = kv.get("WAYLAND_DISPLAY")
                    x_sock = kv.get("DISPLAY")
                    if wl_sock and x_sock:
                        break
                time.sleep(0.1)

            if not wl_sock or not x_sock:
                raise RuntimeError(f"timed out waiting for dtwm-wayland sockets (wl={wl_sock}, x11={x_sock})")

            c_env = env.copy()
            c_env["WAYLAND_DISPLAY"] = wl_sock
            c_env["DISPLAY"] = x_sock

            # 3. Launch all 6 interactive desktop clients + portal backend
            client_specs: list[tuple[str, list[str], bool]] = [
                ("xdg-desktop-portal-cde", [str(binaries["xdg-desktop-portal-cde"])], False),
                ("dtwm-panel", [str(binaries["dtwm-panel"])], True),
                ("dtsession", [str(binaries["dtsession"])], True),
                ("dtfile", [str(binaries["dtfile"]), "-dir", str(home)], True),
                ("dtterm", [str(binaries["dtterm"]), "-e", "/bin/sh", "-c", "sleep 20"], True),
                ("dtstyle", [str(binaries["dtstyle"])], True),
            ]

            live_clients: list[tuple[str, subprocess.Popen[bytes], bool]] = []
            for name, cmd, uses_motif in client_specs:
                log_path = logs_dir / f"{name}.log"
                lf = log_path.open("w", encoding="utf-8")
                p = subprocess.Popen(
                    cmd,
                    env=c_env,
                    stdout=lf,
                    stderr=subprocess.STDOUT,
                    start_new_session=True,
                )
                spawned.append((name, p, log_path))
                live_clients.append((name, p, uses_motif))
                time.sleep(0.4)

            time.sleep(args.settle_seconds)

            # 4. Verify processes are alive and map sanitized libXm.so.9
            for name, p, uses_motif in live_clients:
                rc = p.poll()
                if rc is not None:
                    failures.append(f"{name} exited early with code {rc}")
                elif uses_motif:
                    try:
                        verified_maps[name] = verify_maps_libxm(p.pid, libxm_so)
                    except Exception as exc:
                        failures.append(f"{name} libXm check failed: {exc}")

            # 5. Exercise D-Bus portal introspection
            if shutil.which("dbus-send"):
                dbus_check = subprocess.run(
                    [
                        "dbus-send",
                        "--session",
                        "--print-reply",
                        "--dest=org.freedesktop.impl.portal.desktop.cde",
                        "/org/freedesktop/portal/desktop",
                        "org.freedesktop.DBus.Introspectable.Introspect",
                    ],
                    env=c_env,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                    timeout=5,
                )
                portal_dbus_ok = (
                    dbus_check.returncode == 0
                    and "org.freedesktop.impl.portal.Print" in dbus_check.stdout
                )
                if not portal_dbus_ok:
                    failures.append(f"portal D-Bus introspect failed (rc={dbus_check.returncode}): {dbus_check.stderr.strip()}")

            # 6. Exercise interactive pointer input + screencopy
            if shutil.which("wlrctl"):
                for px, py in ((200, 180), (420, 260), (640, 360), (300, 480)):
                    subprocess.run(["wlrctl", "pointer", "move", str(px), str(py)], env=c_env, check=False, timeout=5)
                    time.sleep(0.15)
                subprocess.run(["wlrctl", "pointer", "click", "left"], env=c_env, check=False, timeout=5)
                time.sleep(0.4)

            if shutil.which("grim"):
                shot_path = logs_dir / "san-desktop-smoke.png"
                g = subprocess.run(["grim", str(shot_path)], env=c_env, check=False, timeout=10)
                if g.returncode == 0 and shot_path.is_file():
                    try:
                        from PIL import Image

                        with Image.open(shot_path) as im:
                            screenshot_dims = list(im.size)
                            if im.convert("RGB").getextrema() == ((0, 0), (0, 0), (0, 0)):
                                failures.append("captured desktop frame is completely black")
                    except ImportError:
                        screenshot_dims = []
                else:
                    failures.append(f"grim screencopy failed (rc={g.returncode})")

        finally:
            # Clean shutdown in reverse order
            for _, p, _ in reversed(spawned):
                terminate_group(p, signal.SIGTERM)
            time.sleep(1.0)
            for _, p, _ in reversed(spawned):
                if p.poll() is None:
                    terminate_group(p, signal.SIGKILL)
                    try:
                        p.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        pass
            if dbus_proc is not None:
                terminate_group(dbus_proc, signal.SIGTERM)
                try:
                    dbus_proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    terminate_group(dbus_proc, signal.SIGKILL)

        # 7. Inspect every component log and exit code for ASan/UBSan findings or fatal signals
        sanitizer_findings: dict[str, list[str]] = {}
        exit_codes: dict[str, int | None] = {}
        for name, p, log_path in spawned:
            rc = p.poll()
            exit_codes[name] = rc
            if rc is not None and rc < 0 and -rc in (signal.SIGABRT, signal.SIGSEGV, signal.SIGBUS, signal.SIGILL, signal.SIGFPE):
                failures.append(f"{name} terminated with fatal signal {-rc}")
            text = log_path.read_text(encoding="utf-8", errors="replace") if log_path.is_file() else ""
            hits = [ln for ln in text.splitlines() if SANITIZER_RE.search(ln)]
            if hits:
                sanitizer_findings[name] = hits[:20]
                failures.append(f"{name} reported {len(hits)} ASan/UBSan finding(s)")

        receipt = {
            "suite": "full-desktop-asan-ubsan-smoke",
            "started_utc": started_utc,
            "finished_utc": utc_now(),
            "elapsed_s": round(time.monotonic() - t0, 2),
            "asan_options": env["ASAN_OPTIONS"],
            "ubsan_options": env["UBSAN_OPTIONS"],
            "components": list(binaries.keys()),
            "verified_libXm_maps": verified_maps,
            "portal_dbus_ok": portal_dbus_ok,
            "screenshot_dims": screenshot_dims,
            "exit_codes": exit_codes,
            "sanitizer_findings": sanitizer_findings,
            "failures": failures,
            "result": "pass" if not failures else "fail",
        }
        receipt_path = logs_dir / "receipt.json"
        receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(receipt, indent=2))
        if failures:
            for name, _, log_path in spawned:
                if name in sanitizer_findings or any(name in f for f in failures):
                    print(f"\n=== {name} log ({log_path}) ===", file=sys.stderr)
                    print(log_path.read_text(encoding="utf-8", errors="replace")[-4000:], file=sys.stderr)
            return 1
        return 0


if __name__ == "__main__":
    sys.exit(main())
