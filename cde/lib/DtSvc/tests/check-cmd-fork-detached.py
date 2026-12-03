#!/usr/bin/env python3
"""Check that the command invoker never leaves the process of a local command a zombie.

CmdForkDetached is extracted verbatim from lib/DtSvc/DtUtil1/CmdMain.c (the
working tree, or another revision with --source-revision REV) and compiled
together with check-cmd-fork-detached.c under the sanitizers.  A revision
without CmdForkDetached forked the command with a plain fork(), which the
negative control stands in for.

Default: the test must pass.
With --source-revision REV: negative control; REV must FAIL the same test
(exit status 0 means the failure was observed).
"""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[3]
relative = "cde/lib/DtSvc/DtUtil1/CmdMain.c"
START = "static pid_t\nCmdForkDetached (void)\n{"
END = "\n}\n"
PLAIN_FORK = "static pid_t\nCmdForkDetached (void)\n{\n   return (fork ());\n}\n"


def sanitize_list(cc):
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src, exe = os.path.join(d, "p.c"), os.path.join(d, "p")
        Path(src).write_text("int main(void) { return 0; }\n", encoding="utf-8")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return "undefined"


ap = argparse.ArgumentParser()
ap.add_argument("--source-revision", help="git revision of the source to use as a negative control")
ap.add_argument("--worktree", type=Path, default=root)
args = ap.parse_args()

if args.source_revision:
    text = subprocess.run(["git", "-C", str(args.worktree), "show",
                           f"{args.source_revision}:{relative}"],
                          check=True, capture_output=True, text=True).stdout
else:
    text = (args.worktree / relative).read_text()

n = text.count(START)
if n == 1:
    start = text.index(START)
    function = text[start:text.index(END, start) + len(END)]
elif n == 0 and args.source_revision:
    function = PLAIN_FORK
else:
    sys.exit(f"CmdForkDetached found {n} times in {relative}, expected 1")

cc = shlex.split(os.environ.get("CC", "cc"))
san = sanitize_list(cc)
with tempfile.TemporaryDirectory(prefix="cmd-fork-detached-", dir=os.environ.get("TMPDIR")) as tmp:
    tmp = Path(tmp)
    (tmp / "cmd-fork-detached.inc").write_text(function)
    exe = tmp / "check-cmd-fork-detached"
    subprocess.run(cc + ["-std=gnu23", "-O1", "-g", "-Wall", "-Werror", f"-fsanitize={san}",
                         "-fno-sanitize-recover=all", f"-I{tmp}",
                         str(here / "check-cmd-fork-detached.c"), "-o", str(exe)], check=True)
    env = dict(os.environ, ASAN_OPTIONS="halt_on_error=1:detect_leaks=0",
               UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    res = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=60)
    sys.stdout.write(res.stdout)
    sys.stderr.write(res.stderr)

if args.source_revision:
    if res.returncode == 0:
        print(f"negative control: {args.source_revision} unexpectedly passes")
        sys.exit(1)
    print(f"negative control: {args.source_revision} fails as expected")
    sys.exit(0)
sys.exit(res.returncode)
