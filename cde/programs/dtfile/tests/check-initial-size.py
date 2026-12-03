#!/usr/bin/env python3
"""Verify dtfile HiDPI- and content-aware initial window sizing."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

here = Path(__file__).resolve().parent
cc = shlex.split(os.environ.get("CC", "cc"))

with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    exe = os.path.join(d, "check-initial-size")
    cmd = cc + ["-O2", "-Wall", str(here / "check-initial-size.c"), "-o", exe, "-lm"]
    subprocess.run(cmd, check=True)
    env = os.environ.copy()
    env["TMPDIR"] = d
    subprocess.run([exe], check=True, env=env)
