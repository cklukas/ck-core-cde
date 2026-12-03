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
 * HelpToolbarI.h - toolbar of the general help dialog (DtHelpDialog)
 *
 * Every DtHelpDialog (dthelpview and the help window of every desktop
 * application) shows the shared DtToolbar of application "dthelp",
 * catalogue "viewer", directly under its menu bar.  The settings live in
 * ~/.dt/toolbars/dthelp.conf and apply to all help windows of all
 * applications.
 */
#ifndef _HelpToolbarI_h
#define _HelpToolbarI_h

#include <X11/Intrinsic.h>
#include <Dt/Toolbar.h>
#include "HelpDialogP.h"

/* Catalogue ids (stable, written to dthelp.conf). */
#define DtHELP_TB_BACK          "backtrack"
#define DtHELP_TB_HOME_TOPIC    "homeTopic"
#define DtHELP_TB_TOP_LEVEL     "topLevel"
#define DtHELP_TB_HISTORY       "history"
#define DtHELP_TB_INDEX         "index"
#define DtHELP_TB_PRINT         "print"
#define DtHELP_TB_COPY          "copy"
#define DtHELP_TB_NEW_WINDOW    "newWindow"

/* The commands the toolbar items run; all are ordinary help dialog
 * callbacks called with the dialog as client data. */
typedef struct {
    XtCallbackProc back;
    XtCallbackProc homeTopic;
    XtCallbackProc topLevel;
    XtCallbackProc history;
    XtCallbackProc index;
    XtCallbackProc print;
    XtCallbackProc copy;
    XtCallbackProc newWindow;
} _DtHelpToolbarProcs;

/* Returns the process-wide "dthelp"/"viewer" catalogue, creating it on the
 * first call.  `w` is any widget of the calling help dialog. */
DtToolbarCatalog _DtHelpToolbarCatalog(Widget w,
                                       const _DtHelpToolbarProcs *procs);

/* Creates the toolbar instance of `hw` (after its menu bar). */
void _DtHelpToolbarCreate(DtHelpDialogWidget hw);

/* Brings the navigation commands of `hw` up to date in one place: the
 * Navigate menu, the display-area popup menu and the toolbar.  Back needs a
 * previous topic, History a non-empty history, Home Topic and All Volumes
 * follow the flags in hw->help_dialog.tb. */
void _DtHelpSyncNavigation(DtHelpDialogWidget hw);

#endif /* _HelpToolbarI_h */
