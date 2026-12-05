#ifndef DTCM_UX_HELPERS_H
#define DTCM_UX_HELPERS_H

#include <stddef.h>
#include <time.h>

typedef enum {
    DTCM_CAT_NONE = 0,
    DTCM_CAT_WORK,
    DTCM_CAT_PERSONAL,
    DTCM_CAT_IMPORTANT,
    DTCM_CAT_TRAVEL,
    DTCM_CAT_COUNT
} DtcmCategory;

typedef struct {
    int x;
    int y;
    int w;
    int h;
    int cache_idx;
    time_t day;
} DtcmHitBox;

int dtcm_iso_week_number(int year, int month, int day);
int dtcm_is_same_day(time_t a, time_t b);
time_t dtcm_shift_time_by_days(time_t t, int delta_days);

DtcmCategory dtcm_category_from_name(const char *name);
const char *dtcm_category_name(DtcmCategory cat);
void dtcm_category_rgb(DtcmCategory cat, unsigned short *r, unsigned short *g, unsigned short *b);
void dtcm_category_pastel_rgb(DtcmCategory cat, unsigned short *r, unsigned short *g, unsigned short *b);

typedef struct {
    int cache_idx;
    int start_min; /* minutes from midnight [0..1440] */
    int end_min;   /* clamped >= start_min + 15 */
    int col;       /* assigned sub-column [0..num_cols-1] */
    int num_cols;  /* total concurrent columns in this overlap cluster */
} DtcmDayBlock;

int dtcm_layout_day_events(DtcmDayBlock *blocks, int count);
int dtcm_snap_minutes(int raw_mins, int step_mins);

typedef struct {
    int cache_idx;       /* index in paint_cache or negative for overlay */
    int start_col;       /* inclusive day column [0..num_cols-1] */
    int end_col;         /* inclusive day column [start_col..num_cols-1] */
    int lane;            /* assigned vertical lane [0..] */
    int continues_left;  /* 1 if event began before this row/week */
    int continues_right; /* 1 if event continues past this row/week */
} DtcmMultiDaySpan;

int dtcm_compute_multiday_spans(DtcmMultiDaySpan *spans, int count, int num_cols);

void dtcm_hittest_clear(void);
void dtcm_hittest_add(int x, int y, int w, int h, int cache_idx, time_t day);
const DtcmHitBox *dtcm_hittest_find(int x, int y);

/* Direct appointment selection state (survives repaints by matching start_time + summary) */
void dtcm_selected_appt_set(int cache_idx, time_t start_time, time_t end_time, int show_time, const char *summary);
void dtcm_selected_appt_clear(void);
int dtcm_selected_appt_is_set(void);
int dtcm_selected_appt_matches(time_t start_time, const char *summary);
int dtcm_selected_appt_get(int *out_cache_idx, time_t *out_start, time_t *out_end, int *out_show_time, char *out_summary, size_t sum_len);
/* Called whenever the selection is set or cleared (e.g. to update a Delete
 * button); NULL removes it. */
void dtcm_selected_appt_set_change_notify(void (*fn)(void));

/* Appointment clipboard for Copy / Paste across days and hours */
void dtcm_clipboard_copy(time_t start_time, time_t end_time, int show_time, const char *summary);
int dtcm_clipboard_has_item(void);
int dtcm_clipboard_get(time_t *out_start, time_t *out_end, int *out_show_time, char *out_summary, size_t sum_len);
void dtcm_clipboard_set_change_notify(void (*fn)(void));

/* Clip a timed event [start_time, end_time] to a single day [day_start, day_end).
 * Handles midnight-crossing and multi-day timed events accurately.
 * Returns 1 if the event overlaps the day, writing [0..1440] minutes to out_*. */
int dtcm_day_event_minutes(time_t start_time, time_t end_time,
                           time_t day_start, time_t day_end,
                           int *out_start_min, int *out_end_min);

/* Widen a CSA range lookup start backward by lookback_days so multi-day
 * spanning events starting before the visible boundary are included. */
time_t dtcm_multiday_lookup_start(time_t view_start, int lookback_days);

/* Half-open interval overlap test for an event [ev_start, ev_end) against
 * [range_start, range_end). When ev_end <= ev_start (point event), checks
 * ev_start in [range_start, range_end). Prevents midnight-ending events
 * from bleeding into the following day. */
int dtcm_event_overlaps_range(time_t ev_start, time_t ev_end,
                              time_t range_start, time_t range_end);

/* Locale has a UTF-8 codeset (so U+2026 / U+2013 may be used in UI text). */
int dtcm_locale_is_utf8(void);

/* Pixel width of the first nbytes of s in some font. */
typedef int (*DtcmMeasureFn)(const char *s, int nbytes, void *ctx);

/* Shorten buf in place so that measure(buf) <= area, cutting at a multibyte
 * character boundary of the current locale and appending ellipsis (blanks
 * and separators left in front of it are dropped). cap is the size of buf.
 * Returns 1 if the text was shortened, 0 if it already fitted. */
int dtcm_fit_text_ellipsis(char *buf, size_t cap, int area,
                           DtcmMeasureFn measure, void *ctx,
                           const char *ellipsis);

/* Calendar targets are "user@host[.domain]". */
int dtcm_calendar_is_own(const char *target, const char *own_target);
/* "bob" for a calendar on the same host, "bob@otherhost" otherwise. */
void dtcm_calendar_display_name(const char *target, const char *own_target,
                                char *out, size_t cap);
/* base for the user's own calendar, "base<sep><display name>" otherwise. */
void dtcm_calendar_title(const char *base, const char *target, const char *own_target,
                         const char *sep, char *out, size_t cap);

/* Multi-line hover text for an event: title, time (or "All day"),
 * optional "Location: ..." and "Calendar: ..." lines. */
void dtcm_format_event_tip(char *out, size_t cap, time_t start, time_t end,
                           int show_time, int hour12, const char *range_sep,
                           const char *summary, const char *location,
                           const char *source);

/* Hover tooltip regions, cleared together with dtcm_hittest_clear(). */
void dtcm_tiptest_add(int x, int y, int w, int h, const char *text);
/* Returns the tooltip text under (x, y) or NULL; *out_key identifies the
 * region within the current paint so callers can tell when it changes. */
const char *dtcm_tiptest_find(int x, int y, int *out_key);

#endif /* DTCM_UX_HELPERS_H */
