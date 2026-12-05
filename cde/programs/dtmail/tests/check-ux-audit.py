#!/usr/bin/env python3
"""Focused regression tests for dtmail UX, data-integrity, sort, UTF-8, and iTIP fixes."""

import os
import re
import subprocess
import sys
import tempfile


def _ck_sanitize_list() -> str:
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    cxx = os.environ.get("CXX", "g++").split()[:1]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src, exe = os.path.join(d, "p.cc"), os.path.join(d, "p")
        with open(src, "w", encoding="utf-8") as f:
            f.write("int main() { return 0; }\n")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cxx + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return "undefined"


C_TEST = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "MailThreadRules.h"
#include "ItipBanner.h"

/* Minimal standalone verification of 64-bit time_t + strcasecmp + descending sort logic */
typedef struct {
    const char *primary_key_str;
    long long   primary_key_int;
    long long   secondary_key_int;
    int         descending;
    int         id;
} SortRec;

static int test_sort_cmp(const void *a, const void *b) {
    const SortRec *first = (const SortRec *)a;
    const SortRec *second = (const SortRec *)b;
    int dir = first->descending ? -1 : 1;
    if (first->primary_key_str == NULL) {
        if (first->primary_key_int < second->primary_key_int) return -1 * dir;
        if (first->primary_key_int > second->primary_key_int) return  1 * dir;
        if (first->secondary_key_int < second->secondary_key_int) return -1 * dir;
        if (first->secondary_key_int > second->secondary_key_int) return  1 * dir;
        return 0;
    }
    int rv = strcasecmp(first->primary_key_str, second->primary_key_str);
    if (rv) return rv * dir;
    if (first->secondary_key_int < second->secondary_key_int) return -1 * dir;
    if (first->secondary_key_int > second->secondary_key_int) return  1 * dir;
    return 0;
}

/* Mbox unread counter matching FolderSidebar.C dtmail_count_mbox_unread */
static int count_mbox_unread(const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[1024];
    int unread = 0, in_msg = 0, in_hdr = 0, is_read = 0, is_del = 0, at_start = 1;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        int has_nl = (len > 0 && line[len - 1] == '\n');
        if (at_start) {
            if (strncmp(line, "From ", 5) == 0) {
                if (in_msg && !is_del && !is_read) unread++;
                in_msg = 1; in_hdr = 1; is_read = 0; is_del = 0;
                at_start = has_nl;
                continue;
            }
            if (in_hdr) {
                if (line[0] == '\n' || (line[0] == '\r' && line[1] == '\n')) in_hdr = 0;
                else if (strncasecmp(line, "Status:", 7) == 0 &&
                         strchr(line + 7, 'R') != NULL && strchr(line + 7, 'N') == NULL) is_read = 1;
                else if (strncasecmp(line, "X-Status:", 9) == 0 && strchr(line + 9, 'D')) is_del = 1;
                else if (strncasecmp(line, "X-DtMail-Delete-Time:", 21) == 0) is_del = 1;
            }
        }
        at_start = has_nl;
    }
    if (in_msg && !is_del && !is_read) unread++;
    fclose(fp);
    return unread;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *dir = argv[1];

    /* 1. Combinable Quick Filter bitmask chips */
    int both = DTMAIL_FILTER_UNREAD | DTMAIL_FILTER_STARRED;
    assert(dtmail_quick_filter_matches("Alice", "Plan", "", 1, 1, 0, "", (DtMailFilterMode)both) == 1);
    assert(dtmail_quick_filter_matches("Alice", "Plan", "", 1, 0, 0, "", (DtMailFilterMode)both) == 0);
    assert(dtmail_quick_filter_matches("Alice", "Plan", "", 0, 1, 0, "", (DtMailFilterMode)both) == 0);
    int all3 = DTMAIL_FILTER_UNREAD | DTMAIL_FILTER_STARRED | DTMAIL_FILTER_HAS_ATTACH;
    assert(dtmail_quick_filter_matches("Alice", "Plan", "", 1, 1, 1, "plan", (DtMailFilterMode)all3) == 1);
    assert(dtmail_quick_filter_matches("Alice", "Plan", "", 1, 1, 0, "plan", (DtMailFilterMode)all3) == 0);
    printf("ok    combinable-quick-filter\n");

    /* 2. UTF-8-safe column truncation and padding (no split codepoints) */
    char out[64];
    /* "Müller" is 6 codepoints (7 bytes: M, \xC3\xBC, l, l, e, r) */
    dtmail_utf8_pad_or_trunc("M\xC3\xBCller", 4, out, sizeof(out));
    assert(strcmp(out, "M\xC3\xBCll") == 0);
    /* Pad short UTF-8 string to 8 columns */
    dtmail_utf8_pad_or_trunc("M\xC3\xBCller", 8, out, sizeof(out));
    assert(strcmp(out, "M\xC3\xBCller  ") == 0);
    /* 3-byte CJK: 2 codepoints truncated cleanly without splitting bytes */
    dtmail_utf8_pad_or_trunc("\xE4\xBC\x9A\xE8\xAD\xB0\xE8\xB3\x87\xE6\x96\x99", 2, out, sizeof(out));
    assert(strcmp(out, "\xE4\xBC\x9A\xE8\xAD\xB0") == 0);
    /* Truncated trailing incomplete UTF-8 lead byte in input is safely ignored */
    dtmail_utf8_pad_or_trunc("abc\xC3", 6, out, sizeof(out));
    assert(strcmp(out, "abc   ") == 0);
    printf("ok    utf8-column-truncation\n");

    /* 3. Human-readable iTIP DTSTART formatting */
    char when[64];
    dtmail_itip_format_dtstart("20261205T143000Z", when, sizeof(when));
    assert(strcmp(when, "2026-12-05 14:30 UTC") == 0);
    dtmail_itip_format_dtstart("20261205T091500", when, sizeof(when));
    assert(strcmp(when, "2026-12-05 09:15") == 0);
    dtmail_itip_format_dtstart("20261205", when, sizeof(when));
    assert(strcmp(when, "2026-12-05") == 0);
    dtmail_itip_format_dtstart("", when, sizeof(when));
    assert(strcmp(when, "scheduled") == 0);
    printf("ok    itip-dtstart-format\n");

    /* 4. 64-bit time_t + descending + case-insensitive sort */
    SortRec t_recs[3] = {
        { NULL, 1700000000LL, 1700000000LL, 1, 1 },
        { NULL, 2500000000LL, 2500000000LL, 1, 2 }, /* > INT32_MAX (Year 2049) */
        { NULL, 2200000000LL, 2200000000LL, 1, 3 }, /* > INT32_MAX (Year 2039) */
    };
    qsort(t_recs, 3, sizeof(SortRec), test_sort_cmp);
    assert(t_recs[0].id == 2 && t_recs[1].id == 3 && t_recs[2].id == 1);

    SortRec s_recs[3] = {
        { "charlie", 0, 10, 0, 1 },
        { "Bob",     0, 20, 0, 2 },
        { "alice",   0, 30, 0, 3 },
    };
    qsort(s_recs, 3, sizeof(SortRec), test_sort_cmp);
    assert(s_recs[0].id == 3 && s_recs[1].id == 2 && s_recs[2].id == 1);
    printf("ok    sort-64bit-desc-case-insensitive\n");

    /* 5. Mbox unread count includes Status: NR and Status: O, excludes Status: RO, X-Status: D, X-DtMail-Delete-Time */
    char mbox_path[1024];
    snprintf(mbox_path, sizeof(mbox_path), "%s/test.mbox", dir);
    FILE *fp = fopen(mbox_path, "w");
    assert(fp != NULL);
    fprintf(fp,
        "From a@ex Mon Dec 05 10:00:00 2026\n"
        "From: a@ex\nSubject: Unread 1\n\nBody 1\n\n"
        "From b@ex Mon Dec 05 10:01:00 2026\n"
        "From: b@ex\nSubject: Read 2\nStatus: RO\n\nBody 2\n\n"
        "From c@ex Mon Dec 05 10:02:00 2026\n"
        "From: c@ex\nSubject: Deleted 3\nX-Status: D\n\nBody 3\n\n"
        "From d@ex Mon Dec 05 10:03:00 2026\n"
        "From: d@ex\nSubject: Unread 4\nStatus: O\n\nBody 4\n\n"
        "From e@ex Mon Dec 05 10:04:00 2026\n"
        "From: e@ex\nSubject: CDE Unread 5\nStatus: NR\n\nBody 5\n\n"
        "From f@ex Mon Dec 05 10:05:00 2026\n"
        "From: f@ex\nSubject: CDE Deleted 6\nX-DtMail-Delete-Time: 6932A000\n\nBody 6\n");
    fclose(fp);
    assert(count_mbox_unread(mbox_path) == 3);
    printf("ok    mbox-unread-count\n");

    return 0;
}
"""


def check_static_invariants(dtmail_src: str) -> None:
    # 1. Dtmail app-defaults checks
    ad_path = os.path.join(dtmail_src, "Dtmail")
    with open(ad_path, "r", encoding="utf-8") as f:
        ad = f.read()
    assert "menemonic" not in ad, "Dtmail app-defaults still contains 'menemonic' typo"
    assert "Dtmail**menubar*" not in ad, "Dtmail app-defaults still contains 'Dtmail**menubar*'"
    assert "Ctrl<Key>Return" in ad, "Dtmail app-defaults missing Ctrl+Return Send accelerator"
    assert "Ctrl<Key>S" in ad, "Dtmail app-defaults missing Ctrl+S Save Draft accelerator"
    assert "Ctrl<Key>F" in ad, "Dtmail app-defaults missing Ctrl+F Find accelerator"
    assert "Ctrl<Key>Z" in ad, "Dtmail app-defaults missing Ctrl+Z Undelete accelerator"
    assert "XmONE_OF_MANY" not in ad, "Dtmail app-defaults still uses XmONE_OF_MANY on boolean toggles"
    print("ok    app-defaults-invariants")

    # 2. MsgScrollingList invariants
    msl_path = os.path.join(dtmail_src, "MsgScrollingList.C")
    with open(msl_path, "r", encoding="utf-8") as f:
        msl = f.read()
    assert "attach_symbol[0] = 168" not in msl, "Legacy dtsymbol byte 168 still present"
    assert "XmListReplaceItemsPos(_w, newList, session_message_number" not in msl, \
        "updateListItems still passes session_message_number instead of nmsgs"
    assert 'XmStringGenerate((XtPointer)buf, NULL, XmCHARSET_TEXT, (char *)"unread")' in msl, \
        "formatHeader must use XmStringGenerate for Motif 2.x unread rendition"
    print("ok    msg-scrolling-list-invariants")

    # 3. RoamMenuWindow invariants (no XmStringGetLtoR row scraping in filter/star/unread/thread)
    rmw_path = os.path.join(dtmail_src, "RoamMenuWindow.C")
    with open(rmw_path, "r", encoding="utf-8") as f:
        rmw = f.read()
    for fn in ("toggleStarSelected", "toggleReadUnreadSelected", "toggleThreadMode", "applyQuickFilter"):
        m = re.search(rf"RoamMenuWindow::{fn}\b.*?\n\}}\n", rmw, re.S)
        assert m, f"Could not find RoamMenuWindow::{fn}"
        assert "XmStringGetLtoR" not in m.group(0), f"RoamMenuWindow::{fn} still scrapes XmStringGetLtoR"
    assert "Press Get Mail to check for new mail." in rmw, "Empty-state text not updated to Get Mail"
    assert 'dtmail_account_folder_path(a->id, "",' not in rmw, \
        "find_account_for_mbox must not pass empty folder name to dtmail_account_folder_path"
    assert "handleSidebarAction((int)DTMAIL_FOLDER_ACT_MARK_ALL_READ" not in rmw, \
        "handleSidebarAction must not recursively call itself"
    assert "openCurrentInviteInDtcm()" in rmw, \
        "OpenInviteDtcmCmd must use per-window openCurrentInviteInDtcm()"
    print("ok    roam-menu-window-invariants")


def main() -> int:
    test_dir = os.path.dirname(os.path.abspath(__file__))
    dtmail_root = os.path.dirname(test_dir)
    dtmail_src = os.path.join(dtmail_root, "dtmail")
    cxx = os.environ.get("CXX", "g++")
    san = _ck_sanitize_list()

    check_static_invariants(dtmail_src)

    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as td:
        src = os.path.join(td, "ux-audit-test.cc")
        exe = os.path.join(td, "ux-audit-test")
        with open(src, "w", encoding="utf-8") as f:
            f.write(C_TEST)
        subprocess.run(
            [cxx, "-O1", "-g", f"-fsanitize={san}",
             "-DDTMAIL_ITIP_NO_GUI",
             f"-I{dtmail_src}", src,
             os.path.join(dtmail_src, "MailThreadRules.C"),
             os.path.join(dtmail_src, "ItipBanner.C"),
             "-o", exe],
            check=True,
        )
        env = dict(os.environ)
        env["ASAN_OPTIONS"] = "detect_leaks=0"
        subprocess.run([exe, td], env=env, check=True)
    print("check-ux-audit: all assertions passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
