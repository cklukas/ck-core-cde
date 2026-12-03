#!/usr/bin/env python3
"""Check that a process-tree session started with -p -W PID ends with its owner.

check-owner-exit.py SRCDIR TTSESSION

SRCDIR is lib/tt/bin/ttsession of the source tree, TTSESSION the built
ttsession.  A session started with ttsession -p has no root process, so
before -W nothing ended it: every login of the Wayland desktop (dtwm-wayland
and dtsession start one) and every test run left a ttsession behind.  The
test starts sessions the way they do, in the background (the default), owned
by a stand-in process, and needs the portmapper to register with; it is
skipped without it.
  - while the owner runs, the session serves;
  - when the owner exits, the session exits and leaves the portmapper;
  - an owner that does not exist is refused;
  - a session without -W still outlives the process that started it.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

srcdir = Path(sys.argv[1]).resolve()
ttsession = Path(sys.argv[2]).resolve()
work = Path(tempfile.mkdtemp(prefix="tt-owner-", dir=os.environ.get("TMPDIR")))
failures = []
stray = []


def finish():
    for pid in stray:
        try:
            os.kill(pid, 15)
        except OSError:
            pass
    shutil.rmtree(work, ignore_errors=True)
    print("%d checks failed" % len(failures) if failures else "all checks passed")
    sys.exit(1 if failures else 0)


def check(name, ok, detail=""):
    print("%-5s %s" % ("ok" if ok else "FAIL", name))
    if not ok:
        failures.append(name)
        for line in str(detail).splitlines()[:8]:
            print("      " + line)


if shutil.which("rpcinfo") is None or subprocess.run(
    ["rpcinfo", "-p", "127.0.0.1"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
).returncode != 0:
    print("skip  no portmapper to register a session with")
    finish()

env = dict(os.environ)
env.pop("DISPLAY", None)
env.pop("TT_SESSION", None)
env.pop("_SUN_TT_SESSION", None)
env["HOME"] = str(work)


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    # a zombie is not alive
    try:
        with open("/proc/%d/stat" % pid) as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return True


def registered(prog):
    r = subprocess.run(["rpcinfo", "-p"], text=True, capture_output=True)
    return [l for l in r.stdout.splitlines() if l.split()[:1] == [prog]]


def start(args):
    """Start a background session as dtwm-wayland and dtsession do.

    Return the exit status of the starting ttsession and the id it printed.
    The id is one line: the daemon that serves the session keeps the output
    open, so read the line, as they do, instead of waiting for its end."""
    p = subprocess.Popen([str(ttsession)] + args, env=env, cwd=work, text=True,
                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE)
    line = p.stdout.readline()
    code = p.wait(timeout=60)
    p.stdout.close()
    err = p.stderr.read() if code else ""
    p.stderr.close()
    return code, line.strip(), err


def wait_gone(pid, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if not alive(pid):
            return True
        time.sleep(0.1)
    return not alive(pid)


# 1. a session owned by a running process serves, and ends with it
owner = subprocess.Popen(["sleep", "600"])
code, sid, err = start(["-s", "-p", "-W", str(owner.pid)])
fields = sid.split()
check("-p -W starts a session and prints its id", code == 0 and len(fields) >= 8,
      "status %r id %r %s" % (code, sid, err))
if code != 0 or len(fields) < 8:
    owner.kill()
    finish()
server = int(fields[1])
prog = fields[2]
stray.append(server)
time.sleep(1.0)
check("the session serves while its owner runs", alive(server) and registered(prog))
owner.kill()
owner.wait()
check("the session exits when its owner exits", wait_gone(server, 10))
left = registered(prog)
check("... and takes itself out of the portmapper", not left, "\n".join(left))

# 2. a session owned by a process that ended before it started is refused
gone = subprocess.Popen(["true"])
gone.wait()
code, sid, err = start(["-s", "-p", "-W", str(gone.pid)])
check("an owner that does not exist is refused", code != 0 and not sid,
      "status %r id %r" % (code, sid))
code, sid, err = start(["-s", "-p", "-W", "x12"])
check("a malformed owner is refused", code != 0 and not sid, "status %r id %r" % (code, sid))

# 3. without -W the session outlives the process that started it: the leak
# that -W is for
starter = subprocess.Popen(["sleep", "600"])
code, sid, err = start(["-s", "-p"])
fields = sid.split()
if code == 0 and len(fields) >= 8:
    server = int(fields[1])
    stray.append(server)
    starter.kill()
    starter.wait()
    check("without -W the session stays (as before)", not wait_gone(server, 3))
    os.kill(server, 15)
    wait_gone(server, 10)
    for vers in ("1", "4"):
        subprocess.run(["rpcinfo", "-d", fields[2], vers], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
else:
    starter.kill()
    check("a session without -W starts", False, "status %r id %r %s" % (code, sid, err))
finish()
