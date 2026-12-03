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
 * MailToolbar.h -- the Mailer's catalogues for the shared CDE toolbar
 * (Dt/Toolbar.h).
 *
 * Two catalogues share ~/.dt/toolbars/dtmail.conf:
 *   [main]     the mailbox window (RoamMenuWindow)
 *   [compose]  the compose window (SendMsgDialog)
 * Each is created once per process; every window creates its own
 * instance with itself as instance_data.
 */
#ifndef DTMAIL_MAIL_TOOLBAR_H
#define DTMAIL_MAIL_TOOLBAR_H

#include <Dt/Toolbar.h>

#define DTMAIL_TOOLBAR_APP      "dtmail"
#define DTMAIL_TOOLBAR_MAIN     "main"
#define DTMAIL_TOOLBAR_COMPOSE  "compose"

/* Message set of DtMail.msg holding the toolbar strings. */
#define DTMAIL_TOOLBAR_MSG_SET  28

/* The catalogue of the mailbox window; created on first use with the
 * application's long-lived shell.  On first creation a Solaris-era
 * ~/.mailrc toolbar (toolbarcommands, toolbarusetext) is imported once
 * when the settings file has no main-window layout yet. */
DtToolbarCatalog dtmail_toolbar_main_catalog(Widget app_shell);

/* The catalogue of the compose window. */
DtToolbarCatalog dtmail_toolbar_compose_catalog(Widget app_shell);

/* Append a separator, "Show Toolbar" and "Customize Toolbar..." to a
 * pulldown.  position < 0 appends; otherwise the three entries start at
 * that XmNpositionIndex. */
void dtmail_toolbar_add_menu_entries(DtToolbarCatalog cat, Widget pulldown,
                                     int position);

#endif /* DTMAIL_MAIL_TOOLBAR_H */
