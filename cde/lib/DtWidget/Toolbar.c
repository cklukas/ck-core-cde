/*
 * Toolbar.c - DtToolbar instances (libDtWidget)
 *
 * One instance per window: an XmForm <name> holding the button row
 * ("toolbar", an XmDrawingArea laid out by this file) and its bottom rule.
 * Covers the widget tree, metrics, label modes, the flat/hover look, the
 * layout pass with flexible spaces and overflow, the context menu, the
 * followers that move up when the toolbar is hidden, the per-instance state
 * store and the coalesced update procedure.  Catalogue-wide settings and
 * their persistence live in ToolbarCatalog.c.
 *
 * Every button the library creates is an XmPushButton, including toggle
 * and radio items: their set state lives in the state store and is drawn
 * here (sunken shadow, select-colour fill, icon composited on that fill).
 * XmToggleButton is not used on the row because CK Core Motif's
 * redisplayPixmap centres only the pixmap of an XmPIXMAP_AND_STRING
 * toggle, which drew icon and label of every labelled toggle too low.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/IntrinsicP.h>
#include <X11/CoreP.h>
#include <X11/Shell.h>
#include <X11/keysym.h>
#include <Xm/Xm.h>
#include <Xm/CascadeBG.h>
#include <Xm/DrawingA.h>
#include <Xm/Form.h>
#include <Xm/MainW.h>
#include <Xm/PushB.h>
#include <Xm/PushBG.h>
#include <Xm/RowColumn.h>
#include <Xm/SeparatoG.h>
#include <Xm/ToggleB.h>
#include <Xm/ToggleBG.h>

#include "ToolbarI.h"

extern Boolean _XmRegisterScaleChange(Widget widget,
                                      void (*proc)(Widget, double, double, XtPointer),
                                      XtPointer closure);
extern void _XmUnregisterScaleChange(Widget widget,
                                     void (*proc)(Widget, double, double, XtPointer),
                                     XtPointer closure);

/* Label resource (Motif 2.3 Appearance.h, not pulled in by Xm/Xm.h).  An
 * older toolkit without it simply ignores the setting. */
#ifndef XmNinsensitiveForeground
#define XmNinsensitiveForeground "insensitiveForeground"
#endif

/* Per-button client data; freed by the button's destroy callback. */
typedef struct {
    DtToolbar    tb;
    char        *id;
    int          cat_index;
    Boolean      overflow_entry;
    Boolean      toggle;          /* toggle or radio item on the row */
    Boolean      hovered;
    Boolean      repeated;
    XtIntervalId repeat_id;
} BtnData;

/* Window size kept across a toolbar height change (keep_begin/keep_end). */
typedef struct {
    Boolean   active;
    Boolean   allow;
    Dimension w, h;
} KeepSize;

static void relayout(DtToolbar tb);
static void compute_palette(DtToolbar tb);
static void keep_begin(DtToolbar tb, KeepSize *k);
static void keep_end(DtToolbar tb, KeepSize *k);
static void fit_parent(DtToolbar tb);
static void post_popup(DtToolbar tb, int entry, XEvent *ev, Widget at);
static void schedule_update(DtToolbar tb);

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static int
pt(DtToolbar tb, double points)
{
    int v = (int)lround(points * tb->scale);
    return v < 1 ? 1 : v;
}

static const DtToolbarItem *
cat_item(DtToolbar tb, int index)
{
    if (index < 0 || index >= tb->cat->n_items)
        return NULL;
    return &tb->cat->items[index].item;
}

static _DtTbState *
state_get(DtToolbar tb, const char *id, Boolean create)
{
    for (int i = 0; i < tb->n_states; i++)
        if (strcmp(tb->states[i].id, id) == 0)
            return &tb->states[i];
    if (!create)
        return NULL;
    if (tb->n_states == tb->cap_states) {
        int cap = tb->cap_states ? tb->cap_states * 2 : 16;
        _DtTbState *v = realloc(tb->states, (size_t)cap * sizeof(*v));
        if (!v)
            return NULL;
        tb->states = v;
        tb->cap_states = cap;
    }
    _DtTbState *s = &tb->states[tb->n_states];
    memset(s, 0, sizeof(*s));
    s->id = strdup(id);
    if (!s->id)
        return NULL;
    tb->n_states++;
    return s;
}

static const char *
item_label(DtToolbar tb, int ci)
{
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it)
        return "";
    _DtTbState *s = state_get(tb, it->id, False);
    if (s && s->label)
        return s->label;
    return it->label ? it->label : it->id;
}

static const char *
item_tooltip(DtToolbar tb, int ci)
{
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it)
        return NULL;
    _DtTbState *s = state_get(tb, it->id, False);
    if (s && s->tooltip)
        return s->tooltip;
    return it->tooltip ? it->tooltip : it->label;
}

static const char *
item_icon(DtToolbar tb, int ci)
{
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it)
        return NULL;
    _DtTbState *s = state_get(tb, it->id, False);
    if (s && s->icon)
        return s->icon;
    return it->icon;
}

static Boolean
item_sensitive(DtToolbar tb, const char *id)
{
    _DtTbState *s = state_get(tb, id, False);
    return s && s->has_sensitive ? s->sensitive : True;
}

static Boolean
item_set(DtToolbar tb, const char *id)
{
    _DtTbState *s = state_get(tb, id, False);
    return s && s->has_set ? s->set : False;
}

static int
entry_by_id(DtToolbar tb, const char *id)
{
    for (int i = 0; i < tb->n_entries; i++)
        if (tb->entries[i].cat_index >= 0 && strcmp(tb->entries[i].id, id) == 0)
            return i;
    return -1;
}

static Time
event_time(XEvent *ev)
{
    if (!ev)
        return CurrentTime;
    switch (ev->type) {
    case ButtonPress:
    case ButtonRelease:
        return ev->xbutton.time;
    case KeyPress:
    case KeyRelease:
        return ev->xkey.time;
    case EnterNotify:
    case LeaveNotify:
        return ev->xcrossing.time;
    default:
        return CurrentTime;
    }
}

static double
luminance(unsigned long rgb)
{
    double c[3];
    for (int i = 0; i < 3; i++) {
        double v = (double)((rgb >> (16 - 8 * i)) & 0xff) / 255.0;
        c[i] = v <= 0.03928 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
}

/* ------------------------------------------------------------------ */
/* Look: flat, hover, set and high contrast                            */
/* ------------------------------------------------------------------ */

/* Label, insensitive and arm pixmaps of an icon button for its current
 * fill colour. */
static void
apply_pixmaps(DtToolbar tb, Widget w, int ci, Pixel fill)
{
    const char *icon = NULL;
    int e = -1;
    for (int i = 0; i < tb->n_entries; i++)
        if (tb->entries[i].w == w) {
            e = i;
            break;
        }
    if (e < 0 || !tb->entries[e].has_icon)
        return;
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it)
        return;
    _DtTbState *st = state_get(tb, it->id, False);
    icon = st && st->icon ? st->icon : it->icon;
    if (!icon)
        return;
    int ipx = tb->icon_px;
    XtVaSetValues(w,
                  XmNlabelPixmap, DtToolbarGetIcon(w, icon, ipx, fill, DtTOOLBAR_ICON_NORMAL),
                  XmNlabelInsensitivePixmap,
                  DtToolbarGetIcon(w, icon, ipx, fill, DtTOOLBAR_ICON_INSENSITIVE),
                  XmNarmPixmap, DtToolbarGetIcon(w, icon, ipx, tb->arm, DtTOOLBAR_ICON_ARMED),
                  NULL);
}

/*
 * Colours of one row button for its state:
 *   rest     flat (shadows in the background colour) or raised (flat: False)
 *   hover    raised
 *   pressed  sunken, filled with the arm colour (Motif's own armed look)
 *   set      sunken, filled with the select colour; toggle and radio items
 *   disabled label in the palette's dimmed-text colour
 * In a high-contrast palette hover, set and pressed buttons get a
 * foreground-coloured outline, set and pressed fills are blends of
 * foreground and background that differ clearly from the background, and
 * the keyboard focus ring is drawn in the foreground colour.
 */
static void
apply_look(DtToolbar tb, Widget w, BtnData *bd)
{
    if (!w || tb->destroying)
        return;
    /* Follow a live palette change of the row (colour sync). */
    Pixel rbg = 0, rfg = 0;
    XtVaGetValues(tb->row, XmNbackground, &rbg, XmNforeground, &rfg, NULL);
    if (rbg != tb->bg || rfg != tb->fg)
        compute_palette(tb);
    Boolean hovered = bd && bd->hovered;
    Boolean set = bd && bd->toggle && item_set(tb, bd->id);
    Boolean raised = !tb->cat->flat || hovered;
    Pixel fill = set ? tb->set_fill : tb->bg;
    Pixel top, bottom, cur = 0;

    if (set) {
        top = tb->bottom;
        bottom = tb->top;
    } else if (raised) {
        top = tb->top;
        bottom = tb->bottom;
    } else {
        top = bottom = tb->bg;
    }
    if (tb->high_contrast && (set || hovered))
        top = bottom = tb->fg;
    XtVaGetValues(w, XmNbackground, &cur, NULL);
    if (cur != fill) {
        XtVaSetValues(w, XmNbackground, fill, NULL);
        if (bd)
            apply_pixmaps(tb, w, bd->cat_index, fill);
    }
    /* Motif draws insensitive label text in XmNinsensitiveForeground, which
     * defaults to the widget's own bottom shadow colour.  The flat look sets
     * that shadow to the background at rest, so pin the insensitive text to
     * the palette's dimmed-text colour; otherwise a disabled button (and
     * every text-fallback button) would draw its label invisibly. */
    XtVaSetValues(w, XmNtopShadowColor, top, XmNbottomShadowColor, bottom,
                  XmNforeground, tb->fg, XmNarmColor, tb->arm,
                  XmNinsensitiveForeground, tb->insensitive_fg, NULL);
    if (tb->high_contrast && tb->highlight > 0)
        XtVaSetValues(w, XmNhighlightColor, tb->fg, NULL);
}

static void
row_expose_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)ev;
    (void)cont;
    if (!tb || tb->destroying || !tb->row)
        return;
    Pixel rbg = 0, rfg = 0;
    XtVaGetValues(tb->row, XmNbackground, &rbg, XmNforeground, &rfg, NULL);
    if (rbg == tb->bg && rfg == tb->fg)
        return;
    compute_palette(tb);
    for (int i = 0; i < tb->n_entries; i++) {
        if (tb->entries[i].w && tb->entries[i].bd)
            apply_look(tb, tb->entries[i].w, (BtnData *)tb->entries[i].bd);
    }
    if (tb->overflow_btn)
        apply_look(tb, tb->overflow_btn, NULL);
}

static void
crossing_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    BtnData *bd = (BtnData *)client;
    (void)cont;
    if (!bd || bd->tb->destroying)
        return;
    if (ev->type == EnterNotify)
        bd->hovered = True;
    else if (ev->type == LeaveNotify)
        bd->hovered = False;
    apply_look(bd->tb, w, bd);
}

/* ------------------------------------------------------------------ */
/* Activation                                                          */
/* ------------------------------------------------------------------ */

static void
dispatch(DtToolbar tb, const char *id, int reason, XEvent *ev, Widget w,
         Boolean set, Boolean from_overflow)
{
    int ci = _DtTbCatFindItem(tb->cat, id);
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it || !it->activate)
        return;
    DtToolbarCallbackStruct cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.reason = reason;
    cbs.event = ev;
    cbs.time = event_time(ev);
    if (cbs.time == CurrentTime && w)
        cbs.time = XtLastTimestampProcessed(XtDisplayOfObject(w));
    cbs.toolbar = tb;
    cbs.id = it->id;
    cbs.widget = w;
    cbs.set = set;
    cbs.from_overflow = from_overflow;
    cbs.instance_data = tb->instance_data;
    it->activate(&cbs, it->item_data);
}

/* Redraw the row button of `id` for its current state. */
static void
refresh_item(DtToolbar tb, const char *id)
{
    int e = entry_by_id(tb, id);
    if (e >= 0 && tb->entries[e].w && tb->entries[e].bd)
        apply_look(tb, tb->entries[e].w, (BtnData *)tb->entries[e].bd);
}

static void
set_radio_state(DtToolbar tb, const char *id)
{
    int ci = _DtTbCatFindItem(tb->cat, id);
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it || it->kind != DtTOOLBAR_RADIO || !it->radio_group)
        return;
    for (int i = 0; i < tb->cat->n_items; i++) {
        const DtToolbarItem *o = &tb->cat->items[i].item;
        if (o->kind != DtTOOLBAR_RADIO || !o->radio_group
            || strcmp(o->radio_group, it->radio_group) != 0)
            continue;
        Boolean on = strcmp(o->id, id) == 0;
        _DtTbState *s = state_get(tb, o->id, True);
        if (s) {
            s->has_set = True;
            s->set = on;
        }
        refresh_item(tb, o->id);
    }
}

static void post_item_menu(DtToolbar tb, const char *id, Widget at, XEvent *ev);

static void
push_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    XmAnyCallbackStruct *cbs = (XmAnyCallbackStruct *)call;
    if (!bd || bd->tb->destroying)
        return;
    if (bd->repeated) {
        bd->repeated = False;
        return;
    }
    const DtToolbarItem *it = cat_item(bd->tb, bd->cat_index);
    if (it && it->kind == DtTOOLBAR_MENU && !bd->overflow_entry) {
        post_item_menu(bd->tb, bd->id, w, cbs ? cbs->event : NULL);
        return;
    }
    dispatch(bd->tb, bd->id, DtTOOLBAR_REASON_ACTIVATE, cbs ? cbs->event : NULL,
             w, False, bd->overflow_entry);
}

/* A toggle or radio item changed by the user, on the row or in the
 * overflow menu: store, redraw, report VALUE_CHANGED once. */
static void
user_set(BtnData *bd, Widget w, Boolean set, XEvent *ev)
{
    DtToolbar tb = bd->tb;
    const DtToolbarItem *it = cat_item(tb, bd->cat_index);
    if (!it)
        return;
    if (it->kind == DtTOOLBAR_RADIO) {
        if (!set || item_set(tb, it->id)) {
            /* Exactly one stays set; choosing the set one changes nothing. */
            if (bd->overflow_entry)
                XmToggleButtonSetState(w, True, False);
            return;
        }
        set_radio_state(tb, it->id);
    } else {
        _DtTbState *s = state_get(tb, it->id, True);
        if (s) {
            s->has_set = True;
            s->set = set;
        }
        refresh_item(tb, it->id);
    }
    dispatch(tb, it->id, DtTOOLBAR_REASON_VALUE_CHANGED, ev, w, set,
             bd->overflow_entry);
}

/* Overflow menu entry of a toggle or radio item (XmToggleButtonGadget). */
static void
toggle_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call;
    if (!bd || bd->tb->destroying)
        return;
    user_set(bd, w, cbs->set ? True : False, cbs->event);
}

/* Row button of a toggle or radio item: a click flips a toggle and sets a
 * radio item. */
static void
toggle_push_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    XmAnyCallbackStruct *cbs = (XmAnyCallbackStruct *)call;
    if (!bd || bd->tb->destroying)
        return;
    const DtToolbarItem *it = cat_item(bd->tb, bd->cat_index);
    if (!it)
        return;
    Boolean set = it->kind == DtTOOLBAR_RADIO ? True : !item_set(bd->tb, it->id);
    user_set(bd, w, set, cbs ? cbs->event : NULL);
}

static void
repeat_fire(XtPointer client, XtIntervalId *id)
{
    BtnData *bd = (BtnData *)client;
    (void)id;
    bd->repeat_id = 0;
    if (bd->tb->destroying)
        return;
    int e = entry_by_id(bd->tb, bd->id);
    Widget w = e >= 0 ? bd->tb->entries[e].w : NULL;
    if (!w || !XtIsSensitive(w))
        return;
    bd->repeated = True;
    dispatch(bd->tb, bd->id, DtTOOLBAR_REASON_ACTIVATE, NULL, w, False, False);
    bd->repeat_id = XtAppAddTimeOut(XtWidgetToApplicationContext(w), 80,
                                    repeat_fire, bd);
}

static void
arm_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    (void)call;
    bd->repeated = False;
    if (bd->repeat_id)
        XtRemoveTimeOut(bd->repeat_id);
    bd->repeat_id = XtAppAddTimeOut(XtWidgetToApplicationContext(w), 400,
                                    repeat_fire, bd);
}

static void
disarm_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    (void)w;
    (void)call;
    if (bd->repeat_id) {
        XtRemoveTimeOut(bd->repeat_id);
        bd->repeat_id = 0;
    }
}

static void
help_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    (void)call;
    if (!bd || bd->tb->destroying)
        return;
    DtToolbarCatalog cat = bd->tb->cat;
    const DtToolbarItem *it = cat_item(bd->tb, bd->cat_index);
    if (cat->help && it)
        cat->help(cat, w, it->id, it->help_id, cat->help_data);
}

static void
btn_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    BtnData *bd = (BtnData *)client;
    (void)w;
    (void)call;
    if (bd->repeat_id)
        XtRemoveTimeOut(bd->repeat_id);
    free(bd->id);
    free(bd);
}

static BtnData *
btn_data(DtToolbar tb, Widget w, const char *id, int ci, Boolean overflow)
{
    BtnData *bd = calloc(1, sizeof(*bd));
    if (!bd)
        return NULL;
    bd->tb = tb;
    bd->id = strdup(id);
    bd->cat_index = ci;
    bd->overflow_entry = overflow;
    XtAddCallback(w, XmNdestroyCallback, btn_destroy_cb, bd);
    return bd;
}

/* ------------------------------------------------------------------ */
/* Context menu                                                        */
/* ------------------------------------------------------------------ */

static int
entry_at(DtToolbar tb, Widget w, int x)
{
    for (int i = 0; i < tb->n_entries; i++)
        if (tb->entries[i].w == w && w != tb->row)
            return tb->entries[i].cat_index >= 0 ? i : -1;
    (void)x;
    return -1;
}

static void
press_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    DtToolbar tb = (DtToolbar)client;
    if (tb->destroying || ev->type != ButtonPress || ev->xbutton.button != Button3)
        return;
    *cont = False;
    post_popup(tb, entry_at(tb, w, ev->xbutton.x), ev, w);
}

static void
key_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    DtToolbar tb = (DtToolbar)client;
    if (tb->destroying || ev->type != KeyPress)
        return;
    KeySym ks = XLookupKeysym(&ev->xkey, 0);
    if ((ks == XK_F10 && (ev->xkey.state & ShiftMask)) || ks == XK_Menu) {
        *cont = False;
        post_popup(tb, entry_at(tb, w, 0), NULL, w);
    }
}

static void
popup_labels_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call;
    (void)w;
    DtToolbarCatalogSetLabelMode(tb->cat, cbs->set ? DtTOOLBAR_ICONS_AND_LABELS
                                                  : DtTOOLBAR_ICONS_ONLY);
}

static void
popup_remove_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)call;
    int e = tb->popup_entry;
    if (e < 0 || e >= tb->n_entries)
        return;
    int raw = tb->entries[e].raw_index;
    DtToolbarCatalog cat = tb->cat;
    if (raw < 0 || raw >= cat->layout.n)
        return;
    _DtTbList l;
    _DtTbListInit(&l);
    _DtTbListCopy(&l, &cat->layout);
    _DtTbListRemove(&l, raw);
    _DtTbCatApplyLayout(cat, (const char *const *)l.v, l.n, True, True);
    _DtTbListFree(&l);
}

static void
popup_customize_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)call;
    DtToolbarPostCustomize(tb->cat, tb->row);
}

static void
popup_hide_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)call;
    DtToolbarCatalogSetVisible(tb->cat, False);
}

static Widget
make_menu_button(Widget parent, const char *name, WidgetClass cls,
                 const char *label, const char *mnemonic)
{
    XmString s = XmStringCreateLocalized((String)label);
    Widget w = XtVaCreateManagedWidget(name, cls, parent, XmNlabelString, s, NULL);
    XmStringFree(s);
    if (mnemonic && mnemonic[0])
        XtVaSetValues(w, XmNmnemonic, (KeySym)(unsigned char)mnemonic[0], NULL);
    return w;
}

static void
ensure_popup(DtToolbar tb)
{
    Arg a[2];
    if (tb->popup)
        return;
    XtSetArg(a[0], XmNpopupEnabled, XmPOPUP_DISABLED);
    tb->popup = XmCreatePopupMenu(tb->row, "toolbarPopup", a, 1);
    tb->popup_labels = make_menu_button(tb->popup, "showLabels",
                                        xmToggleButtonGadgetClass,
                                        _DtTbMsg(3, "Show Labels"), _DtTbMsg(4, "L"));
    XtVaSetValues(tb->popup_labels, XmNvisibleWhenOff, True, NULL);
    XtAddCallback(tb->popup_labels, XmNvalueChangedCallback, popup_labels_cb, tb);
    tb->popup_remove = make_menu_button(tb->popup, "removeItem",
                                        xmPushButtonGadgetClass, "Remove", _DtTbMsg(28, "R"));
    XtAddCallback(tb->popup_remove, XmNactivateCallback, popup_remove_cb, tb);
    tb->popup_customize = make_menu_button(tb->popup, "customizeToolbar",
                                           xmPushButtonGadgetClass,
                                           _DtTbMsg(5, "Customize Toolbar..."),
                                           _DtTbMsg(6, "z"));
    XtAddCallback(tb->popup_customize, XmNactivateCallback, popup_customize_cb, tb);
    XtVaCreateManagedWidget("separator", xmSeparatorGadgetClass, tb->popup, NULL);
    tb->popup_hide = make_menu_button(tb->popup, "hideToolbar",
                                      xmPushButtonGadgetClass,
                                      _DtTbMsg(7, "Hide Toolbar"), _DtTbMsg(29, "H"));
    XtAddCallback(tb->popup_hide, XmNactivateCallback, popup_hide_cb, tb);
}

/* Synthesize a press at the lower left of `at` for XmMenuPosition. */
static void
position_menu(Widget menu, Widget at, XEvent *ev, Boolean below)
{
    XButtonPressedEvent bev;
    if (ev && (ev->type == ButtonPress || ev->type == ButtonRelease)) {
        bev = ev->xbutton;
        bev.type = ButtonPress;
    } else {
        Position rx = 0, ry = 0;
        Dimension h = 0;
        memset(&bev, 0, sizeof(bev));
        bev.type = ButtonPress;
        bev.display = XtDisplayOfObject(at);
        Widget win = at;
        while (win && !XtIsWidget(win))
            win = XtParent(win);
        bev.window = XtWindow(win);
        XtVaGetValues(at, XmNheight, &h, NULL);
        XtTranslateCoords(at, 0, below ? (Position)h : 0, &rx, &ry);
        if (!XtIsWidget(at)) {
            Position gx = 0, gy = 0;
            XtVaGetValues(at, XmNx, &gx, XmNy, &gy, NULL);
            XtTranslateCoords(win, gx, (Position)(gy + (below ? h : 0)), &rx, &ry);
        }
        bev.x_root = rx;
        bev.y_root = ry;
        bev.button = Button3;
        bev.time = XtLastTimestampProcessed(bev.display);
    }
    XmMenuPosition(menu, &bev);
}

static void
post_popup(DtToolbar tb, int entry, XEvent *ev, Widget at)
{
    _DtTbCatCheckReload(tb->cat);
    if (tb->destroying)
        return;
    ensure_popup(tb);
    tb->popup_entry = entry;
    XmToggleButtonSetState(tb->popup_labels, tb->cat->labels, False);
    if (entry >= 0) {
        const char *fmt = _DtTbMsg(8, "Remove \"%s\" from Toolbar");
        const char *label = item_label(tb, tb->entries[entry].cat_index);
        size_t n = strlen(fmt) + strlen(label) + 1;
        char *text = malloc(n);
        if (text) {
            /* The catalogue format must carry exactly one %s. */
            const char *p = strstr(fmt, "%s");
            if (p && !strchr(p + 2, '%') && !memchr(fmt, '%', (size_t)(p - fmt)))
                snprintf(text, n, fmt, label);
            else
                snprintf(text, n, "Remove \"%s\" from Toolbar", label);
            XmString s = XmStringCreateLocalized(text);
            XtVaSetValues(tb->popup_remove, XmNlabelString, s, NULL);
            XmStringFree(s);
            free(text);
        }
        XtManageChild(tb->popup_remove);
    } else {
        XtUnmanageChild(tb->popup_remove);
    }
    position_menu(tb->popup, at ? at : tb->row, ev, False);
    XtManageChild(tb->popup);
}

/* ------------------------------------------------------------------ */
/* Item menus and the overflow menu                                    */
/* ------------------------------------------------------------------ */

static Widget
item_pulldown(DtToolbar tb, const char *id, Widget parent_menu)
{
    char name[DtTOOLBAR_MAX_ID_LENGTH + 8];
    snprintf(name, sizeof(name), "%sMenu", id);
    if (parent_menu)
        return XmCreatePulldownMenu(parent_menu, name, NULL, 0);
    for (int i = 0; i < tb->n_pulldowns; i++)
        if (strcmp(tb->pulldowns[i].id, id) == 0)
            return tb->pulldowns[i].menu;
    Arg a[1];
    XtSetArg(a[0], XmNpopupEnabled, XmPOPUP_DISABLED);
    Widget m = XmCreatePopupMenu(tb->row, name, a, 1);
    void *v = realloc(tb->pulldowns, (size_t)(tb->n_pulldowns + 1) * sizeof(*tb->pulldowns));
    if (v) {
        tb->pulldowns = v;
        tb->pulldowns[tb->n_pulldowns].id = strdup(id);
        tb->pulldowns[tb->n_pulldowns].menu = m;
        tb->n_pulldowns++;
    }
    return m;
}

static void
fill_item_menu(DtToolbar tb, const char *id, Widget menu, XEvent *ev, Widget w,
               Boolean from_overflow)
{
    int ci = _DtTbCatFindItem(tb->cat, id);
    const DtToolbarItem *it = cat_item(tb, ci);
    if (!it)
        return;
    dispatch(tb, id, DtTOOLBAR_REASON_MENU_POST, ev, w, False, from_overflow);
    if (it->menu)
        it->menu(tb, it->id, menu, it->item_data);
}

static void
post_item_menu(DtToolbar tb, const char *id, Widget at, XEvent *ev)
{
    Widget menu = item_pulldown(tb, id, NULL);
    fill_item_menu(tb, id, menu, ev, at, False);
    if (tb->destroying)
        return;
    position_menu(menu, at, NULL, True);
    XtManageChild(menu);
}

static void
overflow_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    XmAnyCallbackStruct *cbs = (XmAnyCallbackStruct *)call;
    Arg a[1];

    if (tb->destroying)
        return;
    if (!tb->overflow_menu) {
        XtSetArg(a[0], XmNpopupEnabled, XmPOPUP_DISABLED);
        tb->overflow_menu = XmCreatePopupMenu(tb->row, "toolbarOverflowMenu", a, 1);
    } else {
        WidgetList kids = NULL;
        Cardinal nk = 0;
        XtVaGetValues(tb->overflow_menu, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
        Widget *copy = nk ? malloc(nk * sizeof(Widget)) : NULL;
        if (copy) {
            memcpy(copy, kids, nk * sizeof(Widget));
            for (Cardinal i = 0; i < nk; i++)
                XtDestroyWidget(copy[i]);
            free(copy);
        }
    }
    int last_sep = 1; /* suppress a leading separator */
    Widget pending_sep = NULL;
    for (int i = 0; i < tb->n_entries; i++) {
        _DtTbEntry *e = &tb->entries[i];
        if (!tb->slots || tb->slots[i].removed != 1)
            continue;
        if (e->kind == _DTTB_SLOT_SEPARATOR) {
            if (!last_sep && !pending_sep)
                pending_sep = XtVaCreateWidget("separator", xmSeparatorGadgetClass,
                                               tb->overflow_menu, NULL);
            continue;
        }
        if (e->kind != _DTTB_SLOT_ITEM)
            continue;
        const DtToolbarItem *it = cat_item(tb, e->cat_index);
        if (!it || it->kind == DtTOOLBAR_CUSTOM)
            continue;
        if (pending_sep) {
            XtManageChild(pending_sep);
            pending_sep = NULL;
        }
        XmString s = XmStringCreateLocalized((String)item_label(tb, e->cat_index));
        Widget mw;
        if (it->kind == DtTOOLBAR_TOGGLE || it->kind == DtTOOLBAR_RADIO) {
            mw = XtVaCreateManagedWidget(it->id, xmToggleButtonGadgetClass,
                                         tb->overflow_menu, XmNlabelString, s,
                                         XmNvisibleWhenOff, True,
                                         XmNindicatorType,
                                         it->kind == DtTOOLBAR_RADIO ? XmONE_OF_MANY
                                                                     : XmN_OF_MANY,
                                         XmNset, item_set(tb, it->id), NULL);
            BtnData *bd = btn_data(tb, mw, it->id, e->cat_index, True);
            XtAddCallback(mw, XmNvalueChangedCallback, toggle_cb, bd);
        } else if (it->kind == DtTOOLBAR_MENU) {
            Widget sub = item_pulldown(tb, it->id, tb->overflow_menu);
            mw = XtVaCreateManagedWidget(it->id, xmCascadeButtonGadgetClass,
                                         tb->overflow_menu, XmNlabelString, s,
                                         XmNsubMenuId, sub, NULL);
            fill_item_menu(tb, it->id, sub, cbs ? cbs->event : NULL, mw, True);
        } else {
            mw = XtVaCreateManagedWidget(it->id, xmPushButtonGadgetClass,
                                         tb->overflow_menu, XmNlabelString, s, NULL);
            BtnData *bd = btn_data(tb, mw, it->id, e->cat_index, True);
            XtAddCallback(mw, XmNactivateCallback, push_cb, bd);
        }
        XmStringFree(s);
        XtSetSensitive(mw, item_sensitive(tb, it->id));
        last_sep = 0;
    }
    if (pending_sep)
        XtDestroyWidget(pending_sep);
    if (tb->destroying)
        return;
    position_menu(tb->overflow_menu, w, NULL, True);
    XtManageChild(tb->overflow_menu);
}

/* ------------------------------------------------------------------ */
/* Building                                                            */
/* ------------------------------------------------------------------ */

static void
compute_metrics(DtToolbar tb)
{
    tb->scale = _DtTbScale(tb->container);
    tb->icon_px = DtToolbarIconPixels(tb->container, tb->cat->icon_points);
    tb->margin = pt(tb, 3);
    tb->shadow = pt(tb, 1);
    if (tb->shadow > tb->margin)
        tb->shadow = tb->margin;
    tb->spacing = pt(tb, 2);
    tb->sep_margin = pt(tb, 4);
    tb->pad_v = pt(tb, 3);
    tb->pad_h = pt(tb, 4);
    tb->gap = pt(tb, 4);
    /* Labels mode: every labelled item is a cell at least about two icons
     * wide with the text inset on both sides, cells are separated like
     * Finder or Explorer toolbar items, and widths round up to a step so
     * neighbours with similar labels get the same width. */
    tb->label_spacing = pt(tb, 4);
    tb->label_pad = pt(tb, 6);
    tb->label_min_w = (int)lround(tb->icon_px * 2.0);
    tb->label_step = pt(tb, 8);
    compute_palette(tb);
    /* With keyboardFocus the focus ring takes its width out of the
     * button's margin, so the icon keeps its full size. */
    tb->highlight = tb->cat->keyboard_focus ? pt(tb, 1) : 0;
    if (tb->highlight + tb->shadow > tb->margin)
        tb->highlight = tb->margin - tb->shadow;
}

/* Colours of the row's palette (again after a live palette change). */
static void
compute_palette(DtToolbar tb)
{
    Pixel fg = 0, bg = 0, top = 0, bottom = 0, sel = 0;
    XtVaGetValues(tb->row, XmNforeground, &fg, XmNbackground, &bg,
                  XmNtopShadowColor, &top, XmNbottomShadowColor, &bottom, NULL);
    unsigned long frgb = _DtTbPixelRgb(tb->row, fg), brgb = _DtTbPixelRgb(tb->row, bg);
    double lf = luminance(frgb), lb = luminance(brgb);
    double hi = lf > lb ? lf : lb, lo = lf > lb ? lb : lf;
    tb->high_contrast = (hi + 0.05) / (lo + 0.05) >= 7.0 && lb < 0.2;
    /* The palette's select colour for this background, as XmToggleButton
     * and XmPushButton (armColor) derive it. */
    Colormap cmap = 0;
    XtVaGetValues(tb->row, XmNcolormap, &cmap, NULL);
    XmGetColors(XtScreen(tb->row), cmap, bg, NULL, NULL, NULL, &sel);
    tb->bg = bg;
    tb->fg = fg;
    tb->top = top;
    tb->bottom = bottom;
    if (tb->high_contrast) {
        /* Fills a clear step away from the background and from each
         * other; the dark-keyline icons stay legible on both. */
        tb->set_fill = _DtTbBlendPixel(tb->row, fg, bg, 30);
        tb->arm = _DtTbBlendPixel(tb->row, fg, bg, 50);
        tb->insensitive_fg = _DtTbBlendPixel(tb->row, fg, bg, 55);
    } else {
        tb->set_fill = sel;
        tb->arm = sel;
        tb->insensitive_fg = bottom;
    }
}

/* Width of a labelled item for text width `tw`. */
static int
label_cell_width(DtToolbar tb, int tw)
{
    int w = tw + 2 * tb->label_pad + 2 * tb->margin;
    if (w < tb->label_min_w)
        w = tb->label_min_w;
    if (tb->label_step > 1)
        w = (w + tb->label_step - 1) / tb->label_step * tb->label_step;
    return w;
}

static void
text_extent(Widget w, const char *text, Dimension *tw, Dimension *th)
{
    XmRenderTable rt = NULL;
    *tw = *th = 0;
    XtVaGetValues(w, XmNrenderTable, &rt, NULL);
    if (!rt || !text)
        return;
    XmString s = XmStringCreateLocalized((String)text);
    XmStringExtent(rt, s, tw, th);
    XmStringFree(s);
}

/* Set label type, pixmaps and strings of a toolbar button for the
 * current mode and compute its natural size. */
static void
present_button(DtToolbar tb, int i)
{
    _DtTbEntry *e = &tb->entries[i];
    const DtToolbarItem *it = cat_item(tb, e->cat_index);
    Widget w = e->w;
    BtnData *bd = (BtnData *)e->bd;
    Boolean labels = tb->cat->labels;
    Boolean important = (it->flags & DtTOOLBAR_IMPORTANT) != 0;
    const char *icon = item_icon(tb, e->cat_index);
    const char *label = item_label(tb, e->cat_index);
    const char *tip = item_tooltip(tb, e->cat_index);
    int m = tb->margin, ipx = tb->icon_px;
    Dimension tw = 0, th = 0;
    Pixel fill = bd && bd->toggle && item_set(tb, it->id) ? tb->set_fill : tb->bg;

    Pixmap pm = icon ? DtToolbarGetIcon(w, icon, ipx, fill, DtTOOLBAR_ICON_NORMAL)
                     : XmUNSPECIFIED_PIXMAP;
    e->has_icon = pm != XmUNSPECIFIED_PIXMAP;
    XmString s = XmStringCreateLocalized((String)label);
    text_extent(w, label, &tw, &th);

    if (e->has_icon)
        apply_pixmaps(tb, w, e->cat_index, fill);
    if (!e->has_icon) {
        XtVaSetValues(w, XmNlabelType, XmSTRING, XmNlabelString, s, NULL);
        e->nat_h = th + 2 * m;
        if (labels) {
            e->nat_w = label_cell_width(tb, tw);
        } else {
            int min = ipx + 2 * m;
            e->nat_w = tw + 2 * m;
            if (e->nat_w < min)
                e->nat_w = min;
        }
    } else if (labels) {
        int pad = pt(tb, 2);
        XtVaSetValues(w, XmNlabelType, XmPIXMAP_AND_STRING, XmNlabelString, s,
                      XmNpixmapPlacement, XmPIXMAP_TOP,
                      XmNpixmapTextPadding, pad, NULL);
        e->nat_w = label_cell_width(tb, tw);
        e->nat_h = ipx + pad + th + 2 * m;
    } else if (important) {
        XtVaSetValues(w, XmNlabelType, XmPIXMAP_AND_STRING, XmNlabelString, s,
                      XmNpixmapPlacement, XmPIXMAP_LEFT,
                      XmNpixmapTextPadding, tb->gap, NULL);
        e->nat_w = ipx + tb->gap + tw + 2 * m;
        e->nat_h = (ipx > th ? ipx : th) + 2 * m;
    } else {
        XtVaSetValues(w, XmNlabelType, XmPIXMAP, XmNlabelString, s, NULL);
        e->nat_w = e->nat_h = ipx + 2 * m;
    }
    XmStringFree(s);
    if (tip && tip[0]) {
        XmString ts = XmStringCreateLocalized((String)tip);
        XtVaSetValues(w, XmNtoolTipString, ts, NULL);
        XmStringFree(ts);
    }
}

static Widget
create_button(DtToolbar tb, int i)
{
    _DtTbEntry *e = &tb->entries[i];
    const DtToolbarItem *it = cat_item(tb, e->cat_index);
    Arg a[16];
    Cardinal n = 0;
    int inner = tb->margin - tb->shadow - tb->highlight;
    Boolean kbd = tb->cat->keyboard_focus;

    XtSetArg(a[n], XmNshadowThickness, tb->shadow); n++;
    XtSetArg(a[n], XmNmarginWidth, inner); n++;
    XtSetArg(a[n], XmNmarginHeight, inner); n++;
    XtSetArg(a[n], XmNhighlightThickness, tb->highlight); n++;
    XtSetArg(a[n], XmNtraversalOn, kbd); n++;
    XtSetArg(a[n], XmNrecomputeSize, False); n++;
    XtSetArg(a[n], XmNalignment, XmALIGNMENT_CENTER); n++;
    XtSetArg(a[n], XmNwidth, 1); n++;
    XtSetArg(a[n], XmNheight, 1); n++;

    Widget w;
    BtnData *bd;
    if (it->kind == DtTOOLBAR_CUSTOM) {
        w = it->create ? it->create(tb, it->id, tb->row, it->item_data) : NULL;
        if (!w)
            return NULL;
        XtWidgetGeometry pref;
        memset(&pref, 0, sizeof(pref));
        XtQueryGeometry(w, NULL, &pref);
        e->nat_w = pref.width > 0 ? pref.width : 100;
        e->nat_h = pref.height > 0 ? pref.height : tb->icon_px;
        e->w = w;
        return w;
    }
    XtSetArg(a[n], XmNbackground, tb->bg); n++;
    XtSetArg(a[n], XmNarmColor, tb->arm); n++;
    w = XtCreateWidget(it->id, xmPushButtonWidgetClass, tb->row, a, n);
    bd = btn_data(tb, w, it->id, e->cat_index, False);
    if (!bd) {
        XtDestroyWidget(w);
        return NULL;
    }
    if (it->kind == DtTOOLBAR_TOGGLE || it->kind == DtTOOLBAR_RADIO) {
        bd->toggle = True;
        XtAddCallback(w, XmNactivateCallback, toggle_push_cb, bd);
    } else {
        XtAddCallback(w, XmNactivateCallback, push_cb, bd);
        if (it->flags & DtTOOLBAR_AUTOREPEAT) {
            XtAddCallback(w, XmNarmCallback, arm_cb, bd);
            XtAddCallback(w, XmNdisarmCallback, disarm_cb, bd);
        }
    }
    XtAddCallback(w, XmNhelpCallback, help_cb, bd);
    XtAddEventHandler(w, EnterWindowMask | LeaveWindowMask, False, crossing_eh, bd);
    XtAddEventHandler(w, ButtonPressMask, False, press_eh, tb);
    if (kbd)
        XtAddEventHandler(w, KeyPressMask, False, key_eh, tb);
    e->w = w;
    e->bd = bd;
    present_button(tb, i);
    XtSetSensitive(w, item_sensitive(tb, it->id));
    apply_look(tb, w, bd);
    return w;
}

static void
present_overflow(DtToolbar tb)
{
    Pixel bg = tb->bg, arm = tb->arm;
    Pixmap pm = DtToolbarGetIcon(tb->overflow_btn, "view-more", tb->icon_px, bg,
                                 DtTOOLBAR_ICON_NORMAL);
    if (pm != XmUNSPECIFIED_PIXMAP) {
        XtVaSetValues(tb->overflow_btn, XmNlabelType, XmPIXMAP, XmNlabelPixmap, pm,
                      XmNarmPixmap,
                      DtToolbarGetIcon(tb->overflow_btn, "view-more", tb->icon_px,
                                       arm, DtTOOLBAR_ICON_ARMED), NULL);
    } else {
        /* ASCII on purpose: not every UI font has the guillemet. */
        XmString s = XmStringCreateLocalized(">>");
        XtVaSetValues(tb->overflow_btn, XmNlabelType, XmSTRING, XmNlabelString, s, NULL);
        XmStringFree(s);
    }
    XmString tip = XmStringCreateLocalized((String)_DtTbMsg(9, "More Toolbar Items"));
    XtVaSetValues(tb->overflow_btn, XmNtoolTipString, tip, NULL);
    XmStringFree(tip);
}

static void
ensure_overflow(DtToolbar tb)
{
    if (tb->overflow_btn) {
        XtVaSetValues(tb->overflow_btn, XmNshadowThickness, tb->shadow,
                      XmNmarginWidth, tb->margin - tb->shadow,
                      XmNmarginHeight, tb->margin - tb->shadow, NULL);
        present_overflow(tb);
        apply_look(tb, tb->overflow_btn, NULL);
        return;
    }
    tb->overflow_btn = XtVaCreateWidget("toolbarOverflow", xmPushButtonWidgetClass,
                                        tb->row,
                                        XmNshadowThickness, tb->shadow,
                                        XmNmarginWidth, tb->margin - tb->shadow,
                                        XmNmarginHeight, tb->margin - tb->shadow,
                                        XmNhighlightThickness, 0,
                                        XmNtraversalOn, False,
                                        XmNrecomputeSize, False,
                                        XmNwidth, 1, XmNheight, 1, NULL);
    XtAddCallback(tb->overflow_btn, XmNactivateCallback, overflow_cb, tb);
    BtnData *bd = btn_data(tb, tb->overflow_btn, "toolbarOverflow", -1, False);
    XtAddEventHandler(tb->overflow_btn, EnterWindowMask | LeaveWindowMask, False,
                      crossing_eh, bd);
    XtAddEventHandler(tb->overflow_btn, ButtonPressMask, False, press_eh, tb);
    present_overflow(tb);
    apply_look(tb, tb->overflow_btn, bd);
}

static void
clear_entries(DtToolbar tb)
{
    for (int i = 0; i < tb->n_entries; i++) {
        if (tb->entries[i].w)
            XtDestroyWidget(tb->entries[i].w);
        free(tb->entries[i].id);
    }
    free(tb->entries);
    free(tb->slots);
    tb->entries = NULL;
    tb->slots = NULL;
    tb->n_entries = 0;
}

static int
shown_proc(const char *id, void *ctx)
{
    return _DtTbCatShown((DtToolbarCatalog)ctx, id);
}

void
_DtTbInstanceRebuild(DtToolbar tb)
{
    DtToolbarCatalog cat = tb->cat;
    _DtTbList norm;
    int *map;

    if (tb->destroying)
        return;
    clear_entries(tb);
    compute_metrics(tb);
    ensure_overflow(tb);

    _DtTbListInit(&norm);
    map = calloc((size_t)(cat->layout.n + 1), sizeof(int));
    _DtTbNormalize((const char *const *)cat->layout.v, cat->layout.n, shown_proc,
                   cat, &norm, map);
    tb->entries = calloc((size_t)(norm.n + 1), sizeof(_DtTbEntry));
    tb->slots = calloc((size_t)(norm.n + 1), sizeof(_DtTbSlot));
    if (!tb->entries || !tb->slots) {
        free(map);
        _DtTbListFree(&norm);
        return;
    }
    tb->n_entries = norm.n;

    int btn_h = tb->icon_px + 2 * tb->margin;
    for (int i = 0; i < norm.n; i++) {
        _DtTbEntry *e = &tb->entries[i];
        e->id = strdup(norm.v[i]);
        e->raw_index = map ? map[i] : -1;
        e->cat_index = -1;
        if (_DtTbIsSeparator(norm.v[i])) {
            e->kind = _DTTB_SLOT_SEPARATOR;
            e->w = XtVaCreateWidget("toolbarSeparator", xmSeparatorGadgetClass, tb->row,
                                    XmNorientation, XmVERTICAL,
                                    XmNseparatorType, XmSHADOW_ETCHED_IN,
                                    XmNshadowThickness, 2,
                                    XmNmargin, 0,
                                    XmNwidth, 2 * tb->sep_margin + 2,
                                    XmNheight, tb->icon_px, NULL);
            e->nat_w = 2 * tb->sep_margin + 2;
            e->nat_h = tb->icon_px;
            continue;
        }
        if (_DtTbIsSpace(norm.v[i])) {
            e->kind = _DTTB_SLOT_SPACE;
            continue;
        }
        e->kind = _DTTB_SLOT_ITEM;
        e->cat_index = _DtTbCatFindItem(cat, norm.v[i]);
        Widget w = create_button(tb, i);
        if (w && (int)e->nat_h > btn_h)
            btn_h = e->nat_h;
        if (w && cat->hook)
            cat->hook(tb, e->id, w, cat->hook_data);
    }
    free(map);
    _DtTbListFree(&norm);

    /* All buttons share the tallest height; labels mode raises it. */
    if (cat->labels) {
        Dimension tw, th;
        text_extent(tb->overflow_btn, "Ag", &tw, &th);
        int lh = tb->icon_px + pt(tb, 2) + th + 2 * tb->margin;
        if (lh > btn_h)
            btn_h = lh;
    }
    tb->btn_h = btn_h;
    tb->row_h = btn_h + 2 * tb->pad_v;
    if (tb->row->core.height != tb->row_h) {
        KeepSize keep;
        keep_begin(tb, &keep);
        XtVaSetValues(tb->row, XmNheight, tb->row_h, NULL);
        fit_parent(tb);
        keep_end(tb, &keep);
    }
    relayout(tb);
    schedule_update(tb);
}

static void
relayout(DtToolbar tb)
{
    Dimension width = 0, ow, oh;
    int overflow_x = 0;

    if (tb->destroying || !tb->row)
        return;
    XtVaGetValues(tb->row, XmNwidth, &width, NULL);
    int avail = width > 1 ? (int)width : 1 << 20;
    for (int i = 0; i < tb->n_entries; i++) {
        _DtTbEntry *e = &tb->entries[i];
        _DtTbSlot *s = &tb->slots[i];
        s->kind = e->kind;
        s->width = e->kind == _DTTB_SLOT_SPACE ? 0 : (e->w ? e->nat_w : 0);
        s->group = -1;
        s->keep = 0;
        const DtToolbarItem *it = cat_item(tb, e->cat_index);
        if (it) {
            s->keep = (it->flags & DtTOOLBAR_KEEP_VISIBLE) != 0;
            if (it->kind == DtTOOLBAR_RADIO && it->radio_group) {
                /* Group number: the first catalogue item of the group. */
                for (int k = 0; k < tb->cat->n_items; k++) {
                    const DtToolbarItem *o = &tb->cat->items[k].item;
                    if (o->kind == DtTOOLBAR_RADIO && o->radio_group
                        && strcmp(o->radio_group, it->radio_group) == 0) {
                        s->group = k;
                        break;
                    }
                }
            }
        }
        if (e->kind == _DTTB_SLOT_ITEM && !e->w)
            s->kind = _DTTB_SLOT_SPACE; /* failed custom item */
    }
    ow = (Dimension)(tb->icon_px + 2 * tb->margin);
    {
        Dimension tw = 0, th = 0;
        unsigned char lt = XmPIXMAP;
        XtVaGetValues(tb->overflow_btn, XmNlabelType, &lt, NULL);
        if (lt == XmSTRING) {
            text_extent(tb->overflow_btn, ">>", &tw, &th);
            if (tw + 2 * tb->margin > ow)
                ow = (Dimension)(tw + 2 * tb->margin);
        }
    }
    oh = (Dimension)tb->btn_h;
    tb->overflowing = _DtTbLayout(tb->slots, tb->n_entries, avail,
                                  tb->cat->labels ? tb->label_spacing : tb->spacing,
                                  tb->pad_h, tb->pad_h, ow, &overflow_x);
    int rtl = _DtTbIsRtl(tb->row);
    for (int i = 0; i < tb->n_entries; i++) {
        _DtTbEntry *e = &tb->entries[i];
        _DtTbSlot *s = &tb->slots[i];
        if (!e->w)
            continue;
        if (s->removed) {
            if (XtIsManaged(e->w))
                XtUnmanageChild(e->w);
            continue;
        }
        int h = e->kind == _DTTB_SLOT_ITEM ? tb->btn_h : e->nat_h;
        const DtToolbarItem *it = cat_item(tb, e->cat_index);
        if (it && it->kind == DtTOOLBAR_CUSTOM && e->nat_h < h)
            h = e->nat_h;
        int y = (tb->row_h - h) / 2;
        int x = rtl && width > 1 ? (int)width - s->x - s->w : s->x;
        XtConfigureWidget(e->w, (Position)x, (Position)y, (Dimension)(s->w > 0 ? s->w : 1),
                          (Dimension)(h > 0 ? h : 1), 0);
        if (!XtIsManaged(e->w))
            XtManageChild(e->w);
    }
    if (tb->overflowing) {
        int x = rtl && width > 1 ? (int)width - overflow_x - ow : overflow_x;
        XtConfigureWidget(tb->overflow_btn, (Position)x,
                          (Position)((tb->row_h - oh) / 2), ow, oh, 0);
        if (!XtIsManaged(tb->overflow_btn))
            XtManageChild(tb->overflow_btn);
    } else if (XtIsManaged(tb->overflow_btn)) {
        XtUnmanageChild(tb->overflow_btn);
    }
}

void
_DtTbInstanceRelayout(DtToolbar tb)
{
    relayout(tb);
}

static void
resize_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    relayout((DtToolbar)client);
}

/* ------------------------------------------------------------------ */
/* Visibility and followers                                            */
/* ------------------------------------------------------------------ */

/*
 * Window size while the toolbar appears, disappears or changes height.
 * DtTOOLBAR_KEEP_WINDOW_SIZE turns the shell's allowShellResize off for the
 * change and puts the old size back if the shell moved anyway;
 * DtTOOLBAR_RESIZE_WINDOW leaves the shell alone, so the parent may grow
 * or shrink the window by the toolbar's height.
 */
static void
keep_begin(DtToolbar tb, KeepSize *k)
{
    memset(k, 0, sizeof(*k));
    if (tb->window_policy != DtTOOLBAR_KEEP_WINDOW_SIZE || !tb->shell
        || !XtIsRealized(tb->shell) || tb->shell->core.being_destroyed)
        return;
    k->active = True;
    k->allow = True;
    XtVaGetValues(tb->shell, XmNwidth, &k->w, XmNheight, &k->h,
                  XmNallowShellResize, &k->allow, NULL);
    XtVaSetValues(tb->shell, XmNallowShellResize, False, NULL);
}

static void
keep_end(DtToolbar tb, KeepSize *k)
{
    Dimension nw = 0, nh = 0;
    if (!k->active || tb->shell->core.being_destroyed)
        return;
    XtVaSetValues(tb->shell, XmNallowShellResize, k->allow, NULL);
    XtVaGetValues(tb->shell, XmNwidth, &nw, XmNheight, &nh, NULL);
    if (nw != k->w || nh != k->h)
        XtVaSetValues(tb->shell, XmNwidth, k->w, XmNheight, k->h, NULL);
}

/*
 * Give the toolbar its height and, in a main window's toolbar area, the
 * area its preferred height.
 *
 * The container is an XmForm that sizes itself from the row and the rule;
 * it is set explicitly so that a parent which laid it out before the row
 * had its height (a toolbar created before the shell is realized, in an
 * area that already holds a follower) asks again.
 *
 * XmMainWindow passes a command-area height change on to the shell and
 * refuses it when the shell may not resize (allowShellResize off, which
 * is how the window keeps its size), so the area would keep its old
 * height: a hidden toolbar left a gap, a shown or taller one pushed the
 * followers out of sight.  Then the area is resized directly and the main
 * window lays out its children again within its own size, which hands the
 * difference to the work window.
 */
static void
fit_parent(DtToolbar tb)
{
    if (tb->destroying)
        return;
    int rule_h = 2;
    if (tb->rule) {
        Dimension sh = 2;
        XtVaGetValues(tb->rule, XmNshadowThickness, &sh, NULL);
        rule_h = sh > 0 ? (int)sh : 2;
    }
    int want = tb->row_h + rule_h;
    if (XtIsManaged(tb->container)) {
        if (want > 1 && tb->container->core.height != want)
            XtVaSetValues(tb->container, XmNheight, (Dimension)want, NULL);
        if (tb->row && tb->row_h > 1 && tb->row->core.height != tb->row_h)
            XtVaSetValues(tb->row, XmNheight, (Dimension)tb->row_h, NULL);
    }
    Widget area = tb->parent, mw = area ? XtParent(area) : NULL;
    if (!mw || !XmIsMainWindow(mw) || !XtIsRealized(mw) || !XtIsManaged(area)
        || mw->core.being_destroyed)
        return;
    XtWidgetGeometry pref;
    memset(&pref, 0, sizeof(pref));
    (void)XtQueryGeometry(area, NULL, &pref);
    if (!(pref.request_mode & CWHeight) || pref.height < 1)
        return;
    Dimension target_h = pref.height;
    if (XtIsManaged(tb->container) && want > 1 && tb->container->core.height != want) {
        int adjusted = (int)target_h + (want - (int)tb->container->core.height);
        if (adjusted >= want)
            target_h = (Dimension)adjusted;
    }
    if (target_h != area->core.height) {
        XtVaSetValues(area, XmNheight, target_h, NULL);
        if (area->core.height != target_h) {
            XtResizeWidget(area, area->core.width, target_h, area->core.border_width);
            XtWidgetProc resize = XtClass(mw)->core_class.resize;
            if (resize)
                (*resize)(mw);
        }
    }
    if (XtIsManaged(tb->container)) {
        if (want > 1 && tb->container->core.height != want)
            XtVaSetValues(tb->container, XmNheight, (Dimension)want, NULL);
        if (tb->row && tb->row_h > 1 && tb->row->core.height != tb->row_h)
            XtVaSetValues(tb->row, XmNheight, (Dimension)tb->row_h, NULL);
    }
}

static void
attach_follower(DtToolbar tb, _DtTbFollower *f, Boolean to_toolbar)
{
    if (!f->w || !XmIsForm(XtParent(f->w)))
        return;
    if (to_toolbar)
        XtVaSetValues(f->w, XmNtopAttachment, XmATTACH_WIDGET,
                      XmNtopWidget, tb->container, XmNtopOffset, f->top_offset, NULL);
    else if (tb->orig_top_attachment == XmATTACH_WIDGET && tb->orig_top_widget)
        XtVaSetValues(f->w, XmNtopAttachment, XmATTACH_WIDGET,
                      XmNtopWidget, tb->orig_top_widget,
                      XmNtopOffset, tb->orig_top_offset + f->top_offset, NULL);
    else
        XtVaSetValues(f->w, XmNtopAttachment, tb->orig_top_attachment,
                      XmNtopOffset, tb->orig_top_offset + f->top_offset, NULL);
}

void
_DtTbInstanceApplyVisible(DtToolbar tb)
{
    Boolean show = tb->inst_visible >= 0 ? (Boolean)tb->inst_visible
                                         : tb->cat->visible;
    KeepSize keep;

    if (tb->destroying)
        return;
    if (show == tb->shown && XtIsManaged(tb->container) == show)
        return;
    keep_begin(tb, &keep);
    tb->shown = show;
    if (show) {
        XtManageChild(tb->container);
        for (int i = 0; i < tb->n_followers; i++)
            attach_follower(tb, &tb->followers[i], True);
    } else {
        for (int i = 0; i < tb->n_followers; i++)
            attach_follower(tb, &tb->followers[i], False);
        XtUnmanageChild(tb->container);
    }
    fit_parent(tb);
    keep_end(tb, &keep);
    if (show)
        schedule_update(tb);
}

void
DtToolbarSetWindowPolicy(DtToolbar tb, DtToolbarWindowPolicy policy)
{
    if (tb)
        tb->window_policy = policy == DtTOOLBAR_RESIZE_WINDOW ? DtTOOLBAR_RESIZE_WINDOW
                                                              : DtTOOLBAR_KEEP_WINDOW_SIZE;
}

void
DtToolbarAddFollower(DtToolbar tb, Widget follower, int top_offset)
{
    if (!tb || !follower)
        return;
    void *v = realloc(tb->followers, (size_t)(tb->n_followers + 1) * sizeof(*tb->followers));
    if (!v)
        return;
    tb->followers = v;
    tb->followers[tb->n_followers].w = follower;
    tb->followers[tb->n_followers].top_offset = top_offset;
    attach_follower(tb, &tb->followers[tb->n_followers], tb->shown);
    tb->n_followers++;
}

void
DtToolbarSetInstanceVisible(DtToolbar tb, Boolean visible)
{
    if (!tb)
        return;
    tb->inst_visible = visible ? 1 : 0;
    _DtTbInstanceApplyVisible(tb);
}

Boolean
DtToolbarIsShown(DtToolbar tb)
{
    return tb ? tb->shown : False;
}

/* ------------------------------------------------------------------ */
/* Update procedure                                                    */
/* ------------------------------------------------------------------ */

static void
update_fire(XtPointer client, XtIntervalId *id)
{
    DtToolbar tb = (DtToolbar)client;
    (void)id;
    tb->update_id = 0;
    if (tb->destroying || !tb->update)
        return;
    tb->update(tb, tb->instance_data);
}

static void
schedule_update(DtToolbar tb)
{
    if (!tb->update || tb->update_id || tb->destroying)
        return;
    tb->update_id = XtAppAddTimeOut(XtWidgetToApplicationContext(tb->container), 0,
                                    update_fire, tb);
}

void
DtToolbarSetUpdateProc(DtToolbar tb, DtToolbarUpdateProc proc)
{
    if (!tb)
        return;
    tb->update = proc;
    schedule_update(tb);
}

void
DtToolbarRequestUpdate(DtToolbar tb)
{
    if (tb)
        schedule_update(tb);
}

/* ------------------------------------------------------------------ */
/* State API                                                           */
/* ------------------------------------------------------------------ */

void
DtToolbarSetSensitive(DtToolbar tb, const char *id, Boolean sensitive)
{
    if (!tb || !id)
        return;
    _DtTbState *s = state_get(tb, id, True);
    if (!s)
        return;
    s->has_sensitive = True;
    s->sensitive = sensitive ? True : False;
    int e = entry_by_id(tb, id);
    if (e >= 0 && tb->entries[e].w)
        XtSetSensitive(tb->entries[e].w, s->sensitive);
}

Boolean
DtToolbarGetSensitive(DtToolbar tb, const char *id)
{
    return tb && id ? item_sensitive(tb, id) : False;
}

void
DtToolbarSetState(DtToolbar tb, const char *id, Boolean set)
{
    if (!tb || !id)
        return;
    int ci = _DtTbCatFindItem(tb->cat, id);
    const DtToolbarItem *it = cat_item(tb, ci);
    if (it && it->kind == DtTOOLBAR_RADIO && set) {
        set_radio_state(tb, id);
        return;
    }
    _DtTbState *s = state_get(tb, id, True);
    if (!s)
        return;
    s->has_set = True;
    s->set = set ? True : False;
    refresh_item(tb, id);
}

Boolean
DtToolbarGetState(DtToolbar tb, const char *id)
{
    return tb && id ? item_set(tb, id) : False;
}

static void
set_override(DtToolbar tb, const char *id, int which, const char *value)
{
    if (!tb || !id)
        return;
    _DtTbState *s = state_get(tb, id, True);
    if (!s)
        return;
    char **slot = which == 0 ? &s->tooltip : which == 1 ? &s->label : &s->icon;
    if ((*slot == NULL && value == NULL)
        || (*slot && value && strcmp(*slot, value) == 0))
        return;
    free(*slot);
    *slot = value ? strdup(value) : NULL;
    int e = entry_by_id(tb, id);
    if (e < 0 || !tb->entries[e].w)
        return;
    const DtToolbarItem *it = cat_item(tb, tb->entries[e].cat_index);
    if (!it || it->kind == DtTOOLBAR_CUSTOM)
        return;
    int old_w = tb->entries[e].nat_w, old_h = tb->entries[e].nat_h;
    present_button(tb, e);
    if (tb->entries[e].nat_h > tb->btn_h)
        _DtTbInstanceRebuild(tb);
    else if (tb->entries[e].nat_w != old_w || tb->entries[e].nat_h != old_h)
        relayout(tb);
}

void
DtToolbarSetItemTooltip(DtToolbar tb, const char *id, const char *tip)
{
    set_override(tb, id, 0, tip);
}

void
DtToolbarSetItemLabel(DtToolbar tb, const char *id, const char *label)
{
    set_override(tb, id, 1, label);
}

void
DtToolbarSetItemIcon(DtToolbar tb, const char *id, const char *icon)
{
    set_override(tb, id, 2, icon);
}

Widget
DtToolbarGetItemWidget(DtToolbar tb, const char *id)
{
    if (!tb || !id)
        return NULL;
    int e = entry_by_id(tb, id);
    if (e < 0 || !tb->entries[e].w || (tb->slots && tb->slots[e].removed))
        return NULL;
    return tb->entries[e].w;
}

void
DtToolbarRescale(DtToolbar tb)
{
    if (tb)
        _DtTbInstanceRebuild(tb);
}

/* ------------------------------------------------------------------ */
/* Creation and destruction                                            */
/* ------------------------------------------------------------------ */

static void
focus_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)cont;
    if (ev->type == FocusIn && !tb->destroying)
        _DtTbCatCheckReload(tb->cat);
}

static void
instance_free(DtToolbar tb)
{
    DtToolbarCatalog cat = tb->cat;
    for (DtToolbar *pp = &cat->instances; *pp; pp = &(*pp)->next) {
        if (*pp == tb) {
            *pp = tb->next;
            break;
        }
    }
    if (tb->update_id)
        XtRemoveTimeOut(tb->update_id);
    if (tb->shell && !tb->shell->core.being_destroyed)
        XtRemoveEventHandler(tb->shell, FocusChangeMask, False, focus_eh, tb);
    for (int i = 0; i < tb->n_entries; i++)
        free(tb->entries[i].id);
    free(tb->entries);
    free(tb->slots);
    for (int i = 0; i < tb->n_states; i++) {
        free(tb->states[i].id);
        free(tb->states[i].label);
        free(tb->states[i].tooltip);
        free(tb->states[i].icon);
    }
    free(tb->states);
    free(tb->followers);
    for (int i = 0; i < tb->n_pulldowns; i++)
        free(tb->pulldowns[i].id);
    free(tb->pulldowns);
    free(tb->name);
    free(tb);
}

static void
toolbar_scale_cb(Widget w, double old_scale, double new_scale, XtPointer client)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    if (!tb || tb->destroying || fabs(new_scale - old_scale) < 0.02)
        return;
    _DtTbInstanceRebuild(tb);
}

static void
container_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbar tb = (DtToolbar)client;
    (void)w;
    (void)call;
    tb->destroying = True;
    if (tb->container)
        _XmUnregisterScaleChange(tb->container, toolbar_scale_cb, tb);
    instance_free(tb);
}

/* Catalogue destroy: cut every link from live widgets back to the catalogue
 * without touching callbacks the application added.  The record itself is
 * kept (button callbacks still refer to it) and is inert from now on. */
void
_DtTbInstanceDetach(DtToolbar tb)
{
    tb->destroying = True;
    if (tb->update_id)
        XtRemoveTimeOut(tb->update_id);
    tb->update_id = 0;
    if (tb->container && !tb->container->core.being_destroyed) {
        _XmUnregisterScaleChange(tb->container, toolbar_scale_cb, tb);
        XtRemoveCallback(tb->container, XmNdestroyCallback,
                         container_destroy_cb, tb);
    }
    if (tb->shell && !tb->shell->core.being_destroyed)
        XtRemoveEventHandler(tb->shell, FocusChangeMask, False, focus_eh, tb);
    tb->shell = NULL;
}

Widget
DtToolbarCreateMainWindowArea(Widget main_window)
{
    if (!main_window)
        return NULL;
    Widget area = XtNameToWidget(main_window, "toolbarArea");
    if (area)
        return area;
    /* The child type makes XmMainWindow file the area as its command
     * window when it is inserted; without it the main window adopts a new
     * child as its work window (dtinfo's Book List lost its list layout). */
    Arg a[4];
    Cardinal n = 0;
    XtSetArg(a[n], XmNshadowThickness, 0); n++;
    XtSetArg(a[n], XmNmarginWidth, 0); n++;
    XtSetArg(a[n], XmNmarginHeight, 0); n++;
    if (XmIsMainWindow(main_window)) {
        XtSetArg(a[n], XmNscrolledWindowChildType, XmCOMMAND_WINDOW); n++;
    }
    area = XtCreateManagedWidget("toolbarArea", xmFormWidgetClass, main_window, a, n);
    if (XmIsMainWindow(main_window))
        XtVaSetValues(main_window, XmNcommandWindow, area, NULL);
    return area;
}

DtToolbar
DtToolbarCreate(DtToolbarCatalog cat, Widget parent, const char *name,
                XtPointer instance_data, ArgList args, Cardinal n_args)
{
    if (!cat || !parent)
        return NULL;
    DtToolbar tb = calloc(1, sizeof(*tb));
    if (!tb)
        return NULL;
    tb->cat = cat;
    tb->parent = parent;
    tb->instance_data = instance_data;
    tb->name = strdup(name && name[0] ? name : cat->name);
    tb->inst_visible = -1;
    tb->popup_entry = -1;

    Boolean in_form = XmIsForm(parent);
    Boolean has_top = False;
    for (Cardinal i = 0; i < n_args; i++)
        if (strcmp(args[i].name, XmNtopAttachment) == 0
            || strcmp(args[i].name, XmNtopWidget) == 0)
            has_top = True;
    ArgList all = calloc(n_args + 8, sizeof(Arg));
    Cardinal n = 0;
    if (!all) {
        free(tb->name);
        free(tb);
        return NULL;
    }
    XtSetArg(all[n], XmNshadowThickness, 0); n++;
    XtSetArg(all[n], XmNmarginWidth, 0); n++;
    XtSetArg(all[n], XmNmarginHeight, 0); n++;
    if (in_form) {
        XtSetArg(all[n], XmNleftAttachment, XmATTACH_FORM); n++;
        XtSetArg(all[n], XmNrightAttachment, XmATTACH_FORM); n++;
        if (!has_top) {
            XtSetArg(all[n], XmNtopAttachment, XmATTACH_FORM); n++;
        }
    }
    for (Cardinal i = 0; i < n_args; i++)
        all[n++] = args[i];
    tb->container = XtCreateWidget(tb->name, xmFormWidgetClass, parent, all, n);
    free(all);

    if (in_form) {
        XtVaGetValues(tb->container, XmNtopAttachment, &tb->orig_top_attachment,
                      XmNtopWidget, &tb->orig_top_widget,
                      XmNtopOffset, &tb->orig_top_offset, NULL);
    } else {
        tb->orig_top_attachment = XmATTACH_FORM;
    }
    tb->rule = XtVaCreateManagedWidget("toolbarRule", xmSeparatorGadgetClass, tb->container,
                                       XmNorientation, XmHORIZONTAL,
                                       XmNseparatorType, XmSHADOW_ETCHED_IN,
                                       XmNshadowThickness, 2,
                                       XmNmargin, 0,
                                       XmNheight, 2,
                                       XmNtopAttachment, XmATTACH_NONE,
                                       XmNleftAttachment, XmATTACH_FORM,
                                       XmNrightAttachment, XmATTACH_FORM,
                                       XmNbottomAttachment, XmATTACH_FORM, NULL);
    tb->row = XtVaCreateManagedWidget("toolbar", xmDrawingAreaWidgetClass, tb->container,
                                      XmNresizePolicy, XmRESIZE_NONE,
                                      XmNmarginWidth, 0,
                                      XmNmarginHeight, 0,
                                      XmNshadowThickness, 0,
                                      XmNtraversalOn, cat->keyboard_focus,
                                      XmNnavigationType,
                                      cat->keyboard_focus ? XmTAB_GROUP : XmNONE,
                                      XmNwidth, 16,
                                      XmNheight, 16,
                                      XmNtopAttachment, XmATTACH_FORM,
                                      XmNleftAttachment, XmATTACH_FORM,
                                      XmNrightAttachment, XmATTACH_FORM,
                                      XmNbottomAttachment, XmATTACH_WIDGET,
                                      XmNbottomWidget, tb->rule, NULL);
    XtAddCallback(tb->row, XmNresizeCallback, resize_cb, tb);
    XtAddEventHandler(tb->row, ExposureMask, False, row_expose_eh, tb);
    XtAddEventHandler(tb->row, ButtonPressMask, False, press_eh, tb);
    if (cat->keyboard_focus)
        XtAddEventHandler(tb->row, KeyPressMask, False, key_eh, tb);
    XtAddCallback(tb->container, XmNdestroyCallback, container_destroy_cb, tb);
    (void)_XmRegisterScaleChange(tb->container, toolbar_scale_cb, tb);

    tb->shell = parent;
    while (tb->shell && !XtIsShell(tb->shell))
        tb->shell = XtParent(tb->shell);
    if (tb->shell)
        XtAddEventHandler(tb->shell, FocusChangeMask, False, focus_eh, tb);

    tb->next = cat->instances;
    cat->instances = tb;

    _DtTbInstanceRebuild(tb);
    tb->shown = False;
    _DtTbInstanceApplyVisible(tb);
    return tb;
}

void
DtToolbarDestroy(DtToolbar tb)
{
    if (tb && tb->container && !tb->destroying)
        XtDestroyWidget(tb->container);
}

DtToolbarCatalog
DtToolbarGetCatalog(DtToolbar tb)
{
    return tb ? tb->cat : NULL;
}

XtPointer
DtToolbarGetInstanceData(DtToolbar tb)
{
    return tb ? tb->instance_data : NULL;
}

Widget
DtToolbarGetWidget(DtToolbar tb)
{
    return tb ? tb->container : NULL;
}
