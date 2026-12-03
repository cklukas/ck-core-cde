/*
 * NavModel.h - toolkit-independent navigation and presentation rules for
 * the File Manager browser window.
 *
 * Everything here is plain C without Xt/Motif dependencies so that the
 * decisions can be regression-tested directly (tests/check-nav-model.c):
 *
 *   - per-window Back/Forward navigation history;
 *   - status line item/hidden counts ("." and ".." are never items);
 *   - which mounted file systems are offered as places on the shelf;
 *   - UTF-8 safe middle ellipsis for labels that do not fit.
 */

#ifndef _Dtfile_NavModel_h
#define _Dtfile_NavModel_h

#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Navigation history                                                  */
/* ------------------------------------------------------------------ */

#define DTFILE_NAV_HISTORY_CAP 64

typedef struct {
    char *hosts[DTFILE_NAV_HISTORY_CAP];
    char *dirs[DTFILE_NAV_HISTORY_CAP];
    int len;   /* number of valid entries */
    int idx;   /* index of the current entry, -1 when empty */
} DtfileNavHistory;

static inline char *
dtfile_nav_strdup(const char *s)
{
    size_t n = strlen(s ? s : "") + 1;
    char *d = (char *)malloc(n);
    if (d)
        memcpy(d, s ? s : "", n);
    return d;
}

static inline void
dtfile_nav_history_init(DtfileNavHistory *h)
{
    memset(h, 0, sizeof(*h));
    h->idx = -1;
}

static inline void
dtfile_nav_history_free(DtfileNavHistory *h)
{
    if (!h)
        return;
    for (int i = 0; i < h->len; ++i)
    {
        free(h->hosts[i]);
        free(h->dirs[i]);
    }
    dtfile_nav_history_init(h);
}

/*
 * Record a visit.  Visiting the current entry again is a no-op; visiting a
 * new place after going Back discards the Forward entries (browser
 * semantics).  When full, the oldest entry is dropped.
 */
static inline void
dtfile_nav_history_visit(DtfileNavHistory *h, const char *host, const char *dir)
{
    if (!h || !dir || !*dir)
        return;
    if (!host)
        host = "";

    if (h->idx >= 0 && h->idx < h->len &&
        strcmp(h->dirs[h->idx], dir) == 0 &&
        strcmp(h->hosts[h->idx], host) == 0)
        return;

    for (int i = h->idx + 1; i < h->len; ++i)
    {
        free(h->hosts[i]);
        free(h->dirs[i]);
        h->hosts[i] = NULL;
        h->dirs[i] = NULL;
    }
    h->len = h->idx + 1;

    if (h->len >= DTFILE_NAV_HISTORY_CAP)
    {
        free(h->hosts[0]);
        free(h->dirs[0]);
        memmove(&h->hosts[0], &h->hosts[1],
                (DTFILE_NAV_HISTORY_CAP - 1) * sizeof(char *));
        memmove(&h->dirs[0], &h->dirs[1],
                (DTFILE_NAV_HISTORY_CAP - 1) * sizeof(char *));
        h->len = DTFILE_NAV_HISTORY_CAP - 1;
        h->hosts[h->len] = NULL;
        h->dirs[h->len] = NULL;
    }

    h->hosts[h->len] = dtfile_nav_strdup(host);
    h->dirs[h->len] = dtfile_nav_strdup(dir);
    h->idx = h->len;
    h->len++;
}

static inline int
dtfile_nav_history_can_step(const DtfileNavHistory *h, int delta)
{
    if (!h || h->idx < 0)
        return 0;
    int target = h->idx + delta;
    return target >= 0 && target < h->len;
}

/*
 * Move the cursor by delta (-1 Back, +1 Forward).  Returns the index of the
 * new current entry, or -1 when that step is not possible.
 */
static inline int
dtfile_nav_history_step(DtfileNavHistory *h, int delta)
{
    if (!dtfile_nav_history_can_step(h, delta))
        return -1;
    h->idx += delta;
    return h->idx;
}

/* ------------------------------------------------------------------ */
/* Parent folder                                                       */
/* ------------------------------------------------------------------ */

/*
 * Write the parent of dir into out.  Returns 0 when dir has no parent
 * ("/" or empty) and 1 otherwise.
 */
static inline int
dtfile_nav_parent(const char *dir, char *out, size_t cap)
{
    if (!dir || !*dir || !out || cap < 2)
        return 0;
    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/')
        len--;
    if (len == 1 && dir[0] == '/')
        return 0;
    size_t cut = len;
    while (cut > 0 && dir[cut - 1] != '/')
        cut--;
    if (cut == 0)
        return 0; /* relative name without a parent */
    while (cut > 1 && dir[cut - 1] == '/')
        cut--;
    if (cut >= cap)
        return 0;
    memcpy(out, dir, cut);
    out[cut] = '\0';
    return 1;
}

/* ------------------------------------------------------------------ */
/* Status line counts                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    int items;   /* entries shown in the view */
    int hidden;  /* real entries hidden by the filter / dot-file rule */
} DtfileStatusCounts;

/*
 * Account one directory entry.  "." and ".." are navigation pseudo
 * entries: they are never items and never hidden objects, whether or not
 * the view shows "..".  Entries whose data type is marked invisible are
 * not user objects either and are not counted.
 */
static inline void
dtfile_status_count_entry(DtfileStatusCounts *c, const char *name,
                          int filtered, int invisible)
{
    if (!c || !name)
        return;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return;
    if (invisible)
        return;
    if (filtered)
        c->hidden++;
    else
        c->items++;
}

/* ------------------------------------------------------------------ */
/* Places: which mounts are offered on the shelf                       */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *dir;        /* mount point */
    const char *fsname;     /* mounted device or source */
    const char *opts;       /* mount options */
    const char *home;       /* user's home directory */
    const char *seed_dev;   /* device of a cloud-init "cidata" seed, or NULL */
} DtfilePlaceMount;

static inline int
dtfile_place_has_opt(const char *opts, const char *opt)
{
    if (!opts || !opt)
        return 0;
    size_t ol = strlen(opt);
    const char *p = opts;
    while (*p)
    {
        const char *end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == ol && strncmp(p, opt, ol) == 0)
            return 1;
        if (!end)
            break;
        p = end + 1;
    }
    return 0;
}

static inline int
dtfile_place_is_under(const char *path, const char *prefix)
{
    size_t pl = strlen(prefix);
    while (pl > 1 && prefix[pl - 1] == '/')
        pl--;
    return strncmp(path, prefix, pl) == 0 &&
           (path[pl] == '/' || path[pl] == '\0');
}

/*
 * Returns 1 when the mount at m->dir is a place a user browses to (the
 * root file system, removable media, network or shared folders, mounts in
 * the home directory) and 0 for operating-system internals such as /boot,
 * /boot/efi, /snap/..., /var, /tmp, /run/... or a cloud-init seed volume.
 * File-system type filtering (proc, tmpfs, squashfs, ...) happens before
 * this check.  The fstab hints x-gvfs-hide / x-gvfs-show are honoured.
 */
static inline int
dtfile_place_mount_visible(const DtfilePlaceMount *m)
{
    static const char *const system_trees[] = {
        "/bin", "/boot", "/dev", "/efi", "/etc", "/lib", "/lib32",
        "/lib64", "/libx32", "/proc", "/root", "/sbin", "/snap", "/srv",
        "/sys", "/tmp", "/usr", "/var", "/opt", "/nix", "/gnu",
        "/lost+found", NULL
    };
    const char *dir;

    if (!m || !m->dir || m->dir[0] != '/')
        return 0;
    dir = m->dir;

    if (dtfile_place_has_opt(m->opts, "x-gvfs-hide"))
        return 0;
    if (strstr(dir, "/.") != NULL)
        return 0;
    if (strcmp(dir, "/") == 0)
        return 1;
    if (m->seed_dev && *m->seed_dev && m->fsname &&
        strcmp(m->fsname, m->seed_dev) == 0)
        return 0;
    if (m->fsname && (strcmp(m->fsname, "LABEL=cidata") == 0 ||
                      strcmp(m->fsname, "LABEL=CIDATA") == 0))
        return 0;
    if (dtfile_place_has_opt(m->opts, "x-gvfs-show"))
        return 1;

    if (m->home && m->home[0] == '/' && strcmp(m->home, "/") != 0 &&
        dtfile_place_is_under(dir, m->home))
        return 1;

    if (dtfile_place_is_under(dir, "/media") && strcmp(dir, "/media") != 0)
        return 1;
    if (dtfile_place_is_under(dir, "/run/media") &&
        strcmp(dir, "/run/media") != 0)
        return 1;
    if (dtfile_place_is_under(dir, "/run"))
        return 0;

    /* A separate /home partition: the Home place already covers it. */
    if (strcmp(dir, "/home") == 0)
        return 0;

    for (int i = 0; system_trees[i]; ++i)
    {
        if (dtfile_place_is_under(dir, system_trees[i]))
            return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Middle ellipsis                                                     */
/* ------------------------------------------------------------------ */

/* Width of text[0..len) in pixels, supplied by the caller. */
typedef int (*DtfileMeasureFn)(const char *text, size_t len, void *ctx);

static inline size_t
dtfile_utf8_prev(const char *s, size_t pos)
{
    if (pos == 0)
        return 0;
    pos--;
    while (pos > 0 && (((unsigned char)s[pos]) & 0xC0) == 0x80)
        pos--;
    return pos;
}

static inline size_t
dtfile_utf8_next(const char *s, size_t len, size_t pos)
{
    if (pos >= len)
        return len;
    pos++;
    while (pos < len && (((unsigned char)s[pos]) & 0xC0) == 0x80)
        pos++;
    return pos;
}

/*
 * Return a malloc'd label that fits max_px: the text itself when it fits,
 * otherwise its beginning and end around the ellipsis ("cde-wa...a09ad77"),
 * keeping a little more of the beginning.  Cuts are made only at UTF-8
 * character boundaries.  When even one character on each side does not fit,
 * the result is the head followed by the ellipsis, or the ellipsis alone.
 */
static inline char *
dtfile_middle_ellipsize(const char *text, int max_px, const char *ellipsis,
                        DtfileMeasureFn measure, void *ctx)
{
    size_t len, elen;
    size_t head, tail; /* head bytes from start, tail = start offset of kept end */
    char *out;

    if (!text)
        return NULL;
    if (!ellipsis)
        ellipsis = "...";
    len = strlen(text);
    elen = strlen(ellipsis);

    if (!measure || measure(text, len, ctx) <= max_px)
        return dtfile_nav_strdup(text);

    /* Start from the whole string and drop characters around the middle,
     * alternating sides so the head keeps the larger share. */
    head = len;
    tail = len;
    {
        /* split point roughly 55% into the string, on a char boundary */
        size_t mid = (len * 55) / 100;
        while (mid > 0 && (((unsigned char)text[mid]) & 0xC0) == 0x80)
            mid--;
        head = mid;
        tail = mid;
    }

    out = (char *)malloc(len + elen + 1);
    if (!out)
        return NULL;

    for (;;)
    {
        size_t tl = len - tail;
        memcpy(out, text, head);
        memcpy(out + head, ellipsis, elen);
        memcpy(out + head + elen, text + tail, tl);
        out[head + elen + tl] = '\0';
        if (measure(out, head + elen + tl, ctx) <= max_px)
            return out;
        if (head == 0 && tail >= len)
            break;
        /* drop from the side that keeps head >= tail share */
        if (tail < len && (len - tail) * 5 >= head * 4)
            tail = dtfile_utf8_next(text, len, tail);
        else if (head > 0)
            head = dtfile_utf8_prev(text, head);
        else
            tail = dtfile_utf8_next(text, len, tail);
    }

    memcpy(out, ellipsis, elen + 1);
    return out;
}

#ifdef __cplusplus
}
#endif

#endif /* _Dtfile_NavModel_h */
