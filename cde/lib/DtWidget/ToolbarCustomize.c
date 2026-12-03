/*
 * ToolbarCustomize.c - the shared Customize Toolbar dialog (libDtWidget)
 *
 * One modeless dialog per catalogue, the same for every application:
 * "Available Items" grouped by the catalogue's palette headings plus the
 * Separator and Flexible Space, the current "Toolbar Items" in order,
 * Add/Remove/Move Up/Move Down, Show Labels Under Icons, Restore Defaults,
 * OK, Cancel and (with a help proc) Help.  Every change applies live to
 * all windows; Cancel restores the settings from when the dialog opened,
 * OK writes them.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/IntrinsicP.h>
#include <X11/CoreP.h>
#include <X11/keysym.h>
#include <Xm/Xm.h>
#include <Xm/Container.h>
#include <Xm/DialogS.h>
#include <Xm/Form.h>
#include <Xm/IconG.h>
#include <Xm/Label.h>
#include <Xm/Protocols.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/ScrolledW.h>
#include <Xm/Separator.h>
#include <Xm/ToggleB.h>

#include "ToolbarI.h"

enum { AV_NONE = -1, AV_SEPARATOR = -2, AV_SPACE = -3, AV_HEADING = -4 };

typedef struct {
    Widget w;
    int    what;     /* catalogue index, AV_SEPARATOR, AV_SPACE, AV_HEADING */
} AvailEntry;

typedef struct {
    DtToolbarCatalog cat;
    Widget       shell, dialog;
    Widget       avail_list, cur_list, desc;
    Widget       add_btn, remove_btn, up_btn, down_btn;
    Widget       labels_toggle, restore_btn, ok_btn, cancel_btn, help_btn;
    AvailEntry  *avail;
    int          n_avail;
    Widget      *cur_pool;
    int          n_pool;
    _DtTbList    work;
    int          cur_sel;
    int          avail_sel;   /* index into avail[], or -1 */
    _DtTbList    snap_layout;
    Boolean      snap_user, snap_labels;
    Boolean      session;     /* shown; neither OK nor Cancel yet */
    Boolean      updating;
    int          icon_px, desc_w;
    Pixmap       sep_pm, space_pm;
} Customize;

static void refresh_lists(Customize *cz);

static int
px(Customize *cz, double points)
{
    int v = (int)(points * _DtTbScale(cz->dialog ? cz->dialog : cz->cat->app_shell) + 0.5);
    return v < 1 ? 1 : v;
}

static XmString
xms(const char *s)
{
    return XmStringCreateLocalized((String)(s ? s : ""));
}

static void
set_label(Widget w, const char *text)
{
    XmString s = xms(text);
    XtVaSetValues(w, XmNlabelString, s, NULL);
    XmStringFree(s);
}

static void
set_mnemonic(Widget w, const char *m)
{
    if (m && m[0])
        XtVaSetValues(w, XmNmnemonic, (KeySym)(unsigned char)m[0], NULL);
}

/* "<fmt with %s>" with every %s replaced by arg (the catalogue string is
 * not trusted as a printf format). */
static char *
subst(const char *fmt, const char *arg)
{
    size_t n = strlen(fmt) + 1, la = strlen(arg);
    for (const char *p = fmt; (p = strstr(p, "%s")); p += 2)
        n += la;
    char *out = malloc(n);
    if (!out)
        return NULL;
    char *o = out;
    for (const char *p = fmt; *p;) {
        if (p[0] == '%' && p[1] == 's') {
            memcpy(o, arg, la);
            o += la;
            p += 2;
        } else {
            *o++ = *p++;
        }
    }
    *o = '\0';
    return out;
}

/* Insert line breaks so text fits width pixels in w's render table. */
static char *
wrap_text(Widget w, const char *text, int width)
{
    XmRenderTable rt = NULL;
    XtVaGetValues(w, XmNrenderTable, &rt, NULL);
    char *out = strdup(text ? text : "");
    if (!out || !rt || width <= 0)
        return out;
    char *line = out;
    char *last_space = NULL;
    for (char *p = out; *p; p++) {
        if (*p == ' ')
            last_space = p;
        char save = p[1];
        p[1] = '\0';
        XmString s = xms(line);
        Dimension tw = XmStringWidth(rt, s);
        XmStringFree(s);
        p[1] = save;
        if ((int)tw > width && last_space && last_space > line) {
            *last_space = '\n';
            line = last_space + 1;
            last_space = NULL;
        }
    }
    return out;
}

/* ------------------------------------------------------------------ */
/* Pixmaps for Separator and Flexible Space                            */
/* ------------------------------------------------------------------ */

static Pixmap
draw_layout_pixmap(Customize *cz, Widget ref, Boolean space)
{
    Display *dpy = XtDisplay(ref);
    Screen *scr = XtScreen(ref);
    int s = cz->icon_px;
    Pixel bg, fg, top, bottom;
    XtVaGetValues(ref, XmNbackground, &bg, XmNforeground, &fg,
                  XmNtopShadowColor, &top, XmNbottomShadowColor, &bottom, NULL);
    Pixmap pm = XCreatePixmap(dpy, RootWindowOfScreen(scr), (unsigned)s, (unsigned)s,
                              (unsigned)DefaultDepthOfScreen(scr));
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    XSetForeground(dpy, gc, bg);
    XFillRectangle(dpy, pm, gc, 0, 0, (unsigned)s, (unsigned)s);
    int lw = s >= 24 ? 2 : 1;
    if (!space) {
        int x = s / 2 - lw;
        XSetForeground(dpy, gc, bottom);
        XFillRectangle(dpy, pm, gc, x, s / 8, (unsigned)lw, (unsigned)(s - s / 4));
        XSetForeground(dpy, gc, top);
        XFillRectangle(dpy, pm, gc, x + lw, s / 8, (unsigned)lw, (unsigned)(s - s / 4));
    } else {
        /* A double-headed arrow between two end bars: |<->| */
        int y = s / 2, a = s / 4, l = s / 8, r = s - s / 8 - lw;
        XSetForeground(dpy, gc, fg);
        XFillRectangle(dpy, pm, gc, l, y - lw / 2, (unsigned)(r - l + lw), (unsigned)lw);
        XFillRectangle(dpy, pm, gc, l, s / 4, (unsigned)lw, (unsigned)(s / 2));
        XFillRectangle(dpy, pm, gc, r, s / 4, (unsigned)lw, (unsigned)(s / 2));
        XPoint left[3] = { { (short)(l + lw), (short)y },
                           { (short)(l + lw + a / 2 + 1), (short)(y - a / 2 - 1) },
                           { (short)(l + lw + a / 2 + 1), (short)(y + a / 2 + 1) } };
        XPoint right[3] = { { (short)r, (short)y },
                            { (short)(r - a / 2 - 1), (short)(y - a / 2 - 1) },
                            { (short)(r - a / 2 - 1), (short)(y + a / 2 + 1) } };
        XFillPolygon(dpy, pm, gc, left, 3, Convex, CoordModeOrigin);
        XFillPolygon(dpy, pm, gc, right, 3, Convex, CoordModeOrigin);
    }
    XFreeGC(dpy, gc);
    return pm;
}

/* ------------------------------------------------------------------ */
/* Lists                                                               */
/* ------------------------------------------------------------------ */

static Boolean
on_toolbar(Customize *cz, const char *id)
{
    return _DtTbListFind(&cz->work, id) >= 0;
}

static void
load_work(Customize *cz)
{
    _DtTbListClear(&cz->work);
    for (int i = 0; i < cz->cat->layout.n; i++) {
        const char *id = cz->cat->layout.v[i];
        if (!_DtTbCatShown(cz->cat, id))
            continue;
        if (!_DtTbIsReserved(id)) {
            int ci = _DtTbCatFindItem(cz->cat, id);
            if (ci < 0 || (cz->cat->items[ci].item.flags & DtTOOLBAR_NOT_IN_PALETTE)
                || on_toolbar(cz, id))
                continue;
        }
        _DtTbListAppend(&cz->work, id);
    }
    if (cz->cur_sel >= cz->work.n)
        cz->cur_sel = cz->work.n - 1;
}

static void
apply_live(Customize *cz)
{
    cz->updating = True;
    _DtTbCatApplyLayout(cz->cat, (const char *const *)cz->work.v, cz->work.n,
                        True, False);
    cz->updating = False;
}

static Pixmap
item_icon(Customize *cz, Widget ref, int ci, Boolean dim)
{
    const DtToolbarItem *it = &cz->cat->items[ci].item;
    Pixel bg;
    if (!it->icon)
        return XmUNSPECIFIED_PIXMAP;
    XtVaGetValues(ref, XmNbackground, &bg, NULL);
    return DtToolbarGetIcon(ref, it->icon, cz->icon_px, bg,
                            dim ? DtTOOLBAR_ICON_INSENSITIVE : DtTOOLBAR_ICON_NORMAL);
}

static void
select_in(Widget list, Widget item)
{
    Widget sel[1];
    sel[0] = item;
    XtVaSetValues(list, XmNselectedObjects, item ? sel : NULL,
                  XmNselectedObjectCount, item ? 1 : 0, NULL);
}

static void
update_buttons(Customize *cz)
{
    Boolean can_add = False;
    const char *desc = "";
    if (cz->avail_sel >= 0 && cz->avail_sel < cz->n_avail) {
        int what = cz->avail[cz->avail_sel].what;
        if (what == AV_SEPARATOR) {
            can_add = True;
            desc = _DtTbMsg(20, "A thin line between groups of buttons.");
        } else if (what == AV_SPACE) {
            can_add = True;
            desc = _DtTbMsg(21, "Takes up free width and pushes the following "
                                "buttons to the right.");
        } else if (what >= 0) {
            const DtToolbarItem *it = &cz->cat->items[what].item;
            can_add = !on_toolbar(cz, it->id);
            desc = it->tooltip ? it->tooltip : it->label;
        }
    }
    char *wrapped = wrap_text(cz->desc, desc, cz->desc_w);
    set_label(cz->desc, wrapped ? wrapped : desc);
    free(wrapped);
    XtSetSensitive(cz->add_btn, can_add);
    XtSetSensitive(cz->remove_btn, cz->cur_sel >= 0 && cz->cur_sel < cz->work.n);
    XtSetSensitive(cz->up_btn, cz->cur_sel > 0 && cz->cur_sel < cz->work.n);
    XtSetSensitive(cz->down_btn, cz->cur_sel >= 0 && cz->cur_sel < cz->work.n - 1);
}

static void
dim_available(Customize *cz)
{
    Pixel fg = 0, bg = 0;
    XtVaGetValues(cz->avail_list, XmNforeground, &fg, XmNbackground, &bg, NULL);
    Pixel dimfg = _DtTbBlendPixel(cz->avail_list, fg, bg, 45);
    for (int i = 0; i < cz->n_avail; i++) {
        int what = cz->avail[i].what;
        if (what < 0)
            continue;
        Boolean dim = on_toolbar(cz, cz->cat->items[what].item.id);
        Pixmap pm = item_icon(cz, cz->avail_list, what, dim);
        XtVaSetValues(cz->avail[i].w, XmNforeground, dim ? dimfg : fg,
                      XmNsmallIconPixmap, pm, NULL);
    }
}

static void
build_available(Customize *cz)
{
    for (int i = 0; i < cz->n_avail; i++)
        XtDestroyWidget(cz->avail[i].w);
    free(cz->avail);
    cz->avail = calloc((size_t)cz->cat->n_items + 64, sizeof(AvailEntry));
    cz->n_avail = 0;
    cz->avail_sel = -1;
    if (!cz->avail)
        return;

    /* Groups in order of first appearance; items without a group first. */
    const char *groups[64];
    int ng = 0;
    groups[ng++] = NULL;
    for (int i = 0; i < cz->cat->n_items && ng < 62; i++) {
        const char *g = cz->cat->items[i].item.group;
        if (!g)
            continue;
        int seen = 0;
        for (int k = 1; k < ng; k++)
            seen |= strcmp(groups[k], g) == 0;
        if (!seen)
            groups[ng++] = g;
    }
    int max = cz->cat->n_items + 60;
    for (int g = 0; g < ng; g++) {
        Widget heading = NULL;
        for (int i = 0; i < cz->cat->n_items && cz->n_avail < max; i++) {
            const DtToolbarItem *it = &cz->cat->items[i].item;
            const char *ig = it->group;
            if ((groups[g] == NULL) != (ig == NULL)
                || (ig && groups[g] && strcmp(ig, groups[g]) != 0))
                continue;
            if (!cz->cat->items[i].available || (it->flags & DtTOOLBAR_NOT_IN_PALETTE))
                continue;
            if (groups[g] && !heading) {
                XmString s = xms(groups[g]);
                heading = XtVaCreateManagedWidget("heading", xmIconGadgetClass,
                                                  cz->avail_list, XmNlabelString, s,
                                                  XmNviewType, XmSMALL_ICON,
                                                  XmNoutlineState, XmEXPANDED, NULL);
                XmStringFree(s);
                cz->avail[cz->n_avail].w = heading;
                cz->avail[cz->n_avail++].what = AV_HEADING;
            }
            XmString s = xms(it->label);
            Widget w = XtVaCreateManagedWidget(it->id, xmIconGadgetClass, cz->avail_list,
                                               XmNlabelString, s,
                                               XmNviewType, XmSMALL_ICON,
                                               XmNentryParent, heading, NULL);
            XmStringFree(s);
            cz->avail[cz->n_avail].w = w;
            cz->avail[cz->n_avail++].what = i;
        }
    }
    XmString s = xms(_DtTbMsg(27, "Layout"));
    Widget heading = XtVaCreateManagedWidget("heading", xmIconGadgetClass, cz->avail_list,
                                             XmNlabelString, s, XmNviewType, XmSMALL_ICON,
                                             XmNoutlineState, XmEXPANDED, NULL);
    XmStringFree(s);
    cz->avail[cz->n_avail].w = heading;
    cz->avail[cz->n_avail++].what = AV_HEADING;
    s = xms(_DtTbMsg(18, "Separator"));
    Widget w = XtVaCreateManagedWidget("separatorItem", xmIconGadgetClass, cz->avail_list,
                                       XmNlabelString, s, XmNviewType, XmSMALL_ICON,
                                       XmNsmallIconPixmap, cz->sep_pm,
                                       XmNentryParent, heading, NULL);
    XmStringFree(s);
    cz->avail[cz->n_avail].w = w;
    cz->avail[cz->n_avail++].what = AV_SEPARATOR;
    s = xms(_DtTbMsg(19, "Flexible Space"));
    w = XtVaCreateManagedWidget("spaceItem", xmIconGadgetClass, cz->avail_list,
                                XmNlabelString, s, XmNviewType, XmSMALL_ICON,
                                XmNsmallIconPixmap, cz->space_pm,
                                XmNentryParent, heading, NULL);
    XmStringFree(s);
    cz->avail[cz->n_avail].w = w;
    cz->avail[cz->n_avail++].what = AV_SPACE;
    /* Headings are expanded so every item is visible. */
    for (int i = 0; i < cz->n_avail; i++)
        if (cz->avail[i].what == AV_HEADING)
            XtVaSetValues(cz->avail[i].w, XmNoutlineState, XmEXPANDED, NULL);
    dim_available(cz);
}

static void
build_current(Customize *cz)
{
    if (cz->work.n > cz->n_pool) {
        Widget *v = realloc(cz->cur_pool, (size_t)cz->work.n * sizeof(Widget));
        if (!v)
            return;
        cz->cur_pool = v;
        while (cz->n_pool < cz->work.n) {
            cz->cur_pool[cz->n_pool] =
                XtVaCreateWidget("toolbarItem", xmIconGadgetClass, cz->cur_list,
                                 XmNviewType, XmSMALL_ICON, NULL);
            cz->n_pool++;
        }
    }
    for (int i = 0; i < cz->n_pool; i++) {
        Widget w = cz->cur_pool[i];
        if (i >= cz->work.n) {
            if (XtIsManaged(w))
                XtUnmanageChild(w);
            continue;
        }
        const char *id = cz->work.v[i];
        Pixmap pm = XmUNSPECIFIED_PIXMAP;
        const char *label;
        char buf[256];
        if (_DtTbIsSeparator(id)) {
            snprintf(buf, sizeof(buf), "--- %s ---", _DtTbMsg(18, "Separator"));
            label = buf;
            pm = cz->sep_pm;
        } else if (_DtTbIsSpace(id)) {
            snprintf(buf, sizeof(buf), "<-> %s", _DtTbMsg(19, "Flexible Space"));
            label = buf;
            pm = cz->space_pm;
        } else {
            int ci = _DtTbCatFindItem(cz->cat, id);
            label = ci >= 0 ? cz->cat->items[ci].item.label : id;
            if (ci >= 0)
                pm = item_icon(cz, cz->cur_list, ci, False);
        }
        XmString s = xms(label);
        XtVaSetValues(w, XmNlabelString, s, XmNsmallIconPixmap, pm, NULL);
        XmStringFree(s);
        if (!XtIsManaged(w))
            XtManageChild(w);
    }
    select_in(cz->cur_list, cz->cur_sel >= 0 && cz->cur_sel < cz->work.n
                                ? cz->cur_pool[cz->cur_sel] : NULL);
}

static void
refresh_lists(Customize *cz)
{
    build_current(cz);
    dim_available(cz);
    XmToggleButtonSetState(cz->labels_toggle, cz->cat->labels, False);
    update_buttons(cz);
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static void
do_add(Customize *cz)
{
    if (cz->avail_sel < 0 || cz->avail_sel >= cz->n_avail)
        return;
    int what = cz->avail[cz->avail_sel].what;
    const char *id;
    if (what == AV_SEPARATOR)
        id = _DTTB_SEPARATOR;
    else if (what == AV_SPACE)
        id = _DTTB_SPACE;
    else if (what >= 0 && !on_toolbar(cz, cz->cat->items[what].item.id))
        id = cz->cat->items[what].item.id;
    else
        return;
    int at = cz->cur_sel >= 0 && cz->cur_sel < cz->work.n ? cz->cur_sel + 1 : cz->work.n;
    if (cz->work.n >= DtTOOLBAR_MAX_LAYOUT_ENTRIES)
        return;
    _DtTbListInsert(&cz->work, at, id);
    cz->cur_sel = at;
    apply_live(cz);
    refresh_lists(cz);
}

static void
do_remove(Customize *cz)
{
    if (cz->cur_sel < 0 || cz->cur_sel >= cz->work.n)
        return;
    _DtTbListRemove(&cz->work, cz->cur_sel);
    if (cz->cur_sel >= cz->work.n)
        cz->cur_sel = cz->work.n - 1;
    apply_live(cz);
    refresh_lists(cz);
}

static void
do_move(Customize *cz, int delta)
{
    int a = cz->cur_sel, b = a + delta;
    if (a < 0 || a >= cz->work.n || b < 0 || b >= cz->work.n)
        return;
    char *t = cz->work.v[a];
    cz->work.v[a] = cz->work.v[b];
    cz->work.v[b] = t;
    cz->cur_sel = b;
    apply_live(cz);
    refresh_lists(cz);
}

static void
close_dialog(Customize *cz)
{
    if (cz->dialog && XtIsManaged(cz->dialog))
        XtUnmanageChild(cz->dialog);
}

static void
add_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    do_add((Customize *)client);
}

static void
remove_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    do_remove((Customize *)client);
}

static void
up_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    do_move((Customize *)client, -1);
}

static void
down_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    do_move((Customize *)client, 1);
}

static void
labels_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call;
    (void)w;
    cz->updating = True;
    _DtTbCatApplyLabels(cz->cat, cbs->set ? True : False, False);
    cz->updating = False;
}

static void
restore_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    (void)w;
    (void)call;
    /* Part of the session like every other edit: OK commits it, Cancel
     * brings the previous items back. */
    cz->updating = True;
    _DtTbCatApplyLayout(cz->cat, NULL, 0, False, False);
    cz->updating = False;
    cz->cur_sel = -1;
    load_work(cz);
    refresh_lists(cz);
}

static void
ok_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    (void)w;
    (void)call;
    cz->session = False;
    _DtTbCatSave(cz->cat);
    close_dialog(cz);
}

/* Put the settings back to the snapshot taken when the dialog opened. */
static void
revert_session(Customize *cz)
{
    if (!cz->session || !cz->cat)
        return;
    cz->session = False;
    cz->updating = True;
    _DtTbCatApplyLayout(cz->cat, (const char *const *)cz->snap_layout.v,
                        cz->snap_layout.n, cz->snap_user, False);
    _DtTbCatApplyLabels(cz->cat, cz->snap_labels, False);
    cz->updating = False;
    /* The file already holds the snapshot (saves during the session write
     * it); this only rewrites it if the bytes differ. */
    _DtTbCatSave(cz->cat);
}

static void
cancel_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    (void)w;
    (void)call;
    if (!cz->dialog || !XtIsManaged(cz->dialog))
        return;
    revert_session(cz);
    close_dialog(cz);
}

static void
help_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    (void)call;
    if (cz->cat->help)
        cz->cat->help(cz->cat, w, NULL, NULL, cz->cat->help_data);
}

static int
avail_index(Customize *cz, Widget w)
{
    for (int i = 0; i < cz->n_avail; i++)
        if (cz->avail[i].w == w)
            return i;
    return -1;
}

static void
avail_select_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    XmContainerSelectCallbackStruct *cbs = (XmContainerSelectCallbackStruct *)call;
    (void)w;
    int i = cbs->selected_item_count > 0 ? avail_index(cz, cbs->selected_items[0]) : -1;
    if (i >= 0 && cz->avail[i].what == AV_HEADING) {
        /* Headings are not items: select the first entry under them. */
        i = i + 1 < cz->n_avail && cz->avail[i + 1].what != AV_HEADING ? i + 1 : -1;
        select_in(cz->avail_list, i >= 0 ? cz->avail[i].w : NULL);
    }
    cz->avail_sel = i;
    update_buttons(cz);
}

static void
avail_default_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    XmContainerSelectCallbackStruct *cbs = (XmContainerSelectCallbackStruct *)call;
    (void)w;
    int i = cbs->selected_item_count > 0 ? avail_index(cz, cbs->selected_items[0])
                                         : cz->avail_sel;
    if (i >= 0 && cz->avail[i].what != AV_HEADING) {
        cz->avail_sel = i;
        do_add(cz);
    }
}

static int
cur_index(Customize *cz, Widget w)
{
    for (int i = 0; i < cz->work.n && i < cz->n_pool; i++)
        if (cz->cur_pool[i] == w)
            return i;
    return -1;
}

static void
cur_select_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    XmContainerSelectCallbackStruct *cbs = (XmContainerSelectCallbackStruct *)call;
    (void)w;
    cz->cur_sel = cbs->selected_item_count > 0 ? cur_index(cz, cbs->selected_items[0]) : -1;
    update_buttons(cz);
}

static void
cur_default_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    XmContainerSelectCallbackStruct *cbs = (XmContainerSelectCallbackStruct *)call;
    (void)w;
    int i = cbs->selected_item_count > 0 ? cur_index(cz, cbs->selected_items[0])
                                         : cz->cur_sel;
    if (i >= 0) {
        cz->cur_sel = i;
        do_remove(cz);
    }
}

static void
cur_key_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    Customize *cz = (Customize *)client;
    (void)w;
    if (ev->type != KeyPress)
        return;
    KeySym ks = XLookupKeysym(&ev->xkey, 0);
    if (ks == XK_Delete || ks == XK_BackSpace || ks == XK_KP_Delete) {
        do_remove(cz);
        *cont = False;
    } else if ((ev->xkey.state & Mod1Mask) && (ks == XK_Up || ks == XK_KP_Up)) {
        do_move(cz, -1);
        *cont = False;
    } else if ((ev->xkey.state & Mod1Mask) && (ks == XK_Down || ks == XK_KP_Down)) {
        do_move(cz, 1);
        *cont = False;
    }
}

static void
wm_close_cb(Widget w, XtPointer client, XtPointer call)
{
    cancel_cb(w, client, call);
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

static Widget
button(Widget parent, const char *name, int label_msg, const char *label,
       int mn_msg, const char *mn, XtCallbackProc cb, Customize *cz)
{
    XmString s = xms(_DtTbMsg(label_msg, label));
    Widget w = XtVaCreateManagedWidget(name, xmPushButtonWidgetClass, parent,
                                       XmNlabelString, s, NULL);
    XmStringFree(s);
    if (mn_msg)
        set_mnemonic(w, _DtTbMsg(mn_msg, mn));
    XtAddCallback(w, XmNactivateCallback, cb, cz);
    return w;
}

static Widget
make_list(Customize *cz, const char *sw_name, const char *list_name, int w, int h,
          Widget *sw_return)
{
    Widget sw = XtVaCreateManagedWidget(sw_name, xmScrolledWindowWidgetClass, cz->dialog,
                                        XmNscrollingPolicy, XmAUTOMATIC,
                                        XmNscrollBarDisplayPolicy, XmAS_NEEDED,
                                        XmNwidth, w, XmNheight, h, NULL);
    Widget list = XtVaCreateManagedWidget(list_name, xmContainerWidgetClass, sw,
                                          XmNlayoutType, XmOUTLINE,
                                          XmNentryViewType, XmSMALL_ICON,
                                          XmNselectionPolicy, XmSINGLE_SELECT,
                                          XmNoutlineButtonPolicy, XmOUTLINE_BUTTON_ABSENT,
                                          XmNoutlineLineStyle, XmNO_LINE,
                                          XmNoutlineIndentation, px(cz, 16),
                                          XmNautomaticSelection, XmAUTO_SELECT,
                                          NULL);
    *sw_return = sw;
    return list;
}

static void
dialog_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    Customize *cz = (Customize *)client;
    (void)w;
    (void)call;
    /* Destroyed under an open session (its parent shell went away): treat
     * it as Cancel so no window keeps uncommitted edits. */
    if (cz->cat && cz->cat->customize == cz) {
        cz->cat->customize = NULL;
        revert_session(cz);
    }
    if (cz->sep_pm)
        XFreePixmap(XtDisplay(w), cz->sep_pm);
    if (cz->space_pm)
        XFreePixmap(XtDisplay(w), cz->space_pm);
    _DtTbListFree(&cz->work);
    _DtTbListFree(&cz->snap_layout);
    free(cz->avail);
    free(cz->cur_pool);
    free(cz);
}

static Customize *
create_dialog(DtToolbarCatalog cat, Widget invoker)
{
    /* One dialog serves every window of the catalogue, so it belongs to the
     * catalogue's application shell, not to the first window that asked:
     * closing that window must not take the dialog with it.  Each post sets
     * transientFor to the invoking window. */
    Widget parent = cat->app_shell;
    if (parent && parent->core.being_destroyed)
        parent = NULL;
    if (!parent) {
        parent = invoker;
        while (parent && !XtIsShell(parent))
            parent = XtParent(parent);
    }
    if (!parent)
        return NULL;

    Customize *cz = calloc(1, sizeof(*cz));
    if (!cz)
        return NULL;
    cz->cat = cat;
    cz->cur_sel = -1;
    cz->avail_sel = -1;
    _DtTbListInit(&cz->work);
    _DtTbListInit(&cz->snap_layout);

    char *title = subst(_DtTbMsg(10, "%s - Customize Toolbar"), cat->title);
    XmString ts = xms(title ? title : "Customize Toolbar");
    free(title);
    Arg a[4];
    int n = 0;
    XtSetArg(a[n], XmNdialogTitle, ts); n++;
    XtSetArg(a[n], XmNautoUnmanage, False); n++;
    XtSetArg(a[n], XmNdialogStyle, XmDIALOG_MODELESS); n++;
    XtSetArg(a[n], XmNnoResize, False); n++;
    cz->dialog = XmCreateFormDialog(parent, "customizeToolbarDialog", a, (Cardinal)n);
    XmStringFree(ts);
    cz->shell = XtParent(cz->dialog);
    XtAddCallback(cz->dialog, XmNdestroyCallback, dialog_destroy_cb, cz);
    XtVaSetValues(cz->shell, XmNdeleteResponse, XmDO_NOTHING, NULL);
    Atom del = XmInternAtom(XtDisplay(cz->shell), "WM_DELETE_WINDOW", False);
    XmAddWMProtocolCallback(cz->shell, del, wm_close_cb, cz);

    int m = px(cz, 8), lw = px(cz, 230), lh = px(cz, 250);
    cz->icon_px = DtToolbarIconPixels(cz->dialog, 16);
    cz->desc_w = lw;
    XtVaSetValues(cz->dialog, XmNmarginWidth, m, XmNmarginHeight, m,
                  XmNhorizontalSpacing, m, XmNverticalSpacing, m, NULL);

    char *intro = subst(_DtTbMsg(11, "Choose the buttons for the %s toolbar. "
                                     "Changes apply to all %s windows."), cat->title);
    XmString s = xms(intro ? intro : "");
    free(intro);
    Widget intro_w = XtVaCreateManagedWidget("introLabel", xmLabelWidgetClass, cz->dialog,
                                             XmNlabelString, s,
                                             XmNalignment, XmALIGNMENT_BEGINNING,
                                             XmNtopAttachment, XmATTACH_FORM,
                                             XmNleftAttachment, XmATTACH_FORM,
                                             XmNrightAttachment, XmATTACH_FORM, NULL);
    XmStringFree(s);

    s = xms(_DtTbMsg(12, "Available Items"));
    Widget avail_label = XtVaCreateManagedWidget("availableLabel", xmLabelWidgetClass,
                                                 cz->dialog, XmNlabelString, s,
                                                 XmNalignment, XmALIGNMENT_BEGINNING,
                                                 XmNtopAttachment, XmATTACH_WIDGET,
                                                 XmNtopWidget, intro_w,
                                                 XmNleftAttachment, XmATTACH_FORM, NULL);
    XmStringFree(s);
    Widget avail_sw;
    cz->avail_list = make_list(cz, "availableScroll", "availableList", lw, lh, &avail_sw);
    XtVaSetValues(avail_sw, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, avail_label,
                  XmNtopOffset, m / 2, XmNleftAttachment, XmATTACH_FORM, NULL);

    Widget mid = XtVaCreateManagedWidget("moveButtons", xmRowColumnWidgetClass, cz->dialog,
                                         XmNorientation, XmVERTICAL,
                                         XmNpacking, XmPACK_COLUMN,
                                         XmNspacing, m,
                                         XmNentryAlignment, XmALIGNMENT_CENTER,
                                         XmNleftAttachment, XmATTACH_WIDGET,
                                         XmNleftWidget, avail_sw,
                                         XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET,
                                         XmNtopWidget, avail_sw,
                                         XmNtopOffset, lh / 3, NULL);
    cz->add_btn = button(mid, "addButton", 14, "Add >", 30, "A", add_cb, cz);
    cz->remove_btn = button(mid, "removeButton", 15, "< Remove", 31, "R", remove_cb, cz);

    s = xms(_DtTbMsg(13, "Toolbar Items"));
    Widget cur_label = XtVaCreateManagedWidget("currentLabel", xmLabelWidgetClass,
                                               cz->dialog, XmNlabelString, s,
                                               XmNalignment, XmALIGNMENT_BEGINNING,
                                               XmNtopAttachment, XmATTACH_WIDGET,
                                               XmNtopWidget, intro_w,
                                               XmNleftAttachment, XmATTACH_WIDGET,
                                               XmNleftWidget, mid, NULL);
    XmStringFree(s);
    Widget cur_sw;
    cz->cur_list = make_list(cz, "currentScroll", "currentList", lw, lh, &cur_sw);
    XtVaSetValues(cur_sw, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, cur_label,
                  XmNtopOffset, m / 2,
                  XmNleftAttachment, XmATTACH_WIDGET, XmNleftWidget, mid,
                  XmNrightAttachment, XmATTACH_FORM, NULL);

    Widget updown = XtVaCreateManagedWidget("orderButtons", xmRowColumnWidgetClass,
                                            cz->dialog,
                                            XmNorientation, XmHORIZONTAL,
                                            XmNspacing, m,
                                            XmNtopAttachment, XmATTACH_WIDGET,
                                            XmNtopWidget, cur_sw,
                                            XmNleftAttachment, XmATTACH_OPPOSITE_WIDGET,
                                            XmNleftWidget, cur_sw, NULL);
    cz->up_btn = button(updown, "moveUpButton", 16, "Move Up", 32, "U", up_cb, cz);
    cz->down_btn = button(updown, "moveDownButton", 17, "Move Down", 33, "D", down_cb, cz);

    cz->desc = XtVaCreateManagedWidget("descriptionLabel", xmLabelWidgetClass, cz->dialog,
                                       XmNalignment, XmALIGNMENT_BEGINNING,
                                       XmNrecomputeSize, True,
                                       XmNtopAttachment, XmATTACH_WIDGET,
                                       XmNtopWidget, avail_sw,
                                       XmNleftAttachment, XmATTACH_FORM, NULL);
    set_label(cz->desc, " \n ");

    s = xms(_DtTbMsg(22, "Show Labels Under Icons"));
    cz->labels_toggle = XtVaCreateManagedWidget("showLabelsToggle", xmToggleButtonWidgetClass,
                                                cz->dialog, XmNlabelString, s,
                                                XmNset, cat->labels,
                                                XmNtopAttachment, XmATTACH_WIDGET,
                                                XmNtopWidget, cz->desc,
                                                XmNleftAttachment, XmATTACH_FORM, NULL);
    XmStringFree(s);
    set_mnemonic(cz->labels_toggle, _DtTbMsg(34, "L"));
    XtAddCallback(cz->labels_toggle, XmNvalueChangedCallback, labels_cb, cz);

    Widget sep = XtVaCreateManagedWidget("separator", xmSeparatorWidgetClass, cz->dialog,
                                         XmNtopAttachment, XmATTACH_WIDGET,
                                         XmNtopWidget, cz->labels_toggle,
                                         XmNleftAttachment, XmATTACH_FORM,
                                         XmNrightAttachment, XmATTACH_FORM, NULL);

    cz->restore_btn = button(cz->dialog, "restoreDefaultsButton", 23, "Restore Defaults",
                             35, "e", restore_cb, cz);
    XtVaSetValues(cz->restore_btn, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, sep,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    Widget right_of = NULL;
    if (cat->help) {
        cz->help_btn = button(cz->dialog, "helpButton", 26, "Help", 0, NULL, help_cb, cz);
        XtVaSetValues(cz->help_btn, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, sep,
                      XmNrightAttachment, XmATTACH_FORM,
                      XmNbottomAttachment, XmATTACH_FORM, NULL);
        right_of = cz->help_btn;
        XtAddCallback(cz->dialog, XmNhelpCallback, help_cb, cz);
    }
    cz->cancel_btn = button(cz->dialog, "cancelButton", 25, "Cancel", 0, NULL, cancel_cb, cz);
    XtVaSetValues(cz->cancel_btn, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, sep,
                  XmNbottomAttachment, XmATTACH_FORM,
                  XmNrightAttachment, right_of ? XmATTACH_WIDGET : XmATTACH_FORM,
                  XmNrightWidget, right_of, NULL);
    cz->ok_btn = button(cz->dialog, "okButton", 24, "OK", 0, NULL, ok_cb, cz);
    XtVaSetValues(cz->ok_btn, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, sep,
                  XmNbottomAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_WIDGET, XmNrightWidget, cz->cancel_btn,
                  NULL);
    /* Equal widths for the action buttons. */
    Dimension bw = 0, w;
    Widget acts[4] = { cz->ok_btn, cz->cancel_btn, cz->help_btn, NULL };
    for (int i = 0; acts[i]; i++) {
        XtVaGetValues(acts[i], XmNwidth, &w, NULL);
        if (w > bw)
            bw = w;
    }
    bw = (Dimension)(bw + 2 * m);
    for (int i = 0; acts[i]; i++)
        XtVaSetValues(acts[i], XmNwidth, bw, XmNrecomputeSize, False, NULL);
    XtVaSetValues(cz->dialog, XmNcancelButton, cz->cancel_btn,
                  XmNdefaultButton, cz->ok_btn, XmNinitialFocus, avail_sw, NULL);

    XtAddCallback(cz->avail_list, XmNselectionCallback, avail_select_cb, cz);
    XtAddCallback(cz->avail_list, XmNdefaultActionCallback, avail_default_cb, cz);
    XtAddCallback(cz->cur_list, XmNselectionCallback, cur_select_cb, cz);
    XtAddCallback(cz->cur_list, XmNdefaultActionCallback, cur_default_cb, cz);
    XtAddEventHandler(cz->cur_list, KeyPressMask, False, cur_key_eh, cz);

    cz->sep_pm = draw_layout_pixmap(cz, cz->avail_list, False);
    cz->space_pm = draw_layout_pixmap(cz, cz->avail_list, True);
    build_available(cz);
    return cz;
}

void
DtToolbarPostCustomize(DtToolbarCatalog cat, Widget invoker)
{
    if (!cat)
        return;
    _DtTbCatCheckReload(cat);
    Customize *cz = (Customize *)cat->customize;
    if (!cz) {
        cz = create_dialog(cat, invoker);
        if (!cz)
            return;
        cat->customize = cz;
    }
    if (!XtIsManaged(cz->dialog)) {
        /* Snapshot for Cancel. */
        _DtTbListCopy(&cz->snap_layout, &cat->layout);
        cz->snap_user = cat->has_user_layout;
        cz->snap_labels = cat->labels;
        cz->session = True;
        cz->cur_sel = -1;
        cz->avail_sel = -1;
        load_work(cz);
        refresh_lists(cz);
        select_in(cz->avail_list, NULL);
    }
    Widget shell = invoker;
    while (shell && !XtIsShell(shell))
        shell = XtParent(shell);
    if (shell && shell != cz->shell && XtIsSubclass(cz->shell, transientShellWidgetClass))
        XtVaSetValues(cz->shell, XmNtransientFor, shell, NULL);
    XtManageChild(cz->dialog);
    if (XtIsRealized(cz->shell))
        XRaiseWindow(XtDisplay(cz->shell), XtWindow(cz->shell));
}

void
_DtTbCustomizeRefresh(DtToolbarCatalog cat)
{
    Customize *cz = (Customize *)cat->customize;
    if (!cz || cz->updating || !cz->dialog)
        return;
    load_work(cz);
    build_available(cz);
    refresh_lists(cz);
}

void
_DtTbCustomizeDestroy(DtToolbarCatalog cat)
{
    Customize *cz = (Customize *)cat->customize;
    if (!cz)
        return;
    Display *dpy = XtDisplay(cz->dialog);
    cz->cat->customize = NULL;
    cz->cat = NULL;
    XtRemoveCallback(cz->dialog, XmNdestroyCallback, dialog_destroy_cb, cz);
    XtDestroyWidget(cz->shell);
    if (cz->sep_pm)
        XFreePixmap(dpy, cz->sep_pm);
    if (cz->space_pm)
        XFreePixmap(dpy, cz->space_pm);
    _DtTbListFree(&cz->work);
    _DtTbListFree(&cz->snap_layout);
    free(cz->avail);
    free(cz->cur_pool);
    free(cz);
}

Boolean
_DtTbCustomizeSession(DtToolbarCatalog cat, const _DtTbList **layout,
                      Boolean *user, Boolean *labels)
{
    Customize *cz = cat ? (Customize *)cat->customize : NULL;
    if (!cz || !cz->session)
        return False;
    if (layout)
        *layout = &cz->snap_layout;
    if (user)
        *user = cz->snap_user;
    if (labels)
        *labels = cz->snap_labels;
    return True;
}

void
_DtTbCustomizeCommitLabels(DtToolbarCatalog cat)
{
    Customize *cz = cat ? (Customize *)cat->customize : NULL;
    if (cz && cz->session && !cz->updating)
        cz->snap_labels = cat->labels;
}

void
_DtTbCustomizeResnapshot(DtToolbarCatalog cat)
{
    Customize *cz = cat ? (Customize *)cat->customize : NULL;
    if (!cz || !cz->session)
        return;
    _DtTbListCopy(&cz->snap_layout, &cat->layout);
    cz->snap_user = cat->has_user_layout;
    cz->snap_labels = cat->labels;
}
