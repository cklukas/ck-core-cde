/*
 * Dt/Toolbar.h -- shared application toolbar for CK Core CDE (libDtWidget)
 *
 * A DtToolbar is the row of buttons directly under an application's menu
 * bar.  The application declares a *catalogue* once per kind of toolbar
 * (for example dtfile "browser", dtmail "main" and "compose"): every item
 * that may appear, with a stable id, label, tooltip, icon name, kind and
 * callback, plus a default layout.  Each window then creates one toolbar
 * *instance* from that catalogue.
 *
 * The library owns everything that must look and behave the same in every
 * application: DPI-aware icon loading, spacing, flat/hover look, label
 * mode, separators and flexible spaces, overflow, the right-click menu, the
 * View > Show Toolbar toggle, the shared Customize Toolbar dialog and the
 * per-user settings file ~/.dt/toolbars/<app>.conf.
 *
 * The application owns only its commands and their state: it pushes
 * sensitivity and toggle state with DtToolbarSetSensitive/DtToolbarSetState
 * (or recomputes everything in an update procedure), and it receives
 * DtToolbarCallbackStruct in the item's activate procedure.
 *
 * Threading: Xt rules apply; call from the application's Xt thread only.
 * Strings passed in are copied unless stated otherwise.
 *
 * This library is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 */
#ifndef _Dt_Toolbar_h
#define _Dt_Toolbar_h

#include <stddef.h>
#include <Xm/Xm.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

/* Version written to and understood in ~/.dt/toolbars/<app>.conf. */
#define DtTOOLBAR_CONFIG_VERSION        1

/* Reserved layout ids.  They may appear any number of times in a layout
 * and are always offered in the Customize dialog. */
#define DtTOOLBAR_SEPARATOR             "separator"
#define DtTOOLBAR_FLEXIBLE_SPACE        "space"

/* Default nominal icon size in points (1 pt = 1/96 in, CDE convention):
 * 24 px at 96 DPI, 36 px at 144 DPI, 48 px at 192 DPI. */
#define DtTOOLBAR_DEFAULT_ICON_POINTS   24
#define DtTOOLBAR_MIN_ICON_POINTS       16
#define DtTOOLBAR_MAX_ICON_POINTS       48

/* Limits enforced by the parser and by DtToolbarCatalogSetLayout. */
#define DtTOOLBAR_MAX_ID_LENGTH         63   /* [A-Za-z][A-Za-z0-9_.-]* */
#define DtTOOLBAR_MAX_LAYOUT_ENTRIES    128

/* ------------------------------------------------------------------ */
/* Types                                                               */
/* ------------------------------------------------------------------ */

typedef struct _DtToolbarCatalogRec *DtToolbarCatalog; /* one per app+name */
typedef struct _DtToolbarRec        *DtToolbar;        /* one per window   */

typedef enum {
    DtTOOLBAR_PUSH = 0,   /* command button                                  */
    DtTOOLBAR_TOGGLE,     /* on/off button, drawn sunken and filled while set*/
    DtTOOLBAR_RADIO,      /* one of a radio_group; exactly one is set        */
    DtTOOLBAR_MENU,       /* button that posts a pull-down filled by `menu`  */
    DtTOOLBAR_CUSTOM      /* app widget from `create` (e.g. a search field)  */
} DtToolbarItemKind;

typedef enum {
    DtTOOLBAR_ICONS_ONLY       = 0,  /* default; tooltips carry the text    */
    DtTOOLBAR_ICONS_AND_LABELS = 1   /* label centred under every icon      */
} DtToolbarLabelMode;

/* What showing or hiding the toolbar does to its window (see
 * DtToolbarSetWindowPolicy). */
typedef enum {
    DtTOOLBAR_KEEP_WINDOW_SIZE = 0,  /* default; the work area grows/shrinks*/
    DtTOOLBAR_RESIZE_WINDOW    = 1   /* the window grows/shrinks instead,
                                        so the work area keeps its size     */
} DtToolbarWindowPolicy;

/* DtToolbarItem.flags */
#define DtTOOLBAR_IMPORTANT       (1U << 0) /* label beside icon even in
                                               icons-only mode (Compose,
                                               New Appointment, Today)     */
#define DtTOOLBAR_NOT_IN_PALETTE  (1U << 1) /* never offered in Customize  */
#define DtTOOLBAR_AUTOREPEAT      (1U << 2) /* repeat while held (zoom)    */
#define DtTOOLBAR_KEEP_VISIBLE    (1U << 3) /* overflow moves it last      */

/* DtToolbarCatalogCreate flags */
#define DtTOOLBAR_HIDDEN_BY_DEFAULT  (1U << 0) /* e.g. dtterm              */
#define DtTOOLBAR_LABELS_BY_DEFAULT  (1U << 1)
#define DtTOOLBAR_NO_PERSIST         (1U << 2) /* tests; never touch disk  */

/* Callback reasons */
#define DtTOOLBAR_REASON_ACTIVATE       1  /* push / menu item activated     */
#define DtTOOLBAR_REASON_VALUE_CHANGED  2  /* toggle or radio changed by user*/
#define DtTOOLBAR_REASON_MENU_POST      3  /* DtTOOLBAR_MENU about to post   */

/* Bits for DtToolbarChangeProc `what` */
#define DtTOOLBAR_CHANGED_VISIBLE   (1U << 0)
#define DtTOOLBAR_CHANGED_LABELS    (1U << 1)
#define DtTOOLBAR_CHANGED_LAYOUT    (1U << 2)
#define DtTOOLBAR_CHANGED_ICON_SIZE (1U << 3)

/* Bits for DtToolbarCreateMenuEntries `which` */
#define DtTOOLBAR_MENU_SHOW_TOOLBAR (1U << 0) /* toggle "Show Toolbar"      */
#define DtTOOLBAR_MENU_SHOW_LABELS  (1U << 1) /* toggle "Show Labels"       */
#define DtTOOLBAR_MENU_CUSTOMIZE    (1U << 2) /* "Customize Toolbar..."     */

/* Icon state for DtToolbarGetIcon */
#define DtTOOLBAR_ICON_NORMAL       0
#define DtTOOLBAR_ICON_ARMED        1  /* composited on armColor/selectColor */
#define DtTOOLBAR_ICON_INSENSITIVE  2  /* dimmed toward the background       */

typedef struct {
    int          reason;          /* DtTOOLBAR_REASON_*                      */
    XEvent      *event;           /* may be NULL                             */
    Time         time;            /* event time, or CurrentTime              */
    DtToolbar    toolbar;
    const char  *id;              /* catalogue id of the item                */
    Widget       widget;          /* toolbar button, or overflow menu entry  */
    Boolean      set;             /* toggle/radio: the new state             */
    Boolean      from_overflow;   /* activated from the overflow menu        */
    XtPointer    instance_data;   /* from DtToolbarCreate                    */
} DtToolbarCallbackStruct;

/* Item command.  item_data is DtToolbarItem.item_data. */
typedef void   (*DtToolbarProc)(DtToolbarCallbackStruct *cbs,
                                XtPointer item_data);

/* DtTOOLBAR_MENU: fill (or refresh) `pulldown` before it posts.  The
 * pulldown persists per instance; the proc may destroy/recreate children. */
typedef void   (*DtToolbarMenuProc)(DtToolbar tb, const char *id,
                                    Widget pulldown, XtPointer item_data);

/* DtTOOLBAR_CUSTOM: create and return an unmanaged child of `parent`. */
typedef Widget (*DtToolbarCreateProc)(DtToolbar tb, const char *id,
                                      Widget parent, XtPointer item_data);

/* Recompute all sensitivity/state of one instance (pull model).  Called
 * (coalesced, from a zero-length timeout) after DtToolbarRequestUpdate, after
 * the layout of the instance was rebuilt, and when the toolbar is shown. */
typedef void   (*DtToolbarUpdateProc)(DtToolbar tb, XtPointer instance_data);

/* Called each time a toolbar button for `id` is (re)created; lets an app
 * attach help callbacks, quick help, arm/disarm previews, drop sites. */
typedef void   (*DtToolbarItemHookProc)(DtToolbar tb, const char *id,
                                        Widget button, XtPointer hook_data);

/* Settings of a catalogue changed (this or another process). */
typedef void   (*DtToolbarChangeProc)(DtToolbarCatalog cat, unsigned int what,
                                      XtPointer data);

/* Help request from the Customize dialog (Help button / F1) or from an
 * item (Motif help key on a button); id is NULL for the dialog. */
typedef void   (*DtToolbarHelpProc)(DtToolbarCatalog cat, Widget w,
                                    const char *id, const char *help_id,
                                    XtPointer data);

/* One catalogue entry.  Arrays of these are usually static const tables;
 * the library copies the strings, so localized text from catgets is fine. */
typedef struct {
    const char          *id;          /* stable, persisted, never localized */
    const char          *label;       /* Title Case, short ("New Folder")   */
    const char          *tooltip;     /* sentence; include the shortcut,
                                         e.g. "... (Ctrl+L)"               */
    const char          *icon;        /* freedesktop-style name, or NULL    */
    const char          *group;       /* palette heading ("Navigation")     */
    DtToolbarItemKind    kind;
    const char          *radio_group; /* DtTOOLBAR_RADIO only               */
    unsigned int         flags;       /* DtTOOLBAR_IMPORTANT ...            */
    DtToolbarProc        activate;    /* PUSH/TOGGLE/RADIO/MENU             */
    XtPointer            item_data;
    DtToolbarMenuProc    menu;        /* DtTOOLBAR_MENU                     */
    DtToolbarCreateProc  create;      /* DtTOOLBAR_CUSTOM                   */
    const char          *help_id;     /* passed to the DtToolbarHelpProc    */
} DtToolbarItem;

/* ------------------------------------------------------------------ */
/* Catalogue: declared once per process for each kind of toolbar      */
/* ------------------------------------------------------------------ */

/*
 * app            program name; selects ~/.dt/toolbars/<app>.conf and the
 *                resource prefix  <app>.toolbar.<name>.* (e.g. "dtfile").
 * name           toolbar name inside the app ("browser", "compose"); it is
 *                the [section] of the settings file and the widget name.
 * title          user-visible owner for the dialog title and intro text,
 *                localized ("File Manager", "Mailer Compose Window").
 * items/n_items  the catalogue; ids must be unique and must not be one of
 *                the reserved ids; invalid entries are rejected with a
 *                warning and skipped.
 * default_layout NULL-terminated ids incl. DtTOOLBAR_SEPARATOR/
 *                DtTOOLBAR_FLEXIBLE_SPACE.  The resource
 *                <app>.toolbar.<name>.defaultItems overrides it.
 *
 * The user's settings file is read here.  Returns the existing catalogue
 * if (app, name) was already created in this process.
 */
DtToolbarCatalog DtToolbarCatalogCreate(Widget            app_shell,
                                        const char       *app,
                                        const char       *name,
                                        const char       *title,
                                        const DtToolbarItem *items,
                                        Cardinal          n_items,
                                        const char *const *default_layout,
                                        unsigned int      flags);

DtToolbarCatalog DtToolbarCatalogFind(const char *app, const char *name);
void             DtToolbarCatalogDestroy(DtToolbarCatalog cat);

/* Make an item unavailable in this process (restricted mode, missing
 * feature, old calendar data version).  It is not shown, not offered in
 * Customize, but stays in the saved layout. */
void    DtToolbarCatalogSetItemAvailable(DtToolbarCatalog cat,
                                         const char *id, Boolean available);

/* Global (per catalogue, per user) settings.  Setters apply live to every
 * instance in this process at once and notify ChangeProcs.  The settings
 * file is written atomically once the changes settle (a fraction of a
 * second after the last one), when the catalogue is destroyed and at
 * process exit; DtToolbarCatalogFlush writes it now. */
void    DtToolbarCatalogSetVisible(DtToolbarCatalog cat, Boolean visible);
Boolean DtToolbarCatalogGetVisible(DtToolbarCatalog cat);
void    DtToolbarCatalogSetLabelMode(DtToolbarCatalog cat,
                                     DtToolbarLabelMode mode);
DtToolbarLabelMode DtToolbarCatalogGetLabelMode(DtToolbarCatalog cat);

/* Current layout as ids (separators/spaces included).  The returned array
 * and strings belong to the library and stay valid until the next change. */
const char *const *DtToolbarCatalogGetLayout(DtToolbarCatalog cat,
                                             Cardinal *n_return);
/* Replace the layout (normalised, persisted).  ids==NULL restores the
 * default layout and removes the user's items= line. */
void    DtToolbarCatalogSetLayout(DtToolbarCatalog cat,
                                  const char *const *ids, Cardinal n);
/* True when the user has a saved items= line (used by one-time imports). */
Boolean DtToolbarCatalogHasUserLayout(DtToolbarCatalog cat);

/* Re-read the settings file now (normally automatic on FocusIn when the
 * file's mtime/size/inode changed).  The file wins: a write still waiting
 * in this process is dropped. */
void    DtToolbarCatalogReload(DtToolbarCatalog cat);
/* Write settings changes that are still waiting, durably (fsync), now.
 * Applications rarely need this: pending changes are also written when
 * the catalogue is destroyed and when the process calls exit(). */
void    DtToolbarCatalogFlush(DtToolbarCatalog cat);
/* Full path of the settings file (library-owned string). */
const char *DtToolbarCatalogGetConfigPath(DtToolbarCatalog cat);

void    DtToolbarCatalogAddChangeProc(DtToolbarCatalog cat,
                                      DtToolbarChangeProc proc, XtPointer data);
void    DtToolbarCatalogRemoveChangeProc(DtToolbarCatalog cat,
                                         DtToolbarChangeProc proc, XtPointer data);
void    DtToolbarCatalogSetItemHook(DtToolbarCatalog cat,
                                    DtToolbarItemHookProc proc, XtPointer data);
/* Without a help proc the Customize dialog has no Help button. */
void    DtToolbarCatalogSetHelpProc(DtToolbarCatalog cat,
                                    DtToolbarHelpProc proc, XtPointer data);

/* Shared Customize Toolbar dialog (one per catalogue, modeless; a second
 * call raises it and re-parents its transient-for to `invoker`'s shell). */
void    DtToolbarPostCustomize(DtToolbarCatalog cat, Widget invoker);

/* ------------------------------------------------------------------ */
/* Instance: one per window                                            */
/* ------------------------------------------------------------------ */

/*
 * Returns (creating once) a vertical XmForm "toolbarArea" installed as the
 * XmMainWindow's command window (XmNscrolledWindowChildType
 * XmCOMMAND_WINDOW, so the main window never takes it for its work
 * window; XmCOMMAND_ABOVE_WORKSPACE).  Create the toolbar in it with
 * DtToolbarCreate; an application that already had a command window
 * (dtfile header) creates that as a further child of the area and
 * registers it with DtToolbarAddFollower.  The toolbar keeps the area at
 * its preferred height when it is shown, hidden or changes height, also
 * when the window keeps its size.
 */
Widget  DtToolbarCreateMainWindowArea(Widget main_window);

/*
 * Create an instance under `parent` (the area above, or any XmForm whose
 * top child the toolbar should become).  In an XmForm the toolbar attaches
 * left/right to the form and top to the form or to XmNtopWidget if given in
 * args (dtcm: under its menu bar).  instance_data is handed back in every
 * callback (FileMgrRec*, RoamMenuWindow*, Calendar*...).
 */
DtToolbar DtToolbarCreate(DtToolbarCatalog cat, Widget parent,
                          const char *name, XtPointer instance_data,
                          ArgList args, Cardinal n_args);
void      DtToolbarDestroy(DtToolbar tb);   /* also via XmNdestroyCallback */

DtToolbarCatalog DtToolbarGetCatalog(DtToolbar tb);
XtPointer DtToolbarGetInstanceData(DtToolbar tb);
/* Outer widget (toolbar row plus its bottom rule).  Managed iff shown. */
Widget    DtToolbarGetWidget(DtToolbar tb);

/* Widgets attached below the toolbar inside the same XmForm.  When the
 * toolbar is hidden they re-attach to whatever the toolbar was attached to,
 * and back when it is shown.  The shell keeps its size; the work area grows
 * or shrinks. */
void      DtToolbarAddFollower(DtToolbar tb, Widget follower, int top_offset);

/* By default (DtTOOLBAR_KEEP_WINDOW_SIZE) showing or hiding the toolbar
 * keeps the window's size: allowShellResize is off while it changes, and
 * the work area grows or shrinks.  DtTOOLBAR_RESIZE_WINDOW leaves the
 * shell's allowShellResize alone, so the window grows or shrinks by the
 * toolbar's height and the work area keeps its size (a terminal keeps its
 * rows).  Set it right after DtToolbarCreate. */
void      DtToolbarSetWindowPolicy(DtToolbar tb, DtToolbarWindowPolicy policy);

/* Per-window override without persisting (rare; e.g. a kiosk window).
 * The catalogue setting still governs the menu toggle. */
void      DtToolbarSetInstanceVisible(DtToolbar tb, Boolean visible);
Boolean   DtToolbarIsShown(DtToolbar tb);

/* Pull-model state: register once; call RequestUpdate whenever selection,
 * history, clipboard ... changed.  Calls are coalesced per instance. */
void      DtToolbarSetUpdateProc(DtToolbar tb, DtToolbarUpdateProc proc);
void      DtToolbarRequestUpdate(DtToolbar tb);

/* Push-model state.  Values are remembered for ids that are not on the
 * toolbar right now and applied when the item appears.  SetState never
 * calls the item's activate procedure.  Setting a RADIO item clears the
 * others of its group. */
void      DtToolbarSetSensitive(DtToolbar tb, const char *id, Boolean sensitive);
Boolean   DtToolbarGetSensitive(DtToolbar tb, const char *id);
void      DtToolbarSetState(DtToolbar tb, const char *id, Boolean set);
Boolean   DtToolbarGetState(DtToolbar tb, const char *id);

/* Dynamic presentation (e.g. "Undo Rename 'a.txt'", the dtinfo lock
 * toggle switching object-locked/object-unlocked).  NULL restores the
 * catalogue value. */
void      DtToolbarSetItemTooltip(DtToolbar tb, const char *id, const char *tip);
void      DtToolbarSetItemLabel(DtToolbar tb, const char *id, const char *label);
void      DtToolbarSetItemIcon(DtToolbar tb, const char *id, const char *icon);

/* Current button for `id`, or NULL if not shown (not in the layout,
 * unavailable, or moved into the overflow menu).  Do not cache it: a
 * relayout may recreate it.  Use the item hook instead.  Every item kind
 * except DtTOOLBAR_CUSTOM is an XmPushButton: the library draws the set
 * state of toggle and radio items itself, so read it with
 * DtToolbarGetState, never from the widget. */
Widget    DtToolbarGetItemWidget(DtToolbar tb, const char *id);

/* Re-evaluate the scale (shell moved to an output with another DPI, or the
 * app's scale changed) and reload icons. */
void      DtToolbarRescale(DtToolbar tb);

/* ------------------------------------------------------------------ */
/* Menu helpers                                                        */
/* ------------------------------------------------------------------ */

/* Create the requested entries in a pulldown (View, or Options where an
 * application has no View menu).  Toggles stay in sync with the catalogue
 * in every window.  Returns the first widget created.  Labels/mnemonics
 * come from the DtWidget message catalogue: "Show Toolbar" (T),
 * "Show Labels" (L), "Customize Toolbar..." (z); no accelerators. */
Widget  DtToolbarCreateMenuEntries(DtToolbarCatalog cat, Widget pulldown,
                                   unsigned int which);
/* Like DtToolbarCreateMenuEntries(cat, pane, DtTOOLBAR_MENU_SHOW_TOOLBAR)
 * with the application's own wording: widget name `name` (NULL:
 * "showToolbar"), label `label` (NULL: "Show Toolbar") and mnemonic, the
 * first character of `mnemonic` (NULL: "T"; "" for none), for a menu where
 * T is taken or that names its toggles differently (dtterm Options >
 * Toolbar). */
Widget  DtToolbarCreateShowToggle(DtToolbarCatalog cat, Widget pulldown,
                                  const char *name, const char *label,
                                  const char *mnemonic);
/* For apps whose menus are built from command objects (dtmail MotifApp):
 * activate the same actions directly. */
void    DtToolbarToggleVisible(DtToolbarCatalog cat);

/* ------------------------------------------------------------------ */
/* Icons (also used for non-toolbar buttons: tab bars, path bars)      */
/* ------------------------------------------------------------------ */

/* Pixel size for `points` on the screen of `ref`:
 * round(points * scale), scale = $CK_TOOLBAR_ICON_SCALE (0.75..4), else
 * XmGetWidgetScale(shell of ref), else display DPI/96, else 1.0. */
int     DtToolbarIconPixels(Widget ref, int points);

/* Find <name>.png for a target size (see the library spec for the search
 * path and size rule).  Returns False if not found. */
Boolean DtToolbarFindIconFile(Widget ref, const char *name, int pixels,
                              char *path_return, size_t path_len,
                              int *file_pixels_return);

/* Load (cached per process by name, pixels, background, state) a pixmap
 * exactly pixels x pixels, composited on `background`.  The cache owns the
 * pixmap; do not free it.  Returns XmUNSPECIFIED_PIXMAP if not found. */
Pixmap  DtToolbarGetIcon(Widget ref, const char *name, int pixels,
                         Pixel background, int state);

/* Convenience for a single button outside a toolbar: set label pixmap,
 * arm and insensitive pixmaps for `points`; falls back to `fallback_text`
 * as the label string when the icon is missing; sets the tooltip. */
Boolean DtToolbarApplyIcon(Widget button, const char *name, int points,
                           const char *fallback_text, const char *tooltip);

#ifdef __cplusplus
}
#endif

#endif /* _Dt_Toolbar_h */
