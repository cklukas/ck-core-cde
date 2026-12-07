/*
 * Probe for check-toolbar-layout.py: a DtToolbar in a real Motif window.
 *
 * Builds a window like the converted applications have it (menu bar with
 * a View menu, a toolbar at the top of the work form, a work area that
 * follows it) and walks it through the instance behaviour, printing
 *
 *   <key> <value>
 *
 * lines for the driver to compare: metrics at scale 2, text fallback,
 * label modes, flexible spaces, overflow, hide/show with followers and a
 * constant shell size, SetState without callbacks, the coalesced update
 * procedure, persistence, reload, the context menu and the Customize
 * dialog's live changes, Cancel and OK, saves during an open Customize
 * session, the dialog outliving the window that opened it, disabled
 * buttons drawing their text, and catalogue destroy leaving no library
 * callbacks on application widgets.  Further: toggle and radio items drawn
 * by the library (push buttons, set look, labels aligned with push items),
 * labels-mode cells and spacing, coalesced settings writes, the main
 * window toolbar area (command window type, follower, created before
 * realize, no gap when hidden in a window that keeps its size), the
 * DtTOOLBAR_RESIZE_WINDOW policy, the Show Toolbar toggle with the
 * application's wording and the high-contrast states.
 *
 * With --demo MODE it shows the window for a screenshot and keeps running:
 * MODE is icons, labels, menu (context menu posted), customize (dialog
 * open), overflow (narrow window), contrast (high-contrast palette, a
 * hovered and a set button) or mainwindow (labels mode in an XmMainWindow
 * toolbar area above a follower).  With --exit-after-change it changes the
 * label mode and calls exit() at once: the settings must still reach the
 * file.
 *
 * Usage: check-toolbar-layout [--demo MODE | --exit-after-change]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/CascadeB.h>
#include <Xm/Container.h>
#include <Xm/Form.h>
#include <Xm/IconG.h>
#include <Xm/Label.h>
#include <Xm/MainW.h>
#include <Xm/PushB.h>
#include <Xm/ScrolledW.h>
#include <Xm/SeparatoG.h>
#include <Xm/RowColumn.h>
#include <Xm/ToggleB.h>
#include <Dt/Toolbar.h>

static XtAppContext app;
static Display *dpy;
static Widget toplevel, mainw, form, work, view_pane;
static DtToolbarCatalog cat;
static DtToolbar tb;
static int activations, updates;
static char conf_path[4096];

static void
settle(void)
{
    for (int round = 0; round < 30; ++round) {
        XSync(dpy, False);
        while (XtAppPending(app))
            XtAppProcessEvent(app, XtIMAll);
    }
}

static void
activate(DtToolbarCallbackStruct *cbs, XtPointer data)
{
    (void)data;
    activations++;
    if (getenv("PROBE_VERBOSE"))
        fprintf(stderr, "activate %s reason %d set %d\n", cbs->id, cbs->reason, cbs->set);
}

static void
update(DtToolbar t, XtPointer data)
{
    (void)t;
    (void)data;
    updates++;
}

static const DtToolbarItem items[] = {
    { "navBack", "Back", "Go back to the previous folder (Alt+Left)", "go-previous",
      "Navigation", DtTOOLBAR_PUSH, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "navForward", "Forward", "Go forward to the next folder (Alt+Right)", "go-next",
      "Navigation", DtTOOLBAR_PUSH, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "navUp", "Up", "Go to the folder that contains this one (Alt+Up)", "go-up",
      "Navigation", DtTOOLBAR_PUSH, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "newTab", "New Tab", "Open this folder in a new tab (Ctrl+T)", "tab-new",
      "Navigation", DtTOOLBAR_PUSH, NULL, DtTOOLBAR_IMPORTANT, activate, NULL, NULL, NULL,
      NULL },
    { "viewIcons", "Icons", "Show the items as icons", "probe-no-such-icon", "View",
      DtTOOLBAR_RADIO, "view", 0, activate, NULL, NULL, NULL, NULL },
    { "viewList", "List", "Show the items as a list", "view-list-details", "View",
      DtTOOLBAR_RADIO, "view", 0, activate, NULL, NULL, NULL, NULL },
    { "find", "Search", "Search this folder and its subfolders (Ctrl+F)", "edit-find",
      "Tools", DtTOOLBAR_PUSH, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "stop", "Stop", "Stop loading this folder", "process-stop", "Tools",
      DtTOOLBAR_PUSH, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "closeTab", "Close Tab", "Close the current tab (Ctrl+W)", "tab-close", "Tools",
      DtTOOLBAR_TOGGLE, NULL, 0, activate, NULL, NULL, NULL, NULL },
    { "closeWindow", "Close", "Close this window", "window-close", "Tools",
      DtTOOLBAR_PUSH, NULL, DtTOOLBAR_KEEP_VISIBLE, activate, NULL, NULL, NULL, NULL },
    { "bad id", "Bad", NULL, NULL, NULL, DtTOOLBAR_PUSH, NULL, 0, NULL, NULL, NULL, NULL,
      NULL },
};

static const char *const defaults[] = {
    "navBack", "navForward", "navUp", "separator", "newTab", "separator",
    "viewIcons", "viewList", "space", "find", "stop", "separator", "closeTab",
    "closeWindow", NULL
};

static Dimension
width_of(Widget w)
{
    Dimension v = 0;
    XtVaGetValues(w, XmNwidth, &v, NULL);
    return v;
}

static Dimension
height_of(Widget w)
{
    Dimension v = 0;
    XtVaGetValues(w, XmNheight, &v, NULL);
    return v;
}

static Position
x_of(Widget w)
{
    Position v = 0;
    XtVaGetValues(w, XmNx, &v, NULL);
    return v;
}

static Widget
row(void)
{
    return XtNameToWidget(DtToolbarGetWidget(tb), "toolbar");
}

static const char *
yesno(int v)
{
    return v ? "yes" : "no";
}

static char *
read_conf_raw(void)
{
    static char buf[8192];
    FILE *f = fopen(conf_path, "r");
    buf[0] = '\0';
    if (f) {
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = '\0';
        fclose(f);
    }
    return buf;
}

/* The settings file after pending (coalesced) writes. */
static char *
read_conf(void)
{
    DtToolbarCatalogFlush(cat);
    return read_conf_raw();
}

static Pixel
pixel_of(Widget w, const char *res)
{
    Pixel p = 0;
    XtVaGetValues(w, res, &p, NULL);
    return p;
}

/* Rows [top, bottom] of w's window that hold pixels other than its
 * background, ignoring a 4 px frame (shadows); -1 when nothing. */
static void
ink_rows(Widget w, int *top, int *bottom)
{
    Pixel bg = pixel_of(w, XmNbackground);
    Dimension wd = 0, ht = 0;
    XtVaGetValues(w, XmNwidth, &wd, XmNheight, &ht, NULL);
    *top = *bottom = -1;
    if (!XtIsRealized(w) || wd < 10 || ht < 10)
        return;
    XImage *im = XGetImage(dpy, XtWindow(w), 0, 0, wd, ht, AllPlanes, ZPixmap);
    if (!im)
        return;
    for (int y = 4; y < (int)ht - 4; y++)
        for (int x = 4; x < (int)wd - 4; x++)
            if (XGetPixel(im, x, y) != bg) {
                if (*top < 0)
                    *top = y;
                *bottom = y;
                break;
            }
    XDestroyImage(im);
}

static void
crossing(Widget w, int type)
{
    XEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.xcrossing.type = type;
    ev.xcrossing.display = dpy;
    ev.xcrossing.window = XtWindow(w);
    ev.xcrossing.mode = NotifyNormal;
    ev.xcrossing.detail = NotifyAncestor;
    ev.xcrossing.time = XtLastTimestampProcessed(dpy);
    XtDispatchEvent(&ev);
}

static void
build(void)
{
    Widget menubar = XmCreateMenuBar(mainw, "menuBar", NULL, 0);
    view_pane = XmCreatePulldownMenu(menubar, "viewMenu", NULL, 0);
    XmString s = XmStringCreateLocalized("View");
    XtVaCreateManagedWidget("view", xmCascadeButtonWidgetClass, menubar,
                            XmNsubMenuId, view_pane, XmNlabelString, s, NULL);
    XmStringFree(s);
    XtManageChild(menubar);

    cat = DtToolbarCatalogCreate(toplevel, "probe", "browser", "File Manager", items,
                                 XtNumber(items), defaults, 0);
    DtToolbarCreateMenuEntries(cat, view_pane,
                               DtTOOLBAR_MENU_SHOW_TOOLBAR | DtTOOLBAR_MENU_SHOW_LABELS
                               | DtTOOLBAR_MENU_CUSTOMIZE);

    form = XtVaCreateManagedWidget("workForm", xmFormWidgetClass, mainw, NULL);
    tb = DtToolbarCreate(cat, form, "toolbar", NULL, NULL, 0);
    s = XmStringCreateLocalized("Work area: the toolbar above is a DtToolbar");
    work = XtVaCreateManagedWidget("workArea", xmLabelWidgetClass, form,
                                   XmNlabelString, s,
                                   XmNleftAttachment, XmATTACH_FORM,
                                   XmNrightAttachment, XmATTACH_FORM,
                                   XmNbottomAttachment, XmATTACH_FORM, NULL);
    XmStringFree(s);
    DtToolbarAddFollower(tb, work, 0);
    DtToolbarSetUpdateProc(tb, update);
    XtVaSetValues(mainw, XmNmenuBar, menubar, XmNworkWindow, form, NULL);
}

static void
press3(Widget w)
{
    XEvent ev;
    Position rx = 0, ry = 0;
    memset(&ev, 0, sizeof(ev));
    XtTranslateCoords(w, 4, 4, &rx, &ry);
    ev.xbutton.type = ButtonPress;
    ev.xbutton.display = dpy;
    ev.xbutton.window = XtWindow(w);
    ev.xbutton.button = Button3;
    ev.xbutton.x = 4;
    ev.xbutton.y = 4;
    ev.xbutton.x_root = rx;
    ev.xbutton.y_root = ry;
    ev.xbutton.time = XtLastTimestampProcessed(dpy);
    ev.xbutton.same_screen = True;
    XtDispatchEvent(&ev);
}

static Widget
popup_child(const char *path)
{
    return XtNameToWidget(row(), path);
}

static Widget
dialog_child(const char *name)
{
    char path[256];
    snprintf(path, sizeof(path), "*customizeToolbarDialog*%s", name);
    return XtNameToWidget(toplevel, path);
}

static void
press(Widget w)
{
    XmPushButtonCallbackStruct cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.reason = XmCR_ACTIVATE;
    XtCallCallbacks(w, XmNactivateCallback, &cbs);
}

/* The n-th managed item gadget of a container (the container has
 * internal children of its own). */
static Widget
nth_item(Widget list, int n)
{
    WidgetList kids = NULL;
    Cardinal nk = 0;
    XtVaGetValues(list, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
    for (Cardinal i = 0; i < nk; i++)
        if (XmIsIconGadget(kids[i]) && XtIsManaged(kids[i]) && n-- == 0)
            return kids[i];
    return NULL;
}

static void
container_select(Widget list, Widget item)
{
    XmContainerSelectCallbackStruct cbs;
    Widget sel[1] = { item };
    memset(&cbs, 0, sizeof(cbs));
    cbs.reason = XmCR_SINGLE_SELECT;
    cbs.selected_items = sel;
    cbs.selected_item_count = 1;
    XtVaSetValues(list, XmNselectedObjects, sel, XmNselectedObjectCount, 1, NULL);
    XtCallCallbacks(list, XmNselectionCallback, &cbs);
}

/* Pixels of w's window in rows [y0, y1) that differ from its background:
 * proves that a label was actually drawn. */
static int
ink_pixels(Widget w, double from, double to)
{
    Pixel bg = 0;
    XtVaGetValues(w, XmNbackground, &bg, NULL);
    Dimension wd = width_of(w), ht = height_of(w);
    int y0 = (int)(ht * from), y1 = (int)(ht * to);
    if (!XtIsRealized(w) || wd < 8 || y1 <= y0)
        return -1;
    XImage *im = XGetImage(dpy, XtWindow(w), 0, y0, wd, (unsigned)(y1 - y0),
                           AllPlanes, ZPixmap);
    if (!im)
        return -1;
    int n = 0;
    /* Skip a 4 px frame so shadows never count as text. */
    for (int y = 4; y < y1 - y0 - 4 && y < im->height; y++)
        for (int x = 4; x < (int)wd - 4; x++)
            if (XGetPixel(im, x, y) != bg)
                n++;
    XDestroyImage(im);
    return n;
}

static int app_destroy_calls;

static void
app_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)client;
    (void)call;
    app_destroy_calls++;
}

static int
layout_is(const char *want)
{
    Cardinal n = 0;
    const char *const *ids = DtToolbarCatalogGetLayout(cat, &n);
    char buf[2048] = "";
    for (Cardinal i = 0; i < n; i++) {
        if (i)
            strcat(buf, ",");
        strcat(buf, ids[i]);
    }
    if (strcmp(buf, want) != 0) {
        printf("# layout %s\n", buf);
        return 0;
    }
    return 1;
}

static Position
y_of(Widget w)
{
    Position v = 0;
    XtVaGetValues(w, XmNy, &v, NULL);
    return v;
}

static const char *const mw_layout[] = { "navBack", "navForward", "navUp", "separator",
                                         "viewIcons", "viewList", "closeTab", NULL };

/* A window like dtfile's: an XmMainWindow whose toolbar area holds the
 * toolbar and, below it, the old command area as a follower, all created
 * before the shell is realized. */
static Widget mw_shell, mw_main, mw_area, mw_header, mw_work;
static DtToolbarCatalog mw_cat;
static DtToolbar mw_tb;

static void
build_mainwindow(Boolean labels)
{
    mw_shell = XtVaAppCreateShell("mainwin", "Probe", topLevelShellWidgetClass, dpy,
                                  XmNwidth, 1200, XmNheight, 500,
                                  XmNallowShellResize, True,
                                  XmNtitle, "DtToolbar in a main window", NULL);
    mw_main = XtVaCreateManagedWidget("main", xmMainWindowWidgetClass, mw_shell, NULL);
    mw_cat = DtToolbarCatalogCreate(toplevel, "probe", "mainwin", "Main Window", items,
                                    XtNumber(items) - 1, mw_layout,
                                    DtTOOLBAR_NO_PERSIST
                                    | (labels ? DtTOOLBAR_LABELS_BY_DEFAULT : 0));
    mw_area = DtToolbarCreateMainWindowArea(mw_main);
    XmString s = XmStringCreateLocalized("Header: the command area that follows the toolbar");
    mw_header = XtVaCreateManagedWidget("header", xmLabelWidgetClass, mw_area,
                                        XmNlabelString, s,
                                        XmNalignment, XmALIGNMENT_BEGINNING,
                                        XmNleftAttachment, XmATTACH_FORM,
                                        XmNrightAttachment, XmATTACH_FORM, NULL);
    XmStringFree(s);
    s = XmStringCreateLocalized("Work window");
    mw_work = XtVaCreateManagedWidget("work", xmLabelWidgetClass, mw_main,
                                      XmNlabelString, s,
                                      XmNscrolledWindowChildType, XmWORK_AREA, NULL);
    XmStringFree(s);
    mw_tb = DtToolbarCreate(mw_cat, mw_area, "toolbar", NULL, NULL, 0);
    DtToolbarAddFollower(mw_tb, mw_header, 0);
    DtToolbarSetState(mw_tb, "viewList", True);
    DtToolbarSetState(mw_tb, "closeTab", True);
    XtRealizeWidget(mw_shell);
    settle();
}

static void
mainwindow_checks(void)
{
    build_mainwindow(False);
    unsigned char type = 0;
    Widget cw = NULL, c = DtToolbarGetWidget(mw_tb);
    XtVaGetValues(mw_area, XmNscrolledWindowChildType, &type, NULL);
    XtVaGetValues(mw_main, XmNcommandWindow, &cw, NULL);
    Dimension hh = height_of(mw_header), sh = height_of(mw_shell);
    Position wy = y_of(mw_work);
    printf("mw_area %s %s %s\n", yesno(type == XmCOMMAND_WINDOW && cw == mw_area),
           yesno(height_of(c) == 74),
           yesno(height_of(mw_area) == 74 + hh && y_of(mw_header) == 74));

    /* The window keeps its size: the work window takes the difference and
     * no gap is left where the toolbar was. */
    DtToolbarCatalogSetVisible(mw_cat, False);
    settle();
    printf("mw_hidden %s %s %s\n", yesno(height_of(mw_area) == hh && y_of(mw_header) == 0),
           yesno(wy - y_of(mw_work) == 74), yesno(height_of(mw_shell) == sh));
    DtToolbarCatalogSetVisible(mw_cat, True);
    settle();
    printf("mw_shown %s %s %s\n", yesno(height_of(mw_area) == 74 + hh),
           yesno(y_of(mw_work) == wy), yesno(height_of(mw_shell) == sh));
    DtToolbarCatalogSetLabelMode(mw_cat, DtTOOLBAR_ICONS_AND_LABELS);
    settle();
    Widget mw_row = XtNameToWidget(c, "toolbar");
    Widget mw_btn = DtToolbarGetItemWidget(mw_tb, "viewList");
    printf("mw_labels %s %s\n",
           yesno(height_of(c) > 74 && height_of(mw_area) == height_of(c) + hh
                 && y_of(mw_header) == height_of(c)
                 && mw_row && height_of(mw_row) == height_of(c) - 2
                 && mw_btn && height_of(mw_row) >= height_of(mw_btn)),
           yesno(height_of(mw_shell) == sh));
    DtToolbarCatalogSetLabelMode(mw_cat, DtTOOLBAR_ICONS_ONLY);
    settle();

    /* DtTOOLBAR_RESIZE_WINDOW: the window shrinks and grows instead and
     * the work window keeps its size. */
    DtToolbarSetWindowPolicy(mw_tb, DtTOOLBAR_RESIZE_WINDOW);
    sh = height_of(mw_shell);
    Dimension wh = height_of(mw_work);
    DtToolbarCatalogSetVisible(mw_cat, False);
    settle();
    int shrank = height_of(mw_shell) == sh - 74 && height_of(mw_work) == wh;
    DtToolbarCatalogSetVisible(mw_cat, True);
    settle();
    printf("resize_policy %s %s\n", yesno(shrank),
           yesno(height_of(mw_shell) == sh && height_of(mw_work) == wh));

    /* The Show Toolbar toggle with the application's wording. */
    {
        Widget pane = XmCreatePulldownMenu(XtParent(view_pane), "termOptions", NULL, 0);
        Widget t = DtToolbarCreateShowToggle(mw_cat, pane, "toolbarToggle", "Toolbar", "o");
        Widget d = DtToolbarCreateShowToggle(mw_cat, pane, NULL, NULL, NULL);
        XmString l1 = NULL, l2 = NULL;
        KeySym m1 = 0, m2 = 0;
        XtVaGetValues(t, XmNlabelString, &l1, XmNmnemonic, &m1, NULL);
        XtVaGetValues(d, XmNlabelString, &l2, XmNmnemonic, &m2, NULL);
        char *s1 = (char *)XmStringUnparse(l1, NULL, XmCHARSET_TEXT, XmCHARSET_TEXT, NULL, 0,
                                           XmOUTPUT_ALL);
        char *s2 = (char *)XmStringUnparse(l2, NULL, XmCHARSET_TEXT, XmCHARSET_TEXT, NULL, 0,
                                           XmOUTPUT_ALL);
        printf("show_toggle_wording %s %s\n",
               yesno(strcmp(XtName(t), "toolbarToggle") == 0 && s1
                     && strcmp(s1, "Toolbar") == 0 && m1 == 'o'
                     && XmToggleButtonGetState(t)),
               yesno(strcmp(XtName(d), "showToolbar") == 0 && s2
                     && strcmp(s2, "Show Toolbar") == 0 && m2 == 'T'));
        XtFree(s1);
        XtFree(s2);
        XmStringFree(l1);
        XmStringFree(l2);
        XtDestroyWidget(pane);
    }
    XtDestroyWidget(mw_shell);
    DtToolbarCatalogDestroy(mw_cat);
    settle();
}

/* High-contrast palette (white on black): hover, set, pressed and focus
 * must each be clearly visible. */
static void
contrast_checks(void)
{
    XrmDatabase db = XtDatabase(dpy);
    XrmPutLineResource(&db, "hc*background: #000000");
    XrmPutLineResource(&db, "hc*foreground: #ffffff");
    XrmPutLineResource(&db, "probe.toolbar.hc.keyboardFocus: True");
    Widget hs = XtVaAppCreateShell("hc", "Probe", topLevelShellWidgetClass, dpy,
                                   XmNwidth, 1200, XmNheight, 200, NULL);
    Widget hf = XtVaCreateManagedWidget("form", xmFormWidgetClass, hs, NULL);
    DtToolbarCatalog hcat = DtToolbarCatalogCreate(toplevel, "probe", "hc", "Contrast", items,
                                                   XtNumber(items) - 1, mw_layout,
                                                   DtTOOLBAR_NO_PERSIST);
    DtToolbar htb = DtToolbarCreate(hcat, hf, "toolbar", NULL, NULL, 0);
    XtRealizeWidget(hs);
    settle();
    DtToolbarSetState(htb, "closeTab", True);
    settle();
    Widget hrow = XtNameToWidget(DtToolbarGetWidget(htb), "toolbar");
    Widget b = DtToolbarGetItemWidget(htb, "navBack");
    Widget t = DtToolbarGetItemWidget(htb, "closeTab");
    Pixel bg = pixel_of(hrow, XmNbackground), fg = pixel_of(hrow, XmNforeground);
    int rest = pixel_of(b, XmNtopShadowColor) == bg && pixel_of(b, XmNbottomShadowColor) == bg;
    crossing(b, EnterNotify);
    int hover = pixel_of(b, XmNtopShadowColor) == fg && pixel_of(b, XmNbottomShadowColor) == fg;
    crossing(b, LeaveNotify);
    hover &= pixel_of(b, XmNtopShadowColor) == bg;
    Pixel fill = pixel_of(t, XmNbackground), arm = pixel_of(b, XmNarmColor);
    int set = pixel_of(t, XmNtopShadowColor) == fg && pixel_of(t, XmNbottomShadowColor) == fg
        && fill != bg && fill != fg;
    int pressed = arm != bg && arm != fg && arm != fill;
    Dimension hl = 0;
    XtVaGetValues(b, XmNhighlightThickness, &hl, NULL);
    int focus = hl >= 2 && pixel_of(b, XmNhighlightColor) == fg;
    int dimmed = pixel_of(b, XmNinsensitiveForeground) != bg;
    printf("contrast %s %s %s %s %s %s\n", yesno(rest), yesno(hover), yesno(set),
           yesno(pressed), yesno(focus), yesno(dimmed));
    /* The focus ring comes out of the margin: the button keeps its size. */
    printf("contrast_size %dx%d\n", width_of(b), height_of(b));
    XtDestroyWidget(hs);
    DtToolbarCatalogDestroy(hcat);
    settle();
}

static void
run_checks(void)
{
    Widget back = DtToolbarGetItemWidget(tb, "navBack");
    printf("button %dx%d\n", width_of(back), height_of(back));
    printf("row_h %d\n", height_of(row()));
    printf("container_h %d\n", height_of(DtToolbarGetWidget(tb)));
    unsigned char lt = 0;
    XtVaGetValues(DtToolbarGetItemWidget(tb, "viewIcons"), XmNlabelType, &lt, NULL);
    printf("fallback_string %s\n", yesno(lt == XmSTRING));
    XtVaGetValues(DtToolbarGetItemWidget(tb, "newTab"), XmNlabelType, &lt, NULL);
    printf("important_beside %s\n",
           yesno(lt == XmPIXMAP_AND_STRING
                 && width_of(DtToolbarGetItemWidget(tb, "newTab")) > height_of(back)));
    Dimension h = height_of(back);
    int same = 1;
    const char *ids[] = { "navForward", "navUp", "newTab", "viewIcons", "find", "closeTab" };
    for (size_t i = 0; i < XtNumber(ids); i++)
        same &= height_of(DtToolbarGetItemWidget(tb, ids[i])) == h;
    printf("uniform_height %s\n", yesno(same));
    Widget last = DtToolbarGetItemWidget(tb, "closeWindow");
    printf("right_aligned %s\n",
           yesno(x_of(last) + width_of(last) + 8 == width_of(row())));
    Widget l = DtToolbarGetItemWidget(tb, "viewList"), f = DtToolbarGetItemWidget(tb, "find");
    printf("space_fills %s\n", yesno(x_of(f) - (x_of(l) + width_of(l)) > 100));

    /* SetState never calls the activate procedure; radio stays exclusive. */
    activations = 0;
    DtToolbarSetState(tb, "viewIcons", True);
    DtToolbarSetState(tb, "closeTab", True);
    DtToolbarSetState(tb, "viewList", True);
    settle();
    printf("setstate_callbacks %d\n", activations);
    printf("radio %d%d\n", DtToolbarGetState(tb, "viewIcons"),
           DtToolbarGetState(tb, "viewList"));
    /* Toggle and radio items are push buttons whose set state the library
     * draws: sunken (shadows swapped) and filled with the select colour. */
    {
        Widget ct = DtToolbarGetItemWidget(tb, "closeTab");
        Widget vl = DtToolbarGetItemWidget(tb, "viewList");
        Widget vi = DtToolbarGetItemWidget(tb, "viewIcons");
        Pixel rbg = pixel_of(row(), XmNbackground);
        printf("toggle_class %s\n", yesno(XmIsPushButton(ct) && XmIsPushButton(vl)));
        int set_look = pixel_of(ct, XmNbackground) != rbg
            && pixel_of(ct, XmNtopShadowColor) == pixel_of(row(), XmNbottomShadowColor)
            && pixel_of(vl, XmNbackground) == pixel_of(ct, XmNbackground)
            && pixel_of(vi, XmNbackground) == rbg;
        DtToolbarSetState(tb, "closeTab", False);
        settle();
        int unset_look = pixel_of(ct, XmNbackground) == rbg;
        DtToolbarSetState(tb, "closeTab", True);
        settle();
        printf("toggle_look %s %s\n", yesno(set_look), yesno(unset_look));
    }
    DtToolbarSetSensitive(tb, "stop", False);
    printf("insensitive %s\n", yesno(!XtIsSensitive(DtToolbarGetItemWidget(tb, "stop"))
                                     && !DtToolbarGetSensitive(tb, "stop")));
    /* A disabled text-fallback button still draws its label (the flat look
     * must not paint insensitive text in the background colour). */
    {
        Widget vi = DtToolbarGetItemWidget(tb, "viewIcons");
        int on = ink_pixels(vi, 0.0, 1.0);
        DtToolbarSetSensitive(tb, "viewIcons", False);
        settle();
        int off = ink_pixels(vi, 0.0, 1.0);
        DtToolbarSetSensitive(tb, "viewIcons", True);
        settle();
        if (getenv("PROBE_VERBOSE"))
            fprintf(stderr, "ink string sensitive %d insensitive %d\n", on, off);
        printf("insensitive_text %s\n", yesno(on > 20 && off > 20));
    }
    /* A user click on a radio item reports VALUE_CHANGED once. */
    press(DtToolbarGetItemWidget(tb, "viewIcons"));
    settle();
    /* Clicking the item that is already set changes nothing. */
    press(DtToolbarGetItemWidget(tb, "viewIcons"));
    settle();
    printf("radio_click %d %d%d\n", activations, DtToolbarGetState(tb, "viewIcons"),
           DtToolbarGetState(tb, "viewList"));
    /* A click flips a toggle item and reports the new state. */
    {
        int before = activations;
        press(DtToolbarGetItemWidget(tb, "closeTab"));
        settle();
        int off = !DtToolbarGetState(tb, "closeTab");
        press(DtToolbarGetItemWidget(tb, "closeTab"));
        settle();
        printf("toggle_click %s %d\n", yesno(off && DtToolbarGetState(tb, "closeTab")),
               activations - before);
    }

    /* Update procedure is coalesced. */
    settle();
    updates = 0;
    for (int i = 0; i < 5; i++)
        DtToolbarRequestUpdate(tb);
    settle();
    printf("update_calls %d\n", updates);

    /* Hide and show: followers move, the shell keeps its size. */
    Dimension sw = width_of(toplevel), sh = height_of(toplevel);
    Dimension wh = height_of(work);
    DtToolbarCatalogSetVisible(cat, False);
    settle();
    unsigned char att = 0;
    XtVaGetValues(work, XmNtopAttachment, &att, NULL);
    Widget showToolbar = XtNameToWidget(view_pane, "showToolbar");
    printf("hidden %s %s %s %s\n", yesno(!XtIsManaged(DtToolbarGetWidget(tb))),
           yesno(att == XmATTACH_FORM), yesno(height_of(work) > wh),
           yesno(!XmToggleButtonGetState(showToolbar)));
    printf("hide_shell_same %s\n", yesno(width_of(toplevel) == sw && height_of(toplevel) == sh));
    /* The change applies at once; the file is written once changes settle. */
    printf("save_deferred %s\n", yesno(strstr(read_conf_raw(), "visible = false") == NULL));
    printf("conf_visible_false %s\n", yesno(strstr(read_conf(), "visible = false") != NULL));
    DtToolbarCatalogSetVisible(cat, True);
    settle();
    Widget top = NULL;
    XtVaGetValues(work, XmNtopAttachment, &att, XmNtopWidget, &top, NULL);
    printf("shown %s %s %s\n", yesno(XtIsManaged(DtToolbarGetWidget(tb))),
           yesno(att == XmATTACH_WIDGET && top == DtToolbarGetWidget(tb)),
           yesno(XmToggleButtonGetState(showToolbar)));
    printf("show_shell_same %s\n", yesno(width_of(toplevel) == sw && height_of(toplevel) == sh));
    printf("work_restored %s\n", yesno(height_of(work) == wh));

    /* Labels mode. */
    DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_AND_LABELS);
    settle();
    back = DtToolbarGetItemWidget(tb, "navBack");
    XtVaGetValues(back, XmNlabelType, &lt, NULL);
    h = height_of(back);
    same = 1;
    for (size_t i = 0; i < XtNumber(ids); i++)
        same &= height_of(DtToolbarGetItemWidget(tb, ids[i])) == h;
    printf("labels %s %s %s %s\n", yesno(lt == XmPIXMAP_AND_STRING),
           yesno(width_of(back) >= 77), yesno(h > 60), yesno(same));
    printf("conf_labels_true %s\n", yesno(strstr(read_conf(), "labels = true") != NULL));
    printf("state_kept %s\n", yesno(DtToolbarGetState(tb, "closeTab")
                                    && pixel_of(DtToolbarGetItemWidget(tb, "closeTab"),
                                                XmNbackground)
                                       != pixel_of(row(), XmNbackground)
                                    && !XtIsSensitive(DtToolbarGetItemWidget(tb, "stop"))));
    /* A set toggle draws its label where a push button does (CK Core
     * Motif's XmToggleButton drew icon and label about 12 px lower and
     * clipped the label). */
    {
        int pt_ = 0, pb = 0, tt = 0, tbm = 0;
        ink_rows(DtToolbarGetItemWidget(tb, "find"), &pt_, &pb);
        ink_rows(DtToolbarGetItemWidget(tb, "closeTab"), &tt, &tbm);
        if (getenv("PROBE_VERBOSE"))
            fprintf(stderr, "ink rows push %d..%d toggle %d..%d height %d\n", pt_, pb, tt,
                    tbm, height_of(DtToolbarGetItemWidget(tb, "find")));
        /* The label is the lowest ink: same baseline, inside the margin.
         * (The icons differ, so their top rows may.) */
        int h = height_of(DtToolbarGetItemWidget(tb, "find"));
        printf("labels_toggle_aligned %s\n",
               yesno(pt_ > 0 && tt > 0 && abs(pb - tbm) <= 1 && tbm < h - 6));
    }
    /* Labelled items are cells at least two icons wide, in 16 px steps,
     * with an 8 px gap: labels never run together. */
    {
        const char *seq[] = { "navBack", "navForward", "navUp" };
        int ok = 1;
        for (size_t i = 0; i < XtNumber(seq); i++) {
            Widget a = DtToolbarGetItemWidget(tb, seq[i]);
            ok &= width_of(a) >= 96 && width_of(a) % 16 == 0;
            if (i + 1 < XtNumber(seq)) {
                Widget b = DtToolbarGetItemWidget(tb, seq[i + 1]);
                ok &= x_of(b) - (x_of(a) + width_of(a)) == 8;
            }
        }
        printf("labels_cells %s\n", yesno(ok));
    }
    /* A disabled icon-and-label button draws its label under the icon. */
    {
        DtToolbarSetSensitive(tb, "navForward", False);
        settle();
        int ink = ink_pixels(DtToolbarGetItemWidget(tb, "navForward"), 0.7, 1.0);
        DtToolbarSetSensitive(tb, "navForward", True);
        settle();
        int ink_on = ink_pixels(DtToolbarGetItemWidget(tb, "navForward"), 0.7, 1.0);
        if (getenv("PROBE_VERBOSE"))
            fprintf(stderr, "ink label insensitive %d sensitive %d\n", ink, ink_on);
        printf("insensitive_label %s\n", yesno(ink > 20 && ink_on > 20));
    }
    DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_ONLY);
    settle();

    /* Overflow: a narrow window keeps KEEP_VISIBLE items. */
    XtVaSetValues(toplevel, XmNwidth, 560, NULL);
    settle();
    Widget ov = XtNameToWidget(row(), "toolbarOverflow");
    printf("overflow %s %s %s\n", yesno(ov && XtIsManaged(ov)),
           yesno(DtToolbarGetItemWidget(tb, "closeWindow") != NULL),
           yesno(DtToolbarGetItemWidget(tb, "closeTab") == NULL));
    XtVaSetValues(toplevel, XmNwidth, sw, NULL);
    settle();
    printf("overflow_gone %s\n", yesno(!XtIsManaged(ov) && DtToolbarGetItemWidget(tb, "closeTab")));

    /* Context menu: Remove "Up" from Toolbar. */
    press3(DtToolbarGetItemWidget(tb, "navUp"));
    settle();
    Widget remove = popup_child("*toolbarPopup*removeItem");
    XmString label = NULL;
    char *text = NULL;
    if (remove) {
        XtVaGetValues(remove, XmNlabelString, &label, NULL);
        text = (char *)XmStringUnparse(label, NULL, XmCHARSET_TEXT, XmCHARSET_TEXT, NULL, 0,
                                       XmOUTPUT_ALL);
    }
    printf("popup_remove_label %s\n", text ? text : "(none)");
    XtFree(text);
    if (label)
        XmStringFree(label);
    if (remove)
        press(remove);
    Widget popup = popup_child("*toolbarPopup");
    if (popup)
        XtUnmanageChild(popup);
    settle();
    printf("removed %s %s\n", yesno(DtToolbarGetItemWidget(tb, "navUp") == NULL),
           yesno(strstr(read_conf(), "items = navBack, navForward, separator, newTab") != NULL));

    /* Customize: changes apply live; Cancel restores; OK keeps. */
    DtToolbarPostCustomize(cat, row());
    settle();
    Widget cur = dialog_child("currentList");
    container_select(cur, nth_item(cur, 0));
    press(dialog_child("removeButton"));
    settle();
    printf("customize_live %s\n", yesno(DtToolbarGetItemWidget(tb, "navBack") == NULL));
    press(dialog_child("restoreDefaultsButton"));
    settle();
    /* Uncommitted: the file still holds the layout the session began with. */
    printf("customize_restore %s %s\n", yesno(DtToolbarGetItemWidget(tb, "navUp") != NULL),
           yesno(strstr(read_conf(), "items = navBack, navForward, separator") != NULL));
    press(dialog_child("cancelButton"));
    settle();
    printf("customize_cancel %s %s %s\n",
           yesno(DtToolbarGetItemWidget(tb, "navUp") == NULL
                 && DtToolbarGetItemWidget(tb, "navBack") != NULL),
           yesno(strstr(read_conf(), "items = navBack, navForward, separator") != NULL),
           yesno(DtToolbarCatalogHasUserLayout(cat)));
    DtToolbarPostCustomize(cat, row());
    settle();
    Widget avail = dialog_child("availableList");
    Widget upItem = XtNameToWidget(avail, "navUp");
    cur = dialog_child("currentList");
    container_select(cur, nth_item(cur, 1));
    container_select(avail, upItem);
    press(dialog_child("addButton"));
    XmToggleButtonSetState(dialog_child("showLabelsToggle"), True, True);
    settle();
    printf("customize_add %s %s\n",
           yesno(layout_is("navBack,navForward,navUp,separator,newTab,separator,viewIcons,"
                           "viewList,space,find,stop,separator,closeTab,closeWindow")),
           yesno(DtToolbarCatalogGetLabelMode(cat) == DtTOOLBAR_ICONS_AND_LABELS));
    press(dialog_child("okButton"));
    settle();
    printf("customize_ok %s %s\n", yesno(strstr(read_conf(), "labels = true") != NULL),
           yesno(strstr(read_conf(), "navForward, navUp, separator") != NULL));

    /* A save from outside the dialog during a session (View > Show Toolbar
     * in any window) writes the session's snapshot, not its live edits;
     * Cancel then leaves memory and file in step. */
    DtToolbarPostCustomize(cat, row());
    settle();
    cur = dialog_child("currentList");
    container_select(cur, nth_item(cur, 0));
    press(dialog_child("removeButton"));
    settle();
    DtToolbarCatalogSetVisible(cat, False);
    settle();
    printf("session_save %s %s %s\n", yesno(DtToolbarGetItemWidget(tb, "navBack") == NULL),
           yesno(strstr(read_conf(), "items = navBack, navForward, navUp") != NULL),
           yesno(strstr(read_conf(), "visible = false") != NULL));
    DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_ONLY);   /* outside commit */
    press(dialog_child("cancelButton"));
    settle();
    printf("session_cancel %s %s %s\n",
           yesno(layout_is("navBack,navForward,navUp,separator,newTab,separator,viewIcons,"
                           "viewList,space,find,stop,separator,closeTab,closeWindow")),
           yesno(strstr(read_conf(), "items = navBack, navForward, navUp") != NULL
                 && strstr(read_conf(), "visible = false") != NULL),
           yesno(DtToolbarCatalogGetLabelMode(cat) == DtTOOLBAR_ICONS_ONLY
                 && strstr(read_conf(), "labels = false") != NULL));
    DtToolbarCatalogSetVisible(cat, True);
    settle();

    /* The dialog belongs to the catalogue's application shell: closing the
     * second window that opened it keeps it (and its session) alive. */
    {
        Widget shell2 = XtVaAppCreateShell("probe2", "Probe", topLevelShellWidgetClass, dpy,
                                           XmNwidth, 900, XmNheight, 300, NULL);
        Widget form2 = XtVaCreateManagedWidget("form2", xmFormWidgetClass, shell2, NULL);
        DtToolbar tb2 = DtToolbarCreate(cat, form2, "toolbar", NULL, NULL, 0);
        XtRealizeWidget(shell2);
        settle();
        DtToolbarPostCustomize(cat, XtNameToWidget(DtToolbarGetWidget(tb2), "toolbar"));
        settle();
        cur = dialog_child("currentList");
        container_select(cur, nth_item(cur, 0));
        press(dialog_child("removeButton"));
        settle();
        XtDestroyWidget(shell2);
        settle();
        Widget dlg = XtNameToWidget(toplevel, "*customizeToolbarDialog");
        printf("dialog_survives %s %s\n", yesno(dlg && XtIsManaged(dlg)),
               yesno(DtToolbarGetItemWidget(tb, "navBack") == NULL));
        /* Destroyed while its session is open: treated as Cancel. */
        if (dlg)
            XtDestroyWidget(XtParent(dlg));
        settle();
        printf("dialog_destroy_cancels %s %s\n",
               yesno(DtToolbarGetItemWidget(tb, "navBack") != NULL),
               yesno(strstr(read_conf(), "items = navBack, navForward, navUp") != NULL));
    }

    /* Catalogue destroy removes only the library's callbacks from the
     * application's pulldown and menu entries. */
    {
        Widget pane2 = XmCreatePulldownMenu(XtParent(view_pane), "otherMenu", NULL, 0);
        DtToolbarCatalog other = DtToolbarCatalogCreate(toplevel, "probe", "other", "Other",
                                                        items, 3, NULL, DtTOOLBAR_NO_PERSIST);
        Widget entry = DtToolbarCreateMenuEntries(other, pane2,
                                                  DtTOOLBAR_MENU_SHOW_TOOLBAR
                                                  | DtTOOLBAR_MENU_CUSTOMIZE);
        DtToolbarCreateShowToggle(other, pane2, "again", NULL, NULL);  /* same pane twice */
        XtAddCallback(entry, XmNdestroyCallback, app_destroy_cb, NULL);
        DtToolbarCatalogDestroy(other);
        settle();
        printf("catalog_destroy %s %d\n",
               yesno(XtHasCallbacks(pane2, XmNmapCallback) != XtCallbackHasSome),
               app_destroy_calls);
        XtDestroyWidget(pane2);
        settle();
    }

    /* Another process changes the file; the catalogue follows. */
    FILE *fp = fopen(conf_path, "w");
    fprintf(fp, "version = 1\n# edited elsewhere\n[browser]\nlabels = false\n"
                "items = navBack, futureItem, space, find\n");
    fclose(fp);
    DtToolbarCatalogReload(cat);
    settle();
    printf("reload %s %s\n", yesno(DtToolbarCatalogGetLabelMode(cat) == DtTOOLBAR_ICONS_ONLY),
           yesno(DtToolbarGetItemWidget(tb, "navForward") == NULL
                 && DtToolbarGetItemWidget(tb, "find") != NULL));
    DtToolbarCatalogSetLayout(cat, (const char *const[]){ "find", "navBack" }, 2);
    printf("unknown_kept %s\n", yesno(strstr(read_conf(), "items = find, navBack, futureItem")
                                      != NULL && strstr(read_conf(), "# edited elsewhere")));
    DtToolbarCatalogSetLayout(cat, NULL, 0);
    printf("defaults_back %s\n", yesno(!DtToolbarCatalogHasUserLayout(cat)
                                       && !strstr(read_conf(), "items =")));
    DtToolbarCatalogSetItemAvailable(cat, "stop", False);
    settle();
    printf("unavailable %s\n", yesno(DtToolbarGetItemWidget(tb, "stop") == NULL
                                     && layout_is("navBack,navForward,navUp,separator,newTab,"
                                                  "separator,viewIcons,viewList,space,find,"
                                                  "stop,separator,closeTab,closeWindow")));
    DtToolbarCatalogSetItemAvailable(cat, "stop", True);

    mainwindow_checks();
    contrast_checks();

    /* Destroying the window releases the instance. */
    DtToolbarDestroy(tb);
    settle();
    printf("destroyed ok\n");
}

int
main(int argc, char **argv)
{
    const char *demo = NULL;
    int one = 1, exit_test = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--demo") == 0 && i + 1 < argc)
            demo = argv[++i];
        else if (strcmp(argv[i], "--exit-after-change") == 0)
            exit_test = 1;
    }
    const char *home = getenv("HOME");
    snprintf(conf_path, sizeof(conf_path), "%s/.dt/toolbars/probe.conf", home ? home : ".");

    XtToolkitInitialize();
    app = XtCreateApplicationContext();
    dpy = XtOpenDisplay(app, NULL, "probe", "Probe", NULL, 0, &one, argv);
    if (!dpy) {
        fprintf(stderr, "cannot open display\n");
        return 2;
    }
    if (demo && strcmp(demo, "contrast") == 0) {
        XrmDatabase db = XtDatabase(dpy);
        XrmPutLineResource(&db, "*background: #000000");
        XrmPutLineResource(&db, "*foreground: #ffffff");
        XrmPutLineResource(&db, "probe.toolbar.browser.keyboardFocus: True");
    }
    toplevel = XtVaAppCreateShell("probe", "Probe", applicationShellWidgetClass, dpy,
                                  XmNwidth, demo ? 1500 : 1700, XmNheight, 520,
                                  XmNtitle, "DtToolbar probe", NULL);
    mainw = XtVaCreateManagedWidget("main", xmMainWindowWidgetClass, toplevel, NULL);
    build();
    XtRealizeWidget(toplevel);
    settle();

    if (exit_test) {
        /* exit() right after a change: the pending write must happen. */
        DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_AND_LABELS);
        printf("exit_pending %s\n", yesno(strstr(read_conf_raw(), "labels = true") == NULL));
        fflush(stdout);
        exit(0);
    }
    if (!demo) {
        run_checks();
        return 0;
    }
    if (strcmp(demo, "mainwindow") == 0) {
        build_mainwindow(True);
        XtAppMainLoop(app);
        return 0;
    }
    DtToolbarSetState(tb, "viewIcons", True);
    DtToolbarSetSensitive(tb, "navForward", False);
    if (strcmp(demo, "labels") == 0)
        DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_AND_LABELS);
    else
        DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_ONLY);
    if (strcmp(demo, "overflow") == 0)
        XtVaSetValues(toplevel, XmNwidth, 700, NULL);
    settle();
    if (strcmp(demo, "menu") == 0)
        press3(DtToolbarGetItemWidget(tb, "navUp"));
    if (strcmp(demo, "contrast") == 0) {
        /* A session palette may override the resources above: give the
         * row the white-on-black palette directly and rebuild. */
        Pixel black = BlackPixelOfScreen(XtScreen(toplevel));
        Pixel white = WhitePixelOfScreen(XtScreen(toplevel));
        XtVaSetValues(DtToolbarGetWidget(tb), XmNbackground, black, NULL);
        XtVaSetValues(row(), XmNbackground, black, XmNforeground, white,
                      XmNtopShadowColor, white, XmNbottomShadowColor, white, NULL);
        DtToolbarRescale(tb);
        settle();
        DtToolbarSetState(tb, "closeTab", True);
        crossing(DtToolbarGetItemWidget(tb, "find"), EnterNotify);
        XmProcessTraversal(DtToolbarGetItemWidget(tb, "navUp"), XmTRAVERSE_CURRENT);
    }
    if (strcmp(demo, "customize") == 0) {
        DtToolbarPostCustomize(cat, row());
        settle();
        Widget avail = dialog_child("availableList");
        Widget it = avail ? XtNameToWidget(avail, "find") : NULL;
        fprintf(stderr, "customize dialog %s\n",
                avail && XtIsManaged(XtNameToWidget(toplevel, "*customizeToolbarDialog"))
                ? "managed" : "missing");
        if (it)
            container_select(avail, it);
        Widget cur = dialog_child("currentList");
        if (nth_item(cur, 4))
            container_select(cur, nth_item(cur, 4));
    }
    XtAppMainLoop(app);
    return 0;
}
