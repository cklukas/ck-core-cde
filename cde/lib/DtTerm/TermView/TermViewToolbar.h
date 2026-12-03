/*
 * CDE - Common Desktop Environment
 *
 * TermViewToolbar.h -- the dtterm toolbar ("dtterm"/"terminal" catalogue of
 * the shared DtToolbar component).
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */

#ifndef	_Dt_TermViewToolbar_h
#define	_Dt_TermViewToolbar_h

#include <Xm/Xm.h>
#include <Dt/Toolbar.h>

#ifdef	__cplusplus
extern "C" {
#endif	/* __cplusplus */

/* The process-wide terminal toolbar catalogue, created on first use from
 * any widget of the application.  May return NULL. */
extern DtToolbarCatalog
_DtTermViewToolbarCatalog
(
    Widget		  ref
);

/* Create the toolbar of one DtTermView window as a child of the view.  The
 * view lays it out between its menu bar and its terminal. */
extern void
_DtTermViewToolbarCreate
(
    Widget		  termView
);

/* Recompute the sensitivity of the window's toolbar buttons soon (selection,
 * font size or clone availability changed).  Safe without a toolbar. */
extern void
_DtTermViewToolbarRequestUpdate
(
    Widget		  termView
);

#ifdef	__cplusplus
} /* close scope of 'extern "C"'... */
#endif	/* __cplusplus */

#endif	/* _Dt_TermViewToolbar_h */
