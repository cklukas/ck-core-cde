/*
 * CDE - Common Desktop Environment
 *
 * Pure-C UX helper routines for Calendar Manager (dtcm):
 * ISO-8601 week numbers, Today/DST-safe day shifting, color categories,
 * and rendered appointment hit-testing for hover previews, context menus,
 * and drag-to-reschedule.
 */

#include <langinfo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <wchar.h>

#include "ux_helpers.h"

int
dtcm_iso_week_number(int year, int month, int day)
{
    struct tm t;
    memset(&t, 0, sizeof(t));
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    if (mktime(&t) == (time_t)-1)
        return 1;

    char buf[8] = "";
    if (strftime(buf, sizeof(buf), "%V", &t) == 0)
        return 1;
    int w = atoi(buf);
    return (w >= 1 && w <= 53) ? w : 1;
}

int
dtcm_is_same_day(time_t a, time_t b)
{
    struct tm ta, tb;
    if (!localtime_r(&a, &ta) || !localtime_r(&b, &tb))
        return 0;
    return (ta.tm_year == tb.tm_year &&
            ta.tm_mon == tb.tm_mon &&
            ta.tm_mday == tb.tm_mday) ? 1 : 0;
}

time_t
dtcm_shift_time_by_days(time_t t, int delta_days)
{
    if (delta_days == 0)
        return t;
    struct tm tm_val;
    if (!localtime_r(&t, &tm_val))
        return t + (time_t)delta_days * 86400;
    tm_val.tm_mday += delta_days;
    tm_val.tm_isdst = -1;
    time_t res = mktime(&tm_val);
    return (res == (time_t)-1) ? (t + (time_t)delta_days * 86400) : res;
}

DtcmCategory
dtcm_category_from_name(const char *name)
{
    if (!name || !name[0])
        return DTCM_CAT_NONE;
    if (strcasecmp(name, "Work") == 0)
        return DTCM_CAT_WORK;
    if (strcasecmp(name, "Personal") == 0)
        return DTCM_CAT_PERSONAL;
    if (strcasecmp(name, "Important") == 0 || strcasecmp(name, "Urgent") == 0)
        return DTCM_CAT_IMPORTANT;
    if (strcasecmp(name, "Travel") == 0)
        return DTCM_CAT_TRAVEL;
    return DTCM_CAT_NONE;
}

const char *
dtcm_category_name(DtcmCategory cat)
{
    switch (cat) {
    case DTCM_CAT_WORK:      return "Work";
    case DTCM_CAT_PERSONAL:  return "Personal";
    case DTCM_CAT_IMPORTANT: return "Important";
    case DTCM_CAT_TRAVEL:    return "Travel";
    default:                 return "";
    }
}

void
dtcm_category_rgb(DtcmCategory cat, unsigned short *r, unsigned short *g, unsigned short *b)
{
    unsigned short rr = 0, gg = 0, bb = 0;
    switch (cat) {
    case DTCM_CAT_WORK:      /* #3b6ea5 */ rr = 0x3b3b; gg = 0x6e6e; bb = 0xa5a5; break;
    case DTCM_CAT_PERSONAL:  /* #3d8b59 */ rr = 0x3d3d; gg = 0x8b8b; bb = 0x5959; break;
    case DTCM_CAT_IMPORTANT: /* #c0392b */ rr = 0xc0c0; gg = 0x3939; bb = 0x2b2b; break;
    case DTCM_CAT_TRAVEL:    /* #c87d1a */ rr = 0xc8c8; gg = 0x7d7d; bb = 0x1a1a; break;
    default:                 rr = 0x6060; gg = 0x6060; bb = 0x6060; break;
    }
    if (r) *r = rr;
    if (g) *g = gg;
    if (b) *b = bb;
}

void
dtcm_category_pastel_rgb(DtcmCategory cat, unsigned short *r, unsigned short *g, unsigned short *b)
{
    unsigned short rr = 0, gg = 0, bb = 0;
    switch (cat) {
    case DTCM_CAT_WORK:      /* soft blue  #d6e4f2 */ rr = 0xd6d6; gg = 0xe4e4; bb = 0xf2f2; break;
    case DTCM_CAT_PERSONAL:  /* soft green #d5ebd9 */ rr = 0xd5d5; gg = 0xebeb; bb = 0xd9d9; break;
    case DTCM_CAT_IMPORTANT: /* soft coral #f4d6d3 */ rr = 0xf4f4; gg = 0xd6d6; bb = 0xd3d3; break;
    case DTCM_CAT_TRAVEL:    /* soft amber #f5e5cc */ rr = 0xf5f5; gg = 0xe5e5; bb = 0xcccc; break;
    default:                 /* soft neutral #e4e1dc */ rr = 0xe4e4; gg = 0xe1e1; bb = 0xdcdc; break;
    }
    if (r) *r = rr;
    if (g) *g = gg;
    if (b) *b = bb;
}

static int
cmp_day_block(const void *a, const void *b)
{
    const DtcmDayBlock *ba = (const DtcmDayBlock *)a;
    const DtcmDayBlock *bb = (const DtcmDayBlock *)b;
    if (ba->start_min != bb->start_min)
        return ba->start_min - bb->start_min;
    if (ba->end_min != bb->end_min)
        return bb->end_min - ba->end_min; /* longer first */
    return ba->cache_idx - bb->cache_idx;
}

int
dtcm_layout_day_events(DtcmDayBlock *blocks, int count)
{
    if (!blocks || count <= 0)
        return 0;

    for (int i = 0; i < count; i++) {
        if (blocks[i].start_min < 0) blocks[i].start_min = 0;
        if (blocks[i].start_min > 1425) blocks[i].start_min = 1425;
        if (blocks[i].end_min < blocks[i].start_min + 15)
            blocks[i].end_min = blocks[i].start_min + 15;
        if (blocks[i].end_min > 1440) blocks[i].end_min = 1440;
        blocks[i].col = 0;
        blocks[i].num_cols = 1;
    }

    qsort(blocks, (size_t)count, sizeof(DtcmDayBlock), cmp_day_block);

    int cluster_start = 0;
    while (cluster_start < count) {
        int cluster_end = cluster_start;
        int max_end = blocks[cluster_start].end_min;

        /* Find connected overlap cluster */
        while (cluster_end + 1 < count && blocks[cluster_end + 1].start_min < max_end) {
            cluster_end++;
            if (blocks[cluster_end].end_min > max_end)
                max_end = blocks[cluster_end].end_min;
        }

        /* Greedy interval coloring inside [cluster_start .. cluster_end] */
        int col_ends[32];
        int num_cols = 0;
        for (int i = cluster_start; i <= cluster_end; i++) {
            int chosen = -1;
            for (int c = 0; c < num_cols; c++) {
                if (col_ends[c] <= blocks[i].start_min) {
                    chosen = c;
                    break;
                }
            }
            if (chosen < 0) {
                if (num_cols < 32) {
                    chosen = num_cols++;
                } else {
                    chosen = 31;
                }
            }
            blocks[i].col = chosen;
            col_ends[chosen] = blocks[i].end_min;
        }
        if (num_cols < 1) num_cols = 1;
        for (int i = cluster_start; i <= cluster_end; i++) {
            blocks[i].num_cols = num_cols;
        }

        cluster_start = cluster_end + 1;
    }

    return count;
}

int
dtcm_snap_minutes(int raw_mins, int step_mins)
{
    if (step_mins <= 0) step_mins = 15;
    int snapped = ((raw_mins + step_mins / 2) / step_mins) * step_mins;
    if (snapped < 0) snapped = 0;
    if (snapped > 1440) snapped = 1440;
    return snapped;
}

static int
cmp_multiday_span(const void *a, const void *b)
{
    const DtcmMultiDaySpan *sa = (const DtcmMultiDaySpan *)a;
    const DtcmMultiDaySpan *sb = (const DtcmMultiDaySpan *)b;
    if (sa->start_col != sb->start_col)
        return sa->start_col - sb->start_col;
    int la = sa->end_col - sa->start_col;
    int lb = sb->end_col - sb->start_col;
    if (la != lb)
        return lb - la; /* wider spans first */
    return sa->cache_idx - sb->cache_idx;
}

int
dtcm_compute_multiday_spans(DtcmMultiDaySpan *spans, int count, int num_cols)
{
    if (!spans || count <= 0 || num_cols <= 0)
        return 0;

    for (int i = 0; i < count; i++) {
        if (spans[i].start_col < 0) spans[i].start_col = 0;
        if (spans[i].start_col >= num_cols) spans[i].start_col = num_cols - 1;
        if (spans[i].end_col < spans[i].start_col) spans[i].end_col = spans[i].start_col;
        if (spans[i].end_col >= num_cols) spans[i].end_col = num_cols - 1;
        spans[i].lane = 0;
    }

    qsort(spans, (size_t)count, sizeof(DtcmMultiDaySpan), cmp_multiday_span);

    int lane_ends[32];
    int num_lanes = 0;
    for (int i = 0; i < count; i++) {
        int chosen = -1;
        for (int l = 0; l < num_lanes; l++) {
            if (lane_ends[l] < spans[i].start_col) {
                chosen = l;
                break;
            }
        }
        if (chosen < 0) {
            if (num_lanes < 32)
                chosen = num_lanes++;
            else
                chosen = 31;
        }
        spans[i].lane = chosen;
        lane_ends[chosen] = spans[i].end_col;
    }
    return num_lanes;
}

static DtcmHitBox *g_hitboxes = NULL;
static int g_hitbox_count = 0;
static int g_hitbox_cap = 0;

static void dtcm_tiptest_clear(void);

void
dtcm_hittest_clear(void)
{
    g_hitbox_count = 0;
    dtcm_tiptest_clear();
}

void
dtcm_hittest_add(int x, int y, int w, int h, int cache_idx, time_t day)
{
    if (w <= 0 || h <= 0 || cache_idx < 0)
        return;
    if (g_hitbox_count == g_hitbox_cap) {
        int ncap = g_hitbox_cap ? g_hitbox_cap * 2 : 64;
        DtcmHitBox *nb = (DtcmHitBox *)realloc(g_hitboxes, (size_t)ncap * sizeof(DtcmHitBox));
        if (!nb)
            return;
        g_hitboxes = nb;
        g_hitbox_cap = ncap;
    }
    DtcmHitBox *hb = &g_hitboxes[g_hitbox_count++];
    hb->x = x;
    hb->y = y;
    hb->w = w;
    hb->h = h;
    hb->cache_idx = cache_idx;
    hb->day = day;
}

const DtcmHitBox *
dtcm_hittest_find(int x, int y)
{
    for (int i = g_hitbox_count - 1; i >= 0; i--) {
        const DtcmHitBox *hb = &g_hitboxes[i];
        if (x >= hb->x && x < hb->x + hb->w &&
            y >= hb->y && y < hb->y + hb->h)
            return hb;
    }
    return NULL;
}

typedef struct {
    int valid;
    int cache_idx;
    time_t start_time;
    time_t end_time;
    int show_time;
    char summary[1024];
} DtcmApptRef;

static DtcmApptRef g_selected_appt = { 0 };
static DtcmApptRef g_clipboard_appt = { 0 };
static void (*g_selected_notify)(void) = NULL;

void
dtcm_selected_appt_set_change_notify(void (*fn)(void))
{
    g_selected_notify = fn;
}

void
dtcm_selected_appt_set(int cache_idx, time_t start_time, time_t end_time, int show_time, const char *summary)
{
    g_selected_appt.valid = 1;
    g_selected_appt.cache_idx = cache_idx;
    g_selected_appt.start_time = start_time;
    g_selected_appt.end_time = end_time;
    g_selected_appt.show_time = show_time;
    snprintf(g_selected_appt.summary, sizeof(g_selected_appt.summary), "%s", summary ? summary : "");
    if (g_selected_notify)
        g_selected_notify();
}

void
dtcm_selected_appt_clear(void)
{
    g_selected_appt.valid = 0;
    g_selected_appt.cache_idx = -1;
    g_selected_appt.summary[0] = '\0';
    if (g_selected_notify)
        g_selected_notify();
}

int
dtcm_selected_appt_is_set(void)
{
    return g_selected_appt.valid;
}

int
dtcm_selected_appt_matches(time_t start_time, const char *summary)
{
    if (!g_selected_appt.valid)
        return 0;
    return (g_selected_appt.start_time == start_time &&
            strcmp(g_selected_appt.summary, summary ? summary : "") == 0) ? 1 : 0;
}

int
dtcm_selected_appt_get(int *out_cache_idx, time_t *out_start, time_t *out_end, int *out_show_time, char *out_summary, size_t sum_len)
{
    if (!g_selected_appt.valid)
        return 0;
    if (out_cache_idx) *out_cache_idx = g_selected_appt.cache_idx;
    if (out_start) *out_start = g_selected_appt.start_time;
    if (out_end) *out_end = g_selected_appt.end_time;
    if (out_show_time) *out_show_time = g_selected_appt.show_time;
    if (out_summary && sum_len > 0)
        snprintf(out_summary, sum_len, "%s", g_selected_appt.summary);
    return 1;
}

static void (*g_clipboard_notify)(void) = NULL;

void
dtcm_clipboard_set_change_notify(void (*fn)(void))
{
    g_clipboard_notify = fn;
}

void
dtcm_clipboard_copy(time_t start_time, time_t end_time, int show_time, const char *summary)
{
    g_clipboard_appt.valid = 1;
    g_clipboard_appt.cache_idx = -1;
    g_clipboard_appt.start_time = start_time;
    g_clipboard_appt.end_time = end_time;
    g_clipboard_appt.show_time = show_time;
    snprintf(g_clipboard_appt.summary, sizeof(g_clipboard_appt.summary), "%s", summary ? summary : "");
    if (g_clipboard_notify)
        g_clipboard_notify();
}

int
dtcm_clipboard_has_item(void)
{
    return g_clipboard_appt.valid;
}

int
dtcm_clipboard_get(time_t *out_start, time_t *out_end, int *out_show_time, char *out_summary, size_t sum_len)
{
    if (!g_clipboard_appt.valid)
        return 0;
    if (out_start) *out_start = g_clipboard_appt.start_time;
    if (out_end) *out_end = g_clipboard_appt.end_time;
    if (out_show_time) *out_show_time = g_clipboard_appt.show_time;
    if (out_summary && sum_len > 0)
        snprintf(out_summary, sum_len, "%s", g_clipboard_appt.summary);
    return 1;
}

int
dtcm_day_event_minutes(time_t start_time, time_t end_time,
                       time_t day_start, time_t day_end,
                       int *out_start_min, int *out_end_min)
{
    if (day_end <= day_start)
        return 0;
    time_t eff_end = (end_time > start_time) ? end_time : (start_time + 3600);
    if (eff_end <= day_start || start_time >= day_end)
        return 0;

    time_t clip_s = (start_time < day_start) ? day_start : start_time;
    time_t clip_e = (eff_end > day_end) ? day_end : eff_end;
    int day_mins = (int)((day_end - day_start + 30) / 60);
    if (day_mins <= 0) day_mins = 1440;

    int sm = (int)((clip_s - day_start) / 60);
    int em = (int)((clip_e - day_start + 59) / 60);
    if (sm < 0) sm = 0;
    if (sm > day_mins - 1) sm = day_mins - 1;
    if (em < sm + 15) em = sm + 15;
    if (em > day_mins) em = day_mins;
    if (em <= sm) em = sm + 1;

    if (out_start_min) *out_start_min = sm;
    if (out_end_min) *out_end_min = em;
    return 1;
}

time_t
dtcm_multiday_lookup_start(time_t view_start, int lookback_days)
{
    if (lookback_days <= 0)
        return view_start;
    time_t shifted = dtcm_shift_time_by_days(view_start, -lookback_days);
    if (shifted < 0)
        return 0;
    return shifted;
}

int
dtcm_event_overlaps_range(time_t ev_start, time_t ev_end,
                          time_t range_start, time_t range_end)
{
    if (range_end <= range_start)
        return 0;
    if (ev_end > ev_start)
        return (ev_start < range_end && ev_end > range_start) ? 1 : 0;
    return (ev_start >= range_start && ev_start < range_end) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Locale, text fitting, calendar naming and event tooltip helpers     */
/* ------------------------------------------------------------------ */

int
dtcm_locale_is_utf8(void)
{
    const char *cs = nl_langinfo(CODESET);
    if (!cs)
        return 0;
    return (strcasecmp(cs, "UTF-8") == 0 || strcasecmp(cs, "utf8") == 0) ? 1 : 0;
}

/* Byte length of the (multibyte) character at s; never 0 for a non-empty
 * string, so invalid sequences still advance one byte at a time. */
static size_t
mb_char_len(const char *s, size_t remain, mbstate_t *st)
{
    size_t n = mbrlen(s, remain, st);
    if (n == (size_t)-1 || n == (size_t)-2 || n == 0) {
        memset(st, 0, sizeof(*st));
        return 1;
    }
    return n;
}

int
dtcm_fit_text_ellipsis(char *buf, size_t cap, int area,
                       DtcmMeasureFn measure, void *ctx,
                       const char *ellipsis)
{
    if (!buf || cap == 0 || !measure)
        return 0;
    size_t len = strlen(buf);
    if (len == 0)
        return 0;
    if (len < cap && measure(buf, (int)len, ctx) <= area)
        return 0;
    if (!ellipsis)
        ellipsis = "...";
    size_t elen = strlen(ellipsis);

    /* bounds[k] is the byte offset after the first k characters. */
    size_t *bounds = (size_t *)malloc((len + 1) * sizeof(size_t));
    char *tmp = (char *)malloc(len + elen + 1);
    if (!bounds || !tmp) {
        free(bounds);
        free(tmp);
        buf[0] = '\0';
        return 1;
    }
    size_t nb = 0;
    mbstate_t st;
    memset(&st, 0, sizeof(st));
    bounds[nb++] = 0;
    for (size_t off = 0; off < len;) {
        off += mb_char_len(buf + off, len - off, &st);
        if (off > len)
            off = len;
        bounds[nb++] = off;
    }

    /* Largest k (fewer than all characters) whose prefix plus the ellipsis
     * fits both the pixel area and the buffer. Widths grow monotonically
     * with the prefix, so a binary search over the boundaries suffices. */
    long lo = 0, hi = (long)nb - 2, best = -1;
    while (lo <= hi) {
        long mid = (lo + hi) / 2;
        size_t pl = bounds[mid];
        int fits = 0;
        if (pl + elen + 1 <= cap) {
            memcpy(tmp, buf, pl);
            memcpy(tmp + pl, ellipsis, elen);
            tmp[pl + elen] = '\0';
            fits = measure(tmp, (int)(pl + elen), ctx) <= area;
        }
        if (fits) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    if (best < 0) {
        /* Not even the ellipsis fits: show nothing rather than a torn glyph. */
        buf[0] = '\0';
    } else {
        size_t pl = bounds[best];
        /* Do not leave a dangling blank or separator in front of the
         * ellipsis, including a free-standing dash ("Team - ..."). */
        for (;;) {
            while (pl > 0 && (buf[pl - 1] == ' ' || buf[pl - 1] == '\t' ||
                              buf[pl - 1] == ',' || buf[pl - 1] == ';' ||
                              buf[pl - 1] == ':'))
                pl--;
            size_t dl = 0;
            if (pl >= 1 && buf[pl - 1] == '-')
                dl = 1;
            else if (pl >= 3 && (unsigned char)buf[pl - 3] == 0xe2 &&
                     (unsigned char)buf[pl - 2] == 0x80 &&
                     ((unsigned char)buf[pl - 1] == 0x93 ||
                      (unsigned char)buf[pl - 1] == 0x94))
                dl = 3;                       /* U+2013 / U+2014 */
            if (dl && pl > dl && buf[pl - dl - 1] == ' ')
                pl -= dl;
            else
                break;
        }
        memcpy(buf + pl, ellipsis, elen);
        buf[pl + elen] = '\0';
    }
    free(bounds);
    free(tmp);
    return 1;
}

/* Split "user@host[.domain]" into the user and the first host label. */
static void
split_target(const char *target, char *user, size_t ulen, char *host, size_t hlen)
{
    user[0] = '\0';
    host[0] = '\0';
    if (!target)
        return;
    const char *at = strchr(target, '@');
    size_t un = at ? (size_t)(at - target) : strlen(target);
    if (un >= ulen)
        un = ulen - 1;
    memcpy(user, target, un);
    user[un] = '\0';
    if (at) {
        const char *h = at + 1;
        size_t hn = strcspn(h, ".");
        if (hn >= hlen)
            hn = hlen - 1;
        memcpy(host, h, hn);
        host[hn] = '\0';
    }
}

int
dtcm_calendar_is_own(const char *target, const char *own_target)
{
    char u1[256], h1[256], u2[256], h2[256];
    if (!target || !own_target)
        return 0;
    split_target(target, u1, sizeof(u1), h1, sizeof(h1));
    split_target(own_target, u2, sizeof(u2), h2, sizeof(h2));
    if (strcmp(u1, u2) != 0)
        return 0;
    /* A target without a host names the local host. */
    if (h1[0] == '\0' || h2[0] == '\0')
        return 1;
    return strcasecmp(h1, h2) == 0;
}

void
dtcm_calendar_display_name(const char *target, const char *own_target,
                           char *out, size_t cap)
{
    char u1[256], h1[256], u2[256], h2[256];
    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!target || !target[0])
        return;
    split_target(target, u1, sizeof(u1), h1, sizeof(h1));
    split_target(own_target ? own_target : "", u2, sizeof(u2), h2, sizeof(h2));
    if (h1[0] == '\0' || (h2[0] != '\0' && strcasecmp(h1, h2) == 0))
        snprintf(out, cap, "%s", u1);        /* same machine: the user is enough */
    else
        snprintf(out, cap, "%s", target);    /* other machine: stay unambiguous */
}

void
dtcm_calendar_title(const char *base, const char *target, const char *own_target,
                    const char *sep, char *out, size_t cap)
{
    if (!out || cap == 0)
        return;
    if (!base)
        base = "";
    if (!target || !target[0] || !own_target ||
        dtcm_calendar_is_own(target, own_target)) {
        snprintf(out, cap, "%s", base);
        return;
    }
    char name[512];
    dtcm_calendar_display_name(target, own_target, name, sizeof(name));
    snprintf(out, cap, "%s%s%s", base, sep ? sep : " - ", name);
}

static void
fmt_clock(char *out, size_t cap, const struct tm *tm, int hour12)
{
    if (hour12) {
        int h = tm->tm_hour % 12;
        if (h == 0)
            h = 12;
        snprintf(out, cap, "%d:%02d %s", h, tm->tm_min, tm->tm_hour < 12 ? "AM" : "PM");
    } else {
        snprintf(out, cap, "%02d:%02d", tm->tm_hour, tm->tm_min);
    }
}

void
dtcm_format_event_tip(char *out, size_t cap, time_t start, time_t end,
                      int show_time, int hour12, const char *range_sep,
                      const char *summary, const char *location,
                      const char *source)
{
    if (!out || cap == 0)
        return;
    out[0] = '\0';
    char title[512];
    size_t ti = 0;
    const char *s = (summary && summary[0]) ? summary : "(No title)";
    /* Only the first line of a multi-line summary is the title. */
    for (; s[ti] && s[ti] != '\n' && s[ti] != '\r' && ti < sizeof(title) - 1; ti++)
        title[ti] = s[ti];
    title[ti] = '\0';

    char when[96];
    if (!show_time) {
        snprintf(when, sizeof(when), "All day");
    } else {
        struct tm tms, tme;
        char a[32], b[32];
        localtime_r(&start, &tms);
        fmt_clock(a, sizeof(a), &tms, hour12);
        if (end > start) {
            localtime_r(&end, &tme);
            fmt_clock(b, sizeof(b), &tme, hour12);
            snprintf(when, sizeof(when), "%s%s%s", a, range_sep ? range_sep : " - ", b);
        } else {
            snprintf(when, sizeof(when), "%s", a);
        }
    }

    int n = snprintf(out, cap, "%s\n%s", title, when);
    if (n < 0 || (size_t)n >= cap)
        return;
    if (location && location[0]) {
        int m = snprintf(out + n, cap - (size_t)n, "\nLocation: %s", location);
        if (m < 0 || (size_t)(n + m) >= cap)
            return;
        n += m;
    }
    if (source && source[0])
        (void)snprintf(out + n, cap - (size_t)n, "\nCalendar: %s", source);
}

typedef struct {
    int x, y, w, h;
    char *text;
} DtcmTipBox;

static DtcmTipBox *g_tipboxes = NULL;
static int g_tip_count = 0;
static int g_tip_cap = 0;
static unsigned int g_tip_generation = 0;

static void
dtcm_tiptest_clear(void)
{
    for (int i = 0; i < g_tip_count; i++)
        free(g_tipboxes[i].text);
    g_tip_count = 0;
    g_tip_generation++;
}

void
dtcm_tiptest_add(int x, int y, int w, int h, const char *text)
{
    if (w <= 0 || h <= 0 || !text || !text[0])
        return;
    if (g_tip_count == g_tip_cap) {
        int ncap = g_tip_cap ? g_tip_cap * 2 : 64;
        DtcmTipBox *nb = (DtcmTipBox *)realloc(g_tipboxes, (size_t)ncap * sizeof(DtcmTipBox));
        if (!nb)
            return;
        g_tipboxes = nb;
        g_tip_cap = ncap;
    }
    char *copy = strdup(text);
    if (!copy)
        return;
    DtcmTipBox *tb = &g_tipboxes[g_tip_count++];
    tb->x = x;
    tb->y = y;
    tb->w = w;
    tb->h = h;
    tb->text = copy;
}

const char *
dtcm_tiptest_find(int x, int y, int *out_key)
{
    /* The last region added wins, matching dtcm_hittest_find(). */
    for (int i = g_tip_count - 1; i >= 0; i--) {
        const DtcmTipBox *tb = &g_tipboxes[i];
        if (x >= tb->x && x < tb->x + tb->w &&
            y >= tb->y && y < tb->y + tb->h) {
            if (out_key)
                *out_key = (int)(((g_tip_generation & 0xffffu) << 15) | ((unsigned)i & 0x7fffu));
            return tb->text;
        }
    }
    if (out_key)
        *out_key = -1;
    return NULL;
}
