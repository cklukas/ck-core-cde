/*
 * toolbar.h -- Calendar main-window toolbar on the shared DtToolbar
 * component (libDtWidget, <Dt/Toolbar.h>).
 *
 * The catalogue (every command that may appear on the toolbar) and the
 * default layout live in toolbar.c.  The settings (shown, labels, button
 * order) are kept by the library in ~/.dt/toolbars/dtcm.conf, section
 * [main].
 */
#ifndef DTCM_TOOLBAR_H
#define DTCM_TOOLBAR_H

#include <Dt/Toolbar.h>
#include "calendar.h"

/* The catalogue, created on first use (the View menu needs it before the
 * toolbar exists). */
extern DtToolbarCatalog	dtcm_toolbar_catalog(Calendar *c);

/* Create c->toolbar (the always-managed area under the menu bar that other
 * main-window widgets attach below) and the toolbar inside it. */
extern void		dtcm_toolbar_create(Calendar *c);

/* View > Show Toolbar and Customize Toolbar... */
extern void		dtcm_toolbar_add_menu_entries(Calendar *c, Widget pane);

/* Mark the Day/Week/Month/Year/Agenda radio item `id` ("viewDay" ...) as
 * the current view.  Never runs the view switch itself. */
extern void		dtcm_toolbar_sync_view(Calendar *c, const char *id);

/* Recompute sensitivity and toggle state (coalesced; cheap to call). */
extern void		dtcm_toolbar_update(Calendar *c);

#endif /* DTCM_TOOLBAR_H */
