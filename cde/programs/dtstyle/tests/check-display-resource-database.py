#!/usr/bin/env python3
"""Check that dtstyle never replaces the display's resource database.

GetRootResourceManagerDatabase() (or, in older sources, the helper that it
replaced) and DupXrmResourceString() are extracted verbatim from Mouse.c and
compiled with check-display-resource-database.c against the real libX11 Xrm
code under AddressSanitizer and UndefinedBehaviorSanitizer.  A source guard
also rejects any XrmSetDatabase() call in the dtstyle program sources; only
the separate colour preview helper process may install its own database.

Default: the test must pass.
With --source-revision REV: negative control; REV must FAIL the same test
(exit status 0 means the failure was observed).
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
DTSTYLE = "cde/programs/dtstyle"
# The preview helper runs as its own process on its own display connection.
SET_DATABASE_ALLOWED = {"ColorPreviewHelper.c"}


def sanitizers(cc, tmp):
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    with tempfile.TemporaryDirectory(dir=tmp) as d:
        src, exe = Path(d) / "p.c", Path(d) / "p"
        src.write_text("int main(void) { return 0; }\n", encoding="utf-8")
        for san in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={san}", str(src), "-o", str(exe)],
                               capture_output=True)
            if r.returncode == 0 and subprocess.run([str(exe)]).returncode == 0:
                return san
    return "undefined"


def read_source(rev, name):
    if rev is None:
        return (REPO / DTSTYLE / name).read_text(encoding="utf-8")
    return subprocess.run(["git", "-C", str(REPO), "show", f"{rev}:{DTSTYLE}/{name}"],
                          check=True, capture_output=True, text=True).stdout


def list_sources(rev):
    if rev is None:
        return sorted(p.name for p in (REPO / DTSTYLE).glob("*.c"))
    out = subprocess.run(["git", "-C", str(REPO), "ls-tree", "--name-only", rev, f"{DTSTYLE}/"],
                         check=True, capture_output=True, text=True).stdout
    return sorted(Path(l).name for l in out.splitlines() if l.endswith(".c"))


def extract(text, anchor):
    if text.count(anchor) != 1:
        raise SystemExit(f"expected anchor {anchor!r} once, found {text.count(anchor)}")
    start = text.index(anchor)
    i = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[start:i] + "\n\n"


def run(rev, tmp):
    failures = []
    for name in list_sources(rev):
        if name in SET_DATABASE_ALLOWED:
            continue
        code = re.sub(r"/\*.*?\*/", "", read_source(rev, name), flags=re.S)
        if re.search(r"\bXrmSetDatabase\s*\(", code):
            failures.append(f"{name} installs a resource database on the display")

    mouse = read_source(rev, "Mouse.c")
    helper = ("static XrmDatabase\nGetRootResourceManagerDatabase("
              if "GetRootResourceManagerDatabase(" in mouse
              else "static void\nRefreshXrmDatabaseFromRoot(")
    extracted = extract(mouse, helper) + extract(
        mouse, "static char *\nDupXrmResourceString(")
    test_c = (HERE / "check-display-resource-database.c").read_text(encoding="utf-8")
    test_c = test_c.replace("/* @@EXTRACTED@@ */", extracted)

    cc = shlex.split(os.environ.get("CC", "cc"))
    src, exe = Path(tmp) / "t.c", Path(tmp) / "t"
    src.write_text(test_c, encoding="utf-8")
    cmd = (cc + ["-std=c23", "-g", "-O1", f"-fsanitize={sanitizers(cc, tmp)}",
                 "-fno-sanitize-recover=all"]
           + shlex.split(os.environ.get("CPPFLAGS", "")) + [str(src), "-o", str(exe)]
           + shlex.split(os.environ.get("LDFLAGS", "")) + ["-lX11"])
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stderr)
        raise SystemExit("check-display-resource-database: compile failed")
    r = subprocess.run([str(exe)], capture_output=True, text=True,
                       env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"})
    sys.stdout.write(r.stdout)
    if r.returncode != 0:
        failures.append(r.stderr.strip().splitlines()[0] if r.stderr.strip() else
                        f"runtime exit status {r.returncode}")
    return failures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source-revision")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        failures = run(args.source_revision, tmp)
    for f in failures:
        print(f"check-display-resource-database: {f}")
    if args.source_revision:
        if failures:
            print(f"check-display-resource-database: negative control "
                  f"{args.source_revision} failed as expected")
            return 0
        print(f"check-display-resource-database: {args.source_revision} unexpectedly passed")
        return 1
    if failures:
        return 1
    print("check-display-resource-database: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
