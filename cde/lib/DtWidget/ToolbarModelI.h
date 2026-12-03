/*
 * ToolbarModelI.h - toolkit-free rules of the shared DtToolbar (libDtWidget)
 *
 * Everything declared here is plain C without Xt, Motif or Xlib so that the
 * decisions can be regression-tested headlessly (tests/check-toolbar-model.c
 * and tests/check-toolbar-icons.c):
 *
 *   - layout id validation and normalisation;
 *   - the per-user settings file ~/.dt/toolbars/<app>.conf: parse, update
 *     of one section with everything else preserved, serialisation and the
 *     atomic write;
 *   - the layout pass (flexible spaces, overflow order);
 *   - the icon size rule and search path;
 *   - PNG decoding, integer nearest-neighbour scaling and compositing.
 *
 * Private to libDtWidget; not installed.
 */
#ifndef _DtToolbarModelI_h
#define _DtToolbarModelI_h

#include <stddef.h>
#include <sys/types.h>
#include <sys/stat.h>

#define _DTTB_SEPARATOR      "separator"
#define _DTTB_SPACE          "space"
#define _DTTB_MAX_ID         63
#define _DTTB_MAX_ENTRIES    128
#define _DTTB_MAX_LINE       4096
#define _DTTB_MAX_FILE       (64 * 1024)
#define _DTTB_CONFIG_VERSION 1

/* ---- string lists ---------------------------------------------------- */

typedef struct {
    char **v;
    int    n;
    int    cap;
} _DtTbList;

void  _DtTbListInit(_DtTbList *l);
void  _DtTbListFree(_DtTbList *l);
void  _DtTbListClear(_DtTbList *l);
int   _DtTbListAppend(_DtTbList *l, const char *s);
int   _DtTbListInsert(_DtTbList *l, int at, const char *s);
void  _DtTbListRemove(_DtTbList *l, int at);
int   _DtTbListCopy(_DtTbList *dst, const _DtTbList *src);
int   _DtTbListSetArray(_DtTbList *dst, const char *const *v, int n);
int   _DtTbListEqual(const _DtTbList *a, const _DtTbList *b);
int   _DtTbListFind(const _DtTbList *l, const char *s);
/* Comma-separated text "a, b, c" (no trailing newline); caller frees. */
char *_DtTbListJoin(const _DtTbList *l);

/* ---- ids and normalisation ------------------------------------------- */

/* [A-Za-z][A-Za-z0-9_.-]{0,62} */
int   _DtTbIdValid(const char *id);
int   _DtTbIsSeparator(const char *id);
int   _DtTbIsSpace(const char *id);
int   _DtTbIsReserved(const char *id);

/* Split an items= value: comma separated, whitespace trimmed, invalid ids
 * dropped, at most _DTTB_MAX_ENTRIES entries.  An empty value gives an
 * empty list. */
void  _DtTbParseItems(const char *value, _DtTbList *out);

/* Predicate deciding whether a command id is shown in this process (known
 * to the catalogue and available). */
typedef int (*_DtTbShownProc)(const char *id, void *ctx);

/* Display normalisation: drops ids that are not shown, duplicate command
 * ids (the first occurrence wins), leading, trailing and adjacent
 * separators and separators next to a flexible space.  If index_map is
 * not NULL it receives, for every output entry, the index of the input
 * entry it came from (room for n entries). */
void  _DtTbNormalize(const char *const *ids, int n,
                     _DtTbShownProc shown, void *ctx,
                     _DtTbList *out, int *index_map);

/* ---- settings file --------------------------------------------------- */

typedef struct {
    int       has_visible, visible;
    int       has_labels,  labels;
    int       has_items;
    _DtTbList items;
} _DtTbSection;

typedef struct {
    char **lines;      /* raw lines without the newline */
    int    n, cap;
    int    corrupt;    /* binary content was found and discarded */
} _DtTbConf;

void  _DtTbSectionInit(_DtTbSection *s);
void  _DtTbSectionFree(_DtTbSection *s);

void  _DtTbConfInit(_DtTbConf *c);
void  _DtTbConfFree(_DtTbConf *c);
/* Parse file data (at most _DTTB_MAX_FILE bytes are used).  Never fails:
 * binary data (NUL bytes) discards the content, overlong lines are kept
 * verbatim but ignored. */
void  _DtTbConfParse(_DtTbConf *c, const char *data, size_t len);
/* "version = N" of the file; 1 when missing or malformed. */
int   _DtTbConfVersion(const _DtTbConf *c);
/* Values of [name]; returns 1 when the section exists. */
int   _DtTbConfGetSection(const _DtTbConf *c, const char *name,
                          _DtTbSection *out);
/* Rewrite the keys of [name] (visible, labels, items; items removed when
 * !has_items), appending the section when missing and the header when the
 * file is empty.  Other sections, comments and unknown lines stay
 * verbatim. */
void  _DtTbConfSetSection(_DtTbConf *c, const char *app, const char *name,
                          const _DtTbSection *s);
/* Serialise; every line ends with '\n'.  Caller frees. */
char *_DtTbConfSerialize(const _DtTbConf *c, size_t *len_return);

/* Read at most _DTTB_MAX_FILE bytes; returns 0 and fills *st on success,
 * -1 (errno set) when the file cannot be read.  Caller frees *data. */
int   _DtTbReadFile(const char *path, char **data, size_t *len,
                    struct stat *st);
/* mkdir -p the parent with mode 0700, write <path>.tmp.<pid> (0600), fsync,
 * rename over path and fsync the directory.  Returns 0 or -1. */
int   _DtTbWriteFileAtomic(const char *path, const char *data, size_t len);

/* ---- layout pass ------------------------------------------------------ */

enum { _DTTB_SLOT_ITEM = 0, _DTTB_SLOT_SEPARATOR, _DTTB_SLOT_SPACE };

typedef struct {
    int kind;      /* _DTTB_SLOT_*                                    */
    int width;     /* natural width (items, separators); 0 for spaces */
    int group;     /* radio group number, or -1                       */
    int keep;      /* DtTOOLBAR_KEEP_VISIBLE                          */
    /* results */
    int removed;   /* moved to the overflow menu (or hidden)          */
    int x;
    int w;
} _DtTbSlot;

/* Lay out slots in avail_width.  spacing goes between two visible
 * non-space slots; pad_l/pad_r at the ends.  Returns 1 when overflow is
 * needed; then *overflow_x receives the x of the overflow button of width
 * overflow_w (placed after a spacing gap at the right end). */
int   _DtTbLayout(_DtTbSlot *s, int n, int avail_width, int spacing,
                  int pad_l, int pad_r, int overflow_w, int *overflow_x);

/* ---- icons ------------------------------------------------------------ */

/* Size rule.  avail: file sizes present for the icon (any order).
 * Returns 0 when nothing is available, else fills:
 *   *file_px  the file size to load,
 *   *factor   integer nearest-neighbour factor (>= 1), or 0 when the file
 *             must be reduced (target below every available size),
 *   *pad      transparent padding on each side after scaling. */
int   _DtTbIconSizeRule(int px, const int *avail, int n_avail,
                        int *file_px, int *factor, int *pad);

#define _DTTB_MAX_ROOTS 8
/* The search roots in order: $CK_TOOLBAR_ICON_DIR, $HOME/.dt/icons/toolbar,
 * <top>/appconfig/icons/$LANG/toolbar, <top>/appconfig/icons/C/toolbar,
 * /usr/local/share/ck-core/icons/toolbar, /usr/share/ck-core/icons/toolbar.
 * Returns the count; strings are malloc'ed (free with _DtTbFreeRoots). */
int   _DtTbIconRoots(char **roots);
void  _DtTbFreeRoots(char **roots, int n);

/* Search name (with -rtl variant and go-previous/go-next mirroring when
 * rtl) in roots for px.  First root holding the name wins; the size rule
 * then picks the file.  Returns 1 and fills path/file_px/factor/pad. */
int   _DtTbFindIcon(char *const *roots, int n_roots, const char *name,
                    int px, int rtl, char *path, size_t path_len,
                    int *file_px, int *factor, int *pad);

/* RGBA8 image. */
typedef struct {
    int            w, h;
    unsigned char *px;    /* w*h*4 bytes, R G B A */
} _DtTbImage;

void  _DtTbImageFree(_DtTbImage *img);
/* Decode PNG (non-interlaced; gray, RGB, palette, gray+alpha, RGBA; bit
 * depths 1..16).  Returns 0 or -1. */
int   _DtTbPngDecode(const unsigned char *data, size_t len, _DtTbImage *out);
int   _DtTbPngLoadFile(const char *path, _DtTbImage *out);
/* Produce exactly px x px from src following the size rule outputs:
 * factor >= 1: nearest-neighbour by factor, then pad on every side;
 * factor == 0: reduce by sampling.  Alpha becomes binary (>= 128). */
int   _DtTbImageFit(const _DtTbImage *src, int px, int factor, int pad,
                    _DtTbImage *out);
/* Composite onto bg (0xRRGGBB).  insensitive: every opaque pixel is
 * desaturated and blended 50% toward bg.  out receives px*px*3 RGB. */
void  _DtTbImageComposite(const _DtTbImage *img, unsigned long bg_rgb,
                          int insensitive, unsigned char *rgb_out);

#endif /* _DtToolbarModelI_h */
