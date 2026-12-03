#!/usr/bin/env python3
"""Verify dtfile navigation history, status counts, place filtering and label ellipsis."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

here = Path(__file__).resolve().parent
cc = shlex.split(os.environ.get("CC", "cc"))

with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    exe = os.path.join(d, "check-nav-model")
    cmd = cc + ["-O2", "-Wall", str(here / "check-nav-model.c"), "-o", exe]
    subprocess.run(cmd, check=True)
    env = os.environ.copy()
    env["TMPDIR"] = d
    subprocess.run([exe], check=True, env=env)
