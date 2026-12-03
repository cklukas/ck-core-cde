/*
 * CDE - Common Desktop Environment
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * These libraries and programs are distributed in the hope that
 * they will be useful, but WITHOUT ANY WARRANTY; without even the
 * implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE. See the GNU Lesser General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with these libraries and programs; if not, write
 * to the Free Software Foundation, Inc., 51 Franklin Street, Fifth
 * Floor, Boston, MA 02110-1301 USA
 */
/*
 * HelpToolbar.c - toolbar of the general help dialog (DtHelpDialog)
 *
 * The help dialog lives in libDtHelp, so this toolbar belongs to every
 * help window of every application and to dthelpview.  One catalogue,
 * application "dthelp", name "viewer", serves them all; its settings are
 * ~/.dt/toolbars/dthelp.conf [viewer].
 *
 * The toolbar replaces the vertical Backtrack / History... / Index... /
 * Top Level button column that used to sit beside the topic tree.  Every
 * item is also reachable from the menus: Navigate (Backtrack, Home Topic,
 * All Volumes, History...), Search (Index...), File (Print..., New
 * Window...) and Edit (Copy).
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <X11/Intrinsic.h>
#include <X11/Xresource.h>
#include <Xm/Xm.h>
#include <Dt/Toolbar.h>

#include <Dt/Help.h>
#include "HelposI.h"
#include "HelpDialogP.h"
#include "HelpToolbarI.h"
#include "HelpNavI.h"

#define DtHELP_TB_APP   "dthelp"
#define DtHELP_TB_NAME  "viewer"

/* Message set 12 of DtHelp.msg holds the toolbar strings. */
#define TBMSG(n, s)     ((char *)_DTGETMESSAGE(12, (n), (s)))

enum {
    TB_BACK,
    TB_HOME_TOPIC,
    TB_TOP_LEVEL,
    TB_HISTORY,
    TB_INDEX,
    TB_PRINT,
    TB_COPY,
    TB_NEW_WINDOW,
    TB_COUNT
};

static XtCallbackProc tbProcs[TB_COUNT];

static const char *const tbDefaultLayout[] = {
    DtHELP_TB_BACK,
    DtHELP_TB_HOME_TOPIC,
    DtHELP_TB_TOP_LEVEL,
    DtTOOLBAR_SEPARATOR,
    DtHELP_TB_HISTORY,
    DtHELP_TB_INDEX,
    DtTOOLBAR_FLEXIBLE_SPACE,
    DtHELP_TB_PRINT,
    nullptr
};

/*
 * Every item runs the same help dialog callback as its menu entry, with
 * the dialog of this toolbar instance as client data.
 */
static void
ActivateItem(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
    intptr_t i = (intptr_t)item_data;

    if (cbs == nullptr || cbs->instance_data == nullptr)
        return;
    if (i < 0 || i >= TB_COUNT || tbProcs[i] == nullptr)
        return;
    tbProcs[i](cbs->widget, cbs->instance_data, nullptr);
}

DtToolbarCatalog
_DtHelpToolbarCatalog(Widget w, const _DtHelpToolbarProcs *procs)
{
    DtToolbarCatalog cat;
    Widget root;

    cat = DtToolbarCatalogFind(DtHELP_TB_APP, DtHELP_TB_NAME);
    if (cat != nullptr)
        return cat;

    if (procs != nullptr) {
        tbProcs[TB_BACK]       = procs->back;
        tbProcs[TB_HOME_TOPIC] = procs->homeTopic;
        tbProcs[TB_TOP_LEVEL]  = procs->topLevel;
        tbProcs[TB_HISTORY]    = procs->history;
        tbProcs[TB_INDEX]      = procs->index;
        tbProcs[TB_PRINT]      = procs->print;
        tbProcs[TB_COPY]       = procs->copy;
        tbProcs[TB_NEW_WINDOW] = procs->newWindow;
    }

    /* The catalogue outlives any one help dialog: hand it the root of the
     * widget tree (the application shell), not the dialog's own shell. */
    root = w;
    while (root != nullptr && XtParent(root) != nullptr)
        root = XtParent(root);

    {
        const char *navigation = TBMSG(18, "Navigation");
        const char *topic = TBMSG(19, "Topic");
        DtToolbarItem items[TB_COUNT] = {
            [TB_BACK] = {
                .id = DtHELP_TB_BACK,
                .label = TBMSG(2, "Back"),
                .tooltip = TBMSG(3, "Go back to the previous topic"),
                .icon = "go-previous",
                .group = navigation,
            },
            [TB_HOME_TOPIC] = {
                .id = DtHELP_TB_HOME_TOPIC,
                .label = TBMSG(4, "Home Topic"),
                .tooltip = TBMSG(5, "Go to the first topic of this help volume"),
                .icon = "go-home",
                .group = navigation,
            },
            [TB_TOP_LEVEL] = {
                .id = DtHELP_TB_TOP_LEVEL,
                .label = TBMSG(6, "All Volumes"),
                .tooltip = TBMSG(7, "Show the list of all help volumes"),
                .icon = "help-contents",
                .group = navigation,
            },
            [TB_HISTORY] = {
                .id = DtHELP_TB_HISTORY,
                .label = TBMSG(8, "History"),
                .tooltip = TBMSG(9, "Show the topics and volumes you have visited"),
                .icon = "document-open-recent",
                .group = navigation,
            },
            [TB_INDEX] = {
                .id = DtHELP_TB_INDEX,
                .label = TBMSG(10, "Index"),
                .tooltip = TBMSG(11, "Search the index of this and other help volumes"),
                .icon = "help-index",
                .group = navigation,
            },
            [TB_PRINT] = {
                .id = DtHELP_TB_PRINT,
                .label = TBMSG(12, "Print"),
                .tooltip = TBMSG(13, "Print this topic or volume"),
                .icon = "document-print",
                .group = topic,
            },
            [TB_COPY] = {
                .id = DtHELP_TB_COPY,
                .label = TBMSG(14, "Copy"),
                .tooltip = TBMSG(15, "Copy the selected text"),
                .icon = "edit-copy",
                .group = topic,
            },
            [TB_NEW_WINDOW] = {
                .id = DtHELP_TB_NEW_WINDOW,
                .label = TBMSG(16, "New Window"),
                .tooltip = TBMSG(17, "Open this topic in another help window"),
                .icon = "window-new",
                .group = topic,
            },
        };

        for (intptr_t i = 0; i < TB_COUNT; i++) {
            items[i].kind = DtTOOLBAR_PUSH;
            items[i].activate = ActivateItem;
            items[i].item_data = (XtPointer)i;
        }

        cat = DtToolbarCatalogCreate(root, DtHELP_TB_APP, DtHELP_TB_NAME,
                                     TBMSG(1, "Help Viewer"),
                                     items, TB_COUNT, tbDefaultLayout, 0);
    }

    /* All Volumes and New Window exist only in help dialogs created with
     * DtNshowTopLevelButton / DtNshowNewWindowButton (dthelpview).  They
     * become available when the first such dialog is created. */
    if (cat != nullptr) {
        DtToolbarCatalogSetItemAvailable(cat, DtHELP_TB_TOP_LEVEL, False);
        DtToolbarCatalogSetItemAvailable(cat, DtHELP_TB_NEW_WINDOW, False);
    }
    return cat;
}

/*
 * The help dialog's own render tables are the help reading fonts (in a
 * session without Style Manager resources a fixed-width font), so the
 * toolbar would inherit them for its labels.  Like menu bars and dialogs
 * in a CDE session, the toolbar uses the desktop UI font instead: the
 * Style Manager's *systemFont, else the CDE "system" interface font of
 * the small size class, which CK Core Motif maps to the sans-serif UI font
 * at the display's scale.  Returns NULL if neither converts.
 */
#define DtHELP_TB_DEFAULT_FONT \
    "-dt-interface system-medium-r-normal-s*-*-*-*-*-*-*-*-*:"

static XmRenderTable
ToolbarRenderTable(Widget w)
{
    Display *dpy = XtDisplay(w);
    String appName = nullptr, appClass = nullptr;
    char name[256], cls[256];
    char *type = nullptr;
    XrmValue value = { 0, nullptr };
    const char *font = nullptr;
    XrmValue from, to;
    XmRenderTable rt = nullptr;

    XtGetApplicationNameAndClass(dpy, &appName, &appClass);
    snprintf(name, sizeof(name), "%s.systemFont", appName ? appName : "dthelp");
    snprintf(cls, sizeof(cls), "%s.SystemFont", appClass ? appClass : "Dthelp");
    if (XrmGetResource(XtDatabase(dpy), name, cls, &type, &value)
        && value.addr != nullptr && ((char *)value.addr)[0] != '\0')
        font = (const char *)value.addr;

    for (int pass = 0; pass < 2 && rt == nullptr; pass++) {
        const char *spec = pass == 0 ? font : DtHELP_TB_DEFAULT_FONT;
        if (spec == nullptr)
            continue;
        from.addr = (XPointer)spec;
        from.size = (unsigned int)strlen(spec) + 1;
        to.addr = (XPointer)&rt;
        to.size = sizeof(rt);
        if (!XtConvertAndStore(w, XmRString, &from, XmRRenderTable, &to))
            rt = nullptr;
    }
    return rt;
}

void
_DtHelpToolbarCreate(DtHelpDialogWidget hw)
{
    Arg args[2];
    Cardinal n = 0;
    XmRenderTable rt;

    DtToolbarCatalog cat;
    DtToolbar tb;

    hw->help_dialog.tb.toolbar = nullptr;
    hw->help_dialog.tb.toolbarArea = nullptr;

    cat = DtToolbarCatalogFind(DtHELP_TB_APP, DtHELP_TB_NAME);
    if (cat == nullptr)
        return;

    if (hw->help_dialog.browser.showTopLevelBtn)
        DtToolbarCatalogSetItemAvailable(cat, DtHELP_TB_TOP_LEVEL, True);
    if (hw->help_dialog.menu.showDupBtn)
        DtToolbarCatalogSetItemAvailable(cat, DtHELP_TB_NEW_WINDOW, True);

    /* The toolbar container is an XmForm: its button and label render
     * tables reach the toolbar buttons and the overflow button. */
    rt = ToolbarRenderTable((Widget)hw);
    if (rt != nullptr) {
        XtSetArg(args[n], XmNbuttonRenderTable, rt); n++;
        XtSetArg(args[n], XmNlabelRenderTable, rt); n++;
    }
    tb = DtToolbarCreate(cat, (Widget)hw, "toolbar", (XtPointer)hw,
                         args, n);
    if (tb == nullptr)
        return;
    hw->help_dialog.tb.toolbar = tb;
    hw->help_dialog.tb.toolbarArea = DtToolbarGetWidget(tb);
}

static void
SetSensitive(Widget w, int sensitive)
{
    if (w != nullptr)
        XtSetSensitive(w, sensitive ? True : False);
}

void
_DtHelpSyncNavigation(DtHelpDialogWidget hw)
{
    _DtHelpNavInput in;
    _DtHelpNavState s;
    DtToolbar tb = hw->help_dialog.tb.toolbar;

    in.jumpNodes = hw->help_dialog.backtr.totalJumpNodes;
    in.hasHistory = hw->help_dialog.history.pHistoryListHead != nullptr;
    in.homeTopicApplies = hw->help_dialog.tb.homeTopicSensitive;
    in.showTopLevel = hw->help_dialog.browser.showTopLevelBtn;
    in.topLevelApplies = hw->help_dialog.tb.topLevelSensitive;
    in.showNewWindow = hw->help_dialog.menu.showDupBtn;
    s = _DtHelpComputeNavigation(&in);

    SetSensitive(hw->help_dialog.menu.backBtn, s.back);
    SetSensitive(hw->help_dialog.menu.popupBackBtn, s.back);
    SetSensitive(hw->help_dialog.menu.topBtn, s.homeTopic);
    SetSensitive(hw->help_dialog.menu.popupTopBtn, s.homeTopic);
    SetSensitive(hw->help_dialog.menu.historyBtn, s.history);
    SetSensitive(hw->help_dialog.tb.topLevelBtn, s.topLevel);

    if (tb == nullptr)
        return;
    DtToolbarSetSensitive(tb, DtHELP_TB_BACK, s.back);
    DtToolbarSetSensitive(tb, DtHELP_TB_HOME_TOPIC, s.homeTopic);
    DtToolbarSetSensitive(tb, DtHELP_TB_TOP_LEVEL, s.topLevel);
    DtToolbarSetSensitive(tb, DtHELP_TB_HISTORY, s.history);
    DtToolbarSetSensitive(tb, DtHELP_TB_NEW_WINDOW, s.newWindow);
}
