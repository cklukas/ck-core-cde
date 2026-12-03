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
 */

/*
 * MailToolbar.C -- catalogues of the Mailer's toolbars.
 *
 * Every item also exists as a menu entry or a keyboard shortcut; the
 * tooltip names the shortcut.  The tables below are also read by
 * tests/check-toolbar-catalogue.py, which checks ids, the default
 * layouts, the icons and the DtMail.msg set 28 strings, so keep one
 * DTMAIL_TB_ITEM per line.
 */
#include <stdlib.h>
#include <string.h>

#include <Xm/Xm.h>
#include <Xm/RowColumn.h>
#include <Xm/SeparatoG.h>

#include <DtMail/DtMail.hh>
#include "RoamApp.h"
#include "RoamMenuWindow.h"
#include "SendMsgDialog.h"
#include "MailMsg.h"
#include "Help.hh"
#include "DtMailHelp.hh"
#include "MailToolbar.h"
#include "MailToolbarImport.h"

struct DtMailTbSpec {
    const char         *id;
    int                 label_msg;
    const char         *label;
    int                 tip_msg;
    const char         *tooltip;
    const char         *icon;
    int                 group;      /* index into tb_groups */
    DtToolbarItemKind   kind;
    unsigned int        flags;
};

#define DTMAIL_TB_ITEM(id, lm, label, tm, tip, icon, group, kind, flags) \
    { id, lm, label, tm, tip, icon, group, kind, flags }

struct DtMailTbText {
    int         msg;
    const char *text;
};

/* Palette headings of the Customize dialog. */
enum {
    TB_GROUP_MAIL, TB_GROUP_REPLY, TB_GROUP_ORGANIZE, TB_GROUP_FIND,
    TB_GROUP_VIEW, TB_GROUP_MESSAGE, TB_GROUP_EDIT, TB_GROUP_TOOLS
};

static const DtMailTbText tb_groups[] = {
    { 3, "Mail" },
    { 4, "Reply" },
    { 5, "Organize" },
    { 6, "Find and Navigate" },
    { 7, "View" },
    { 8, "Message" },
    { 9, "Edit" },
    { 10, "Tools" },
};

static const DtMailTbText tb_title_main    = { 1, "Mailer" };
static const DtMailTbText tb_title_compose = { 2, "Mailer Compose Window" };

/* Mailbox window ([main]). */
static const DtMailTbSpec main_specs[] = {
DTMAIL_TB_ITEM("compose", 11, "New Message", 12, "Write a new message (Ctrl+N)", "mail-message-new", TB_GROUP_MAIL, DtTOOLBAR_PUSH, DtTOOLBAR_IMPORTANT),
DTMAIL_TB_ITEM("getMail", 13, "Get Mail", 14, "Check for new mail and synchronize remote accounts", "mail-send-receive", TB_GROUP_MAIL, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("reply", 15, "Reply", 16, "Reply to the sender of the selected message (R)", "mail-reply-sender", TB_GROUP_REPLY, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("replyAll", 17, "Reply All", 18, "Reply to the sender and all recipients of the selected message (A)", "mail-reply-all", TB_GROUP_REPLY, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("forward", 19, "Forward", 20, "Forward the selected message to someone else (F)", "mail-forward", TB_GROUP_REPLY, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("archive", 21, "Archive", 22, "Move the selected messages to the Archive folder (E)", "mail-archive", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("star", 23, "Star", 24, "Star or unstar the selected messages (S)", "mail-mark-important", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("readUnread", 25, "Read/Unread", 26, "Mark the selected messages as read or unread (U)", "mail-mark-unread", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("junk", 27, "Junk", 28, "Move the selected messages to the Junk folder", "mail-mark-junk", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("delete", 29, "Delete", 30, "Delete the selected messages; Undelete brings them back (Delete)", "user-trash", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("undelete", 31, "Undelete", 32, "Restore the last deleted message", "edit-undo", TB_GROUP_ORGANIZE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("moveTo", 33, "Move To", 34, "Move the selected messages to another mailbox", "mail-move", TB_GROUP_ORGANIZE, DtTOOLBAR_MENU, 0),
DTMAIL_TB_ITEM("previousMessage", 35, "Previous", 36, "Show the previous message (K)", "go-up", TB_GROUP_FIND, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("nextMessage", 37, "Next", 38, "Show the next message (J)", "go-down", TB_GROUP_FIND, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("search", 39, "Search", 40, "Filter the message list as you type (Ctrl+/)", "edit-find", TB_GROUP_FIND, DtTOOLBAR_TOGGLE, 0),
DTMAIL_TB_ITEM("findMessages", 41, "Find Messages", 42, "Find messages by sender, subject or text", "system-search", TB_GROUP_FIND, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("print", 43, "Print", 44, "Print the selected messages", "document-print", TB_GROUP_MAIL, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("openMessage", 45, "Open in Window", 46, "Open the selected message in its own window", "window-new", TB_GROUP_MAIL, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("folders", 47, "Folders", 48, "Show or hide the accounts and folders sidebar (Ctrl+B)", "view-sidebar", TB_GROUP_VIEW, DtTOOLBAR_TOGGLE, 0),
DTMAIL_TB_ITEM("threads", 49, "Threads", 50, "Group messages by conversation", "mail-thread", TB_GROUP_VIEW, DtTOOLBAR_TOGGLE, 0),
};

static const char *const main_layout[] = {
    "compose", "getMail", DtTOOLBAR_SEPARATOR,
    "reply", "replyAll", "forward", DtTOOLBAR_SEPARATOR,
    "archive", "star", "junk", "delete", DtTOOLBAR_SEPARATOR,
    "moveTo", DtTOOLBAR_FLEXIBLE_SPACE,
    "search",
    NULL
};

/* Compose window ([compose]). */
static const DtMailTbSpec compose_specs[] = {
DTMAIL_TB_ITEM("composeSend", 51, "Send", 52, "Send this message", "mail-send", TB_GROUP_MESSAGE, DtTOOLBAR_PUSH, DtTOOLBAR_IMPORTANT),
DTMAIL_TB_ITEM("composeAttach", 53, "Attach", 54, "Attach a file to this message", "mail-attachment", TB_GROUP_MESSAGE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeInclude", 55, "Include File", 56, "Insert the text of a file at the cursor", "insert-text", TB_GROUP_MESSAGE, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeTemplates", 69, "Templates", 70, "Insert a saved template", "text-x-generic-template", TB_GROUP_MESSAGE, DtTOOLBAR_MENU, 0),
DTMAIL_TB_ITEM("composeUndo", 57, "Undo", 58, "Undo the last edit", "edit-undo", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeCut", 59, "Cut", 60, "Cut the selected text", "edit-cut", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeCopy", 61, "Copy", 62, "Copy the selected text", "edit-copy", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composePaste", 63, "Paste", 64, "Paste text at the cursor", "edit-paste", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeFindChange", 65, "Find and Replace", 66, "Find or replace text in this message", "edit-find-replace", TB_GROUP_TOOLS, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeSpell", 67, "Check Spelling", 68, "Check the spelling of this message", "tools-check-spelling", TB_GROUP_TOOLS, DtTOOLBAR_PUSH, 0),
DTMAIL_TB_ITEM("composeWrap", 71, "Wrap Lines", 72, "Wrap long lines to the window width", "format-text-wrap", TB_GROUP_TOOLS, DtTOOLBAR_TOGGLE, 0),
};

static const char *const compose_layout[] = {
    "composeSend", "composeAttach", DtTOOLBAR_SEPARATOR,
    "composeUndo", "composeCut", "composeCopy", "composePaste",
    DtTOOLBAR_SEPARATOR,
    "composeFindChange", "composeSpell", DtTOOLBAR_SEPARATOR,
    "composeTemplates",
    NULL
};

#define TB_TEXT(msg, text) CATGETS(DT_catd, DTMAIL_TOOLBAR_MSG_SET, msg, text)

/* ------------------------------------------------------------------ */
/* Dispatch into the window objects                                    */
/* ------------------------------------------------------------------ */

static void
main_activate(DtToolbarCallbackStruct *cbs, XtPointer)
{
    RoamMenuWindow *rmw = (RoamMenuWindow *) cbs->instance_data;
    if (rmw)
        rmw->toolbarActivate(cbs);
}

static void
main_menu(DtToolbar tb, const char *id, Widget pulldown, XtPointer)
{
    RoamMenuWindow *rmw = (RoamMenuWindow *) DtToolbarGetInstanceData(tb);
    if (rmw && id && strcmp(id, "moveTo") == 0)
        rmw->toolbarFillMoveMenu(pulldown);
}

static void
compose_activate(DtToolbarCallbackStruct *cbs, XtPointer)
{
    SendMsgDialog *smd = (SendMsgDialog *) cbs->instance_data;
    if (smd)
        smd->toolbarActivate(cbs);
}

static void
compose_menu(DtToolbar tb, const char *id, Widget pulldown, XtPointer)
{
    SendMsgDialog *smd = (SendMsgDialog *) DtToolbarGetInstanceData(tb);
    if (smd && id && strcmp(id, "composeTemplates") == 0)
        smd->toolbarFillTemplatesMenu(pulldown);
}

/* Keep the context help the old text buttons had. */
static void
main_item_hook(DtToolbar, const char *id, Widget button, XtPointer)
{
    if (!id || !button)
        return;
    if (strcmp(id, "reply") == 0)
        XtAddCallback(button, XmNhelpCallback, HelpCB, (void *)DTMAILREPLYBTNID);
    else if (strcmp(id, "delete") == 0)
        XtAddCallback(button, XmNhelpCallback, HelpCB, (void *)DTMAILDELBTNID);
    else
        XtAddCallback(button, XmNhelpCallback, HelpCB, (void *)DTMAILWINDOWID);
}

static void
compose_item_hook(DtToolbar, const char *, Widget button, XtPointer)
{
    if (button)
        XtAddCallback(button, XmNhelpCallback, HelpCB, (void *)DTMAILCOMPOSEWINDOW);
}

/* ------------------------------------------------------------------ */
/* Catalogues                                                          */
/* ------------------------------------------------------------------ */

static DtToolbarItem *
build_items(const DtMailTbSpec *specs, Cardinal n, DtToolbarProc activate,
            DtToolbarMenuProc menu)
{
    DtToolbarItem *items = (DtToolbarItem *) calloc(n, sizeof(DtToolbarItem));
    if (!items)
        return NULL;
    for (Cardinal i = 0; i < n; i++) {
        const DtMailTbText *g = &tb_groups[specs[i].group];
        items[i].id = specs[i].id;
        items[i].label = TB_TEXT(specs[i].label_msg, specs[i].label);
        items[i].tooltip = TB_TEXT(specs[i].tip_msg, specs[i].tooltip);
        items[i].icon = specs[i].icon;
        items[i].group = TB_TEXT(g->msg, g->text);
        items[i].kind = specs[i].kind;
        items[i].flags = specs[i].flags;
        items[i].activate = activate;
        items[i].menu = specs[i].kind == DtTOOLBAR_MENU ? menu : NULL;
    }
    return items;
}

static void
import_mailrc_toolbar(DtToolbarCatalog cat)
{
    if (!cat || DtToolbarCatalogHasUserLayout(cat))
        return;

    DtMailEnv error;
    DtMail::Session *session = theRoamApp.session() ?
                               theRoamApp.session()->session() : NULL;
    if (!session)
        return;
    DtMail::MailRc *mailrc = session->mailRc(error);
    if (!mailrc || error.isSet())
        return;

    const char *commands = NULL;
    error.clear();
    mailrc->getValue(error, "toolbarcommands", &commands);
    if (error.isSet() || !commands) {
        if (commands)
            free((void *) commands);
        return;
    }

    const char *ids[DtTOOLBAR_MAX_LAYOUT_ENTRIES];
    int n = dtmail_toolbar_import_commands(commands, ids,
                                           DtTOOLBAR_MAX_LAYOUT_ENTRIES);
    free((void *) commands);
    if (n <= 0)
        return;

    const char *usetext = NULL;
    error.clear();
    mailrc->getValue(error, "toolbarusetext", &usetext);
    Boolean labels = (!error.isSet()) ? TRUE : FALSE;
    if (usetext)
        free((void *) usetext);

    DtToolbarCatalogSetLayout(cat, ids, (Cardinal) n);
    if (labels)
        DtToolbarCatalogSetLabelMode(cat, DtTOOLBAR_ICONS_AND_LABELS);
}

DtToolbarCatalog
dtmail_toolbar_main_catalog(Widget app_shell)
{
    DtToolbarCatalog cat = DtToolbarCatalogFind(DTMAIL_TOOLBAR_APP,
                                                DTMAIL_TOOLBAR_MAIN);
    if (cat || !app_shell)
        return cat;

    Cardinal n = XtNumber(main_specs);
    DtToolbarItem *items = build_items(main_specs, n, main_activate, main_menu);
    if (!items)
        return NULL;
    cat = DtToolbarCatalogCreate(app_shell, DTMAIL_TOOLBAR_APP,
                                 DTMAIL_TOOLBAR_MAIN,
                                 TB_TEXT(tb_title_main.msg, tb_title_main.text),
                                 items, n, main_layout, 0);
    free(items);
    if (cat) {
        DtToolbarCatalogSetItemHook(cat, main_item_hook, NULL);
        import_mailrc_toolbar(cat);
    }
    return cat;
}

DtToolbarCatalog
dtmail_toolbar_compose_catalog(Widget app_shell)
{
    DtToolbarCatalog cat = DtToolbarCatalogFind(DTMAIL_TOOLBAR_APP,
                                                DTMAIL_TOOLBAR_COMPOSE);
    if (cat || !app_shell)
        return cat;

    Cardinal n = XtNumber(compose_specs);
    DtToolbarItem *items = build_items(compose_specs, n, compose_activate,
                                       compose_menu);
    if (!items)
        return NULL;
    cat = DtToolbarCatalogCreate(app_shell, DTMAIL_TOOLBAR_APP,
                                 DTMAIL_TOOLBAR_COMPOSE,
                                 TB_TEXT(tb_title_compose.msg,
                                         tb_title_compose.text),
                                 items, n, compose_layout, 0);
    free(items);
    if (cat)
        DtToolbarCatalogSetItemHook(cat, compose_item_hook, NULL);
    return cat;
}

void
dtmail_toolbar_add_menu_entries(DtToolbarCatalog cat, Widget pulldown,
                                int position)
{
    if (!cat || !pulldown)
        return;

    WidgetList kids = NULL;
    Cardinal before = 0, after = 0;
    XtVaGetValues(pulldown, XmNnumChildren, &before, NULL);

    XtVaCreateManagedWidget("toolbarSeparator", xmSeparatorGadgetClass,
                            pulldown, NULL);
    DtToolbarCreateMenuEntries(cat, pulldown,
                               DtTOOLBAR_MENU_SHOW_TOOLBAR |
                               DtTOOLBAR_MENU_CUSTOMIZE);
    if (position < 0)
        return;

    /* Move the new entries (the last children) to `position`. */
    XtVaGetValues(pulldown, XmNchildren, &kids, XmNnumChildren, &after, NULL);
    if (!kids || after <= before)
        return;
    Cardinal count = after - before;
    Widget *added = (Widget *) malloc(count * sizeof(Widget));
    if (!added)
        return;
    memcpy(added, kids + before, count * sizeof(Widget));
    for (Cardinal i = 0; i < count; i++)
        XtVaSetValues(added[i], XmNpositionIndex, (short)(position + (int) i),
                      NULL);
    free(added);
}
