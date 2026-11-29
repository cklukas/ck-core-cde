#!/usr/bin/env python3
"""Standalone test for dtcm desktop alarm notifications (notify_desktop.c)."""

import json
import os
import subprocess
import sys
import tempfile
import time

MOCK_NOTIFY = r"""#!/usr/bin/env python3
import json, os, sys

def _ck_sanitize_list() -> str:
    import os, shlex, subprocess, tempfile
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    for var in ("CC", "CXX", "CLANG", "TT_COMPILE", "CSA_COMPILE", "CMSD_COMPILE",
                "SPC_COMPILE", "DTSVC_COMPILE", "DTSR_COMPILE", "DTMAIL_CC",
                "DTMAIL_COMPILE", "DIRSELECT_CC"):
        val = os.environ.get(var, "").strip()
        if val:
            cc = shlex.split(val)[:1]
            break
    else:
        cc = ["cc"]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src, exe = os.path.join(d, "p.c"), os.path.join(d, "p")
        with open(src, "w", encoding="utf-8") as f:
            f.write("int main(void) { return 0; }\n")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return "undefined"


_CK_SANITIZE_LIST = _ck_sanitize_list()

out = os.environ["MOCK_NOTIFY_OUT"]
with open(out, "w", encoding="utf-8") as f:
    json.dump(sys.argv[1:], f)
"""

C_HARNESS = r"""
#include <assert.h>
#include <stdlib.h>
#include "notify_desktop.h"

int main(int argc, char **argv)
{
    assert(argc >= 2);
    if (argv[1][0] == '1') {
        assert(dtcm_notify_reminder("-urgent budget review\n", "14:00 to 15:00") == 0);
    } else {
        setenv("DTCM_DESKTOP_NOTIFY", "0", 1);
        assert(dtcm_notify_reminder("Should not fire", "10:00") == 0);
    }
    return 0;
}
"""


def main() -> int:
    test_dir = os.path.dirname(os.path.abspath(__file__))
    dtcm_dir = os.path.dirname(test_dir)
    cc = os.environ.get("CC", "clang")

    with tempfile.TemporaryDirectory() as td:
        mock = os.path.join(td, "mock-notify-send")
        with open(mock, "w", encoding="utf-8") as f:
            f.write(MOCK_NOTIFY)
        os.chmod(mock, 0o755)

        src = os.path.join(td, "notify-test.c")
        exe = os.path.join(td, "notify-test")
        with open(src, "w", encoding="utf-8") as f:
            f.write(C_HARNESS)

        subprocess.run(
            [cc, "-O1", "-g", f"-fsanitize={_CK_SANITIZE_LIST}",
             f"-I{dtcm_dir}", src, os.path.join(dtcm_dir, "notify_desktop.c"),
             "-o", exe],
            check=True,
        )

        out_json = os.path.join(td, "out.json")
        env = dict(os.environ)
        env["DTCM_NOTIFY_BIN"] = mock
        env["MOCK_NOTIFY_OUT"] = out_json
        env["ASAN_OPTIONS"] = "detect_leaks=0"

        subprocess.run([exe, "1"], env=env, check=True)
        for _ in range(40):
            if os.path.exists(out_json) and os.path.getsize(out_json) > 0:
                break
            time.sleep(0.05)
        assert os.path.exists(out_json), "mock notify-send did not run"
        args = json.load(open(out_json, encoding="utf-8"))
        assert "--app-name=Calendar" in args
        assert "--icon=office-calendar" in args
        assert "--" in args
        sep_idx = args.index("--")
        assert args[sep_idx + 1] == "Calendar Reminder (14:00 to 15:00)"
        assert args[sep_idx + 2] == "-urgent budget review"
        print("ok    notify-send-invoked-with-flag-guard")

        os.unlink(out_json)
        subprocess.run([exe, "0"], env=env, check=True)
        time.sleep(0.2)
        assert not os.path.exists(out_json), "notification fired despite DTCM_DESKTOP_NOTIFY=0"
        print("ok    opt-out-respected")

    print("check-notify-desktop: all assertions passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
