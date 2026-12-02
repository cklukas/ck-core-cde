#!/usr/bin/env python3
"""Check the 0070.dtdesktopenv session hook (Qt theme and Motif AT-SPI2 bridge).

The hook is sourced by the X11 Xsession (Xsession.d) and by Xsession.wayland,
so it is exercised under every POSIX-family shell found here (always sh; ksh,
dash and bash when installed) with "set -eu", against a fake sysroot for the
Qt plugin directories and a fake gsettings command.
"""
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile

CONFIG = Path(__file__).resolve().parents[1] / "config"
HOOK = CONFIG / "0070.dtdesktopenv"
WAYLAND = Path(__file__).resolve().parents[3] / "debian" / "Xsession.wayland"
SM_WAYLAND = Path(__file__).resolve().parents[2] / "dtsession" / "SmWayland.c"

QT6_GTK3 = "usr/lib/x86_64-linux-gnu/qt6/plugins/platformthemes/libqgtk3.so"
QT6_PORTAL = "usr/lib/x86_64-linux-gnu/qt6/plugins/platformthemes/libqxdgdesktopportal.so"
QT5_GTK3 = "usr/lib/qt5/plugins/platformthemes/libqgtk3.so"
QT6_LIB64 = "usr/lib64/qt6/plugins/platformthemes/libqxdgdesktopportal.so"

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def shells():
    found = ["sh"]
    for name in ("ksh", "dash", "bash"):
        if shutil.which(name):
            found.append(name)
    return found


def run(shell, work, plugins=(), conf=None, screen_reader=None, gsettings=True,
        env_extra=None, home=True):
    root = work / "root"
    shutil.rmtree(root, ignore_errors=True)
    for rel in plugins:
        path = root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"")
    home_dir = work / "home"
    shutil.rmtree(home_dir, ignore_errors=True)
    (home_dir / ".dt").mkdir(parents=True)
    if conf is not None:
        (home_dir / ".dt" / "accessibility.conf").write_text(conf)
    gs = work / "fake-gsettings"
    gs.write_text(
        "#!/bin/sh\n"
        '[ "$1 $2 $3" = "get org.gnome.desktop.a11y.applications screen-reader-enabled" ] || exit 1\n'
        'if [ -n "${FAKE_SR:-}" ]; then echo "$FAKE_SR"; exit 0; fi\n'
        'echo "No such schema" >&2; exit 1\n'
    )
    gs.chmod(gs.stat().st_mode | stat.S_IXUSR)

    env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "CK_CDE_SYSROOT": str(root)}
    if home:
        env["HOME"] = str(home_dir)
    env["CK_CDE_GSETTINGS"] = str(gs) if gsettings else str(work / "missing-gsettings")
    if screen_reader is not None:
        env["FAKE_SR"] = screen_reader
    env.update(env_extra or {})
    script = (
        'set -eu\n'
        f'. "{HOOK}"\n'
        'echo "QT=${QT_QPA_PLATFORMTHEME:-<unset>}"\n'
        'echo "XM=${XM_ACCESSIBILITY:-<unset>}"\n'
        'set | grep "^_dtde_" || true\n'
        'echo done\n'
    )
    proc = subprocess.run([shell, "-c", script], env=env, capture_output=True, text=True, timeout=30)
    out = {}
    leaked = []
    for line in proc.stdout.splitlines():
        if line.startswith("_dtde_"):
            leaked.append(line)
        elif "=" in line:
            k, v = line.split("=", 1)
            out[k] = v
    ok = proc.returncode == 0 and proc.stdout.rstrip().endswith("done")
    return ok, out, leaked, proc


def main():
    check(HOOK.is_file(), f"{HOOK} missing")
    check(os.access(HOOK, os.X_OK), "0070.dtdesktopenv must be executable: Xsession only sources -x files")
    am = (CONFIG / "Makefile.am").read_text()
    check("0070.dtdesktopenv" in am.split("dist_xsess_SCRIPTS", 1)[1].splitlines()[0],
          "Makefile.am must install 0070.dtdesktopenv into Xsession.d")
    wl = WAYLAND.read_text()
    check("/usr/dt/config/Xsession.d/0070.dtdesktopenv" in wl, "Xsession.wayland must source the hook")
    check(wl.count("QT_QPA_PLATFORMTHEME") >= 2,
          "Xsession.wayland must export QT_QPA_PLATFORMTHEME to the activation environment")
    check("atspi_bridge" not in wl, "Xsession.wayland must not duplicate the hook's accessibility logic")
    sm = SM_WAYLAND.read_text()
    vars_start = sm.index("activation_vars='")
    vars_text = sm[vars_start:sm.index("';", vars_start)]
    for var in ("QT_QPA_PLATFORMTHEME", "XM_ACCESSIBILITY"):
        check(var in vars_text, f"dtsession --wayland must export {var} to the activation environment")

    cases = [
        # (name, kwargs, expected QT, expected XM)
        # The bridge is on by default; only a saved "off" without a running
        # screen reader exports XM_ACCESSIBILITY=0.
        ("qt6 gtk3 preferred", dict(plugins=(QT6_GTK3, QT6_PORTAL, QT5_GTK3)), "gtk3", "1"),
        ("qt6 portal without gtk3", dict(plugins=(QT6_PORTAL, QT5_GTK3)), "xdgdesktopportal", "1"),
        ("qt6 portal in lib64", dict(plugins=(QT6_LIB64,)), "xdgdesktopportal", "1"),
        ("qt5 gtk3 only", dict(plugins=(QT5_GTK3,)), "gtk3", "1"),
        ("no qt plugins", dict(), "<unset>", "1"),
        ("user qt theme wins", dict(plugins=(QT6_GTK3,), env_extra={"QT_QPA_PLATFORMTHEME": "kde"}),
         "kde", "1"),
        ("style manager bridge on", dict(conf="sticky_keys=1\natspi_bridge=1\n"), "<unset>", "1"),
        ("style manager spaced yes", dict(conf="atspi_bridge = yes\r\n"), "<unset>", "1"),
        ("legacy key", dict(conf="xm_accessibility=on\n"), "<unset>", "1"),
        ("conf without bridge key", dict(conf="sticky_keys=1\n"), "<unset>", "1"),
        ("unrecognised value keeps default", dict(conf="atspi_bridge=maybe\n"), "<unset>", "1"),
        ("last value wins", dict(conf="atspi_bridge=0\natspi_bridge=1\n"), "<unset>", "1"),
        ("screen reader overrides saved off", dict(conf="atspi_bridge=0\n", screen_reader="true"),
         "<unset>", "1"),
        ("screen reader without conf", dict(screen_reader="true"), "<unset>", "1"),
        ("screen reader off, default on", dict(screen_reader="false"), "<unset>", "1"),
        ("saved off, no reader", dict(conf="atspi_bridge=0\n", screen_reader="false"), "<unset>", "0"),
        ("saved Off with CRLF", dict(conf="atspi_bridge = Off\r\n"), "<unset>", "0"),
        ("legacy key off", dict(conf="xm_accessibility=false\n"), "<unset>", "0"),
        ("saved off, schema missing", dict(conf="atspi_bridge=0\n"), "<unset>", "0"),
        ("saved off, gsettings missing", dict(conf="atspi_bridge=no\n", gsettings=False, screen_reader="true"),
         "<unset>", "0"),
        ("explicit env wins", dict(screen_reader="true", env_extra={"XM_ACCESSIBILITY": "0"}), "<unset>", "0"),
        ("explicit env on wins over saved off", dict(conf="atspi_bridge=0\n", env_extra={"XM_ACCESSIBILITY": "1"}),
         "<unset>", "1"),
        ("no HOME under set -u", dict(home=False, plugins=(QT6_GTK3,)), "gtk3", "1"),
    ]

    tmp_base = os.environ.get("TMPDIR") or None
    with tempfile.TemporaryDirectory(prefix="dtdesktopenv-", dir=tmp_base) as d:
        work = Path(d)
        for shell in shells():
            for name, kwargs, want_qt, want_xm in cases:
                ok, out, leaked, proc = run(shell, work, **kwargs)
                label = f"[{shell}] {name}"
                check(ok, f"{label}: hook failed rc={proc.returncode} stderr={proc.stderr.strip()!r}")
                check(out.get("QT") == want_qt, f"{label}: QT_QPA_PLATFORMTHEME={out.get('QT')!r}, want {want_qt!r}")
                check(out.get("XM") == want_xm, f"{label}: XM_ACCESSIBILITY={out.get('XM')!r}, want {want_xm!r}")
                check(not leaked, f"{label}: leaked helper variables {leaked}")
        print(f"check-desktop-env: shells tested: {', '.join(shells())}")

    if failures:
        for f in failures:
            print("FAIL:", f, file=sys.stderr)
        return 1
    print("check-desktop-env: all desktop environment hook checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
