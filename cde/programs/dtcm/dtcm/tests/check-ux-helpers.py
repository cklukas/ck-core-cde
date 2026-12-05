#!/usr/bin/env python3
"""Standalone ASan/UBSan test for dtcm UX helpers (ux_helpers.c + ics_io.c CATEGORIES)."""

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
#define _DEFAULT_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <locale.h>
#include <wchar.h>
#include "ux_helpers.h"
#include "ics_io.h"

/* 10 px per character (multibyte aware), like a monospace font. */
static int measure_chars(const char *s, int nbytes, void *ctx)
{
    (void)ctx;
    int n = 0;
    mbstate_t st;
    memset(&st, 0, sizeof(st));
    for (int off = 0; off < nbytes;) {
        size_t l = mbrlen(s + off, (size_t)(nbytes - off), &st);
        if (l == (size_t)-1 || l == (size_t)-2 || l == 0) {
            memset(&st, 0, sizeof(st));
            l = 1;
        }
        off += (int)l;
        n++;
    }
    return n * 10;
}

/* 10 px per byte: makes a mid-character cut visible as a width win. */
static int measure_bytes(const char *s, int nbytes, void *ctx)
{
    (void)s; (void)ctx;
    return nbytes * 10;
}

static int g_sel_notified = 0;
static void on_sel_change(void) { g_sel_notified++; }

static int valid_utf8(const char *s)
{
    mbstate_t st;
    memset(&st, 0, sizeof(st));
    size_t len = strlen(s);
    for (size_t off = 0; off < len;) {
        size_t l = mbrlen(s + off, len - off, &st);
        if (l == (size_t)-1 || l == (size_t)-2 || l == 0)
            return 0;
        off += l;
    }
    return 1;
}

int main(void)
{
    /* 1. ISO-8601 week numbers */
    assert(dtcm_iso_week_number(2026, 1, 1) == 1);
    assert(dtcm_iso_week_number(2026, 11, 21) == 47);
    assert(dtcm_iso_week_number(2026, 12, 31) == 53);
    assert(dtcm_iso_week_number(2024, 2, 29) == 9);
    printf("ok    iso-week-numbers\n");

    /* 2. Same-day comparison */
    struct tm t1 = { 0 }, t2 = { 0 }, t3 = { 0 };
    t1.tm_year = 126; t1.tm_mon = 10; t1.tm_mday = 21; t1.tm_hour = 0; t1.tm_min = 5; t1.tm_isdst = -1;
    t2.tm_year = 126; t2.tm_mon = 10; t2.tm_mday = 21; t2.tm_hour = 23; t2.tm_min = 55; t2.tm_isdst = -1;
    t3.tm_year = 126; t3.tm_mon = 10; t3.tm_mday = 22; t3.tm_hour = 0; t3.tm_min = 5; t3.tm_isdst = -1;
    assert(dtcm_is_same_day(mktime(&t1), mktime(&t2)) == 1);
    assert(dtcm_is_same_day(mktime(&t1), mktime(&t3)) == 0);
    printf("ok    same-day\n");

    /* 3. DST-preserving day shift (Europe/Berlin spring forward 2026-03-29) */
    setenv("TZ", ":Europe/Berlin", 1);
    tzset();
    struct tm pre = { 0 };
    pre.tm_year = 126; pre.tm_mon = 2; pre.tm_mday = 28; pre.tm_hour = 10; pre.tm_min = 30; pre.tm_isdst = -1;
    time_t t_pre = mktime(&pre);
    time_t t_post = dtcm_shift_time_by_days(t_pre, 2);
    struct tm post = { 0 };
    localtime_r(&t_post, &post);
    assert(post.tm_mon == 2 && post.tm_mday == 30 && post.tm_hour == 10 && post.tm_min == 30);
    printf("ok    dst-preserving-day-shift\n");

    /* 4. Categories + compose/decompose round-trip */
    assert(dtcm_category_from_name("Work") == DTCM_CAT_WORK);
    assert(dtcm_category_from_name("personal") == DTCM_CAT_PERSONAL);
    assert(dtcm_category_from_name("Urgent") == DTCM_CAT_IMPORTANT);
    assert(dtcm_category_from_name("Travel") == DTCM_CAT_TRAVEL);
    assert(strcmp(dtcm_category_name(DTCM_CAT_WORK), "Work") == 0);

    DtcmIcsEvent ev = { 0 };
    snprintf(ev.summary, sizeof(ev.summary), "Architecture Review");
    snprintf(ev.location, sizeof(ev.location), "Conf Room B");
    snprintf(ev.category, sizeof(ev.category), "Work");
    snprintf(ev.description, sizeof(ev.description), "Bring slides");
    char what[2048];
    dtcm_ics_compose_what(&ev, what, sizeof(what));

    char sum[256], loc[256], cat[64], desc[512];
    dtcm_ics_decompose_what_ex(what, sum, sizeof(sum), loc, sizeof(loc),
                               cat, sizeof(cat), desc, sizeof(desc));
    assert(strcmp(sum, "Architecture Review") == 0);
    assert(strcmp(loc, "Conf Room B") == 0);
    assert(strcmp(cat, "Work") == 0);
    assert(strcmp(desc, "Bring slides") == 0);
    printf("ok    categories-and-what-roundtrip\n");

    /* 5. Hit-testing */
    dtcm_hittest_clear();
    dtcm_hittest_add(10, 20, 100, 18, 3, t_pre);
    dtcm_hittest_add(10, 40, 100, 18, 7, t_post);
    const DtcmHitBox *hb = dtcm_hittest_find(50, 25);
    assert(hb != NULL && hb->cache_idx == 3 && hb->day == t_pre);
    hb = dtcm_hittest_find(50, 45);
    assert(hb != NULL && hb->cache_idx == 7 && hb->day == t_post);
    assert(dtcm_hittest_find(5, 5) == NULL);
    dtcm_hittest_clear();
    assert(dtcm_hittest_find(50, 25) == NULL);
    printf("ok    hittest\n");

    /* 6. Day view overlap layout + 15-min snap */
    DtcmDayBlock blks[4] = {
        { .cache_idx = 0, .start_min = 600, .end_min = 660 }, /* 10:00-11:00 */
        { .cache_idx = 1, .start_min = 630, .end_min = 690 }, /* 10:30-11:30 */
        { .cache_idx = 2, .start_min = 660, .end_min = 720 }, /* 11:00-12:00 */
        { .cache_idx = 3, .start_min = 840, .end_min = 900 }, /* 14:00-15:00 (isolated) */
    };
    assert(dtcm_layout_day_events(blks, 4) == 4);
    assert(blks[0].num_cols == 2 && blks[1].num_cols == 2 && blks[2].num_cols == 2);
    assert(blks[0].col == 0 && blks[1].col == 1 && blks[2].col == 0);
    assert(blks[3].num_cols == 1 && blks[3].col == 0);
    assert(dtcm_snap_minutes(607, 15) == 600);
    assert(dtcm_snap_minutes(608, 15) == 615);
    assert(dtcm_snap_minutes(-10, 15) == 0);
    assert(dtcm_snap_minutes(1500, 15) == 1440);
    printf("ok    day-overlap-layout-and-snap\n");

    DtcmMultiDaySpan spans[4] = {
        { .cache_idx = 0, .start_col = 1, .end_col = 4 }, /* Mon-Thu */
        { .cache_idx = 1, .start_col = 2, .end_col = 5 }, /* Tue-Fri (overlaps 0 -> lane 1) */
        { .cache_idx = 2, .start_col = 5, .end_col = 6 }, /* Fri-Sat (after 0 -> reuses lane 0) */
        { .cache_idx = 3, .start_col = 0, .end_col = 6 }, /* Sun-Sat (widest, starts first -> lane 0) */
    };
    int lanes = dtcm_compute_multiday_spans(spans, 4, 7);
    assert(lanes == 3);
    /* Sorted by start_col: idx 3 (0..6) lane 0, idx 0 (1..4) lane 1, idx 1 (2..5) lane 2, idx 2 (5..6) reuses lane 1 */
    assert(spans[0].cache_idx == 3 && spans[0].lane == 0);
    assert(spans[1].cache_idx == 0 && spans[1].lane == 1);
    assert(spans[2].cache_idx == 1 && spans[2].lane == 2);
    assert(spans[3].cache_idx == 2 && spans[3].lane == 1);
    printf("ok    multiday-span-lanes\n");

    dtcm_selected_appt_clear();
    assert(!dtcm_selected_appt_is_set());
    dtcm_selected_appt_set(3, 1000, 4600, 1, "Design Sync");
    assert(dtcm_selected_appt_is_set());
    assert(dtcm_selected_appt_matches(1000, "Design Sync"));
    assert(!dtcm_selected_appt_matches(1000, "Other"));
    dtcm_clipboard_copy(1000, 4600, 1, "Design Sync");
    assert(dtcm_clipboard_has_item());
    time_t cs = 0, ce = 0; int cst = 0; char csum[64];
    assert(dtcm_clipboard_get(&cs, &ce, &cst, csum, sizeof(csum)) == 1);
    assert(cs == 1000 && ce == 4600 && cst == 1 && strcmp(csum, "Design Sync") == 0);
    dtcm_selected_appt_clear();
    assert(!dtcm_selected_appt_is_set());
    printf("ok    selection-and-clipboard\n");

    /* The selection change notification drives the toolbar's Delete button. */
    dtcm_selected_appt_set_change_notify(on_sel_change);
    dtcm_selected_appt_set(1, 10, 20, 1, "A");
    assert(g_sel_notified == 1);
    dtcm_selected_appt_clear();
    assert(g_sel_notified == 2);
    dtcm_selected_appt_set_change_notify(NULL);
    dtcm_selected_appt_set(1, 10, 20, 1, "A");
    dtcm_selected_appt_clear();
    assert(g_sel_notified == 2);
    printf("ok    selection-change-notify\n");

    /* 7. Ellipsis truncation at character boundaries (Month cells, cards) */
    if (!setlocale(LC_ALL, "C.UTF-8") && !setlocale(LC_ALL, "en_US.UTF-8")) {
        fprintf(stderr, "no UTF-8 locale available\n");
        return 1;
    }
    assert(dtcm_locale_is_utf8() == 1);
    const char *ell = "\xe2\x80\xa6";   /* U+2026 */
    char fb[128];

    snprintf(fb, sizeof(fb), "11:00a Standup");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 200, measure_chars, NULL, ell) == 0);
    assert(strcmp(fb, "11:00a Standup") == 0);

    /* The review case: "11:00a Architecture Sync, W" was cut without a hint. */
    snprintf(fb, sizeof(fb), "11:00a Architecture Sync, Weekly");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 200, measure_chars, NULL, ell) == 1);
    assert(strcmp(fb, "11:00a Architecture\xe2\x80\xa6") == 0);   /* 19 chars + ellipsis */
    assert(measure_chars(fb, (int)strlen(fb), NULL) <= 200);

    /* Separators in front of the ellipsis are dropped. */
    snprintf(fb, sizeof(fb), "Sync, Weekly");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 60, measure_chars, NULL, ell) == 1);
    assert(strcmp(fb, "Sync\xe2\x80\xa6") == 0);
    snprintf(fb, sizeof(fb), "Team \xe2\x80\x93 Review");             /* en dash */
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 80, measure_chars, NULL, ell) == 1);
    assert(strcmp(fb, "Team\xe2\x80\xa6") == 0);
    snprintf(fb, sizeof(fb), "Mon - Fri planning");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 70, measure_chars, NULL, "...") == 1);
    assert(strcmp(fb, "Mon...") == 0);
    snprintf(fb, sizeof(fb), "Follow-up call");                        /* word hyphen stays */
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 80, measure_chars, NULL, ell) == 1);
    assert(strcmp(fb, "Follow-\xe2\x80\xa6") == 0);

    /* Multibyte titles are cut between characters, never inside one. */
    snprintf(fb, sizeof(fb), "Gr\xc3\xb6\xc3\x9f" "e \xc3\x9c" "berpr\xc3\xbc" "fung");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 50, measure_chars, NULL, ell) == 1);
    assert(strcmp(fb, "Gr\xc3\xb6\xc3\x9f\xe2\x80\xa6") == 0);
    assert(valid_utf8(fb));

    snprintf(fb, sizeof(fb), "\xc3\xb6\xc3\xb6\xc3\xb6");          /* 3 chars, 6 bytes */
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 50, measure_bytes, NULL, "...") == 1);
    assert(strcmp(fb, "\xc3\xb6...") == 0);
    snprintf(fb, sizeof(fb), "\xc3\xb6\xc3\xb6\xc3\xb6");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 40, measure_bytes, NULL, "...") == 1);
    assert(strcmp(fb, "...") == 0);                               /* no half "ö" */
    assert(valid_utf8(fb));

    /* Not even the ellipsis fits: draw nothing. */
    snprintf(fb, sizeof(fb), "Planning");
    assert(dtcm_fit_text_ellipsis(fb, sizeof(fb), 5, measure_chars, NULL, ell) == 1);
    assert(fb[0] == '\0');

    /* The destination buffer bounds the result (ellipsis is 3 bytes). */
    char small[8];
    snprintf(small, sizeof(small), "abcdefg");
    assert(dtcm_fit_text_ellipsis(small, sizeof(small), 65, measure_chars, NULL, ell) == 1);
    assert(strcmp(small, "abcd\xe2\x80\xa6") == 0);              /* 4 + 3 bytes + NUL */
    printf("ok    ellipsis-fit\n");

    /* 8. User-facing calendar names and window titles */
    const char *own = "klukas@lima-cde-ubuntu2604";
    const char *dash = " \xe2\x80\x93 ";
    char tb[256];
    assert(dtcm_calendar_is_own(own, own));
    assert(dtcm_calendar_is_own("klukas@lima-cde-ubuntu2604.local", own));
    assert(dtcm_calendar_is_own("klukas", own));
    assert(!dtcm_calendar_is_own("bob@lima-cde-ubuntu2604", own));
    assert(!dtcm_calendar_is_own("klukas@server", own));
    dtcm_calendar_title("Calendar", own, own, dash, tb, sizeof(tb));
    assert(strcmp(tb, "Calendar") == 0);
    assert(strchr(tb, '@') == NULL);
    dtcm_calendar_title("Calendar", "bob@lima-cde-ubuntu2604", own, dash, tb, sizeof(tb));
    assert(strcmp(tb, "Calendar \xe2\x80\x93 bob") == 0);
    dtcm_calendar_title("Calendar", "bob@server.example.org", own, dash, tb, sizeof(tb));
    assert(strcmp(tb, "Calendar \xe2\x80\x93 bob@server.example.org") == 0);
    dtcm_calendar_title("Calendar : To Do Editor", own, own, dash, tb, sizeof(tb));
    assert(strcmp(tb, "Calendar : To Do Editor") == 0);
    dtcm_calendar_display_name(own, own, tb, sizeof(tb));
    assert(strcmp(tb, "klukas") == 0);
    printf("ok    calendar-titles\n");

    /* 9. Event tooltip text and tooltip regions */
    setenv("TZ", "UTC", 1);
    tzset();
    struct tm evt = { 0 };
    evt.tm_year = 126; evt.tm_mon = 11; evt.tm_mday = 3; evt.tm_hour = 11; evt.tm_min = 0;
    time_t ev_s = timegm(&evt);
    time_t ev_e = ev_s + 3600;
    char tip[512];
    dtcm_format_event_tip(tip, sizeof(tip), ev_s, ev_e, 1, 0, "\xe2\x80\x93",
                          "Architecture Sync, Weekly", "Room B", NULL);
    assert(strcmp(tip, "Architecture Sync, Weekly\n11:00\xe2\x80\x93" "12:00\nLocation: Room B") == 0);
    dtcm_format_event_tip(tip, sizeof(tip), ev_s, ev_e, 1, 1, " - ",
                          "Review\nsecond line", NULL, "Team");
    assert(strcmp(tip, "Review\n11:00 AM - 12:00 PM\nCalendar: Team") == 0);
    dtcm_format_event_tip(tip, sizeof(tip), ev_s, ev_s, 0, 0, " - ", "", NULL, NULL);
    assert(strcmp(tip, "(No title)\nAll day") == 0);
    char tiny[12];
    dtcm_format_event_tip(tiny, sizeof(tiny), ev_s, ev_e, 1, 0, " - ",
                          "A very long title", "Somewhere", "Src");
    assert(strlen(tiny) < sizeof(tiny));

    int key1 = 0, key2 = 0;
    dtcm_hittest_clear();
    dtcm_tiptest_add(10, 10, 100, 20, "first");
    dtcm_tiptest_add(50, 15, 100, 20, "second");
    dtcm_tiptest_add(0, 0, 0, 10, "empty-area");
    assert(dtcm_tiptest_find(5, 5, &key1) == NULL && key1 == -1);
    assert(strcmp(dtcm_tiptest_find(20, 12, &key1), "first") == 0);
    assert(strcmp(dtcm_tiptest_find(60, 20, &key2), "second") == 0);   /* last wins */
    assert(key1 != key2);
    dtcm_hittest_clear();                                              /* clears tips too */
    assert(dtcm_tiptest_find(20, 12, NULL) == NULL);
    printf("ok    event-tooltips\n");

    /* Midnight-crossing duration & multi-day timed clipping */
    struct tm d1 = {0}, d2 = {0}, d3 = {0};
    d1.tm_year = 2026 - 1900; d1.tm_mon = 11; d1.tm_mday = 5; d1.tm_isdst = -1;
    d2.tm_year = 2026 - 1900; d2.tm_mon = 11; d2.tm_mday = 6; d2.tm_isdst = -1;
    d3.tm_year = 2026 - 1900; d3.tm_mon = 11; d3.tm_mday = 7; d3.tm_isdst = -1;
    time_t t_day1 = mktime(&d1);
    time_t t_day2 = mktime(&d2);
    time_t t_day3 = mktime(&d3);

    int sm = 0, em = 0;
    /* 23:00 on day1 -> 01:00 on day2 */
    time_t ev_cross_s = t_day1 + 23 * 3600;
    time_t ev_cross_e = t_day2 + 1 * 3600;
    assert(dtcm_day_event_minutes(ev_cross_s, ev_cross_e, t_day1, t_day2, &sm, &em) == 1);
    assert(sm == 23 * 60 && em == 24 * 60);
    assert(dtcm_day_event_minutes(ev_cross_s, ev_cross_e, t_day2, t_day3, &sm, &em) == 1);
    assert(sm == 0 && em == 60);
    /* Non-overlapping day */
    assert(dtcm_day_event_minutes(t_day1 + 9 * 3600, t_day1 + 10 * 3600, t_day2, t_day3, &sm, &em) == 0);
    printf("ok    midnight-crossing-duration\n");

    /* Multi-day lookup lookback */
    time_t widened = dtcm_multiday_lookup_start(t_day1, 31);
    assert(widened < t_day1);
    assert(t_day1 - widened >= 30 * 86400 && t_day1 - widened <= 32 * 86400);
    assert(dtcm_multiday_lookup_start(t_day1, 0) == t_day1);
    printf("ok    multiday-lookup-start\n");

    /* Half-open event range overlap (midnight exclusive-end must not bleed into next day) */
    assert(dtcm_event_overlaps_range(t_day1, t_day2, t_day1, t_day2) == 1);
    assert(dtcm_event_overlaps_range(t_day1, t_day2, t_day2, t_day3) == 0);
    assert(dtcm_event_overlaps_range(t_day1 + 22 * 3600, t_day2, t_day2, t_day3) == 0);
    assert(dtcm_event_overlaps_range(t_day1, t_day3, t_day2, t_day3) == 1);
    /* Zero-duration point event at midnight belongs to day2 only */
    assert(dtcm_event_overlaps_range(t_day2, t_day2, t_day1, t_day2) == 0);
    assert(dtcm_event_overlaps_range(t_day2, t_day2, t_day2, t_day3) == 1);
    printf("ok    event-overlaps-range\n");

    return 0;
}
"""


def main() -> int:
    test_dir = os.path.dirname(os.path.abspath(__file__))
    dtcm_dir = os.path.dirname(test_dir)
    cc = os.environ.get("CC", "clang")

    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, "ux-test.c")
        exe = os.path.join(td, "ux-test")
        with open(src, "w", encoding="utf-8") as f:
            f.write(C_TEST)
        subprocess.run(
            [cc, "-O1", "-g", f"-fsanitize={_CK_SANITIZE_LIST}",
             f"-I{dtcm_dir}", src,
             os.path.join(dtcm_dir, "ux_helpers.c"),
             os.path.join(dtcm_dir, "ics_io.c"),
             "-o", exe],
            check=True,
        )
        env = dict(os.environ)
        env["ASAN_OPTIONS"] = "detect_leaks=0"
        subprocess.run([exe], env=env, check=True)
    print("check-ux-helpers: all assertions passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
