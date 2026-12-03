/*
 * Toolbar.h - the File Manager toolbar (catalogue "browser" of the shared
 *             DtToolbar component in libDtWidget, <Dt/Toolbar.h>).
 *
 * dtfile owns only the catalogue of commands, their dispatch and their
 * state; the library draws the toolbar, its right-click menu, the
 * Customize dialog and the settings file ~/.dt/toolbars/dtfile.conf.
 * The Trash window has no toolbar.
 */

#ifndef _Dtfile_Toolbar_h
#define _Dtfile_Toolbar_h

#include <X11/Intrinsic.h>
#include <Xm/Xm.h>
#include "Encaps.h"
#include "FileMgr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Create the toolbar of a browser window in `area`, the command area from
 * DtToolbarCreateMainWindowArea(); `follower` (the header with shelf, path
 * and tab bar) is attached below it and moves up when it is hidden. */
void DtfileToolbarCreate(FileMgrRec *rec, Widget area, Widget follower);

/* Forget the window before its widgets are destroyed. */
void DtfileToolbarDetach(FileMgrRec *rec);

/* Add Show Toolbar and Customize Toolbar... to the (shared) View pane,
 * before `before` (the first entry of the following group), followed by a
 * separator. */
void DtfileToolbarCreateMenuEntries(Widget view_pane, Widget before);

/* Recompute sensitivity and toggle state (coalesced).  The rec may belong
 * to a window without toolbar; the call is then ignored. */
void DtfileToolbarRequestUpdate(FileMgrRec *rec);
void DtfileToolbarRequestUpdateAll(void);

#ifdef __cplusplus
}
#endif

#endif /* _Dtfile_Toolbar_h */
