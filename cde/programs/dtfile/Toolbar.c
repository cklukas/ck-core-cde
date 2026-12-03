/*
 * Toolbar.c - the File Manager toolbar.
 *
 * One DtToolbar catalogue ("dtfile", "browser") per process and one
 * toolbar per browser window, directly under the menu bar.  The shared
 * libDtWidget component draws the buttons, the right-click menu (Show
 * Labels, Remove, Customize Toolbar..., Hide Toolbar), the Customize dialog
 * and keeps ~/.dt/toolbars/dtfile.conf.  This file declares the commands,
 * dispatches them to the existing File Manager functions and recomputes
 * their state (ToolbarRules.h) whenever the selection, the folder, the
 * history, the clipboard, the undo stack or the view changes.
 */

#include <Xm/Xm.h>
#include <Xm/SeparatoG.h>
#include <X11/Xatom.h>

#include <Dt/Toolbar.h>

#include "Encaps.h"
#include "FileMgr.h"
#include "Desktop.h"
#include "Main.h"
#include "Help.h"
#include "Prefs.h"
#include "Archive.h"
#include "Devices.h"
#include "BrowserErgonomics.h"
#include "ClipboardUndo.h"
#include "Toolbar.h"
#include "ToolbarRules.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Message set 43 of dtfile.msg: item k (1-based, in table order) has its
 * label at 2k-1 and its tooltip at 2k; the group headings, the dialog
 * title and the dynamic Undo tooltip follow. */
#define TB_SET            43
#define TB_MSG_GROUP_BASE 51
#define TB_MSG_TITLE      55
#define TB_MSG_UNDO_TIP   56

enum {
    TB_GROUP_NAVIGATION = 0,
    TB_GROUP_ORGANIZE,
    TB_GROUP_VIEW,
    TB_GROUP_TOOLS,
    TB_GROUP_COUNT
};

static const char *const tb_group_names[TB_GROUP_COUNT] = {
    "Navigation", "Organize", "View", "Tools"
};

typedef enum {
    TB_CMD_BACK = 1,
    TB_CMD_FORWARD,
    TB_CMD_UP,
    TB_CMD_HOME,
    TB_CMD_LOCATION,
    TB_CMD_NEW_TAB,
    TB_CMD_NEW_FOLDER,
    TB_CMD_NEW_FILE,
    TB_CMD_CUT,
    TB_CMD_COPY,
    TB_CMD_PASTE,
    TB_CMD_RENAME,
    TB_CMD_TRASH,
    TB_CMD_PROPERTIES,
    TB_CMD_UNDO,
    TB_CMD_SELECT_ALL,
    TB_CMD_COMPRESS,
    TB_CMD_EXTRACT,
    TB_CMD_VIEW_ICONS,
    TB_CMD_VIEW_LIST,
    TB_CMD_SHOW_HIDDEN,
    TB_CMD_REFRESH,
    TB_CMD_SEARCH,
    TB_CMD_TERMINAL,
    TB_CMD_CONNECT
} DtfileToolbarCmd;

typedef struct {
    const char *id;          /* stable; stored in ~/.dt/toolbars/dtfile.conf */
    const char *label;       /* message 2k-1 of set 43                       */
    const char *tooltip;     /* message 2k of set 43                         */
    const char *icon;        /* programs/icons/toolbar/<N>x<N>/<icon>.png    */
    int group;
    DtToolbarItemKind kind;
    const char *radio_group;
    DtfileToolbarCmd cmd;
} DtfileToolbarDef;

/* tests/check-toolbar-catalogue.py parses this table. */
static const DtfileToolbarDef tb_defs[] = {
    { "navBack", "Back", "Go back to the previous folder (Alt+Left)",
      "go-previous", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_BACK },
    { "navForward", "Forward", "Go forward to the next folder (Alt+Right)",
      "go-next", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_FORWARD },
    { "navUp", "Up", "Go to the folder that contains this one (Alt+Up)",
      "go-up", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_UP },
    { "navHome", "Home", "Go to your home folder (Alt+Home)",
      "go-home", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_HOME },
    { "goLocation", "Location", "Type the path of a folder to go to (Ctrl+L)",
      "go-jump", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_LOCATION },
    { "newTab", "New Tab", "Open this folder in a new tab (Ctrl+T)",
      "tab-new", TB_GROUP_NAVIGATION, DtTOOLBAR_PUSH, NULL, TB_CMD_NEW_TAB },
    { "newFolder", "New Folder", "Create a new folder in this folder",
      "folder-new", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_NEW_FOLDER },
    { "newFile", "New File", "Create a new empty file in this folder",
      "document-new", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_NEW_FILE },
    { "cut", "Cut", "Cut the selected items to move them with Paste (Ctrl+X)",
      "edit-cut", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_CUT },
    { "copy", "Copy", "Copy the selected items to paste them elsewhere (Ctrl+C)",
      "edit-copy", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_COPY },
    { "paste", "Paste", "Paste cut or copied items into this folder (Ctrl+V)",
      "edit-paste", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_PASTE },
    { "rename", "Rename", "Rename the selected item (F2)",
      "edit-rename", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_RENAME },
    { "moveToTrash", "Move to Trash", "Move the selected items to the Trash (Ctrl+Z undoes it)",
      "user-trash", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_TRASH },
    { "properties", "Properties", "Show the owner, permissions, size and dates of the selected item",
      "document-properties", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_PROPERTIES },
    { "undo", "Undo", "Undo the last copy, move, rename or trash (Ctrl+Z)",
      "edit-undo", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_UNDO },
    { "selectAll", "Select All", "Select every item in this folder (Ctrl+/)",
      "edit-select-all", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_SELECT_ALL },
    { "compress", "Compress", "Pack the selected items into an archive",
      "archive-insert", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_COMPRESS },
    { "extractHere", "Extract Here", "Unpack the selected archive into this folder",
      "archive-extract", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, NULL, TB_CMD_EXTRACT },
    { "viewIcons", "Icons", "Show the items as icons",
      "view-list-icons", TB_GROUP_VIEW, DtTOOLBAR_RADIO, "view", TB_CMD_VIEW_ICONS },
    { "viewList", "List", "Show the items as a list with size, date and permissions",
      "view-list-details", TB_GROUP_VIEW, DtTOOLBAR_RADIO, "view", TB_CMD_VIEW_LIST },
    { "showHidden", "Show Hidden", "Show or hide hidden files (Ctrl+H)",
      "view-hidden", TB_GROUP_VIEW, DtTOOLBAR_TOGGLE, NULL, TB_CMD_SHOW_HIDDEN },
    { "refresh", "Refresh", "Read this folder again from disk",
      "view-refresh", TB_GROUP_VIEW, DtTOOLBAR_PUSH, NULL, TB_CMD_REFRESH },
    { "search", "Search", "Search this folder and its subfolders by name or content (Ctrl+F)",
      "edit-find", TB_GROUP_TOOLS, DtTOOLBAR_PUSH, NULL, TB_CMD_SEARCH },
    { "openTerminal", "Terminal", "Open a terminal window in this folder (Shift+F4)",
      "utilities-terminal", TB_GROUP_TOOLS, DtTOOLBAR_PUSH, NULL, TB_CMD_TERMINAL },
    { "connectServer", "Connect to Server", "Connect to a network share or remote server",
      "network-server", TB_GROUP_TOOLS, DtTOOLBAR_PUSH, NULL, TB_CMD_CONNECT },
};

#define TB_NDEFS ((int)(sizeof(tb_defs) / sizeof(tb_defs[0])))

/* Default layout; the resource Dtfile.toolbar.browser.defaultItems and the
 * user's items= line override it. */
static const char *const tb_default_layout[] = {
    "navBack", "navForward", "navUp", "navHome",
    DtTOOLBAR_SEPARATOR,
    "newFolder",
    DtTOOLBAR_SEPARATOR,
    "cut", "copy", "paste", "rename", "moveToTrash",
    DtTOOLBAR_SEPARATOR,
    "viewIcons", "viewList",
    DtTOOLBAR_FLEXIBLE_SPACE,
    "search", "openTerminal",
    NULL
};

typedef struct {
    FileMgrRec *rec;
    DtToolbar tb;
    Widget area;
    unsigned char last_icon_view;
} DtfileToolbarWin;

static DtToolbarCatalog g_cat = NULL;
static DtfileToolbarWin *g_wins = NULL;
static int g_nwins = 0;

static DtfileToolbarWin *
find_win(const FileMgrRec *rec)
{
    if (!rec)
        return NULL;
    for (int i = 0; i < g_nwins; ++i)
        if (g_wins[i].rec == rec)
            return &g_wins[i];
    return NULL;
}

static FileMgrData *
win_fmd(const DtfileToolbarWin *win)
{
    if (!win || !win->rec)
        return NULL;
    DialogData *dd = _DtGetInstanceData((XtPointer)win->rec);
    return dd ? (FileMgrData *)dd->data : NULL;
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

/* Switch between the icon views and the attribute list the way
 * View > Set View Options does, so that dialog shows the same choice. */
static void
set_view_mode(DtfileToolbarWin *win, FileMgrData *fmd, unsigned char mode)
{
    PreferencesData *pd = NULL;
    if (fmd->preferences)
        pd = (PreferencesData *)fmd->preferences->data;

    if (fmd->show_type == MULTIPLE_DIRECTORY)
    {
        fmd->view_tree = mode;
        if (pd)
            pd->view_tree = mode;
    }
    else
    {
        fmd->view_single = mode;
        if (pd)
            pd->view_single = mode;
    }
    if (fmd->view == mode)
        return;
    if (fmd->view != BY_ATTRIBUTES)
        win->last_icon_view = fmd->view;
    fmd->view = mode;
    fmd->newSize = True;
    FileMgrRedisplayFiles(win->rec, fmd, False);
}

static void
toolbar_activate(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
    DtfileToolbarWin *win = find_win((FileMgrRec *)cbs->instance_data);
    FileMgrData *fmd = win_fmd(win);
    if (!fmd || fmd == trashFileMgrData)
        return;
    FileMgrRec *rec = win->rec;
    Time t = cbs->time;
    if (t == CurrentTime && rec->shell)
        t = XtLastTimestampProcessed(XtDisplay(rec->shell));

    /* The Selected-menu callbacks below take FM_POPUP and find the window
     * through XmNuserData of the parent of their widget: the header's
     * parent, the command area, carries the window record. */
    Widget proxy = rec->header_frame;

    switch ((DtfileToolbarCmd)(intptr_t)item_data)
    {
    case TB_CMD_BACK:
        (void)DtfileHistoryStep(fmd, -1);
        break;
    case TB_CMD_FORWARD:
        (void)DtfileHistoryStep(fmd, +1);
        break;
    case TB_CMD_UP:
        (void)DtfileGoParent(fmd);
        break;
    case TB_CMD_HOME:
        (void)DtfileGoHome(fmd);
        break;
    case TB_CMD_LOCATION:
        (void)DtfileShowLocationField(fmd);
        break;
    case TB_CMD_NEW_TAB:
        (void)DtfileTabOpen(fmd, fmd->host, fmd->current_directory, True);
        break;
    case TB_CMD_NEW_FOLDER:
        ShowMakeFileDialogForRec(rec, True);
        break;
    case TB_CMD_NEW_FILE:
        ShowMakeFileDialogForRec(rec, False);
        break;
    case TB_CMD_CUT:
        (void)DtfileClipboardCopyOrCutSelection(fmd, True, t);
        break;
    case TB_CMD_COPY:
        (void)DtfileClipboardCopyOrCutSelection(fmd, False, t);
        break;
    case TB_CMD_PASTE:
        DtfileClipboardPasteIntoView(fmd, t);
        break;
    case TB_CMD_RENAME:
        (void)DtfileStartInlineRename(fmd);
        break;
    case TB_CMD_TRASH:
        if (fmd->selected_file_count > 0)
        {
            fmd->popup_menu_icon = NULL;   /* act on the selection */
            TrashFiles(proxy, (XtPointer)(XtArgVal)FM_POPUP, NULL);
        }
        break;
    case TB_CMD_PROPERTIES:
        if (fmd->selected_file_count == 1 && fmd->selection_list)
        {
            fmd->popup_menu_icon = fmd->selection_list[0];
            ShowModAttrDialog(proxy, (XtPointer)(XtArgVal)FM_POPUP, NULL);
        }
        break;
    case TB_CMD_UNDO:
        (void)DtfileUndoExecuteLast(fmd);
        break;
    case TB_CMD_SELECT_ALL:
        SelectAll(proxy, (XtPointer)(XtArgVal)FM_POPUP, NULL);
        break;
    case TB_CMD_COMPRESS:
        DtfileCompressSelection(fmd);
        break;
    case TB_CMD_EXTRACT:
        DtfileExtractSelectionHere(fmd);
        break;
    case TB_CMD_VIEW_ICONS:
        if (cbs->set)
            set_view_mode(win, fmd, win->last_icon_view);
        break;
    case TB_CMD_VIEW_LIST:
        if (cbs->set)
            set_view_mode(win, fmd, BY_ATTRIBUTES);
        break;
    case TB_CMD_SHOW_HIDDEN:
        if ((cbs->set != 0) != (fmd->show_hid_enabled != 0))
            (void)DtfileToggleHiddenFiles(fmd);
        break;
    case TB_CMD_REFRESH:
        DtfileRereadForRec(rec);
        break;
    case TB_CMD_SEARCH:
        DtfileSearchOpenBar(fmd);
        break;
    case TB_CMD_TERMINAL:
        DtfileOpenTerminalForRec(rec);
        break;
    case TB_CMD_CONNECT:
        ShowConnectServerForFileMgr(rec, "smb");
        break;
    }

    /* The command may have closed the window. */
    win = find_win(rec);
    if (win)
        DtToolbarRequestUpdate(win->tb);
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

/* 1 when the folder shows at least one object besides . and .. */
static int
has_visible_items(FileMgrData *fmd)
{
    for (int d = 0; fmd->directory_set && d < fmd->directory_count; ++d)
    {
        DirectorySet *ds = fmd->directory_set[d];
        for (int i = 0; ds && ds->file_view_data && i < ds->file_count; ++i)
        {
            FileViewData *fvd = ds->file_view_data[i];
            const char *name = (fvd && fvd->file_data) ? fvd->file_data->file_name : NULL;
            if (!fvd || !fvd->displayed || !name ||
                strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
                continue;
            return 1;
        }
    }
    return 0;
}

/* Something may be on CLIPBOARD.  Under Wayland the owner of the data
 * device selection is not visible through Xlib, so only an X11 session can
 * rule a paste out in advance; Ctrl+V and Paste report an empty clipboard
 * either way. */
static int
clipboard_maybe_full(FileMgrRec *rec)
{
    Boolean cut = False;
    int count = 0;
    if (DtfileClipboardHasLocalOwnership(&cut, &count) && count > 0)
        return 1;
    const char *wl = getenv("WAYLAND_DISPLAY");
    if (wl && wl[0])
        return 1;
    if (!rec->shell)
        return 1;
    Display *dpy = XtDisplay(rec->shell);
    Atom clip = XInternAtom(dpy, "CLIPBOARD", False);
    return XGetSelectionOwner(dpy, clip) != None;
}

static void
toolbar_update(DtToolbar tb, XtPointer instance_data)
{
    DtfileToolbarWin *win = find_win((FileMgrRec *)instance_data);
    FileMgrData *fmd = win_fmd(win);
    if (!fmd || win->tb != tb)
        return;
    FileMgrRec *rec = win->rec;
    unsigned int st = rec->menuStates;
    const char *cwd = fmd->current_directory;
    DtfileToolbarInputs in;

    memset(&in, 0, sizeof(in));
    in.can_back = DtfileHistoryCanStep(fmd, -1);
    in.can_forward = DtfileHistoryCanStep(fmd, +1);
    in.can_up = cwd && strcmp(cwd, "/") != 0 &&
                !(fmd->restricted_directory &&
                  strcmp(cwd, fmd->restricted_directory) == 0);
    {
        const char *home = users_home_dir[0] ? users_home_dir : getenv("HOME");
        char h[PATH_MAX];
        snprintf(h, sizeof(h), "%s", home ? home : "");
        size_t len = strlen(h);
        while (len > 1 && h[len - 1] == '/')
            h[--len] = '\0';
        in.can_home = !fmd->restricted_directory && h[0] &&
                      !(cwd && strcmp(cwd, h) == 0);
    }
    in.location_field = !fmd->restricted_directory && !fmd->toolbox;
    in.tab_room = DtfileTabCanOpen(fmd);
    in.writable = cwd && access(cwd, W_OK | X_OK) == 0;
    in.selected = fmd->selected_file_count;
    in.may_rename = (st & RENAME) != 0 && !fmd->toolbox;
    in.may_trash = (st & TRASH) != 0;
    in.may_modify = (st & MODIFY) != 0;
    in.may_compress = (st & COMPRESS_FILES) != 0;
    in.may_extract = (st & EXTRACT_ARCHIVE) != 0;
    in.trash_ready = TrashIsInitialized();
    in.new_folder_open = rec->create_directoryBtn_child != NULL;
    in.new_file_open = rec->create_dataBtn_child != NULL;
    in.undo_depth = DtfileUndoDepth();
    in.clipboard_available = clipboard_maybe_full(rec);
    in.visible_items = has_visible_items(fmd);
    in.list_view = fmd->view == BY_ATTRIBUTES;
    in.show_hidden = fmd->show_hid_enabled;

    if (!in.list_view)
        win->last_icon_view = fmd->view;

    for (int i = 0; i < TB_NDEFS; ++i)
    {
        int sensitive = 1, set = 0;
        if (!dtfile_toolbar_rule(tb_defs[i].id, &in, &sensitive, &set))
            continue;
        DtToolbarSetSensitive(tb, tb_defs[i].id, sensitive != 0);
        if (tb_defs[i].kind != DtTOOLBAR_PUSH)
            DtToolbarSetState(tb, tb_defs[i].id, set != 0);
    }

    /* "Undo: Rename a.txt -> b.txt (Ctrl+Z)" */
    if (in.undo_depth > 0 && DtfileUndoTopSummary())
    {
        char tip[512];
        snprintf(tip, sizeof(tip),
                 GETMESSAGE(TB_SET, TB_MSG_UNDO_TIP, "Undo: %s (Ctrl+Z)"),
                 DtfileUndoTopSummary());
        DtToolbarSetItemTooltip(tb, "undo", tip);
    }
    else
        DtToolbarSetItemTooltip(tb, "undo", NULL);
}

static void
shell_focus_eh(Widget w, XtPointer client_data, XEvent *event, Boolean *cont)
{
    (void)w;
    (void)cont;
    if (event->type == FocusIn)
        DtfileToolbarRequestUpdate((FileMgrRec *)client_data);
}

static void
item_hook(DtToolbar tb, const char *id, Widget button, XtPointer data)
{
    (void)tb;
    (void)id;
    (void)data;
    /* F1 and Help > On Item on a toolbar button explain the view. */
    XtAddCallback(button, XmNhelpCallback, HelpRequestCB,
                  (XtPointer)HELP_FILE_MANAGER_VIEW_STR);
}

/* ------------------------------------------------------------------ */
/* Catalogue and windows                                               */
/* ------------------------------------------------------------------ */

/*
 * The toolbar's container is created and managed before the window is
 * realized, inside the command area that already holds the header.  With
 * CK Core Motif at the pinned revision the command area keeps the
 * container at its initial height of one pixel (it never asks the
 * container again), so the toolbar row would be clipped away.  Give the
 * container its preferred height after creation and after every change of
 * labels, layout or icon size.
 */
static void
fit_toolbar(DtfileToolbarWin *win)
{
    Widget c = win && win->tb ? DtToolbarGetWidget(win->tb) : NULL;
    if (!c || !XtIsManaged(c))
        return;
    XtWidgetGeometry pref;
    memset(&pref, 0, sizeof(pref));
    (void)XtQueryGeometry(c, NULL, &pref);
    if ((pref.request_mode & CWHeight) && pref.height > 1 && pref.height != XtHeight(c))
        XtVaSetValues(c, XmNheight, pref.height, NULL);
}

static void
fit_all_cb(XtPointer client_data, XtIntervalId *id)
{
    (void)client_data;
    (void)id;
    for (int i = 0; i < g_nwins; ++i)
        fit_toolbar(&g_wins[i]);
}

static void
catalog_changed(DtToolbarCatalog cat, unsigned int what, XtPointer data)
{
    (void)cat;
    (void)what;
    (void)data;
    /* After the library has rebuilt the rows. */
    if (toplevel)
        XtAppAddTimeOut(XtWidgetToApplicationContext(toplevel), 0, fit_all_cb, NULL);
}

static DtToolbarCatalog
toolbar_catalog(void)
{
    if (g_cat || !toplevel)
        return g_cat;

    DtToolbarItem items[TB_NDEFS];
    const char *groups[TB_GROUP_COUNT];
    for (int g = 0; g < TB_GROUP_COUNT; ++g)
        groups[g] = GETMESSAGE(TB_SET, TB_MSG_GROUP_BASE + g, (char *)tb_group_names[g]);

    memset(items, 0, sizeof(items));
    for (int i = 0; i < TB_NDEFS; ++i)
    {
        const DtfileToolbarDef *d = &tb_defs[i];
        items[i].id = d->id;
        items[i].label = GETMESSAGE(TB_SET, 2 * i + 1, (char *)d->label);
        items[i].tooltip = GETMESSAGE(TB_SET, 2 * i + 2, (char *)d->tooltip);
        items[i].icon = d->icon;
        items[i].group = groups[d->group];
        items[i].kind = d->kind;
        items[i].radio_group = d->radio_group;
        items[i].activate = toolbar_activate;
        items[i].item_data = (XtPointer)(intptr_t)d->cmd;
    }

    g_cat = DtToolbarCatalogCreate(toplevel, "dtfile", "browser",
                                   GETMESSAGE(TB_SET, TB_MSG_TITLE, "File Manager"),
                                   items, (Cardinal)TB_NDEFS, tb_default_layout, 0);
    if (!g_cat)
        return NULL;
    if (restrictMode)
    {
        DtToolbarCatalogSetItemAvailable(g_cat, "navHome", False);
        DtToolbarCatalogSetItemAvailable(g_cat, "openTerminal", False);
        DtToolbarCatalogSetItemAvailable(g_cat, "connectServer", False);
    }
    DtToolbarCatalogSetItemHook(g_cat, item_hook, NULL);
    DtToolbarCatalogAddChangeProc(g_cat, catalog_changed, NULL);
    return g_cat;
}

void
DtfileToolbarCreateMenuEntries(Widget view_pane, Widget before)
{
    DtToolbarCatalog cat = toolbar_catalog();
    if (!cat || !view_pane)
        return;

    short pos = -1;
    if (before)
    {
        XtVaGetValues(before, XmNpositionIndex, &pos, NULL);
    }
    Widget first = DtToolbarCreateMenuEntries(cat, view_pane,
                                              DtTOOLBAR_MENU_SHOW_TOOLBAR |
                                              DtTOOLBAR_MENU_CUSTOMIZE);
    (void)XtVaCreateManagedWidget("toolbarSeparator", xmSeparatorGadgetClass,
                                  view_pane, NULL);
    if (pos < 0 || !first)
        return;

    /* The new entries (Show Toolbar, Customize Toolbar..., separator) are
     * the last three children; move them in front of `before`. */
    WidgetList kids = NULL;
    Cardinal nkids = 0;
    XtVaGetValues(view_pane, XmNchildren, &kids, XmNnumChildren, &nkids, NULL);
    if (nkids < 3 || kids[nkids - 3] != first)
        return;
    Widget moved[3] = { kids[nkids - 3], kids[nkids - 2], kids[nkids - 1] };
    for (int i = 0; i < 3; ++i)
        XtVaSetValues(moved[i], XmNpositionIndex, (short)(pos + i), NULL);
}

void
DtfileToolbarCreate(FileMgrRec *rec, Widget area, Widget follower)
{
    DtToolbarCatalog cat = toolbar_catalog();
    if (!cat || !rec || !area || find_win(rec))
        return;

    DtfileToolbarWin *v = (DtfileToolbarWin *)realloc(g_wins, (size_t)(g_nwins + 1) * sizeof(*g_wins));
    if (!v)
        return;
    g_wins = v;
    DtfileToolbarWin *win = &g_wins[g_nwins];
    memset(win, 0, sizeof(*win));
    win->rec = rec;
    win->area = area;
    win->last_icon_view = BY_NAME_AND_ICON;
    g_nwins++;

    /* Window record for the FM_POPUP callbacks (see toolbar_activate). */
    XtVaSetValues(area, XmNuserData, rec, NULL);

    win->tb = DtToolbarCreate(cat, area, NULL, (XtPointer)rec, NULL, 0);
    if (!win->tb)
    {
        g_nwins--;
        return;
    }
    if (follower)
    {
        XtVaSetValues(follower,
                      XmNleftAttachment, XmATTACH_FORM,
                      XmNrightAttachment, XmATTACH_FORM,
                      NULL);
        DtToolbarAddFollower(win->tb, follower, 0);
    }
    DtToolbarSetUpdateProc(win->tb, toolbar_update);
    fit_toolbar(win);
    if (rec->shell)
        XtAddEventHandler(rec->shell, FocusChangeMask, False, shell_focus_eh, (XtPointer)rec);
    DtToolbarRequestUpdate(win->tb);
}

void
DtfileToolbarDetach(FileMgrRec *rec)
{
    for (int i = 0; i < g_nwins; ++i)
    {
        if (g_wins[i].rec != rec)
            continue;
        if (rec->shell)
            XtRemoveEventHandler(rec->shell, FocusChangeMask, False,
                                 shell_focus_eh, (XtPointer)rec);
        DtToolbarSetUpdateProc(g_wins[i].tb, NULL);
        g_wins[i] = g_wins[--g_nwins];
        return;
    }
}

void
DtfileToolbarRequestUpdate(FileMgrRec *rec)
{
    DtfileToolbarWin *win = find_win(rec);
    if (win && win->tb)
        DtToolbarRequestUpdate(win->tb);
}

void
DtfileToolbarRequestUpdateAll(void)
{
    for (int i = 0; i < g_nwins; ++i)
        if (g_wins[i].tb)
            DtToolbarRequestUpdate(g_wins[i].tb);
}
