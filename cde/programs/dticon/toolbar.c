/*
 * toolbar.c -- the Icon Editor's command toolbar.
 *
 * dticon declares one DtToolbar catalogue ("dticon", "editor") and puts its
 * instance in the free command-window slot of the XmMainWindow, directly
 * under the menu bar and above the instruction line, the drawing-tool
 * palette and the editing area.  The library owns the look, icons, label
 * mode, overflow, right-click menu, Customize dialog and
 * ~/.dt/toolbars/dticon.conf; this file owns only the commands and their
 * state.
 *
 * Every toolbar command is also a menu item, and the menu widgets stay
 * authoritative:
 *  - a push button calls the activate callbacks of its menu item, so the
 *    toolbar runs exactly the code the menu runs;
 *  - a toggle or radio button sets the menu's toggle with notify, so the
 *    menu's own value-changed callback (Process_GridState, New_FileFormat,
 *    New_MagFactor) does the work;
 *  - the update procedure copies sensitivity and state back from the menu
 *    widgets and the globals behind them.  The places that change a menu
 *    item's sensitivity call DticonToolbarSync().
 *
 * This library is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 */
#include <stdio.h>
#include <string.h>

#include <X11/keysym.h>
#include <Xm/Xm.h>
#include <Xm/RowColumn.h>
#include <Xm/SeparatoG.h>
#include <Xm/ToggleBG.h>
#include <Dt/Toolbar.h>

#include "externals.h"
#include "main.h"
#include "toolbar.h"

extern Widget fileMenu_new_pb, fileMenu_open_pb, fileMenu_save_pb,
              fileMenu_saveAs_pb;
extern Widget editMenu_undo_pb, editMenu_cut_pb, editMenu_copy_pb,
              editMenu_paste_pb, editMenu_selectAll_pb, editMenu_clear_pb,
              editMenu_rotate_pb, editMenu_flip_pb, editMenu_scale_pb,
              editMenu_resize_pb, editMenu_addHS_pb, editMenu_deleteHS_pb,
              editMenu_grabImage_pb;
extern Widget rotateMenu_pb1, rotateMenu_pb2, flipMenu_pb1, flipMenu_pb2;
extern Widget optionsMenu_grid, formatMenu_xbm_tb, formatMenu_xpm_tb;
extern Widget magMenu_zoomIn_pb, magMenu_zoomOut_pb;
extern Widget magMenu_2x_tb, magMenu_3x_tb, magMenu_4x_tb, magMenu_5x_tb,
              magMenu_6x_tb, magMenu_8x_tb, magMenu_10x_tb, magMenu_12x_tb,
              magMenu_14x_tb, magMenu_16x_tb, magMenu_18x_tb, magMenu_20x_tb;

enum {
    CMD_NEW, CMD_OPEN, CMD_SAVE, CMD_SAVE_AS,
    CMD_UNDO, CMD_CUT, CMD_COPY, CMD_PASTE, CMD_SELECT_ALL, CMD_CLEAR,
    CMD_ROTATE_LEFT, CMD_ROTATE_RIGHT, CMD_FLIP_H, CMD_FLIP_V, CMD_SCALE,
    CMD_RESIZE, CMD_ADD_HOTSPOT, CMD_DELETE_HOTSPOT, CMD_GRAB,
    CMD_GRID, CMD_ZOOM_OUT, CMD_ZOOM_IN, CMD_MAGNIFICATION,
    CMD_FORMAT_XPM, CMD_FORMAT_XBM
};

/*
 * Ids are persisted in dticon.conf and never localized.  The order is the
 * order of the Customize dialog's Available Items.  tests/check-toolbar-
 * catalogue.py reads this table, the default layout and the icon names.
 * Labels and tooltips are messages msg and msg + 1 of set 20 in dticon.msg.
 */
typedef struct {
    const char *id;
    int msg;
    const char *label;
    const char *tooltip;
    const char *icon;        /* NULL: the button shows its label */
    int group;               /* index into group_text */
    DtToolbarItemKind kind;
    int cmd;
} IconToolbarEntry;

static const IconToolbarEntry icon_entries[] = {
    { "newIcon", 1, "New", "Start a new, empty icon (Ctrl+N)",
      "document-new", 0, DtTOOLBAR_PUSH, CMD_NEW },
    { "openIcon", 3, "Open", "Open an icon file (Ctrl+O)",
      "document-open", 0, DtTOOLBAR_PUSH, CMD_OPEN },
    { "saveIcon", 5, "Save", "Save the icon (Ctrl+S)",
      "document-save", 0, DtTOOLBAR_PUSH, CMD_SAVE },
    { "saveIconAs", 7, "Save As", "Save the icon under a new name (Ctrl+A)",
      "document-save-as", 0, DtTOOLBAR_PUSH, CMD_SAVE_AS },
    { "undo", 9, "Undo", "Undo the last change (Ctrl+Z)",
      "edit-undo", 1, DtTOOLBAR_PUSH, CMD_UNDO },
    { "cut", 11, "Cut", "Cut the selected area (Ctrl+X)",
      "edit-cut", 1, DtTOOLBAR_PUSH, CMD_CUT },
    { "copy", 13, "Copy", "Copy the selected area (Ctrl+C)",
      "edit-copy", 1, DtTOOLBAR_PUSH, CMD_COPY },
    { "paste", 15, "Paste", "Paste the cut or copied area (Ctrl+V)",
      "edit-paste", 1, DtTOOLBAR_PUSH, CMD_PASTE },
    { "selectAll", 17, "Select All", "Select the whole icon",
      "edit-select-all", 1, DtTOOLBAR_PUSH, CMD_SELECT_ALL },
    { "clearIcon", 19, "Clear", "Erase the whole icon",
      "edit-clear", 1, DtTOOLBAR_PUSH, CMD_CLEAR },
    { "rotateLeft", 21, "Rotate Left", "Rotate the selected area to the left",
      "object-rotate-left", 2, DtTOOLBAR_PUSH, CMD_ROTATE_LEFT },
    { "rotateRight", 23, "Rotate Right", "Rotate the selected area to the right",
      "object-rotate-right", 2, DtTOOLBAR_PUSH, CMD_ROTATE_RIGHT },
    { "flipHorizontal", 25, "Flip Horizontal",
      "Flip the selected area horizontally",
      "object-flip-horizontal", 2, DtTOOLBAR_PUSH, CMD_FLIP_H },
    { "flipVertical", 27, "Flip Vertical", "Flip the selected area vertically",
      "object-flip-vertical", 2, DtTOOLBAR_PUSH, CMD_FLIP_V },
    { "scaleArea", 29, "Scale", "Scale the selected area to a new size",
      "transform-scale", 2, DtTOOLBAR_PUSH, CMD_SCALE },
    { "resizeIcon", 31, "Resize Icon", "Change the width and height of the icon",
      "image-resize", 3, DtTOOLBAR_PUSH, CMD_RESIZE },
    { "addHotSpot", 33, "Add Hot Spot",
      "Click a pixel to make it the hot spot of a cursor icon",
      "crosshairs", 3, DtTOOLBAR_PUSH, CMD_ADD_HOTSPOT },
    { "deleteHotSpot", 35, "Delete Hot Spot", "Remove the hot spot of the icon",
      "crosshairs-delete", 3, DtTOOLBAR_PUSH, CMD_DELETE_HOTSPOT },
    { "grabScreen", 37, "Grab Screen", "Copy an area of the screen into the icon",
      "applets-screenshooter", 3, DtTOOLBAR_PUSH, CMD_GRAB },
    { "visibleGrid", 39, "Grid", "Show or hide the grid of the editing area",
      "view-grid", 4, DtTOOLBAR_TOGGLE, CMD_GRID },
    { "zoomOut", 41, "Zoom Out", "Show the icon at a smaller magnification (Ctrl+-)",
      "zoom-out", 4, DtTOOLBAR_PUSH, CMD_ZOOM_OUT },
    { "zoomIn", 43, "Zoom In", "Show the icon at a larger magnification (Ctrl++)",
      "zoom-in", 4, DtTOOLBAR_PUSH, CMD_ZOOM_IN },
    { "magnification", 45, "Magnification",
      "Choose the magnification of the editing area",
      NULL, 4, DtTOOLBAR_MENU, CMD_MAGNIFICATION },
    { "formatXpm", 47, "XPM", "Save the icon as a color XPM pixmap",
      "image-x-xpixmap", 5, DtTOOLBAR_RADIO, CMD_FORMAT_XPM },
    { "formatXbm", 49, "XBM", "Save the icon as a two-color XBM bitmap",
      "image-x-xbitmap", 5, DtTOOLBAR_RADIO, CMD_FORMAT_XBM },
};

#define ICON_N_ENTRIES (sizeof(icon_entries) / sizeof(icon_entries[0]))

static const char *const icon_default_layout[] = {
    "newIcon", "openIcon", "saveIcon",
    DtTOOLBAR_SEPARATOR,
    "undo",
    DtTOOLBAR_SEPARATOR,
    "cut", "copy", "paste",
    DtTOOLBAR_SEPARATOR,
    "visibleGrid",
    DtTOOLBAR_SEPARATOR,
    "zoomOut", "magnification", "zoomIn",
    DtTOOLBAR_FLEXIBLE_SPACE,
    "grabScreen",
    NULL
};

/* Group headings: messages 80.. of set 20. */
static const char *const group_text[] = {
    "File", "Edit", "Area", "Icon", "View", "Output Format"
};

/* Options > Magnification, smallest first. */
static const int mag_steps[] = { 2, 3, 4, 5, 6, 8, 10, 12, 14, 16, 18, 20 };
#define N_MAG_STEPS ((int)(sizeof(mag_steps) / sizeof(mag_steps[0])))

static DtToolbarCatalog icon_catalog = NULL;
static DtToolbar icon_toolbar = NULL;
static int shown_mag = 0;               /* MagFactor in the item label */

static Widget
mag_widget(int step)
{
    switch (step) {
    case 0:  return magMenu_2x_tb;
    case 1:  return magMenu_3x_tb;
    case 2:  return magMenu_4x_tb;
    case 3:  return magMenu_5x_tb;
    case 4:  return magMenu_6x_tb;
    case 5:  return magMenu_8x_tb;
    case 6:  return magMenu_10x_tb;
    case 7:  return magMenu_12x_tb;
    case 8:  return magMenu_14x_tb;
    case 9:  return magMenu_16x_tb;
    case 10: return magMenu_18x_tb;
    case 11: return magMenu_20x_tb;
    default: return NULL;
    }
}

/* The menu item whose command and sensitivity a push button shares. */
static Widget
menu_item(int cmd)
{
    switch (cmd) {
    case CMD_NEW:            return fileMenu_new_pb;
    case CMD_OPEN:           return fileMenu_open_pb;
    case CMD_SAVE:           return fileMenu_save_pb;
    case CMD_SAVE_AS:        return fileMenu_saveAs_pb;
    case CMD_UNDO:           return editMenu_undo_pb;
    case CMD_CUT:            return editMenu_cut_pb;
    case CMD_COPY:           return editMenu_copy_pb;
    case CMD_PASTE:          return editMenu_paste_pb;
    case CMD_SELECT_ALL:     return editMenu_selectAll_pb;
    case CMD_CLEAR:          return editMenu_clear_pb;
    case CMD_ROTATE_LEFT:    return rotateMenu_pb1;
    case CMD_ROTATE_RIGHT:   return rotateMenu_pb2;
    case CMD_FLIP_V:         return flipMenu_pb1;
    case CMD_FLIP_H:         return flipMenu_pb2;
    case CMD_SCALE:          return editMenu_scale_pb;
    case CMD_RESIZE:         return editMenu_resize_pb;
    case CMD_ADD_HOTSPOT:    return editMenu_addHS_pb;
    case CMD_DELETE_HOTSPOT: return editMenu_deleteHS_pb;
    case CMD_GRAB:           return editMenu_grabImage_pb;
    case CMD_ZOOM_OUT:       return magMenu_zoomOut_pb;
    case CMD_ZOOM_IN:        return magMenu_zoomIn_pb;
    default:                 return NULL;
    }
}

/* Rotate and Flip live in cascades; their sensitivity is the cascade's. */
static Widget
sensitivity_widget(int cmd)
{
    switch (cmd) {
    case CMD_ROTATE_LEFT:
    case CMD_ROTATE_RIGHT:   return editMenu_rotate_pb;
    case CMD_FLIP_H:
    case CMD_FLIP_V:         return editMenu_flip_pb;
    default:                 return menu_item(cmd);
    }
}

/* Set one toggle of a radio menu with notify, after clearing the others
 * without notify: dticon's menu callbacks act on every value change, so a
 * toggle that is switched off must not call them. */
static void
set_radio_menu_toggle(Widget *group, int n, Widget on)
{
    if (on == NULL)
        return;
    for (int i = 0; i < n; i++)
        if (group[i] != NULL && group[i] != on)
            XmToggleButtonGadgetSetState(group[i], False, False);
    XmToggleButtonGadgetSetState(on, True, True);
}

static void
set_magnification(int factor)
{
    Widget group[N_MAG_STEPS];

    for (int i = 0; i < N_MAG_STEPS; i++)
        group[i] = mag_widget(i);
    for (int i = 0; i < N_MAG_STEPS; i++)
        if (mag_steps[i] == factor) {
            if (factor != MagFactor || !XmToggleButtonGadgetGetState(group[i]))
                set_radio_menu_toggle(group, N_MAG_STEPS, group[i]);
            return;
        }
}

void
DticonStepMagnification(int direction)
{
    int target = 0;

    if (direction > 0) {
        for (int i = 0; i < N_MAG_STEPS && target == 0; i++)
            if (mag_steps[i] > MagFactor)
                target = mag_steps[i];
    } else if (direction < 0) {
        for (int i = N_MAG_STEPS - 1; i >= 0 && target == 0; i--)
            if (mag_steps[i] < MagFactor)
                target = mag_steps[i];
    }
    if (target != 0)
        set_magnification(target);
    DticonToolbarSync();
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

static void
icon_toolbar_activate(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
    int cmd = (int)(long)item_data;
    Widget w;

    switch (cmd) {
    case CMD_GRID:
        if (optionsMenu_grid != NULL)
            XmToggleButtonGadgetSetState(optionsMenu_grid, cbs->set, True);
        break;
    case CMD_FORMAT_XPM:
    case CMD_FORMAT_XBM:
        if (cbs->set) {
            Widget group[2] = { formatMenu_xpm_tb, formatMenu_xbm_tb };
            set_radio_menu_toggle(group, 2, group[cmd == CMD_FORMAT_XPM ? 0 : 1]);
        }
        break;
    case CMD_MAGNIFICATION:
        break;                  /* the pull-down does the work */
    default:
        /* Through the menu item, so the code behind it (including the
         * sensitivity changes the menu callbacks make) is the same
         * whether the menu or the toolbar invoked it. */
        w = menu_item(cmd);
        if (w != NULL && XtIsSensitive(sensitivity_widget(cmd))) {
            XmPushButtonCallbackStruct pcb;
            memset(&pcb, 0, sizeof(pcb));
            pcb.reason = XmCR_ACTIVATE;
            pcb.event = cbs->event;
            pcb.click_count = 1;
            XtCallCallbacks(w, XmNactivateCallback, (XtPointer)&pcb);
        }
        break;
    }
    DticonToolbarSync();
}

static void
mag_menu_value_changed(Widget w, XtPointer client, XtPointer call)
{
    XmToggleButtonCallbackStruct *tcb = (XmToggleButtonCallbackStruct *)call;
    (void)w;
    if (tcb != NULL && tcb->set)
        set_magnification((int)(long)client);
    DticonToolbarSync();
}

/* The Magnification button's pull-down: the same 2x..20x radio list as
 * Options > Magnification, created once and refreshed before it posts. */
static void
icon_toolbar_mag_menu(DtToolbar tb, const char *id, Widget pulldown,
                      XtPointer item_data)
{
    WidgetList kids = NULL;
    Cardinal nk = 0;
    (void)tb;
    (void)id;
    (void)item_data;

    XtVaGetValues(pulldown, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
    if (nk == 0) {
        XtVaSetValues(pulldown, XmNradioBehavior, True, NULL);
        for (int i = 0; i < N_MAG_STEPS; i++) {
            char name[16], text[16];
            XmString s;
            Widget t;

            snprintf(name, sizeof(name), "mag%dx", mag_steps[i]);
            snprintf(text, sizeof(text), "%dx", mag_steps[i]);
            s = XmStringCreateLocalized(text);
            t = XtVaCreateManagedWidget(name, xmToggleButtonGadgetClass, pulldown,
                                        XmNlabelString, s,
                                        XmNindicatorType, XmONE_OF_MANY,
                                        XmNvisibleWhenOff, True,
                                        NULL);
            XmStringFree(s);
            XtAddCallback(t, XmNvalueChangedCallback, mag_menu_value_changed,
                          (XtPointer)(long)mag_steps[i]);
        }
        XtVaGetValues(pulldown, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
    }
    for (Cardinal i = 0; i < nk && i < (Cardinal)N_MAG_STEPS; i++)
        XmToggleButtonGadgetSetState(kids[i], mag_steps[i] == MagFactor, False);
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static Boolean
menu_sensitive(Widget w)
{
    return w != NULL && XtIsSensitive(w);
}

static void
icon_toolbar_update(DtToolbar tb, XtPointer instance_data)
{
    (void)instance_data;

    for (Cardinal i = 0; i < ICON_N_ENTRIES; i++) {
        const IconToolbarEntry *e = &icon_entries[i];
        if (e->kind == DtTOOLBAR_PUSH)
            DtToolbarSetSensitive(tb, e->id, menu_sensitive(sensitivity_widget(e->cmd)));
    }
    DtToolbarSetSensitive(tb, "visibleGrid", menu_sensitive(optionsMenu_grid));
    DtToolbarSetState(tb, "visibleGrid", GridEnabled);
    DtToolbarSetState(tb, fileFormat == FORMAT_XBM ? "formatXbm" : "formatXpm", True);

    if (MagFactor != shown_mag) {
        char text[16];
        snprintf(text, sizeof(text), "%dx", MagFactor);
        DtToolbarSetItemLabel(tb, "magnification", text);
        shown_mag = MagFactor;
    }
}

void
DticonToolbarSync(void)
{
    /* The Zoom menu items end the magnification list. */
    if (magMenu_zoomIn_pb != NULL)
        XtSetSensitive(magMenu_zoomIn_pb, MagFactor < mag_steps[N_MAG_STEPS - 1]);
    if (magMenu_zoomOut_pb != NULL)
        XtSetSensitive(magMenu_zoomOut_pb, MagFactor > mag_steps[0]);
    if (icon_toolbar != NULL)
        DtToolbarRequestUpdate(icon_toolbar);
}

static void
icon_toolbar_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)client;
    (void)call;
    icon_toolbar = NULL;
}

/* ------------------------------------------------------------------ */
/* Catalogue                                                           */
/* ------------------------------------------------------------------ */

static DtToolbarCatalog
icon_toolbar_catalog(void)
{
    DtToolbarItem items[ICON_N_ENTRIES];
    const char *groups[XtNumber(group_text)];

    if (icon_catalog != NULL)
        return icon_catalog;

    for (Cardinal g = 0; g < XtNumber(group_text); g++)
        groups[g] = GETSTR(20, 80 + (int)g, (char *)group_text[g]);

    for (Cardinal i = 0; i < ICON_N_ENTRIES; i++) {
        const IconToolbarEntry *e = &icon_entries[i];
        DtToolbarItem *it = &items[i];

        memset(it, 0, sizeof(*it));
        it->id = e->id;
        it->label = GETSTR(20, e->msg, (char *)e->label);
        it->tooltip = GETSTR(20, e->msg + 1, (char *)e->tooltip);
        it->icon = e->icon;
        it->group = groups[e->group];
        it->kind = e->kind;
        it->radio_group = e->kind == DtTOOLBAR_RADIO ? "outputFormat" : NULL;
        it->flags = (e->cmd == CMD_ZOOM_IN || e->cmd == CMD_ZOOM_OUT)
                        ? DtTOOLBAR_AUTOREPEAT : 0;
        it->activate = icon_toolbar_activate;
        it->item_data = (XtPointer)(long)e->cmd;
        it->menu = e->kind == DtTOOLBAR_MENU ? icon_toolbar_mag_menu : NULL;
    }

    icon_catalog = DtToolbarCatalogCreate(
        dtIconShell, "dticon", "editor",
        GETSTR(20, 90, "Icon Editor"),
        items, (Cardinal)ICON_N_ENTRIES, icon_default_layout, 0);
    return icon_catalog;
}

void
DticonPopulateOptionsMenuToolbar(Widget options_pane)
{
    DtToolbarCatalog cat = icon_toolbar_catalog();
    if (cat == NULL || options_pane == NULL)
        return;
    XtVaCreateManagedWidget("toolbarSep", xmSeparatorGadgetClass, options_pane, NULL);
    DtToolbarCreateMenuEntries(cat, options_pane,
                               DtTOOLBAR_MENU_SHOW_TOOLBAR | DtTOOLBAR_MENU_CUSTOMIZE);
}

Widget
DticonCreateToolbar(Widget main_window)
{
    DtToolbarCatalog cat = icon_toolbar_catalog();
    Widget area;

    if (cat == NULL || main_window == NULL)
        return NULL;
    area = DtToolbarCreateMainWindowArea(main_window);
    if (area == NULL || icon_toolbar != NULL)
        return area;

    icon_toolbar = DtToolbarCreate(cat, area, "toolbar", NULL, NULL, 0);
    if (icon_toolbar == NULL)
        return area;
    DtToolbarSetUpdateProc(icon_toolbar, icon_toolbar_update);
    XtAddCallback(DtToolbarGetWidget(icon_toolbar), XmNdestroyCallback,
                  icon_toolbar_destroy_cb, NULL);
    DticonToolbarSync();
    return area;
}

/*
 * The Icon Editor's window is only as wide as its colour palettes, which is
 * narrower than the default toolbar at most scales, so the window would open
 * with half of its default buttons in the overflow menu.  Before the shell
 * is realized, give the toolbar row a very wide trial width and lay it out
 * again (DtToolbarRescale): every button then gets its natural size and
 * position.  The width the toolbar wants is the extent of the buttons up to
 * the first flexible space, a little room for that space, and the extent of
 * the buttons after it (measured from the right end of the trial row).
 */
#define TRIAL_ROW_WIDTH 16000

void
DticonFitToolbarWidth(Widget shell)
{
    const char *const *layout;
    Cardinal n = 0;
    int head = 0, tail = 0, gap = 0, prev_right = -1, x0 = -1;
    Boolean after_space = False;
    Dimension row_w = 0;
    Widget row;
    int want;

    if (icon_toolbar == NULL || shell == NULL || XtIsRealized(shell)
        || !DtToolbarIsShown(icon_toolbar))
        return;
    row = XtNameToWidget(DtToolbarGetWidget(icon_toolbar), "toolbar");
    if (row == NULL)
        return;
    XtVaGetValues(row, XmNwidth, &row_w, NULL);
    XtVaSetValues(row, XmNwidth, (Dimension)TRIAL_ROW_WIDTH, NULL);
    DtToolbarRescale(icon_toolbar);

    layout = DtToolbarCatalogGetLayout(icon_catalog, &n);
    for (Cardinal i = 0; layout != NULL && i < n; i++) {
        Widget w;
        Position x = 0;
        Dimension width = 0;

        if (strcmp(layout[i], DtTOOLBAR_FLEXIBLE_SPACE) == 0) {
            after_space = True;
            continue;
        }
        w = DtToolbarGetItemWidget(icon_toolbar, layout[i]);
        if (w == NULL)
            continue;
        XtVaGetValues(w, XmNx, &x, XmNwidth, &width, NULL);
        if (x0 < 0)
            x0 = x;
        if (after_space) {
            if (tail == 0)
                tail = TRIAL_ROW_WIDTH - x;
        } else {
            if (gap == 0 && prev_right >= 0 && x > prev_right)
                gap = x - prev_right;
            prev_right = x + (int)width;
            head = prev_right;
        }
    }

    if (head <= 0) {
        XtVaSetValues(row, XmNwidth, row_w > 0 ? row_w : (Dimension)16, NULL);
        DtToolbarRescale(icon_toolbar);
        return;
    }
    want = after_space ? head + 4 * gap + tail : head + (x0 > 0 ? x0 : 0);
    if (want > WidthOfScreen(XtScreen(shell)) * 9 / 10)
        want = WidthOfScreen(XtScreen(shell)) * 9 / 10;
    /* The row keeps that width as its preferred width, so the main window
     * asks for it; the row stays attached to both sides of the window and
     * follows it when the user makes the window narrower. */
    XtVaSetValues(row, XmNwidth, (Dimension)want, NULL);
    DtToolbarRescale(icon_toolbar);
}

/* ------------------------------------------------------------------ */
/* Zoom accelerators                                                   */
/* ------------------------------------------------------------------ */

/*
 * A Motif accelerator matches a key code and the exact modifiers.  "+" is
 * Shift+= on some keyboards and a key of its own on others, so the
 * accelerator list is built from the display's keyboard map: each keysym
 * gets Ctrl, plus Shift when it is on the shifted level of its key, and a
 * key that is already in the list is not added twice (Motif would run the
 * command once per matching entry).
 */
static void
add_ctrl_key(Display *dpy, char *buf, size_t len, KeyCode *seen, Boolean *seen_shift,
             int *n_seen, KeySym sym, const char *name)
{
    KeyCode kc = XKeysymToKeycode(dpy, sym);
    KeyCode min_kc = 0;
    int per = 0;
    KeySym *table;
    Boolean shift = False;

    if (kc == 0)
        return;
    table = XtGetKeysymTable(dpy, &min_kc, &per);
    if (table != NULL && per > 1 && kc >= min_kc) {
        KeySym *syms = table + (size_t)(kc - min_kc) * (size_t)per;
        shift = syms[0] != sym && syms[1] == sym;
    }
    for (int i = 0; i < *n_seen; i++)
        if (seen[i] == kc && seen_shift[i] == shift)
            return;
    seen[*n_seen] = kc;
    seen_shift[*n_seen] = shift;
    (*n_seen)++;
    snprintf(buf + strlen(buf), len - strlen(buf), "%s%s<Key>%s",
             buf[0] ? ", " : "", shift ? "Ctrl Shift" : "Ctrl", name);
}

static void
set_zoom_accelerator(Widget w, const KeySym *syms, const char *const *names,
                     int n, const char *text)
{
    char buf[160] = "";
    KeyCode seen[8];
    Boolean seen_shift[8];
    int n_seen = 0;
    String current = NULL;
    Boolean have_resource;

    if (w == NULL)
        return;
    /* A resource setting (Dticon*magnificationMenu.zoomIn.accelerator)
     * wins.  The gadget returns a copy of its accelerator. */
    XtVaGetValues(w, XmNaccelerator, &current, NULL);
    have_resource = current != NULL && current[0] != '\0';
    XtFree(current);
    if (have_resource)
        return;
    for (int i = 0; i < n && i < 8; i++)
        add_ctrl_key(XtDisplayOfObject(w), buf, sizeof(buf), seen, seen_shift, &n_seen,
                     syms[i], names[i]);
    if (buf[0] == '\0')
        return;
    XmString s = XmStringCreateLocalized((String)text);
    XtVaSetValues(w, XmNaccelerator, buf, XmNacceleratorText, s, NULL);
    XmStringFree(s);
}

void
DticonSetZoomAccelerators(Widget zoom_in, Widget zoom_out)
{
    static const KeySym in_syms[] = { XK_plus, XK_equal, XK_KP_Add };
    static const char *const in_names[] = { "plus", "equal", "KP_Add" };
    static const KeySym out_syms[] = { XK_minus, XK_KP_Subtract };
    static const char *const out_names[] = { "minus", "KP_Subtract" };

    set_zoom_accelerator(zoom_in, in_syms, in_names, 3,
                         GETSTR(20, 104, "Ctrl++"));
    set_zoom_accelerator(zoom_out, out_syms, out_names, 2,
                         GETSTR(20, 107, "Ctrl+-"));
}
