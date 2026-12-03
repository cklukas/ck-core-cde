/*
 * padToolbar.c -- the Text Editor's command toolbar.
 *
 * dtpad declares one DtToolbar catalogue ("dtpad", "editor") and gives every
 * edit window an instance in its XmMainWindow command area, directly under
 * the menu bar.  The library owns the look, icons, label mode, overflow,
 * right-click menu, Customize dialog and ~/.dt/toolbars/dtpad.conf; this file
 * owns only the commands and their state.
 *
 * Every toolbar command is also a menu item.  The toolbar's sensitivity is
 * copied from that menu item, so viewOnly mode, ToolTalk edit requests and
 * the text selection (SetSelectionMenuItems) drive both through one path.
 * Toggle states come from the editor state itself (Wrap To Fit, line
 * numbers, syntax highlighting).
 */
#include "padToolbar.h"
#include "padTabs.h"

#include <Dt/Toolbar.h>
#include <Xm/SeparatoG.h>
#include <Xm/ToggleB.h>

#include <stdlib.h>

extern Widget topLevelWithWmCommand; /* declared in main.c */

enum {
    CMD_NEW, CMD_OPEN, CMD_SAVE, CMD_SAVE_AS, CMD_PRINT,
    CMD_UNDO, CMD_CUT, CMD_COPY, CMD_PASTE, CMD_FIND_CHANGE, CMD_SPELL,
    CMD_NEW_TAB, CMD_CLOSE_TAB,
    CMD_WRAP, CMD_LINE_NUMBERS, CMD_SYNTAX,
    CMD_FORMAT_PARA
};

/*
 * Ids are persisted in dtpad.conf and never localized.  The order is the
 * order of the Customize dialog's Available Items.  tests/check-toolbar-
 * catalogue.py reads this table, the default layout and the icon names.
 */
typedef struct {
    const char *id;
    int msg;                 /* label = msg, tooltip = msg + 1 in set 16 */
    const char *label;
    const char *tooltip;
    const char *icon;
    int group;               /* index into group_text */
    DtToolbarItemKind kind;
    int cmd;
} PadToolbarEntry;

static const PadToolbarEntry pad_entries[] = {
    { "newDocument", 1, "New", "Start a new, empty document",
      "document-new", 0, DtTOOLBAR_PUSH, CMD_NEW },
    { "openDocument", 3, "Open", "Open a file",
      "document-open", 0, DtTOOLBAR_PUSH, CMD_OPEN },
    { "saveDocument", 5, "Save", "Save the document",
      "document-save", 0, DtTOOLBAR_PUSH, CMD_SAVE },
    { "saveAs", 7, "Save As", "Save the document under a new name",
      "document-save-as", 0, DtTOOLBAR_PUSH, CMD_SAVE_AS },
    { "print", 9, "Print", "Print the document (Ctrl+P)",
      "document-print", 0, DtTOOLBAR_PUSH, CMD_PRINT },
    { "undo", 11, "Undo", "Undo the last edit (Ctrl+Z)",
      "edit-undo", 1, DtTOOLBAR_PUSH, CMD_UNDO },
    { "cut", 13, "Cut", "Cut the selected text (Ctrl+X)",
      "edit-cut", 1, DtTOOLBAR_PUSH, CMD_CUT },
    { "copy", 15, "Copy", "Copy the selected text (Ctrl+C)",
      "edit-copy", 1, DtTOOLBAR_PUSH, CMD_COPY },
    { "paste", 17, "Paste", "Paste text at the cursor (Ctrl+V)",
      "edit-paste", 1, DtTOOLBAR_PUSH, CMD_PASTE },
    { "findChange", 19, "Find and Replace",
      "Find text, or replace it with other text (Ctrl+F)",
      "edit-find-replace", 1, DtTOOLBAR_PUSH, CMD_FIND_CHANGE },
    { "checkSpelling", 21, "Check Spelling", "Check the spelling of the document",
      "tools-check-spelling", 1, DtTOOLBAR_PUSH, CMD_SPELL },
    { "newTab", 23, "New Tab", "Open a new, empty tab (Ctrl+T)",
      "tab-new", 2, DtTOOLBAR_PUSH, CMD_NEW_TAB },
    { "closeTab", 25, "Close Tab", "Close the current tab (Ctrl+W)",
      "tab-close", 2, DtTOOLBAR_PUSH, CMD_CLOSE_TAB },
    { "wrapToFit", 27, "Wrap Lines", "Wrap long lines to the window width",
      "format-text-wrap", 3, DtTOOLBAR_TOGGLE, CMD_WRAP },
    { "lineNumbers", 29, "Line Numbers", "Show line numbers next to the text",
      "view-line-numbers", 3, DtTOOLBAR_TOGGLE, CMD_LINE_NUMBERS },
    { "syntaxHighlighting", 31, "Highlighting", "Color the syntax of source files",
      "format-text-highlight", 3, DtTOOLBAR_TOGGLE, CMD_SYNTAX },
    { "formatParagraph", 33, "Format Paragraph",
      "Rewrap the current paragraph to the margins",
      "format-justify-fill", 4, DtTOOLBAR_PUSH, CMD_FORMAT_PARA },
};

#define PAD_N_ENTRIES (sizeof(pad_entries) / sizeof(pad_entries[0]))

static const char *const pad_default_layout[] = {
    "newDocument", "openDocument", "saveDocument",
    DtTOOLBAR_SEPARATOR,
    "print",
    DtTOOLBAR_SEPARATOR,
    "undo", "cut", "copy", "paste",
    DtTOOLBAR_SEPARATOR,
    "findChange", "checkSpelling",
    DtTOOLBAR_FLEXIBLE_SPACE,
    "wrapToFit",
    NULL
};

/* Group headings: messages 40.. of set 16. */
static const char *const group_text[] = {
    "File", "Edit", "Tabs", "Options", "Format"
};

typedef struct _PadToolbarRec {
    Editor *pad;
    DtToolbar tb;
    struct _PadToolbarRec *next;
} PadToolbarRec;

static DtToolbarCatalog pad_catalog = NULL;
static PadToolbarRec *pad_toolbars = NULL;

static PadToolbarRec *
find_rec(Editor *pPad)
{
    for (PadToolbarRec *r = pad_toolbars; r != NULL; r = r->next)
        if (r->pad == pPad)
            return r;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

static void
pad_toolbar_activate(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
    Editor *pPad = (Editor *)cbs->instance_data;
    int cmd = (int)(long)item_data;
    FileWidgets *fw;
    EditWidgets *ew;

    if (pPad == NULL || !pPad->inUse)
        return;
    fw = &pPad->fileStuff.fileWidgets;
    ew = &pPad->editStuff.widgets;

    /* The menu callbacks are called with their own menu item, so the code
     * behind them sees the same widget whether the menu or the toolbar
     * invoked it. */
    switch (cmd) {
    case CMD_NEW:         FileNewCB(fw->newBtn, (XtPointer)pPad, NULL); break;
    case CMD_OPEN:        FileOpenCB(fw->openBtn, (XtPointer)pPad, NULL); break;
    case CMD_SAVE:        FileSaveCB(fw->saveBtn, (XtPointer)pPad, NULL); break;
    case CMD_SAVE_AS:     FileSaveAsCB(fw->saveAsBtn, (XtPointer)pPad, NULL); break;
    case CMD_PRINT:       FileXpPrintCB(fw->printBtn, (XtPointer)pPad, NULL); break;
    case CMD_UNDO:        EditUndoCB(ew->undoBtn, (XtPointer)pPad, NULL); break;
    case CMD_CUT:         EditCutCB(ew->cutBtn, (XtPointer)pPad, NULL); break;
    case CMD_COPY:        EditCopyCB(ew->copyBtn, (XtPointer)pPad, NULL); break;
    case CMD_PASTE:       EditPasteCB(ew->pasteBtn, (XtPointer)pPad, NULL); break;
    case CMD_FIND_CHANGE: FindChangeCB(ew->findChangeBtn, (XtPointer)pPad, NULL); break;
    case CMD_SPELL:       CheckSpellingCB(ew->checkSpellingBtn, (XtPointer)pPad, NULL); break;
    case CMD_NEW_TAB:     DtpadNewTab(pPad, NULL); break;
    case CMD_CLOSE_TAB:   DtpadCloseActiveTab(pPad); break;
    case CMD_WRAP:
        /* Through the Options toggle, so WordWrapCB does all the work
         * (editor, session default, Save dialogs) exactly as for the menu. */
        if (pPad->optionsStuff.widgets.wordWrapBtn != NULL)
            XmToggleButtonSetState(pPad->optionsStuff.widgets.wordWrapBtn,
                                   cbs->set, True);
        DtpadToolbarUpdate(pPad);
        break;
    case CMD_LINE_NUMBERS: DtpadSetLineNumbers(pPad, cbs->set); break;
    case CMD_SYNTAX:       DtpadSetSyntaxHighlighting(pPad, cbs->set); break;
    case CMD_FORMAT_PARA:  FormatParaCB(pPad->formatStuff.widgets.formatBtn,
                                        (XtPointer)pPad, NULL); break;
    default: break;
    }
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
pad_toolbar_update(DtToolbar tb, XtPointer instance_data)
{
    Editor *pPad = (Editor *)instance_data;
    FileWidgets *fw;
    EditWidgets *ew;

    if (pPad == NULL || pPad->editor == NULL)
        return;
    fw = &pPad->fileStuff.fileWidgets;
    ew = &pPad->editStuff.widgets;

    DtToolbarSetSensitive(tb, "newDocument", menu_sensitive(fw->newBtn));
    DtToolbarSetSensitive(tb, "openDocument", menu_sensitive(fw->openBtn));
    DtToolbarSetSensitive(tb, "saveDocument", menu_sensitive(fw->saveBtn));
    DtToolbarSetSensitive(tb, "saveAs", menu_sensitive(fw->saveAsBtn));
    DtToolbarSetSensitive(tb, "print", menu_sensitive(fw->printBtn));
    DtToolbarSetSensitive(tb, "undo", menu_sensitive(ew->undoBtn));
    DtToolbarSetSensitive(tb, "cut", menu_sensitive(ew->cutBtn));
    DtToolbarSetSensitive(tb, "copy", menu_sensitive(ew->copyBtn));
    DtToolbarSetSensitive(tb, "paste", menu_sensitive(ew->pasteBtn));
    DtToolbarSetSensitive(tb, "findChange", menu_sensitive(ew->findChangeBtn));
    DtToolbarSetSensitive(tb, "checkSpelling", menu_sensitive(ew->checkSpellingBtn));
    DtToolbarSetSensitive(tb, "closeTab", DtpadGetTabCount(pPad) > 1);
    DtToolbarSetSensitive(tb, "wrapToFit",
                          menu_sensitive(pPad->optionsStuff.widgets.wordWrapBtn));
    DtToolbarSetSensitive(tb, "formatParagraph",
                          menu_sensitive(pPad->formatStuff.widgets.formatBtn));

    DtToolbarSetState(tb, "wrapToFit", pPad->xrdb.wordWrap ? True : False);
    DtToolbarSetState(tb, "lineNumbers", DtpadGetLineNumbers(pPad));
    DtToolbarSetState(tb, "syntaxHighlighting", DtpadGetSyntaxHighlighting(pPad));
}

void
DtpadToolbarUpdate(Editor *pPad)
{
    PadToolbarRec *r = find_rec(pPad);
    if (r != NULL && r->tb != NULL)
        DtToolbarRequestUpdate(r->tb);
}

/* The clipboard and dialogs of other windows may have changed while the
 * window was in the background. */
static void
pad_toolbar_focus_eh(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    (void)cont;
    if (ev != NULL && ev->type == FocusIn)
        DtpadToolbarUpdate((Editor *)client);
}

static void
pad_toolbar_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    PadToolbarRec *dead = (PadToolbarRec *)client;
    (void)w;
    (void)call;
    for (PadToolbarRec **pp = &pad_toolbars; *pp != NULL; pp = &(*pp)->next) {
        if (*pp == dead) {
            *pp = dead->next;
            free(dead);
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Catalogue                                                           */
/* ------------------------------------------------------------------ */

static DtToolbarCatalog
pad_toolbar_catalog(Editor *pPad)
{
    DtToolbarItem items[PAD_N_ENTRIES];
    const char *groups[XtNumber(group_text)];
    Widget shell;

    if (pad_catalog != NULL)
        return pad_catalog;

    for (Cardinal g = 0; g < XtNumber(group_text); g++)
        groups[g] = (const char *)GETMESSAGE(16, 40 + (int)g, (char *)group_text[g]);

    for (Cardinal i = 0; i < PAD_N_ENTRIES; i++) {
        const PadToolbarEntry *e = &pad_entries[i];
        DtToolbarItem *it = &items[i];

        it->id = e->id;
        it->label = (const char *)GETMESSAGE(16, e->msg, (char *)e->label);
        it->tooltip = (const char *)GETMESSAGE(16, e->msg + 1, (char *)e->tooltip);
        it->icon = e->icon;
        it->group = groups[e->group];
        it->kind = e->kind;
        it->radio_group = NULL;
        it->flags = 0;
        it->activate = pad_toolbar_activate;
        it->item_data = (XtPointer)(long)e->cmd;
        it->menu = NULL;
        it->create = NULL;
        it->help_id = NULL;
    }

    /* The Customize dialog is a child of the catalogue's shell, so it must
     * outlive every edit window: use the process's first shell, not the
     * (reusable) shell of one pad. */
    shell = topLevelWithWmCommand != NULL ? topLevelWithWmCommand : pPad->app_shell;
    pad_catalog = DtToolbarCatalogCreate(
        shell, "dtpad", "editor",
        (const char *)GETMESSAGE(16, 50, "Text Editor"),
        items, (Cardinal)PAD_N_ENTRIES, pad_default_layout, 0);
    return pad_catalog;
}

void
DtpadPopulateOptionsMenuToolbar(Editor *pPad, Widget options_pane)
{
    DtToolbarCatalog cat = pad_toolbar_catalog(pPad);
    if (cat == NULL || options_pane == NULL)
        return;
    XtVaCreateManagedWidget("toolbarSep", xmSeparatorGadgetClass, options_pane, NULL);
    DtToolbarCreateMenuEntries(cat, options_pane,
                               DtTOOLBAR_MENU_SHOW_TOOLBAR | DtTOOLBAR_MENU_CUSTOMIZE);
}

Widget
DtpadCreateToolbar(Editor *pPad)
{
    DtToolbarCatalog cat = pad_toolbar_catalog(pPad);
    PadToolbarRec *r;
    Widget area;

    if (cat == NULL || pPad->mainWindow == NULL)
        return NULL;
    area = DtToolbarCreateMainWindowArea(pPad->mainWindow);
    if (area == NULL)
        return NULL;
    if (find_rec(pPad) != NULL)
        return area;

    r = (PadToolbarRec *)calloc(1, sizeof(*r));
    if (r == NULL)
        return area;
    r->pad = pPad;
    r->tb = DtToolbarCreate(cat, area, "toolbar", (XtPointer)pPad, NULL, 0);
    if (r->tb == NULL) {
        free(r);
        return area;
    }
    r->next = pad_toolbars;
    pad_toolbars = r;

    DtToolbarSetUpdateProc(r->tb, pad_toolbar_update);
    XtAddCallback(DtToolbarGetWidget(r->tb), XmNdestroyCallback,
                  pad_toolbar_destroy_cb, (XtPointer)r);
    XtAddEventHandler(pPad->app_shell, FocusChangeMask, False,
                      pad_toolbar_focus_eh, (XtPointer)pPad);
    DtToolbarRequestUpdate(r->tb);
    return area;
}
