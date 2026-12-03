/*
 * CDE - Common Desktop Environment
 *
 * TermViewToolbar.c -- the dtterm toolbar.
 *
 * The toolbar uses the shared DtToolbar component of libDtWidget, so it
 * looks and behaves like the toolbars of the other CDE applications: icons
 * with tooltips, Show Labels and Customize Toolbar... on the right-click
 * menu, and per-user settings in ~/.dt/toolbars/dtterm.conf [terminal].
 *
 * Terminal users expect a bare window, so the toolbar is hidden until the
 * user turns it on with Options > Toolbar.  Its buttons never take the
 * keyboard focus, so every key still goes to the shell.  Every command is
 * also a menu item and runs through the menu's own code.
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */

#include "TermHeader.h"
#include <Xm/Xm.h>
#include <Dt/Toolbar.h>
#include "TermViewP.h"
#include "TermViewMenu.h"
#include "TermViewToolbar.h"
#include "TermPrimSelect.h"
#include "TermPrimMessageCatI.h"

/* Item commands: the menu commands plus the two Font Size steps. */
#define	TB_FONT_SMALLER		100
#define	TB_FONT_LARGER		101

static DtToolbarCatalog terminalCatalog = (DtToolbarCatalog) 0;

static void
activateItem(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
    Widget tv = (Widget) cbs->instance_data;
    long cmd = (long) item_data;

    if (!tv)
	return;
    switch (cmd) {
    case TB_FONT_SMALLER:
	(void) _DtTermViewMenuStepFont(tv, -1);
	break;
    case TB_FONT_LARGER:
	(void) _DtTermViewMenuStepFont(tv, 1);
	break;
    default:
	_DtTermViewMenuRunCommand(tv, (_DtTermViewMenuCommand) cmd,
		cbs->event);
	break;
    }
    _DtTermViewToolbarRequestUpdate(tv);
}

DtToolbarCatalog
_DtTermViewToolbarCatalog
(
    Widget		  ref
)
{
    static DtToolbarItem items[8];
    static const char *const layout[] = {
	"newWindow",
	DtTOOLBAR_SEPARATOR,
	"copy",
	"paste",
	DtTOOLBAR_SEPARATOR,
	"fontSmaller",
	"fontLarger",
	DtTOOLBAR_FLEXIBLE_SPACE,
	"terminalOptions",
	"globalOptions",
	nullptr
    };
    Widget shell;
    int n = 0;

    if (terminalCatalog || !ref)
	return(terminalCatalog);

    _DtTermProcessLock();
    if (terminalCatalog) {
	_DtTermProcessUnlock();
	return(terminalCatalog);
    }

#define	ITEM(i, l, t, ic, g, fl, cmd)					\
    items[n].id = (i);							\
    items[n].label = (l);						\
    items[n].tooltip = (t);						\
    items[n].icon = (ic);						\
    items[n].group = (g);						\
    items[n].kind = DtTOOLBAR_PUSH;					\
    items[n].flags = (fl);						\
    items[n].activate = activateItem;					\
    items[n].item_data = (XtPointer) (long) (cmd);			\
    n++

    ITEM("newWindow",
	    GETMESSAGE(NL_SETN_ViewMenu,102, "New Window"),
	    GETMESSAGE(NL_SETN_ViewMenu,103, "Open another terminal window"),
	    "window-new",
	    GETMESSAGE(NL_SETN_ViewMenu,118, "Window"),
	    0, _DtTermViewCmdNewWindow);
    ITEM("copy",
	    GETMESSAGE(NL_SETN_ViewMenu,104, "Copy"),
	    GETMESSAGE(NL_SETN_ViewMenu,105,
		    "Copy the selected text (Ctrl+Insert)"),
	    "edit-copy",
	    GETMESSAGE(NL_SETN_ViewMenu,119, "Edit"),
	    0, _DtTermViewCmdCopy);
    ITEM("paste",
	    GETMESSAGE(NL_SETN_ViewMenu,106, "Paste"),
	    GETMESSAGE(NL_SETN_ViewMenu,107,
		    "Paste text into the terminal (Shift+Insert)"),
	    "edit-paste",
	    GETMESSAGE(NL_SETN_ViewMenu,119, "Edit"),
	    0, _DtTermViewCmdPaste);
    ITEM("fontSmaller",
	    GETMESSAGE(NL_SETN_ViewMenu,108, "Smaller"),
	    GETMESSAGE(NL_SETN_ViewMenu,109, "Use the next smaller font size"),
	    "zoom-out",
	    GETMESSAGE(NL_SETN_ViewMenu,120, "Font Size"),
	    DtTOOLBAR_AUTOREPEAT, TB_FONT_SMALLER);
    ITEM("fontLarger",
	    GETMESSAGE(NL_SETN_ViewMenu,110, "Larger"),
	    GETMESSAGE(NL_SETN_ViewMenu,111, "Use the next larger font size"),
	    "zoom-in",
	    GETMESSAGE(NL_SETN_ViewMenu,120, "Font Size"),
	    DtTOOLBAR_AUTOREPEAT, TB_FONT_LARGER);
    ITEM("softReset",
	    GETMESSAGE(NL_SETN_ViewMenu,112, "Reset"),
	    GETMESSAGE(NL_SETN_ViewMenu,113,
		    "Reset the terminal modes without clearing the screen"),
	    "edit-clear",
	    GETMESSAGE(NL_SETN_ViewMenu,121, "Options"),
	    0, _DtTermViewCmdSoftReset);
    ITEM("terminalOptions",
	    GETMESSAGE(NL_SETN_ViewMenu,114, "Terminal Options"),
	    GETMESSAGE(NL_SETN_ViewMenu,115, "Change settings of this terminal"),
	    "preferences-terminal",
	    GETMESSAGE(NL_SETN_ViewMenu,121, "Options"),
	    0, _DtTermViewCmdTerminalOptions);
    ITEM("globalOptions",
	    GETMESSAGE(NL_SETN_ViewMenu,116, "Global Options"),
	    GETMESSAGE(NL_SETN_ViewMenu,117,
		    "Change settings for all terminal windows"),
	    "preferences-system",
	    GETMESSAGE(NL_SETN_ViewMenu,121, "Options"),
	    0, _DtTermViewCmdGlobalOptions);
#undef	ITEM

    /* The catalogue outlives every terminal window (a dtterm server keeps
     * running when its windows close), and the shared Customize dialog is
     * a child of this shell, so give it a shell of its own that is never
     * realized, as the menus do.
     */
    shell = XtAppCreateShell((char *) 0, "Dtterm",
	    applicationShellWidgetClass, XtDisplay(ref), (ArgList) 0, 0);

    terminalCatalog = DtToolbarCatalogCreate(shell, "dtterm", "terminal",
	    GETMESSAGE(NL_SETN_ViewMenu,122, "Terminal"),
	    items, (Cardinal) n, layout, DtTOOLBAR_HIDDEN_BY_DEFAULT);
    _DtTermProcessUnlock();
    return(terminalCatalog);
}

static void
updateToolbar(DtToolbar tb, XtPointer instance_data)
{
    Widget tv = (Widget) instance_data;
    Widget term;

    if (!tv || tv->core.being_destroyed || !DtToolbarIsShown(tb))
	return;

    DtToolbarSetSensitive(tb, "newWindow", DtTermViewGetCloneEnabled(tv));

    term = _DtTermViewGetChild(tv, DtTermTERM_WIDGET);
    DtToolbarSetSensitive(tb, "copy",
	    term ? _DtTermPrimSelectHasSelection(term) : False);

    DtToolbarSetSensitive(tb, "fontSmaller", _DtTermViewMenuCanStepFont(tv, -1));
    DtToolbarSetSensitive(tb, "fontLarger", _DtTermViewMenuCanStepFont(tv, 1));
}

/* A selection is made or cleared with the pointer; the toolbar also checks
 * again whenever the pointer comes to it, so Copy is current when used. */
static void
requestUpdateHandler(Widget w, XtPointer client_data, XEvent *event,
	Boolean *cont)
{
    DtToolbarRequestUpdate((DtToolbar) client_data);
}

static void
toolbarDestroyedCallback(Widget w, XtPointer client_data, XtPointer call_data)
{
    DtTermViewWidget tw = (DtTermViewWidget) client_data;

    tw->termview.toolbar = (XtPointer) 0;
    tw->termview.toolbarWidget = (Widget) 0;
}

void
_DtTermViewToolbarCreate
(
    Widget		  w
)
{
    DtTermViewWidget tw = (DtTermViewWidget) w;
    DtToolbarCatalog cat;
    DtToolbar tb;

    if (!w || tw->termview.toolbar)
	return;
    cat = _DtTermViewToolbarCatalog(w);
    if (!cat)
	return;

    tb = DtToolbarCreate(cat, w, nullptr, (XtPointer) w, (ArgList) 0, 0);
    if (!tb)
	return;
    tw->termview.toolbar = (XtPointer) tb;
    tw->termview.toolbarWidget = DtToolbarGetWidget(tb);
    /* Like Options > Menu Bar: showing or hiding the toolbar makes the
     * window taller or shorter, so the terminal keeps its rows and no line
     * moves into the scroll-back. */
    DtToolbarSetWindowPolicy(tb, DtTOOLBAR_RESIZE_WINDOW);
    DtToolbarSetUpdateProc(tb, updateToolbar);

    if (tw->termview.term)
	(void) XtAddEventHandler(tw->termview.term, ButtonReleaseMask, False,
		requestUpdateHandler, (XtPointer) tb);
    (void) XtAddEventHandler(tw->termview.toolbarWidget, EnterWindowMask,
	    False, requestUpdateHandler, (XtPointer) tb);
    (void) XtAddCallback(tw->termview.toolbarWidget, XmNdestroyCallback,
	    toolbarDestroyedCallback, (XtPointer) tw);
}

void
_DtTermViewToolbarRequestUpdate
(
    Widget		  w
)
{
    DtTermViewWidget tw = (DtTermViewWidget) w;

    if (w && XtIsSubclass(w, dtTermViewWidgetClass) && tw->termview.toolbar)
	DtToolbarRequestUpdate((DtToolbar) tw->termview.toolbar);
}
