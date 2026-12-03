/*
 * CDE - Common Desktop Environment
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */
/*
 * DtToolbarUI.h -- the Print Manager toolbar (shared DtToolbar component).
 *
 * The toolbar sits in the XmMainWindow command-window slot directly under
 * the menu bar of the Print Manager (dtprintinfo -all) and Printer Jobs
 * windows.  Its commands reuse the object actions of DtApp, and its state
 * follows the selection (DtWorkArea::NotifySelected) and every printer or
 * job list update.  Settings: ~/.dt/toolbars/dtprintinfo.conf [printers].
 */

#ifndef DTTOOLBARUI_H
#define DTTOOLBARUI_H

#include <Dt/Toolbar.h>

class DtApp;
class DtMainW;

class DtPrintToolbar
{
 public:
   // Create the catalogue, the View menu entries and the toolbar of
   // app->window.  Does nothing in the Desktop Printers (-edit) window.
   static void Create(DtApp *app, bool queue_admin);

   // DtToolbarUpdateProc; instance_data is the DtMainW.
   static void Update(DtToolbar tb, XtPointer instance_data);

   // Read the printer and job lists again without rebuilding the window.
   static void Refresh(DtApp *app);
};

#endif // DTTOOLBARUI_H
