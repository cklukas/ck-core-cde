/*
 * padToolbar.h -- the Text Editor's command toolbar (shared DtToolbar).
 *
 * The toolbar is the row under the menu bar.  Its catalogue ("dtpad",
 * "editor") lists the File, Edit, Tabs, Options and Format commands that
 * also exist in the menus; its settings live in ~/.dt/toolbars/dtpad.conf.
 */
#ifndef DTPAD_PAD_TOOLBAR_H
#define DTPAD_PAD_TOOLBAR_H

#include "dtpad.h"

/* Create the toolbar of pPad's main window and return the command-window
 * area that holds it (pass it to XmMainWindowSetAreas).  Call once per
 * Editor, after the menu bar and the work area exist. */
Widget DtpadCreateToolbar(Editor *pPad);

/* Add "Show Toolbar" and "Customize Toolbar..." to the Options menu. */
void DtpadPopulateOptionsMenuToolbar(Editor *pPad, Widget options_pane);

/* Recompute the sensitivity and toggle state of pPad's toolbar from the
 * menus and the editor state.  Coalesced; safe before the toolbar exists. */
void DtpadToolbarUpdate(Editor *pPad);

#endif /* DTPAD_PAD_TOOLBAR_H */
