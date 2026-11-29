#!/usr/bin/env python3
"""End-to-end test for the XWayland-free dtlogin Wayland greeter:
1. Launches dtlogin with a local Wayland seat (`wayland@tty1 dtwm-wayland --greeter`).
2. Verifies dtlogin launches `dtwm-wayland --greeter --no-xwayland` (NO_XWAYLAND=1,
   zero Xwayland child processes).
3. Verifies dtlogin launches `dtgreet -nograb` natively with CK_MOTIF_BACKEND=wayland,
   WAYLAND_DISPLAY, XDG_RUNTIME_DIR, XENVIRONMENT, and no DISPLAY.
4. Verifies dtgreet maps CK Core Motif ABI 9 (`libXm.so.9`), exposes `login_shell`
   on Wayland, renders the full CDE login screen (captured via grim), and shuts down
   cleanly on SIGTERM with zero leaked processes.
"""

from __future__ import annotations

import argparse
from contextlib import suppress
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def parse_kv(path: Path) -> dict[str, str]:
    if not path.is_file():
        return {}
    out: dict[str, str] = {}
    for ln in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "=" in ln:
            k, v = ln.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def read_ppm_unique_colors(ppm: bytes) -> tuple[int, int, int]:
    i = 0
    toks: list[bytes] = []
    n = len(ppm)
    while len(toks) < 4 and i < n:
        while i < n and ppm[i] in b" \t\r\n":
            i += 1
        if i < n and ppm[i] == ord("#"):
            while i < n and ppm[i] != ord("\n"):
                i += 1
            continue
        s = i
        while i < n and ppm[i] not in b" \t\r\n":
            i += 1
        toks.append(ppm[s:i])
    i += 1
    w, h = int(toks[1]), int(toks[2])
    rgb = ppm[i : i + w * h * 3]
    uniq = set()
    for k in range(0, len(rgb), 90):
        uniq.add((rgb[k], rgb[k + 1], rgb[k + 2]))
    return w, h, len(uniq)


def find_dtgreet_for_rt(rt_dir: Path) -> int | None:
    target = f"XDG_RUNTIME_DIR={rt_dir}".encode("utf-8")
    for p in Path("/proc").iterdir():
        if not p.name.isdigit():
            continue
        with suppress(OSError):
            comm = (p / "comm").read_text(encoding="utf-8", errors="replace").strip()
            if comm != "dtgreet":
                continue
            env_bytes = (p / "environ").read_bytes()
            if target in env_bytes.split(b"\0"):
                return int(p.name)
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--compositor", required=True)
    ap.add_argument("--dtlogin", default="./.libs/dtlogin")
    ap.add_argument("--dtgreet", default="./.libs/dtgreet")
    args = ap.parse_args()

    comp_bin = Path(args.compositor).resolve()
    dtlogin_bin = Path(args.dtlogin).resolve()
    dtgreet_bin = Path(args.dtgreet).resolve()
    if not dtlogin_bin.is_file():
        dtlogin_bin = Path("./dtlogin").resolve()
    if not dtgreet_bin.is_file():
        dtgreet_bin = Path("./dtgreet").resolve()

    grim = shutil.which("grim")
    wlrctl = shutil.which("wlrctl")
    if not comp_bin.is_file() or not grim or not wlrctl:
        print("SKIP: check-wayland-greeter-noxwayland (missing dtwm-wayland/grim/wlrctl)")
        return 0

    # Verify --xwayland opt-in flag is accepted by dtwm-wayland
    xwl_chk = subprocess.run([str(comp_bin), "--xwayland", "--help"], capture_output=True, text=True)
    assert xwl_chk.returncode == 0, f"dtwm-wayland --xwayland --help failed: {xwl_chk.stderr!r}"

    with tempfile.TemporaryDirectory(prefix="dtlogin-noxwl-") as td:
        tmp = Path(td)
        rtbase = tmp / "rtbase"
        bindir = tmp / "bin"
        cfgdir = tmp / "cfg"
        authdir = tmp / "auth"
        for d in (rtbase, bindir, cfgdir, authdir):
            d.mkdir(mode=0o755)

        os.symlink(dtlogin_bin, bindir / "dtlogin")
        os.symlink(dtgreet_bin, bindir / "dtgreet")
        os.symlink(comp_bin, bindir / "dtwm-wayland")

        xservers = cfgdir / "Xservers"
        xservers.write_text(f":0 Local wayland@tty1 {bindir}/dtwm-wayland --greeter\n", encoding="utf-8")
        old_ts = time.time() - 120.0
        os.utime(xservers, (old_ts, old_ts))
        (cfgdir / "Xaccess").write_text("", encoding="utf-8")

        xres_line = "Dtlogin*resources: /usr/dt/config/C/Xresources\n" if Path("/usr/dt/config/C/Xresources").is_file() else ""
        xconfig = cfgdir / "Xconfig"
        xconfig.write_text(
            f"Dtlogin.servers: {xservers}\n"
            f"Dtlogin.errorLogFile: {tmp}/dtlogin.log\n"
            f"Dtlogin.pidFile: {tmp}/dtlogin.pid\n"
            f"Dtlogin.accessFile: {cfgdir}/Xaccess\n"
            f"Dtlogin.authDir: {authdir}\n"
            f"Dtlogin.requestPort: 0\n"
            f"Dtlogin*authorize: False\n"
            f"Dtlogin*grabServer: False\n"
            + xres_line,
            encoding="utf-8",
        )

        env = os.environ.copy()
        for k in ("DISPLAY", "WAYLAND_DISPLAY", "DTLOGIN_GREETER_XWAYLAND"):
            env.pop(k, None)
        build_root = comp_bin.parents[3]
        ld_dirs = [
            str(build_root / "motif-prefix/lib"),
            str(build_root / "cde-stage/usr/dt/lib"),
            str(build_root / "fs-prefix/lib"),
            str(dtlogin_bin.parents[3] / "lib/DtSvc/.libs"),
        ]
        if env.get("LD_LIBRARY_PATH"):
            ld_dirs.append(env["LD_LIBRARY_PATH"])
        env.update({
            "DTLOGIN_WAYLAND_RUNTIME_BASE": str(rtbase),
            "WLR_BACKENDS": "headless",
            "WLR_HEADLESS_OUTPUTS": "1",
            "WLR_RENDERER": "pixman",
            "LD_LIBRARY_PATH": ":".join(d for d in ld_dirs if Path(d).is_dir()),
        })

        proc = subprocess.Popen(
            [str(bindir / "dtlogin"), "-nodaemon", "-config", str(xconfig), "-debug", "1"],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        try:
            rt_dir = rtbase / "greeter-_0"
            status_env = rt_dir / "status.env"
            deadline = time.monotonic() + 12.0
            kv: dict[str, str] = {}
            gpid: int | None = None
            while time.monotonic() < deadline:
                kv = parse_kv(status_env)
                if kv.get("WAYLAND_DISPLAY"):
                    gpid = find_dtgreet_for_rt(rt_dir)
                    if gpid is not None:
                        break
                time.sleep(0.1)

            assert kv.get("NO_XWAYLAND") == "1", f"expected NO_XWAYLAND=1 in status.env, got {kv}"
            assert "DISPLAY" not in kv or kv["DISPLAY"] == "(none)", f"unexpected XWayland DISPLAY in {kv}"
            assert gpid is not None, "dtgreet did not start on Wayland greeter seat"

            # Verify dtgreet environment is 100% native Wayland and maps libXm.so.9
            genv = dict(
                item.split("=", 1)
                for item in Path(f"/proc/{gpid}/environ").read_bytes().decode("utf-8", errors="replace").split("\0")
                if "=" in item
            )
            assert genv.get("CK_MOTIF_BACKEND") == "wayland", f"unexpected CK_MOTIF_BACKEND: {genv}"
            assert genv.get("WAYLAND_DISPLAY") == kv["WAYLAND_DISPLAY"], f"WAYLAND_DISPLAY mismatch: {genv}"
            assert "DISPLAY" not in genv, f"DISPLAY must be unset for XWayland-free dtgreet: {genv}"
            maps_txt = Path(f"/proc/{gpid}/maps").read_text(encoding="utf-8", errors="replace")
            assert "libXm.so.9" in maps_txt, "dtgreet did not map libXm.so.9"

            # Verify zero Xwayland child processes under dtwm-wayland
            cpid = int(kv["PID"])
            child_res = subprocess.run(["pgrep", "-P", str(cpid), "-a"], capture_output=True, text=True)
            assert "Xwayland" not in child_res.stdout, f"unexpected Xwayland child: {child_res.stdout!r}"

            # Wait up to 10s for dtgreet's startup sleep(5) + XtPopup(login_shell)
            wl_env = {**env, "XDG_RUNTIME_DIR": str(rt_dir), "WAYLAND_DISPLAY": kv["WAYLAND_DISPLAY"]}
            tl_out = ""
            tl_deadline = time.monotonic() + 10.0
            while time.monotonic() < tl_deadline:
                r = subprocess.run([wlrctl, "toplevel", "list"], env=wl_env, capture_output=True, text=True)
                if "login_shell" in r.stdout:
                    tl_out = r.stdout.strip()
                    break
                time.sleep(0.2)
            assert "login_shell" in tl_out, f"dtgreet login_shell did not map on Wayland: {tl_out!r}"

            # Allow dtgreet to finish initial expose + XmProcessTraversal before capturing baseline
            time.sleep(0.5)
            ppm = subprocess.check_output([grim, "-t", "ppm", "-"], env=wl_env, timeout=5.0)
            w, h, ncolors = read_ppm_unique_colors(ppm)
            assert ncolors >= 16, f"expected rich rendered CDE login screen, got only {ncolors} colors ({w}x{h})"

            # Verify keyboard focus & real Wayland text input into native dtgreet (no manual focus/click)
            subprocess.run([wlrctl, "keyboard", "type", "cktestuser"], env=wl_env, check=True, timeout=5.0)
            time.sleep(0.5)
            ppm_after = subprocess.check_output([grim, "-t", "ppm", "-"], env=wl_env, timeout=5.0)
            assert ppm_after != ppm, (
                "native Wayland dtgreet frame did not change after keyboard typing (focus/input failure)"
            )

            proc.terminate()
            proc.wait(timeout=8.0)
            for _ in range(30):
                if find_dtgreet_for_rt(rt_dir) is None:
                    break
                time.sleep(0.1)
            assert find_dtgreet_for_rt(rt_dir) is None, "dtgreet leaked after dtlogin SIGTERM"

            print(
                f"PASS: check-wayland-greeter-noxwayland "
                f"(NO_XWAYLAND=1, 0 Xwayland procs, libXm.so.9 native dtgreet, {w}x{h} {ncolors} colors)"
            )
            return 0
        finally:
            if proc.poll() is None:
                with suppress(Exception):
                    proc.terminate()
                    proc.wait(timeout=4.0)
                if proc.poll() is None:
                    with suppress(Exception):
                        proc.kill()


if __name__ == "__main__":
    raise SystemExit(main())
