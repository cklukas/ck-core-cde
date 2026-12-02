#!/usr/bin/env python3
"""Check the GTK theme name cde-color-sync publishes for each scheme.

GTK 3 has no built-in "Adwaita-dark": an unknown theme name falls back to
light Adwaita even with gtk-application-prefer-dark-theme=1.  A dark scheme
must therefore publish "<base>-dark" only when that theme is installed.  A
running GTK 3 application also keeps the prefer-dark value it read at start
and reloads only when the theme name changes, so for Adwaita both schemes use
a name that fixes the variant: Adwaita-dark when installed, otherwise the
CDE-Adwaita-dark / CDE-Adwaita-light wrapper themes that import GTK 3's
built-in stylesheets.  GTK 4 gets "Adwaita".  The checks run
`cde-color-sync --apply` without a display or session bus, so only the
gtk-3.0/gtk-4.0 settings.ini files and the wrapper are written, in a private
HOME.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def run_case(tool: Path, work: Path, scheme: str, themes: dict[str, list[str]],
             base: str | None = None) -> tuple[str, str]:
    """themes maps a location ("sys", "home", "data_home") to theme names."""
    home = work / "home"
    sysdata = work / "sysdata"
    for d in (home, sysdata):
        if d.exists():
            subprocess.run(["rm", "-rf", str(d)], check=True)
        d.mkdir(parents=True)
    roots = {
        "sys": sysdata / "themes",
        "home": home / ".themes",
        "data_home": home / ".local/share/themes",
    }
    for where, names in themes.items():
        for name in names:
            (roots[where] / name / "gtk-3.0").mkdir(parents=True)
    env = {
        "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
        "HOME": str(home),
        "XDG_CONFIG_HOME": str(home / ".config"),
        "XDG_DATA_DIRS": str(sysdata),
        "GSETTINGS_BACKEND": "memory",
    }
    if base:
        env["CK_CDE_GTK_THEME_BASE"] = base
    subprocess.run([str(tool), "--apply", scheme], env=env, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20)
    result = []
    for ver in ("gtk-3.0", "gtk-4.0"):
        ini = (home / ".config" / ver / "settings.ini").read_text(encoding="utf-8")
        kv = dict(ln.split("=", 1) for ln in ini.splitlines() if "=" in ln)
        result.append((kv.get("gtk-theme-name", ""), kv.get("gtk-application-prefer-dark-theme", "")))
    assert result[0][1] == result[1][1], f"prefer-dark differs between GTK 3 and 4: {result}"
    gtk4_want = "Adwaita" if result[0][0] in WRAPPERS else result[0][0]
    assert result[1][0] == gtk4_want, f"gtk-4.0 theme {result[1][0]!r}, want {gtk4_want!r}"
    for name, sheet in WRAPPERS.items():
        css_path = home / ".local/share/themes" / name / "gtk-3.0/gtk.css"
        if result[0][0] == name:
            css = css_path.read_text(encoding="utf-8")
            assert f"resource:///org/gtk/libgtk/theme/Adwaita/{sheet}\")" in css, css
            assert not (css_path.parent / "gtk-dark.css").exists()
        else:
            assert not css_path.exists(), f"{name} written although not used"
    return result[0]


WRAPPERS = {"CDE-Adwaita-dark": "gtk-contained-dark.css", "CDE-Adwaita-light": "gtk-contained.css"}


CASES = [
    # (scheme, installed themes, CK_CDE_GTK_THEME_BASE, expected name, expected prefer-dark)
    ("dark", {}, None, "CDE-Adwaita-dark", "1"),
    ("modern_dark", {}, None, "CDE-Adwaita-dark", "1"),
    ("light", {}, None, "CDE-Adwaita-light", "0"),
    ("light", {"sys": ["Adwaita-dark"]}, None, "CDE-Adwaita-light", "0"),
    ("dark", {"sys": ["Adwaita-dark"]}, None, "Adwaita-dark", "1"),
    ("dark", {"data_home": ["Adwaita-dark"]}, None, "Adwaita-dark", "1"),
    ("dark", {"sys": ["Yaru", "Yaru-dark"]}, None, "Yaru-dark", "1"),
    ("dark", {"sys": ["Yaru"]}, None, "Yaru", "1"),
    ("light", {"sys": ["Yaru", "Yaru-dark"]}, None, "Yaru", "0"),
    ("dark", {}, "Arc", "Arc", "1"),
    ("light", {}, "Arc", "Arc", "0"),
    ("dark", {"home": ["Arc-dark"]}, "Arc", "Arc-dark", "1"),
    ("high-contrast", {}, None, "HighContrast", "0"),
]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tool", default="./cde-color-sync")
    args = ap.parse_args()
    tool = Path(args.tool).resolve()
    with tempfile.TemporaryDirectory(prefix="color-sync-theme-") as td:
        for scheme, themes, base, want_name, want_dark in CASES:
            got = run_case(tool, Path(td), scheme, themes, base)
            assert got == (want_name, want_dark), (
                f"{scheme} with {themes} base={base}: got {got}, want {(want_name, want_dark)}")
    print(f"check-color-sync-theme: {len(CASES)} cases passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
