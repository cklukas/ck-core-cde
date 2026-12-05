#!/usr/bin/env python3
"""ASan/UBSan unit test for dtcm Undo ring buffer (undo_stack.c)."""
import os
import subprocess
import sys
import tempfile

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


C_TEST = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "undo_stack.h"

static int g_notified = 0;
static void on_change(void) { g_notified++; }

int main(void)
{
    dtcm_undo_clear();
    assert(!dtcm_undo_can_undo());
    assert(dtcm_undo_count() == 0);

    dtcm_undo_push_delete(1000, 4600, 1, "Meeting A\nLocation: Room 1\nCategory: Work");
    dtcm_undo_push_reschedule(2000, 5600, 3800, 7400, 1, "Meeting B");
    assert(dtcm_undo_can_undo());
    assert(dtcm_undo_count() == 2);

    DtcmUndoEntry e;
    assert(dtcm_undo_pop(&e) == 1);
    assert(e.kind == DTCM_UNDO_RESCHEDULE);
    assert(e.old_start == 2000 && e.old_end == 5600);
    assert(e.new_start == 3800 && e.new_end == 7400);
    assert(strcmp(e.summary, "Meeting B") == 0);

    assert(dtcm_undo_pop(&e) == 1);
    assert(e.kind == DTCM_UNDO_DELETE);
    assert(e.old_start == 1000 && e.old_end == 4600);
    assert(strstr(e.summary, "Meeting A") != NULL);
    assert(!dtcm_undo_can_undo());
    assert(dtcm_undo_pop(&e) == 0);
    printf("ok    undo-push-pop\n");

    /* Ring wraparound (> DTCM_UNDO_MAX entries) */
    for (int i = 0; i < DTCM_UNDO_MAX + 5; i++) {
        char buf[32];
        snprintf(buf, sizeof(buf), "Item %d", i);
        dtcm_undo_push_delete(100 + i, 200 + i, 1, buf);
    }
    assert(dtcm_undo_count() == DTCM_UNDO_MAX);
    assert(dtcm_undo_pop(&e) == 1);
    assert(strcmp(e.summary, "Item 14") == 0);
    for (int i = 0; i < DTCM_UNDO_MAX - 1; i++)
        assert(dtcm_undo_pop(&e) == 1);
    assert(strcmp(e.summary, "Item 5") == 0);
    assert(dtcm_undo_count() == 0);
    printf("ok    undo-ring-wraparound\n");

    /* The change notification drives the toolbar's Undo button. */
    dtcm_undo_set_change_notify(on_change);
    g_notified = 0;
    dtcm_undo_push_delete(1, 2, 1, "x");
    assert(g_notified == 1);
    assert(dtcm_undo_pop(&e) == 1);
    assert(g_notified == 2);
    assert(dtcm_undo_pop(&e) == 0);   /* nothing popped: no notification */
    assert(g_notified == 2);
    dtcm_undo_clear();
    assert(g_notified == 3);
    dtcm_undo_set_change_notify(NULL);
    dtcm_undo_push_delete(1, 2, 1, "x");
    assert(g_notified == 3);
    dtcm_undo_clear();
    printf("ok    undo-change-notify\n");

    /* Summary + time edit undo and add undo */
    dtcm_undo_push_edit(1000, 4600, 2000, 5600, 1,
                        "Old Title\nLocation: Room 1\nCategory: Work",
                        "New Title\nLocation: Room 1\nCategory: Important");
    dtcm_undo_push_add(3000, 6600, 1, "Pasted Event");
    assert(dtcm_undo_count() == 2);
    assert(dtcm_undo_pop(&e) == 1);
    assert(e.kind == DTCM_UNDO_ADD);
    assert(e.new_start == 3000 && e.new_end == 6600);
    assert(strcmp(e.summary, "Pasted Event") == 0);
    assert(dtcm_undo_pop(&e) == 1);
    assert(e.kind == DTCM_UNDO_RESCHEDULE);
    assert(e.old_start == 1000 && e.new_start == 2000);
    assert(strcmp(e.old_summary, "Old Title\nLocation: Room 1\nCategory: Work") == 0);
    assert(strcmp(e.summary, "New Title\nLocation: Room 1\nCategory: Important") == 0);
    printf("ok    undo-edit-and-add\n");

    return 0;
}
"""


def main() -> int:
    test_dir = os.path.dirname(os.path.abspath(__file__))
    dtcm_dir = os.path.dirname(test_dir)
    cc = os.environ.get("CC", "clang")

    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, "undo-test.c")
        exe = os.path.join(td, "undo-test")
        with open(src, "w", encoding="utf-8") as f:
            f.write(C_TEST)
        subprocess.run(
            [cc, "-O1", "-g", f"-fsanitize={_CK_SANITIZE_LIST}",
             f"-I{dtcm_dir}", src,
             os.path.join(dtcm_dir, "undo_stack.c"),
             "-o", exe],
            check=True,
        )
        env = dict(os.environ)
        env["ASAN_OPTIONS"] = "detect_leaks=0"
        subprocess.run([exe], env=env, check=True)
    print("check-undo-stack: all assertions passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
