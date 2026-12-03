/*
 * ToolbarModel.c - toolkit-free rules of the shared DtToolbar (libDtWidget)
 *
 * Layout ids, normalisation, the per-user settings file, the layout pass
 * and the icon size rule and search path.  No Xt, Motif or Xlib here; see
 * ToolbarModelI.h and tests/check-toolbar-model.c.
 */

#include "ToolbarModelI.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define _DTTB_STR2(x) #x
#define _DTTB_STR(x)  _DTTB_STR2(x)
#ifdef CDE_INSTALLATION_TOP
#define _DTTB_TOP _DTTB_STR(CDE_INSTALLATION_TOP)
#else
#define _DTTB_TOP "/usr/dt"
#endif

/* ------------------------------------------------------------------ */
/* String lists                                                        */
/* ------------------------------------------------------------------ */

void
_DtTbListInit(_DtTbList *l)
{
    l->v = NULL;
    l->n = 0;
    l->cap = 0;
}

void
_DtTbListClear(_DtTbList *l)
{
    for (int i = 0; i < l->n; i++)
        free(l->v[i]);
    l->n = 0;
    if (l->v)
        l->v[0] = NULL;
}

void
_DtTbListFree(_DtTbList *l)
{
    _DtTbListClear(l);
    free(l->v);
    _DtTbListInit(l);
}

static int
list_reserve(_DtTbList *l, int need)
{
    if (need + 1 <= l->cap)
        return 0;
    int cap = l->cap ? l->cap * 2 : 16;
    while (cap < need + 1)
        cap *= 2;
    char **v = realloc(l->v, (size_t)cap * sizeof(char *));
    if (!v)
        return -1;
    l->v = v;
    l->cap = cap;
    return 0;
}

int
_DtTbListInsert(_DtTbList *l, int at, const char *s)
{
    if (at < 0 || at > l->n)
        at = l->n;
    if (list_reserve(l, l->n + 1))
        return -1;
    char *copy = strdup(s ? s : "");
    if (!copy)
        return -1;
    memmove(l->v + at + 1, l->v + at, (size_t)(l->n - at) * sizeof(char *));
    l->v[at] = copy;
    l->n++;
    l->v[l->n] = NULL;
    return 0;
}

int
_DtTbListAppend(_DtTbList *l, const char *s)
{
    return _DtTbListInsert(l, l->n, s);
}

void
_DtTbListRemove(_DtTbList *l, int at)
{
    if (at < 0 || at >= l->n)
        return;
    free(l->v[at]);
    memmove(l->v + at, l->v + at + 1, (size_t)(l->n - at - 1) * sizeof(char *));
    l->n--;
    l->v[l->n] = NULL;
}

int
_DtTbListSetArray(_DtTbList *dst, const char *const *v, int n)
{
    _DtTbListClear(dst);
    if (list_reserve(dst, n))
        return -1;
    for (int i = 0; i < n; i++)
        if (_DtTbListAppend(dst, v[i]))
            return -1;
    if (dst->v)
        dst->v[dst->n] = NULL;
    return 0;
}

int
_DtTbListCopy(_DtTbList *dst, const _DtTbList *src)
{
    if (dst == src)
        return 0;
    return _DtTbListSetArray(dst, (const char *const *)src->v, src->n);
}

int
_DtTbListEqual(const _DtTbList *a, const _DtTbList *b)
{
    if (a->n != b->n)
        return 0;
    for (int i = 0; i < a->n; i++)
        if (strcmp(a->v[i], b->v[i]) != 0)
            return 0;
    return 1;
}

int
_DtTbListFind(const _DtTbList *l, const char *s)
{
    for (int i = 0; i < l->n; i++)
        if (strcmp(l->v[i], s) == 0)
            return i;
    return -1;
}

char *
_DtTbListJoin(const _DtTbList *l)
{
    size_t len = 1;
    for (int i = 0; i < l->n; i++)
        len += strlen(l->v[i]) + 2;
    char *s = malloc(len);
    if (!s)
        return NULL;
    s[0] = '\0';
    char *p = s;
    for (int i = 0; i < l->n; i++) {
        if (i) {
            *p++ = ',';
            *p++ = ' ';
        }
        size_t k = strlen(l->v[i]);
        memcpy(p, l->v[i], k);
        p += k;
        *p = '\0';
    }
    return s;
}

/* ------------------------------------------------------------------ */
/* Ids                                                                 */
/* ------------------------------------------------------------------ */

int
_DtTbIdValid(const char *id)
{
    if (!id || !isascii((unsigned char)id[0]) || !isalpha((unsigned char)id[0]))
        return 0;
    size_t n = 0;
    for (const char *p = id; *p; p++, n++) {
        unsigned char c = (unsigned char)*p;
        if (n >= _DTTB_MAX_ID)
            return 0;
        if (!(isascii(c) && (isalnum(c) || c == '_' || c == '.' || c == '-')))
            return 0;
    }
    return 1;
}

int
_DtTbIsSeparator(const char *id)
{
    return id && strcmp(id, _DTTB_SEPARATOR) == 0;
}

int
_DtTbIsSpace(const char *id)
{
    return id && strcmp(id, _DTTB_SPACE) == 0;
}

int
_DtTbIsReserved(const char *id)
{
    return _DtTbIsSeparator(id) || _DtTbIsSpace(id);
}

static char *
trim(char *s)
{
    while (*s && isspace((unsigned char)*s))
        s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = '\0';
    return s;
}

void
_DtTbParseItems(const char *value, _DtTbList *out)
{
    _DtTbListClear(out);
    if (!value)
        return;
    char *copy = strdup(value);
    if (!copy)
        return;
    char *p = copy;
    for (;;) {
        char *comma = strchr(p, ',');
        if (comma)
            *comma = '\0';
        char *id = trim(p);
        if (*id && _DtTbIdValid(id) && out->n < _DTTB_MAX_ENTRIES)
            _DtTbListAppend(out, id);
        if (!comma)
            break;
        p = comma + 1;
    }
    free(copy);
}

void
_DtTbNormalize(const char *const *ids, int n, _DtTbShownProc shown, void *ctx,
               _DtTbList *out, int *index_map)
{
    int pending_sep = -1;

    _DtTbListClear(out);
    for (int i = 0; i < n; i++) {
        const char *id = ids[i];
        if (!id || !_DtTbIdValid(id))
            continue;
        const char *last = out->n ? out->v[out->n - 1] : NULL;
        if (_DtTbIsSeparator(id)) {
            if (last && !_DtTbIsSpace(last) && !_DtTbIsSeparator(last)
                && pending_sep < 0)
                pending_sep = i;
            continue;
        }
        if (_DtTbIsSpace(id)) {
            pending_sep = -1;
            if (index_map)
                index_map[out->n] = i;
            _DtTbListAppend(out, id);
            continue;
        }
        if (shown && !shown(id, ctx))
            continue;
        if (_DtTbListFind(out, id) >= 0)
            continue;
        if (pending_sep >= 0) {
            if (index_map)
                index_map[out->n] = pending_sep;
            _DtTbListAppend(out, _DTTB_SEPARATOR);
            pending_sep = -1;
        }
        if (index_map)
            index_map[out->n] = i;
        _DtTbListAppend(out, id);
    }
}

/* ------------------------------------------------------------------ */
/* Settings file                                                       */
/* ------------------------------------------------------------------ */

void
_DtTbSectionInit(_DtTbSection *s)
{
    memset(s, 0, sizeof(*s));
    _DtTbListInit(&s->items);
}

void
_DtTbSectionFree(_DtTbSection *s)
{
    _DtTbListFree(&s->items);
    memset(s, 0, sizeof(*s));
}

void
_DtTbConfInit(_DtTbConf *c)
{
    memset(c, 0, sizeof(*c));
}

void
_DtTbConfFree(_DtTbConf *c)
{
    for (int i = 0; i < c->n; i++)
        free(c->lines[i]);
    free(c->lines);
    memset(c, 0, sizeof(*c));
}

static int
conf_insert(_DtTbConf *c, int at, const char *text)
{
    if (c->n + 1 > c->cap) {
        int cap = c->cap ? c->cap * 2 : 32;
        char **v = realloc(c->lines, (size_t)cap * sizeof(char *));
        if (!v)
            return -1;
        c->lines = v;
        c->cap = cap;
    }
    char *copy = strdup(text);
    if (!copy)
        return -1;
    if (at < 0 || at > c->n)
        at = c->n;
    memmove(c->lines + at + 1, c->lines + at, (size_t)(c->n - at) * sizeof(char *));
    c->lines[at] = copy;
    c->n++;
    return 0;
}

static void
conf_remove(_DtTbConf *c, int at)
{
    free(c->lines[at]);
    memmove(c->lines + at, c->lines + at + 1, (size_t)(c->n - at - 1) * sizeof(char *));
    c->n--;
}

static void
conf_replace(_DtTbConf *c, int at, const char *text)
{
    char *copy = strdup(text);
    if (!copy)
        return;
    free(c->lines[at]);
    c->lines[at] = copy;
}

void
_DtTbConfParse(_DtTbConf *c, const char *data, size_t len)
{
    _DtTbConfFree(c);
    if (!data)
        return;
    if (len > _DTTB_MAX_FILE) {
        /* Read up to 64 KiB; a line cut there is dropped. */
        len = _DTTB_MAX_FILE;
        while (len > 0 && data[len - 1] != '\n')
            len--;
    }
    if (memchr(data, '\0', len)) {
        c->corrupt = 1;
        return;
    }
    size_t start = 0;
    while (start < len) {
        const char *nl = memchr(data + start, '\n', len - start);
        size_t end = nl ? (size_t)(nl - data) : len;
        char *line = malloc(end - start + 1);
        if (!line)
            return;
        memcpy(line, data + start, end - start);
        line[end - start] = '\0';
        conf_insert(c, c->n, line);
        free(line);
        start = end + 1;
    }
}

/* Classify a line: returns 0 blank/comment/ignored, 1 section header
 * (*name set), 2 key/value (*key, *value set).  buf receives a trimmed
 * copy that the out pointers point into. */
static int
classify(const char *line, char *buf, size_t buflen, char **name, char **key,
         char **value)
{
    size_t len = strlen(line);
    if (len >= _DTTB_MAX_LINE || len + 1 > buflen)
        return 0;
    memcpy(buf, line, len + 1);
    char *s = trim(buf);
    if (!*s || *s == '#' || *s == ';')
        return 0;
    if (*s == '[') {
        char *e = s + strlen(s) - 1;
        if (*e != ']')
            return 0;
        *e = '\0';
        *name = trim(s + 1);
        return 1;
    }
    char *eq = strchr(s, '=');
    if (!eq)
        return 0;
    *eq = '\0';
    *key = trim(s);
    *value = trim(eq + 1);
    if (!**key)
        return 0;
    return 2;
}

static int
parse_bool(const char *v, int *out)
{
    static const char *const yes[] = { "true", "yes", "on", "1" };
    static const char *const no[] = { "false", "no", "off", "0" };
    for (size_t i = 0; i < 4; i++) {
        if (strcasecmp(v, yes[i]) == 0) {
            *out = 1;
            return 1;
        }
        if (strcasecmp(v, no[i]) == 0) {
            *out = 0;
            return 1;
        }
    }
    return 0;
}

int
_DtTbConfVersion(const _DtTbConf *c)
{
    char buf[_DTTB_MAX_LINE + 1];
    for (int i = 0; i < c->n; i++) {
        char *name, *key, *value;
        int k = classify(c->lines[i], buf, sizeof(buf), &name, &key, &value);
        if (k == 1)
            break; /* version belongs before the first section */
        if (k == 2 && strcasecmp(key, "version") == 0) {
            char *end;
            long v = strtol(value, &end, 10);
            if (*value && !*end && v >= 1 && v < INT_MAX)
                return (int)v;
            return 1;
        }
    }
    return 1;
}

int
_DtTbConfGetSection(const _DtTbConf *c, const char *name, _DtTbSection *out)
{
    char buf[_DTTB_MAX_LINE + 1];
    int in = 0, found = 0;

    _DtTbSectionFree(out);
    _DtTbSectionInit(out);
    for (int i = 0; i < c->n; i++) {
        char *sname, *key, *value;
        int k = classify(c->lines[i], buf, sizeof(buf), &sname, &key, &value);
        if (k == 1) {
            in = strcmp(sname, name) == 0;
            found |= in;
            continue;
        }
        if (k != 2 || !in)
            continue;
        int b;
        if (strcasecmp(key, "visible") == 0) {
            if (parse_bool(value, &b)) {
                out->has_visible = 1;
                out->visible = b;
            }
        } else if (strcasecmp(key, "labels") == 0) {
            if (parse_bool(value, &b)) {
                out->has_labels = 1;
                out->labels = b;
            }
        } else if (strcasecmp(key, "items") == 0) {
            out->has_items = 1;
            _DtTbParseItems(value, &out->items);
        }
    }
    return found;
}

/* Index of the line holding [name], or -1. */
static int
find_section(const _DtTbConf *c, const char *name)
{
    char buf[_DTTB_MAX_LINE + 1];
    for (int i = 0; i < c->n; i++) {
        char *sname, *key, *value;
        if (classify(c->lines[i], buf, sizeof(buf), &sname, &key, &value) == 1
            && strcmp(sname, name) == 0)
            return i;
    }
    return -1;
}

static int
section_end(const _DtTbConf *c, int header)
{
    char buf[_DTTB_MAX_LINE + 1];
    for (int i = header + 1; i < c->n; i++) {
        char *sname, *key, *value;
        if (classify(c->lines[i], buf, sizeof(buf), &sname, &key, &value) == 1)
            return i;
    }
    return c->n;
}

/* Set or delete (text == NULL) key within lines (header, end). */
static void
set_key(_DtTbConf *c, int header, const char *keyname, const char *text)
{
    char buf[_DTTB_MAX_LINE + 1];
    int end = section_end(c, header);
    int done = 0;

    for (int i = header + 1; i < end; i++) {
        char *sname, *key, *value;
        if (classify(c->lines[i], buf, sizeof(buf), &sname, &key, &value) != 2
            || strcasecmp(key, keyname) != 0)
            continue;
        if (text && !done) {
            conf_replace(c, i, text);
            done = 1;
        } else {
            conf_remove(c, i);
            i--;
            end--;
        }
    }
    if (text && !done) {
        /* After the last non-blank line of the section. */
        int at = end;
        while (at > header + 1) {
            const char *l = c->lines[at - 1];
            while (*l && isspace((unsigned char)*l))
                l++;
            if (*l)
                break;
            at--;
        }
        conf_insert(c, at, text);
    }
}

void
_DtTbConfSetSection(_DtTbConf *c, const char *app, const char *name,
                    const _DtTbSection *s)
{
    char line[_DTTB_MAX_LINE + 64];

    if (c->n == 0) {
        snprintf(line, sizeof(line),
                 "# CK Core CDE toolbar settings for %s. "
                 "Lines with unknown keys are ignored.", app ? app : "");
        conf_insert(c, c->n, line);
        conf_insert(c, c->n, "# Delete this file to restore the defaults.");
        snprintf(line, sizeof(line), "version = %d", _DTTB_CONFIG_VERSION);
        conf_insert(c, c->n, line);
    }
    int header = find_section(c, name);
    if (header < 0) {
        const char *last = c->n ? c->lines[c->n - 1] : "";
        while (*last && isspace((unsigned char)*last))
            last++;
        if (c->n && *last)
            conf_insert(c, c->n, "");
        snprintf(line, sizeof(line), "[%s]", name);
        conf_insert(c, c->n, line);
        header = c->n - 1;
    }
    if (s->has_visible) {
        snprintf(line, sizeof(line), "visible = %s", s->visible ? "true" : "false");
        set_key(c, header, "visible", line);
    }
    if (s->has_labels) {
        snprintf(line, sizeof(line), "labels = %s", s->labels ? "true" : "false");
        set_key(c, header, "labels", line);
    }
    if (s->has_items) {
        char *joined = _DtTbListJoin(&s->items);
        if (joined) {
            size_t need = strlen(joined) + 16;
            char *l = malloc(need);
            if (l) {
                snprintf(l, need, "items = %s", joined);
                if (strlen(l) < _DTTB_MAX_LINE)
                    set_key(c, header, "items", l);
                free(l);
            }
            free(joined);
        }
    } else {
        set_key(c, header, "items", NULL);
    }
}

char *
_DtTbConfSerialize(const _DtTbConf *c, size_t *len_return)
{
    size_t len = 0;
    for (int i = 0; i < c->n; i++)
        len += strlen(c->lines[i]) + 1;
    char *s = malloc(len + 1);
    if (!s)
        return NULL;
    char *p = s;
    for (int i = 0; i < c->n; i++) {
        size_t k = strlen(c->lines[i]);
        memcpy(p, c->lines[i], k);
        p += k;
        *p++ = '\n';
    }
    *p = '\0';
    if (len_return)
        *len_return = len;
    return s;
}

int
_DtTbReadFile(const char *path, char **data, size_t *len, struct stat *st)
{
    *data = NULL;
    *len = 0;
    int fd = open(path, O_RDONLY | O_NOCTTY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    struct stat sb;
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    size_t cap = _DTTB_MAX_FILE + 1;
    char *buf = malloc(cap + 1);
    if (!buf) {
        close(fd);
        return -1;
    }
    size_t got = 0;
    while (got < cap) {
        ssize_t r = read(fd, buf + got, cap - got);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return -1;
        }
        if (r == 0)
            break;
        got += (size_t)r;
    }
    close(fd);
    buf[got] = '\0';
    *data = buf;
    *len = got;
    if (st)
        *st = sb;
    return 0;
}

static int
mkdir_p(const char *dir)
{
    char tmp[PATH_MAX];
    size_t n = strlen(dir);
    if (n == 0 || n >= sizeof(tmp))
        return -1;
    memcpy(tmp, dir, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (mkdir(tmp, 0700) != 0 && errno != EEXIST)
            return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0700) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

int
_DtTbWriteFileAtomic(const char *path, const char *data, size_t len)
{
    char dir[PATH_MAX], tmp[PATH_MAX + 32];
    size_t n = strlen(path);

    if (n == 0 || n >= sizeof(dir))
        return -1;
    memcpy(dir, path, n + 1);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (mkdir_p(dir) != 0)
            return -1;
    } else {
        strcpy(dir, slash ? "/" : ".");
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0 && errno == EEXIST) {
        unlink(tmp);
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    }
    if (fd < 0)
        return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            goto fail;
        }
        off += (size_t)w;
    }
    if (fsync(fd) != 0 || fchmod(fd, 0600) != 0)
        goto fail;
    if (close(fd) != 0) {
        fd = -1;
        goto fail;
    }
    fd = -1;
    if (rename(tmp, path) != 0)
        goto fail;
    int dfd = open(dir, O_RDONLY | O_CLOEXEC);
    if (dfd >= 0) {
        fsync(dfd);
        close(dfd);
    }
    return 0;
fail:
    if (fd >= 0)
        close(fd);
    unlink(tmp);
    return -1;
}

/* ------------------------------------------------------------------ */
/* Layout pass                                                         */
/* ------------------------------------------------------------------ */

/* Hide separators that ended up first, last or next to another
 * separator or a space among the visible slots (removed = 2: hidden, not
 * offered in the overflow menu). */
static void
fix_separators(_DtTbSlot *s, int n)
{
    int last_kind = -1; /* kind of the last visible slot */
    int last_sep = -1;
    for (int i = 0; i < n; i++) {
        if (s[i].removed == 2)
            s[i].removed = 0;
    }
    for (int i = 0; i < n; i++) {
        if (s[i].removed)
            continue;
        if (s[i].kind == _DTTB_SLOT_SEPARATOR) {
            if (last_kind != _DTTB_SLOT_ITEM) {
                s[i].removed = 2;
                continue;
            }
            last_sep = i;
        } else if (s[i].kind == _DTTB_SLOT_SPACE && last_kind == _DTTB_SLOT_SEPARATOR) {
            s[last_sep].removed = 2;
        }
        last_kind = s[i].kind;
    }
    if (last_kind == _DTTB_SLOT_SEPARATOR && last_sep >= 0)
        s[last_sep].removed = 2;
}

static int
natural_width(const _DtTbSlot *s, int n, int spacing, int pad_l, int pad_r,
              int *n_spaces)
{
    int w = pad_l + pad_r, count = 0, spaces = 0;
    for (int i = 0; i < n; i++) {
        if (s[i].removed)
            continue;
        if (s[i].kind == _DTTB_SLOT_SPACE) {
            spaces++;
            continue;
        }
        w += s[i].width;
        count++;
    }
    if (count > 1)
        w += (count - 1) * spacing;
    if (n_spaces)
        *n_spaces = spaces;
    return w;
}

/* Remove the last removable unit (skipping keep items when keep_pass is
 * 0).  Returns 1 when something was removed. */
static int
remove_unit(_DtTbSlot *s, int n, int keep_pass)
{
    for (int i = n - 1; i >= 0; i--) {
        if (s[i].removed == 1 || s[i].kind != _DTTB_SLOT_ITEM)
            continue;
        if (s[i].keep && !keep_pass)
            continue;
        int first = i;
        if (s[i].group >= 0) {
            for (int j = 0; j < n; j++) {
                if (s[j].kind == _DTTB_SLOT_ITEM && s[j].group == s[i].group) {
                    if (s[j].removed != 1 && s[j].keep && !keep_pass)
                        continue;
                    s[j].removed = 1;
                    if (j < first)
                        first = j;
                }
            }
        } else {
            s[i].removed = 1;
        }
        /* The separator directly before the unit goes with it. */
        for (int j = first - 1; j >= 0; j--) {
            if (s[j].removed == 1)
                continue;
            if (s[j].kind == _DTTB_SLOT_SEPARATOR)
                s[j].removed = 1;
            break;
        }
        return 1;
    }
    return 0;
}

int
_DtTbLayout(_DtTbSlot *s, int n, int avail_width, int spacing, int pad_l,
            int pad_r, int overflow_w, int *overflow_x)
{
    int spaces, overflow = 0;

    for (int i = 0; i < n; i++) {
        s[i].removed = 0;
        s[i].x = 0;
        s[i].w = 0;
    }
    fix_separators(s, n);
    int need = natural_width(s, n, spacing, pad_l, pad_r, &spaces);
    if (need > avail_width) {
        overflow = 1;
        for (int pass = 0; pass < 2; pass++) {
            for (;;) {
                int used = natural_width(s, n, spacing, pad_l, pad_r, NULL);
                int any = 0;
                for (int i = 0; i < n; i++)
                    any |= !s[i].removed && s[i].kind != _DTTB_SLOT_SPACE;
                if (any)
                    used += spacing;
                if (used + overflow_w <= avail_width)
                    break;
                if (!remove_unit(s, n, pass))
                    break;
                fix_separators(s, n);
            }
        }
        need = natural_width(s, n, spacing, pad_l, pad_r, &spaces);
    }
    int extra = overflow ? 0 : avail_width - need;
    if (extra < 0)
        extra = 0;
    int share = spaces ? extra / spaces : 0;
    int rest = spaces ? extra % spaces : 0;
    int seen_spaces = 0, need_gap = 0, x = pad_l;
    for (int i = 0; i < n; i++) {
        if (s[i].removed)
            continue;
        if (s[i].kind == _DTTB_SLOT_SPACE) {
            seen_spaces++;
            s[i].x = x;
            s[i].w = share + (seen_spaces == spaces ? rest : 0);
            x += s[i].w;
            continue;
        }
        if (need_gap)
            x += spacing;
        s[i].x = x;
        s[i].w = s[i].width;
        x += s[i].w;
        need_gap = 1;
    }
    if (overflow && overflow_x) {
        int ox = avail_width - pad_r - overflow_w;
        *overflow_x = ox < pad_l ? pad_l : ox;
    }
    return overflow;
}

/* ------------------------------------------------------------------ */
/* Icon size rule and search path                                     */
/* ------------------------------------------------------------------ */

int
_DtTbIconSizeRule(int px, const int *avail, int n_avail, int *file_px,
                  int *factor, int *pad)
{
    int best_mult = 0, best_le = 0, smallest = 0;
    if (px <= 0 || n_avail <= 0)
        return 0;
    for (int i = 0; i < n_avail; i++) {
        int sz = avail[i];
        if (sz <= 0)
            continue;
        if (px % sz == 0 && sz > best_mult)
            best_mult = sz;
        if (sz <= px && sz > best_le)
            best_le = sz;
        if (!smallest || sz < smallest)
            smallest = sz;
    }
    if (!smallest)
        return 0;
    if (best_mult) {
        *file_px = best_mult;
        *factor = px / best_mult;
        *pad = 0;
    } else if (best_le) {
        *file_px = best_le;
        *factor = 1;
        *pad = (px - best_le) / 2;
    } else {
        *file_px = smallest;
        *factor = 0;
        *pad = 0;
    }
    return 1;
}

static char *
xstrdup_join(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    char *s = malloc(la + lb + 1);
    if (!s)
        return NULL;
    memcpy(s, a, la);
    memcpy(s + la, b, lb + 1);
    return s;
}

int
_DtTbIconRoots(char **roots)
{
    int n = 0;
    const char *env = getenv("CK_TOOLBAR_ICON_DIR");
    const char *home = getenv("HOME");
    const char *lang = getenv("LANG");

    if (env && env[0] == '/')
        roots[n++] = strdup(env);
    if (home && home[0] == '/')
        roots[n++] = xstrdup_join(home, "/.dt/icons/toolbar");
    if (lang && lang[0] && strcmp(lang, "C") != 0 && strcmp(lang, "POSIX") != 0
        && !strchr(lang, '/') && strlen(lang) < 64 && lang[0] != '.') {
        char buf[PATH_MAX];
        snprintf(buf, sizeof(buf), "%s/appconfig/icons/%s/toolbar", _DTTB_TOP, lang);
        roots[n++] = strdup(buf);
    }
    roots[n++] = strdup(_DTTB_TOP "/appconfig/icons/C/toolbar");
    roots[n++] = strdup("/usr/local/share/ck-core/icons/toolbar");
    roots[n++] = strdup("/usr/share/ck-core/icons/toolbar");
    /* Drop failed allocations. */
    int k = 0;
    for (int i = 0; i < n; i++)
        if (roots[i])
            roots[k++] = roots[i];
    return k;
}

void
_DtTbFreeRoots(char **roots, int n)
{
    for (int i = 0; i < n; i++)
        free(roots[i]);
}

static int
find_in_root(const char *root, const char *name, int px, char *path,
             size_t path_len, int *file_px, int *factor, int *pad)
{
    static const int std[] = { 16, 24, 32, 48 };
    int avail[5], n = 0;
    char cand[PATH_MAX];

    for (size_t i = 0; i < sizeof(std) / sizeof(std[0]); i++) {
        snprintf(cand, sizeof(cand), "%s/%dx%d/%s.png", root, std[i], std[i], name);
        if (access(cand, R_OK) == 0)
            avail[n++] = std[i];
    }
    if (px != 16 && px != 24 && px != 32 && px != 48 && px > 0 && px <= 512) {
        snprintf(cand, sizeof(cand), "%s/%dx%d/%s.png", root, px, px, name);
        if (access(cand, R_OK) == 0)
            avail[n++] = px;
    }
    if (!n || !_DtTbIconSizeRule(px, avail, n, file_px, factor, pad))
        return 0;
    snprintf(path, path_len, "%s/%dx%d/%s.png", root, *file_px, *file_px, name);
    return 1;
}

int
_DtTbFindIcon(char *const *roots, int n_roots, const char *name, int px,
              int rtl, char *path, size_t path_len, int *file_px, int *factor,
              int *pad)
{
    char cands[2][_DTTB_MAX_ID + 8];
    int nc = 0;

    if (!name || !_DtTbIdValid(name))
        return 0;
    if (rtl) {
        snprintf(cands[nc++], sizeof(cands[0]), "%s-rtl", name);
        if (strcmp(name, "go-previous") == 0)
            snprintf(cands[nc++], sizeof(cands[0]), "go-next");
        else if (strcmp(name, "go-next") == 0)
            snprintf(cands[nc++], sizeof(cands[0]), "go-previous");
        else
            snprintf(cands[nc++], sizeof(cands[0]), "%s", name);
    } else {
        snprintf(cands[nc++], sizeof(cands[0]), "%s", name);
    }
    for (int c = 0; c < nc; c++)
        for (int r = 0; r < n_roots; r++)
            if (roots[r] && find_in_root(roots[r], cands[c], px, path, path_len,
                                         file_px, factor, pad))
                return 1;
    return 0;
}
