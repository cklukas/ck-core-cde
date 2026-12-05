/*
 * CDE - Common Desktop Environment
 *
 * Persistent collapsible Accounts & Folders left sidebar for dtmail.
 */

#include "FolderSidebar.h"
#include "MailAccountStore.h"

#include <X11/cursorfont.h>
#include <Xm/DrawingA.h>
#include <Xm/Form.h>
#include <Xm/Label.h>
#include <Xm/List.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/Separator.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_SIDEBAR_ITEMS 256

typedef struct {
    char label[256];
    char mbox_path[1024];
    int  is_header;
} SidebarEntry;

struct DtMailFolderSidebar {
    Widget form;
    Widget sash;
    Widget right_pane;
    Widget list_w;
    Widget popup_menu;
    Widget popup_empty_btn;
    DtMailFolderSelectCB  on_select;
    void *userdata;
    DtMailFolderActionCB  on_action;
    void *action_userdata;
    int visible;
    int suppress_select;
    int dragging;
    int drag_x;
    Dimension drag_w;
    Dimension last_w;
    unsigned char saved_rp;
    Cursor sash_cursor;
    char current_path[1024];
    char ctx_path[1024];
    SidebarEntry entries[MAX_SIDEBAR_ITEMS];
    int nentries;
};

static void on_sash_expose(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)call_data;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)cd;
    if (!sb || !XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Window win = XtWindow(w);
    if (sb->sash_cursor == None) {
        sb->sash_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
    }
    XDefineCursor(dpy, win, sb->sash_cursor);
    Dimension ww = 0, wh = 0;
    Pixel ts = 0, bs = 0, bg = 0;
    XtVaGetValues(w, XmNwidth, &ww, XmNheight, &wh,
                  XmNtopShadowColor, &ts, XmNbottomShadowColor, &bs,
                  XmNbackground, &bg, NULL);
    GC gc = XCreateGC(dpy, win, 0, NULL);
    int cx = (int)ww / 2;
    /* Full-height etched divider line */
    XSetForeground(dpy, gc, bs);
    XDrawLine(dpy, win, gc, cx - 1, 6, cx - 1, (int)wh - 6);
    XSetForeground(dpy, gc, ts);
    XDrawLine(dpy, win, gc, cx, 6, cx, (int)wh - 6);
    /* Classic Motif 3D raised sash grip handle in vertical center */
    if ((int)wh > 48 && (int)ww >= 8) {
        int gh = 36;
        int gw = 6;
        int gx = cx - gw / 2;
        int gy = ((int)wh - gh) / 2;
        XSetForeground(dpy, gc, bg);
        XFillRectangle(dpy, win, gc, gx, gy, (unsigned int)gw, (unsigned int)gh);
        XSetForeground(dpy, gc, ts);
        XDrawLine(dpy, win, gc, gx, gy, gx + gw - 1, gy);
        XDrawLine(dpy, win, gc, gx, gy, gx, gy + gh - 1);
        XSetForeground(dpy, gc, bs);
        XDrawLine(dpy, win, gc, gx + gw - 1, gy, gx + gw - 1, gy + gh - 1);
        XDrawLine(dpy, win, gc, gx, gy + gh - 1, gx + gw - 1, gy + gh - 1);
        for (int i = -1; i <= 1; i++) {
            int dy = gy + gh / 2 + i * 6;
            XSetForeground(dpy, gc, bs);
            XDrawLine(dpy, win, gc, gx + 1, dy, gx + gw - 2, dy);
            XSetForeground(dpy, gc, ts);
            XDrawLine(dpy, win, gc, gx + 1, dy + 1, gx + gw - 2, dy + 1);
        }
    }
    XFreeGC(dpy, gc);
}

static void on_sash_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)cont;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)cd;
    if (!sb || !sb->form || !ev || !XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Widget parent = XtParent(w);
    if (ev->type == EnterNotify) {
        if (sb->sash_cursor == None)
            sb->sash_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        XDefineCursor(dpy, XtWindow(w), sb->sash_cursor);
    } else if (ev->type == ButtonPress && ev->xbutton.button == Button1) {
        if (sb->sash_cursor == None)
            sb->sash_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        sb->dragging = 1;
        sb->drag_x = ev->xbutton.x_root;
        XtVaGetValues(sb->form, XmNwidth, &sb->drag_w, NULL);
        sb->last_w = sb->drag_w;
        if (parent) {
            XtVaGetValues(parent, XmNresizePolicy, &sb->saved_rp, NULL);
            XtVaSetValues(parent, XmNresizePolicy, XmRESIZE_NONE, NULL);
        }
        XGrabPointer(dpy, XtWindow(w), False,
                     ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None,
                     sb->sash_cursor, ev->xbutton.time);
    } else if (ev->type == MotionNotify && sb->dragging) {
        XEvent next;
        while (XCheckTypedWindowEvent(dpy, XtWindow(w), MotionNotify, &next)) {
            *ev = next;
        }
        int nw = (int)sb->drag_w + (ev->xmotion.x_root - sb->drag_x);
        if (nw < 160) nw = 160;
        if (nw > 560) nw = 560;
        if ((Dimension)nw != sb->last_w) {
            sb->last_w = (Dimension)nw;
            XtVaSetValues(sb->form, XmNwidth, (Dimension)nw, NULL);
            XFlush(dpy);
        }
    } else if (ev->type == ButtonRelease && ev->xbutton.button == Button1) {
        if (sb->dragging) {
            sb->dragging = 0;
            XUngrabPointer(dpy, ev->xbutton.time);
            if (parent)
                XtVaSetValues(parent, XmNresizePolicy, sb->saved_rp, NULL);
        }
    }
}

int dtmail_count_mbox_unread(const char *path)
{
    if (!path || !path[0]) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[1024];
    int unread = 0;
    int in_msg = 0;
    int in_headers = 0;
    int is_read = 0;
    int is_deleted = 0;
    int at_line_start = 1;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        int has_nl = (len > 0 && line[len - 1] == '\n');
        if (at_line_start) {
            if (strncmp(line, "From ", 5) == 0) {
                if (in_msg && !is_deleted && !is_read) {
                    unread++;
                }
                in_msg = 1;
                in_headers = 1;
                is_read = 0;
                is_deleted = 0;
                at_line_start = has_nl;
                continue;
            }
            if (in_headers) {
                if (line[0] == '\n' || (line[0] == '\r' && line[1] == '\n')) {
                    in_headers = 0;
                } else if (strncasecmp(line, "Status:", 7) == 0) {
                    /* CDE marks unread messages as "Status: NR" and read as "Status: RO" */
                    if (strchr(line + 7, 'R') != NULL && strchr(line + 7, 'N') == NULL) {
                        is_read = 1;
                    }
                } else if (strncasecmp(line, "X-Status:", 9) == 0) {
                    if (strchr(line + 9, 'D') != NULL) is_deleted = 1;
                } else if (strncasecmp(line, "X-DtMail-Delete-Time:", 21) == 0) {
                    is_deleted = 1;
                }
            }
        }
        at_line_start = has_nl;
    }
    if (in_msg && !is_deleted && !is_read) {
        unread++;
    }
    fclose(fp);
    return unread;
}

static void add_entry(DtMailFolderSidebar *sb,
                      const char *label,
                      const char *mbox_path,
                      int is_header)
{
    if (!sb || sb->nentries >= MAX_SIDEBAR_ITEMS) return;
    SidebarEntry *e = &sb->entries[sb->nentries++];
    snprintf(e->label, sizeof(e->label), "%s", label ? label : "");
    snprintf(e->mbox_path, sizeof(e->mbox_path), "%s", mbox_path ? mbox_path : "");
    e->is_header = is_header;
}

static void on_list_select(Widget w, XtPointer client_data, XtPointer call_data)
{
    (void)w;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)client_data;
    XmListCallbackStruct *cbs = (XmListCallbackStruct *)call_data;
    if (!sb || sb->suppress_select || !cbs ||
        cbs->item_position < 1 || cbs->item_position > sb->nentries) {
        return;
    }
    SidebarEntry *e = &sb->entries[cbs->item_position - 1];
    if (e->is_header || !e->mbox_path[0]) {
        /* Skip selecting [Account] headers and restore current folder highlight */
        sb->suppress_select = 1;
        XmListDeselectPos(sb->list_w, cbs->item_position);
        sb->suppress_select = 0;
        if (sb->current_path[0]) {
            dtmail_folder_sidebar_select_path(sb, sb->current_path);
        }
        return;
    }
    snprintf(sb->current_path, sizeof(sb->current_path), "%s", e->mbox_path);
    if (sb->on_select) {
        sb->on_select(e->mbox_path, sb->userdata);
    }
}

static int path_is_trash_or_junk(const char *path, int *is_junk_out)
{
    if (is_junk_out) *is_junk_out = 0;
    if (!path || !path[0]) return 0;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (strcasecmp(base, "Trash") == 0) return 1;
    if (strcasecmp(base, "Junk") == 0 || strcasecmp(base, "Spam") == 0) {
        if (is_junk_out) *is_junk_out = 1;
        return 1;
    }
    return 0;
}

static void on_sidebar_ctx_action(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)call_data;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)cd;
    if (!sb || !sb->on_action || !sb->ctx_path[0]) return;
    XtPointer tag = NULL;
    XtVaGetValues(w, XmNuserData, &tag, NULL);
    DtMailFolderAction act = (DtMailFolderAction)(intptr_t)tag;
    sb->on_action(act, sb->ctx_path, sb->action_userdata);
}

static void on_sidebar_popup_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cont;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)cd;
    if (!sb || !sb->popup_menu || !ev || ev->type != ButtonPress) return;
    if (ev->xbutton.button != Button3) return;

    int pos = XmListYToPos(sb->list_w, ev->xbutton.y);
    if (pos < 1 || pos > sb->nentries) return;
    SidebarEntry *e = &sb->entries[pos - 1];
    if (e->is_header || !e->mbox_path[0]) return;

    snprintf(sb->ctx_path, sizeof(sb->ctx_path), "%s", e->mbox_path);
    if (sb->popup_empty_btn) {
        int is_junk = 0;
        int can_empty = path_is_trash_or_junk(sb->ctx_path, &is_junk);
        XmString es = XmStringCreateLocalized((char *)(is_junk ? "Empty Junk" : "Empty Trash"));
        XtVaSetValues(sb->popup_empty_btn, XmNlabelString, es, NULL);
        XmStringFree(es);
        XtSetSensitive(sb->popup_empty_btn, can_empty ? True : False);
    }

    XmMenuPosition(sb->popup_menu, &ev->xbutton);
    XtManageChild(sb->popup_menu);
}

void dtmail_folder_sidebar_set_action_cb(DtMailFolderSidebar *sb,
                                         DtMailFolderActionCB on_action,
                                         void *userdata)
{
    if (!sb) return;
    sb->on_action = on_action;
    sb->action_userdata = userdata;
}

void dtmail_folder_sidebar_refresh(DtMailFolderSidebar *sb)
{
    if (!sb || !sb->list_w) return;
    sb->nentries = 0;

    char inbox_path[1024] = "";
    const char *home = getenv("HOME");
    if (dtmail_ensure_local_fallback_inbox(inbox_path, sizeof(inbox_path)) == 0) {
        int n = dtmail_count_mbox_unread(inbox_path);
        char lbl[256];
        if (n > 0) snprintf(lbl, sizeof(lbl), "Local Inbox (%d)", n);
        else snprintf(lbl, sizeof(lbl), "Local Inbox");
        add_entry(sb, lbl, inbox_path, 0);
    }

    if (home && home[0]) {
        char drafts_path[1024];
        snprintf(drafts_path, sizeof(drafts_path), "%s/.dt/mail/Drafts", home);
        int nd = dtmail_count_mbox_unread(drafts_path);
        char lbl[256];
        if (nd > 0) snprintf(lbl, sizeof(lbl), "Drafts (%d)", nd);
        else snprintf(lbl, sizeof(lbl), "Drafts");
        add_entry(sb, lbl, drafts_path, 0);
    }

    static const char *std_folders[] = {
        "INBOX", "Drafts", "Sent", "Archive", "Trash", "Junk", NULL
    };

    int naccts = dtmail_accounts_count();
    for (int i = 0; i < naccts; i++) {
        const DtMailAccount *a = dtmail_accounts_get(i);
        if (!a || !a->enabled) continue;
        char hdr[256];
        snprintf(hdr, sizeof(hdr), "[%s]", a->name[0] ? a->name : a->email);
        add_entry(sb, hdr, "", 1);

        for (int f = 0; std_folders[f]; f++) {
            char fpath[1024];
            if (dtmail_account_folder_path(a->id, std_folders[f], fpath, sizeof(fpath)) == 0) {
                int cnt = dtmail_count_mbox_unread(fpath);
                char flbl[256];
                if (cnt > 0) snprintf(flbl, sizeof(flbl), "  %s (%d)", std_folders[f], cnt);
                else snprintf(flbl, sizeof(flbl), "  %s", std_folders[f]);
                add_entry(sb, flbl, fpath, 0);
            }
        }
    }

    XmListDeleteAllItems(sb->list_w);
    if (sb->nentries > 0) {
        XmString *items = (XmString *)calloc((size_t)sb->nentries, sizeof(XmString));
        if (items) {
            for (int i = 0; i < sb->nentries; i++) {
                items[i] = XmStringCreateLocalized(sb->entries[i].label);
            }
            XmListAddItemsUnselected(sb->list_w, items, sb->nentries, 1);
            for (int i = 0; i < sb->nentries; i++) {
                XmStringFree(items[i]);
            }
            free(items);
        }
    }
    if (sb->current_path[0]) {
        dtmail_folder_sidebar_select_path(sb, sb->current_path);
    }
}

void dtmail_folder_sidebar_set_top_widget(DtMailFolderSidebar *sb, Widget top_w)
{
    if (!sb || !sb->form) return;
    if (top_w) {
        XtVaSetValues(sb->form,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, top_w,
            XmNtopOffset, 0,
            NULL);
        if (sb->sash) {
            XtVaSetValues(sb->sash,
                XmNtopAttachment, XmATTACH_WIDGET,
                XmNtopWidget, top_w,
                XmNtopOffset, 0,
                NULL);
        }
    } else {
        XtVaSetValues(sb->form,
            XmNtopAttachment, XmATTACH_FORM,
            XmNtopOffset, 0,
            NULL);
        if (sb->sash) {
            XtVaSetValues(sb->sash,
                XmNtopAttachment, XmATTACH_FORM,
                XmNtopOffset, 0,
                NULL);
        }
    }
}

void dtmail_folder_sidebar_select_path(DtMailFolderSidebar *sb, const char *mbox_path)
{
    if (!sb || !sb->list_w || !mbox_path || !mbox_path[0]) return;
    snprintf(sb->current_path, sizeof(sb->current_path), "%s", mbox_path);
    for (int i = 0; i < sb->nentries; i++) {
        if (!sb->entries[i].is_header &&
            strcmp(sb->entries[i].mbox_path, mbox_path) == 0) {
            sb->suppress_select = 1;
            XmListSelectPos(sb->list_w, i + 1, False);
            sb->suppress_select = 0;
            return;
        }
    }
}

void dtmail_folder_sidebar_set_visible(DtMailFolderSidebar *sb, int visible)
{
    if (!sb || !sb->form) return;
    sb->visible = visible ? 1 : 0;
    Widget anchor = sb->sash ? sb->sash : sb->form;
    if (sb->visible) {
        XtManageChild(sb->form);
        if (sb->sash) XtManageChild(sb->sash);
        if (sb->right_pane) {
            XtVaSetValues(sb->right_pane,
                XmNleftAttachment, XmATTACH_WIDGET,
                XmNleftWidget, anchor,
                XmNleftOffset, 0,
                NULL);
        }
    } else {
        if (sb->right_pane) {
            XtVaSetValues(sb->right_pane,
                XmNleftAttachment, XmATTACH_FORM,
                XmNleftOffset, 0,
                NULL);
        }
        if (sb->sash) XtUnmanageChild(sb->sash);
        XtUnmanageChild(sb->form);
    }
}

int dtmail_folder_sidebar_is_visible(const DtMailFolderSidebar *sb)
{
    return sb ? sb->visible : 0;
}

Widget dtmail_folder_sidebar_sash_widget(const DtMailFolderSidebar *sb)
{
    return sb ? sb->sash : NULL;
}

Widget dtmail_folder_sidebar_widget(const DtMailFolderSidebar *sb)
{
    return sb ? sb->form : NULL;
}

DtMailFolderSidebar *dtmail_folder_sidebar_create(
    Widget parent_form,
    Widget right_pane,
    DtMailFolderSelectCB on_select,
    void *userdata)
{
    if (!parent_form) return NULL;
    DtMailFolderSidebar *sb = (DtMailFolderSidebar *)calloc(1, sizeof(DtMailFolderSidebar));
    if (!sb) return NULL;

    sb->right_pane = right_pane;
    sb->on_select = on_select;
    sb->userdata = userdata;
    sb->visible = 1;

    sb->form = XtVaCreateManagedWidget("FolderSidebar", xmFormWidgetClass, parent_form,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 4,
        XmNbottomOffset, 4,
        XmNwidth, 220,
        XmNresizable, True,
        XmNresizePolicy, XmRESIZE_NONE,
        XmNshadowThickness, 1,
        XmNshadowType, XmSHADOW_ETCHED_IN,
        XmNmarginWidth, 4,
        XmNmarginHeight, 4,
        NULL);

    sb->sash = XtVaCreateManagedWidget("FolderSidebarSash", xmDrawingAreaWidgetClass, parent_form,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        XmNbottomOffset, 4,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, sb->form,
        XmNwidth, 10,
        XmNmarginWidth, 0,
        XmNmarginHeight, 0,
        XmNtraversalOn, False,
        NULL);
    XtAddCallback(sb->sash, XmNexposeCallback, on_sash_expose, sb);
    XtAddEventHandler(sb->sash,
        EnterWindowMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask,
        False, on_sash_event, sb);

    XmString hdr_s = XmStringCreateLocalized((char *)"Accounts & Folders");
    Widget hdr_lbl = XtVaCreateManagedWidget("FolderSidebarHeader", xmLabelWidgetClass, sb->form,
        XmNlabelString, hdr_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_FORM,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 6,
        XmNrightAttachment, XmATTACH_FORM,
        XmNrightOffset, 6,
        NULL);

    /* Compute DPI/font-aware sidebar width so the header never clips.
     * Sync and account management live in the toolbar and the Mailbox
     * menu (Sync Remote Mail, Accounts & Servers...); the sidebar only
     * lists folders. */
    {
        XmFontList fl = NULL;
        XtVaGetValues(hdr_lbl, XmNfontList, &fl, NULL);
        if (fl) {
            Dimension hw = XmStringWidth(fl, hdr_s);
            Dimension sw = 220;
            if (hw + 32 > sw) sw = (Dimension)(hw + 32);
            if (sw > 440) sw = 440;
            XtVaSetValues(sb->form, XmNwidth, sw, NULL);
        }
    }
    XmStringFree(hdr_s);

    Arg args[8];
    int n = 0;
    XtSetArg(args[n], XmNselectionPolicy, XmBROWSE_SELECT); n++;
    XtSetArg(args[n], XmNlistSizePolicy, XmCONSTANT); n++;
    sb->list_w = XmCreateScrolledList(sb->form, (char *)"FolderSidebarList", args, n);
    /* The default reversed ground colours put the list background as text
     * on a foreground-coloured bar, which is hard to read in several
     * palettes; use a distinct selection bar with the list foreground. */
    dtmail_list_apply_select_color(sb->list_w);
    XtManageChild(sb->list_w);
    XtAddCallback(sb->list_w, XmNbrowseSelectionCallback, on_list_select, sb);
    XtAddCallback(sb->list_w, XmNdefaultActionCallback, on_list_select, sb);

    /* Right-click context menu for folder actions */
    sb->popup_menu = XmCreatePopupMenu(sb->list_w, (char *)"FolderSidebarPopup", NULL, 0);
    {
        static const struct { const char *name; const char *label; DtMailFolderAction act; } items[] = {
            { "CtxMarkAllRead",  "Mark All as Read",    DTMAIL_FOLDER_ACT_MARK_ALL_READ },
            { "CtxSyncFolder",   "Sync Folder",         DTMAIL_FOLDER_ACT_SYNC },
            { "CtxEmptyFolder",  "Empty Trash",         DTMAIL_FOLDER_ACT_EMPTY },
            { "CtxOpenNewWin",   "Open in New Window",  DTMAIL_FOLDER_ACT_OPEN_NEW_WINDOW }
        };
        for (int i = 0; i < 4; i++) {
            XmString ls = XmStringCreateLocalized((char *)items[i].label);
            Widget pb = XtVaCreateManagedWidget(items[i].name, xmPushButtonWidgetClass,
                sb->popup_menu,
                XmNlabelString, ls,
                XmNuserData, (XtPointer)(intptr_t)items[i].act,
                NULL);
            XmStringFree(ls);
            XtAddCallback(pb, XmNactivateCallback, on_sidebar_ctx_action, sb);
            if (items[i].act == DTMAIL_FOLDER_ACT_EMPTY) {
                sb->popup_empty_btn = pb;
            }
        }
    }
    XtAddEventHandler(sb->list_w, ButtonPressMask, False, on_sidebar_popup_event, sb);

    XtVaSetValues(XtParent(sb->list_w),
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, hdr_lbl,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_FORM,
        XmNbottomOffset, 4,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 4,
        XmNrightAttachment, XmATTACH_FORM,
        XmNrightOffset, 4,
        NULL);

    dtmail_folder_sidebar_refresh(sb);
    dtmail_folder_sidebar_set_visible(sb, 1);
    return sb;
}

void
dtmail_list_apply_select_color(Widget list_w)
{
    if (!list_w) return;
    Display *dpy = XtDisplay(list_w);
    Colormap cmap = 0;
    Pixel fg = 0, bg = 0;
    XtVaGetValues(list_w, XmNforeground, &fg, XmNbackground, &bg,
                  XmNcolormap, &cmap, NULL);
    if (!cmap) cmap = DefaultColormapOfScreen(XtScreen(list_w));
    XColor xc[2];
    memset(xc, 0, sizeof(xc));
    xc[0].pixel = fg;
    xc[1].pixel = bg;
    XQueryColors(dpy, cmap, xc, 2);
    unsigned short f[3] = { xc[0].red, xc[0].green, xc[0].blue };
    unsigned short b[3] = { xc[1].red, xc[1].green, xc[1].blue };
    unsigned short s[3];
    dtmail_pick_select_rgb(f, b, s);
    XColor sel;
    memset(&sel, 0, sizeof(sel));
    sel.red = s[0];
    sel.green = s[1];
    sel.blue = s[2];
    sel.flags = DoRed | DoGreen | DoBlue;
    /* Without a colour cell the Motif default (reversed colours) stays. */
    if (XAllocColor(dpy, cmap, &sel))
        XtVaSetValues(list_w, XmNselectColor, sel.pixel, NULL);
}

void dtmail_folder_sidebar_destroy(DtMailFolderSidebar *sb)
{
    if (!sb) return;
    free(sb);
}
