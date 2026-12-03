/*
 * ToolbarI.h - private structures of the shared DtToolbar (libDtWidget)
 *
 * Shared by Toolbar.c (instances), ToolbarCatalog.c (catalogues, settings,
 * menu helpers), ToolbarCustomize.c (the Customize dialog) and
 * ToolbarIcon.c (icon loading).  Not installed.
 */
#ifndef _DtToolbarI_h
#define _DtToolbarI_h

#include <sys/stat.h>
#include <Dt/Toolbar.h>
#include "ToolbarModelI.h"

/* DtWidget.msg set 7 */
#define _DTTB_MSG_SET 7
const char *_DtTbMsg(int n, const char *def);

typedef struct {
    DtToolbarItem item;        /* strings owned (strdup) */
    Boolean       available;
} _DtTbCatItem;

typedef struct _DtTbProcEntry {
    DtToolbarChangeProc     proc;
    XtPointer               data;
    struct _DtTbProcEntry  *next;
} _DtTbProcEntry;

typedef struct _DtTbMenuEntry {
    Widget                  w;
    unsigned int            which;   /* one DtTOOLBAR_MENU_* bit */
    struct _DtTbMenuEntry  *next;
} _DtTbMenuEntry;

/* An application pulldown that received menu entries; it carries the
 * library's XmNmapCallback until the pane or the catalogue goes away. */
typedef struct _DtTbPaneEntry {
    Widget                  pane;
    struct _DtTbPaneEntry  *next;
} _DtTbPaneEntry;

struct _DtToolbarCatalogRec {
    char              *app, *name, *title;
    Widget             app_shell;
    _DtTbCatItem      *items;
    int                n_items;
    unsigned int       flags;
    _DtTbList          default_layout;  /* compiled default or resource */
    _DtTbList          layout;          /* current raw layout           */
    Boolean            has_user_layout;
    Boolean            visible;
    Boolean            labels;
    int                icon_points;
    Boolean            flat;
    Boolean            keyboard_focus;
    Boolean            def_visible;     /* resource or compiled default */
    Boolean            def_labels;
    Boolean            read_only;
    Boolean            warned;
    Boolean            dirty;           /* settings wait for the write */
    XtIntervalId       save_id;         /* pending coalesced write     */
    char              *conf_path;
    Boolean            have_stat;
    struct stat        last_stat;
    struct _DtToolbarRec *instances;
    _DtTbProcEntry    *change_procs;
    _DtTbMenuEntry    *menu_entries;
    _DtTbPaneEntry    *panes;
    DtToolbarItemHookProc hook;
    XtPointer          hook_data;
    DtToolbarHelpProc  help;
    XtPointer          help_data;
    void              *customize;       /* ToolbarCustomize.c state */
    struct _DtToolbarCatalogRec *next;
};

typedef struct {
    char    *id;
    Boolean  has_sensitive, sensitive;
    Boolean  has_set, set;
    char    *label, *tooltip, *icon;  /* overrides, NULL = catalogue */
} _DtTbState;

typedef struct {
    char     *id;           /* layout id                              */
    int       cat_index;    /* -1 for separator/space                  */
    int       raw_index;    /* index in the catalogue's raw layout     */
    int       kind;         /* _DTTB_SLOT_*                            */
    Widget    w;            /* button / separator / custom widget      */
    void     *bd;           /* Toolbar.c button data (library buttons) */
    Boolean   has_icon;
    int       nat_w, nat_h; /* natural size in pixels                  */
} _DtTbEntry;

typedef struct {
    Widget  w;
    int     top_offset;
} _DtTbFollower;

struct _DtToolbarRec {
    DtToolbarCatalog   cat;
    Widget             parent;
    Widget             container;     /* XmForm <name>        */
    Widget             row;           /* XmDrawingArea toolbar */
    Widget             rule;          /* XmSeparatorGadget     */
    Widget             overflow_btn;
    Widget             popup;         /* toolbarPopup           */
    Widget             popup_labels, popup_remove, popup_customize, popup_hide;
    Widget             overflow_menu;
    Widget             shell;
    XtPointer          instance_data;
    char              *name;

    _DtTbEntry        *entries;
    int                n_entries;
    _DtTbSlot         *slots;
    int                overflowing;

    _DtTbState        *states;
    int                n_states, cap_states;

    _DtTbFollower     *followers;
    int                n_followers;
    /* Attachment of the container before any follower moved it. */
    unsigned char      orig_top_attachment;
    Widget             orig_top_widget;
    int                orig_top_offset;

    int                inst_visible;   /* -1 none, else override */
    Boolean            shown;
    int                window_policy;  /* DtToolbarWindowPolicy */

    DtToolbarUpdateProc update;
    XtIntervalId       update_id;

    /* Metrics in pixels. */
    double             scale;
    int                icon_px;
    int                margin;        /* button margin incl. shadow */
    int                shadow;
    int                spacing;
    int                sep_margin;
    int                pad_v, pad_h;
    int                gap;           /* icon/label gap */
    int                highlight;     /* focus ring (keyboardFocus only) */
    int                label_spacing; /* gap between labelled items */
    int                label_pad;     /* text inset of a labelled item */
    int                label_min_w;   /* narrowest labelled item */
    int                label_step;    /* labelled widths round up to this */
    int                row_h, btn_h;

    /* Palette of the row, resolved once per rebuild.  set_fill fills a
     * set toggle or radio item, arm a pressed button. */
    Pixel              bg, fg, top, bottom, set_fill, arm, insensitive_fg;

    int                popup_entry;   /* entry index under the press, -1 */
    struct {
        char  *id;
        Widget menu;
    }                  *pulldowns;
    int                n_pulldowns;

    Boolean            destroying;
    Boolean            high_contrast;
    struct _DtToolbarRec *next;
};

/* ToolbarCatalog.c */
int      _DtTbCatFindItem(DtToolbarCatalog cat, const char *id);
Boolean  _DtTbCatShown(DtToolbarCatalog cat, const char *id);
void     _DtTbCatApplyLayout(DtToolbarCatalog cat, const char *const *ids,
                             int n, Boolean user, Boolean persist);
void     _DtTbCatApplyLabels(DtToolbarCatalog cat, Boolean labels,
                             Boolean persist);
/* Schedule a coalesced write of the settings (see ToolbarCatalog.c). */
void     _DtTbCatSave(DtToolbarCatalog cat);
/* Write a scheduled save now. */
void     _DtTbCatFlush(DtToolbarCatalog cat);
void     _DtTbCatCheckReload(DtToolbarCatalog cat);
void     _DtTbCatNotify(DtToolbarCatalog cat, unsigned int what);
void     _DtTbCatSyncMenus(DtToolbarCatalog cat);

/* Toolbar.c */
void     _DtTbInstanceRebuild(DtToolbar tb);
void     _DtTbInstanceApplyVisible(DtToolbar tb);
void     _DtTbInstanceRelayout(DtToolbar tb);
void     _DtTbInstanceDetach(DtToolbar tb);

/* ToolbarCustomize.c */
void     _DtTbCustomizeDestroy(DtToolbarCatalog cat);
void     _DtTbCustomizeRefresh(DtToolbarCatalog cat);
/* While a Customize session is open (dialog shown, neither OK nor Cancel
 * yet) its edits are live but uncommitted: _DtTbCatSave then writes the
 * session's snapshot layout and labels instead of the live ones. */
Boolean  _DtTbCustomizeSession(DtToolbarCatalog cat, const _DtTbList **layout,
                               Boolean *user, Boolean *labels);
/* A labels change made outside the dialog is committed at once; fold it
 * into the snapshot so Cancel keeps it. */
void     _DtTbCustomizeCommitLabels(DtToolbarCatalog cat);
/* Settings were re-read from disk: they become the new snapshot. */
void     _DtTbCustomizeResnapshot(DtToolbarCatalog cat);

/* ToolbarIcon.c */
double   _DtTbScale(Widget ref);
int      _DtTbIsRtl(Widget ref);
unsigned long _DtTbPixelRgb(Widget ref, Pixel p);
Pixel    _DtTbBlendPixel(Widget ref, Pixel a, Pixel b, int percent_a);

#endif /* _DtToolbarI_h */
