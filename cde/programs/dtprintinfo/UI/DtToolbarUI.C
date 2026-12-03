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
 * DtToolbarUI.C -- the Print Manager toolbar (see DtToolbarUI.h).
 */

#include "DtToolbarUI.h"
#include "DtToolbarState.h"
#include "DtApp.h"
#include "DtMainW.h"
#include "DtWorkArea.h"
#include "DtPrinterIcon.h"
#include "DtPrtJobIcon.h"
#include "DtSetPref.h"
#include "Button.h"
#include "Sep.h"
#include "PrintJob.h"
#include "Queue.h"

#include "dtprintinfomsg.h"

#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// The selection the toolbar acts on, resolved from DtMainW's record.
struct ToolbarSelection
{
   BaseUI *obj;
   DtPrinterIcon *printer;  // selected printer, or the printer of the job
   DtPrtJobIcon *job;       // selected job
};

static void ResolveSelection(DtMainW *window, ToolbarSelection *sel)
{
   sel->obj = NULL;
   sel->printer = NULL;
   sel->job = NULL;

   // The recorded object may have been deleted since (a cancelled job, a
   // job list update); only trust the pointer while its id still exists.
   if (!window->toolbar_sel_id || !window->container ||
       !window->container->ObjectExists(window->toolbar_sel_id))
      return;
   BaseUI *obj = window->toolbar_sel;
   if (!obj || !obj->Selected() || !obj->Parent())
      return;

   if (obj->UIClass() == ICON &&
       obj->Parent()->UISubClass() == SCROLLED_ICON_LIST)
    {
      sel->obj = obj;
      sel->printer = (DtPrinterIcon *)obj;
    }
   else if (obj->UIClass() == ICON &&
            obj->Parent()->UISubClass() == SCROLLED_HORIZONTAL_ROW_COLUMN &&
            obj->Parent()->Parent() &&
            obj->Parent()->Parent()->UIClass() == ICON)
    {
      sel->obj = obj;
      sel->job = (DtPrtJobIcon *)obj;
      sel->printer = (DtPrinterIcon *)obj->Parent()->Parent();
    }
}

static bool JobCancelable(DtPrtJobIcon *job)
{
   if (getuid() == 0)
      return true;
   BaseObj *print_job = job->PrintJobObj();
   if (!print_job)
      return false;
   const char *user = getenv("LOGNAME");
   if (!user || !*user)
    {
      struct passwd *pw = getpwuid(getuid());
      user = pw ? pw->pw_name : NULL;
    }
   return DtPrintToolbarOwnerMatches(print_job->AttributeValue((char *)OWNER),
                                     user);
}

void DtPrintToolbar::Update(DtToolbar tb, XtPointer instance_data)
{
   DtMainW *window = (DtMainW *)instance_data;
   DtApp *app = (DtApp *)window->Parent();
   ToolbarSelection sel;
   ResolveSelection(window, &sel);

   DtPrintToolbarInput in;
   in.print_manager = app->app_mode == PRINT_MANAGER;
   in.queue_admin = app->queue_admin;
   in.have_printer = sel.printer != NULL;
   in.printer_open = sel.printer && sel.printer->Open();
   in.queue_up = sel.printer && sel.printer->PrintQueueUp();
   in.have_job = sel.job != NULL;
   in.job_cancelable = sel.job && JobCancelable(sel.job);

   unsigned int bits = DtPrintToolbarSensitive(&in);
   // While the window shuts down nothing may start.
   if (app->save_state)
      bits = 0;
   int i;
   for (i = 0; i < DTPT_N_COMMANDS; i++)
      DtToolbarSetSensitive(tb, DtPrintToolbarIds[i],
                            (bits & DTPT_BIT(i)) ? True : False);
}

void DtPrintToolbar::Refresh(DtApp *app)
{
   DtMainW *window = app->window;
   if (app->save_state || window->in_find)
      return;

   window->WorkingCursor(true);
   int i;
   for (i = 0; i < window->container->NumChildren(); i++)
    {
      BaseUI *child = window->container->Children()[i];
      if (child->UIClass() != ICON)
         continue;
      DtPrinterIcon *printer = (DtPrinterIcon *)child;
      printer->Update();
      // OpenClose on an open printer reads its job list again (as the
      // periodic update does); a remote query already running is left alone.
      if (printer->Visible() && printer->Open() && printer->updating == false)
         app->OpenClose(printer);
    }
   window->WorkingCursor(false);
   app->UpdateStatusLine();
   window->ToolbarRequestUpdate();
}

static void ActivateCB(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
   DtMainW *window = (DtMainW *)cbs->instance_data;
   DtApp *app = (DtApp *)window->Parent();
   int cmd = (int)(long)item_data;
   ToolbarSelection sel;
   ResolveSelection(window, &sel);

   switch (cmd)
    {
    case DTPT_SHOW_JOBS:
      if (sel.printer && sel.printer->Open() == false)
         app->ActionCB(sel.printer, (char *)OPEN);
      break;
    case DTPT_HIDE_JOBS:
      if (sel.printer && sel.printer->Open())
         app->ActionCB(sel.printer, (char *)CLOSE);
      break;
    case DTPT_CANCEL_JOB:
      if (sel.job)
         app->ActionCB(sel.job, (char *)CANCEL_PRINT_JOB);
      break;
    case DTPT_PROPERTIES:
      if (sel.obj)
         app->ActionCB(sel.obj, (char *)PROPERTY);
      break;
    case DTPT_FIND:
      app->ActionCB(window, (char *)FIND);
      break;
    case DTPT_PRINTER_LIST:
      app->ShowPrinterList();
      break;
    case DTPT_REFRESH:
      DtPrintToolbar::Refresh(app);
      break;
    case DTPT_START_QUEUE:
      if (sel.printer)
         app->ActionCB(sel.printer, (char *)START_QUEUE);
      break;
    case DTPT_STOP_QUEUE:
      if (sel.printer)
         app->ActionCB(sel.printer, (char *)STOP_QUEUE);
      break;
    case DTPT_OPTIONS:
      if (window->setPrefD)
         window->setPrefD->Visible(true);
      break;
    }
   window->ToolbarRequestUpdate();
}

static void HelpCB(DtToolbarCatalog, Widget, const char *, const char *,
                   XtPointer data)
{
   DtMainW *window = (DtMainW *)data;
   if (window->PrinterAppMode() == PRINT_MANAGER)
      window->DisplayHelp("MainWindowDE");
   else
      window->DisplayHelp("PJMainWindowDE");
}

static void RefreshMenuCB(void *data)
{
   DtPrintToolbar::Refresh((DtApp *)data);
}

void DtPrintToolbar::Create(DtApp *app, bool queue_admin)
{
   DtMainW *window = app->window;
   if (app->app_mode == CONFIG_PRINTERS || !window->viewMenu)
      return;

   const char *labels[DTPT_N_COMMANDS] =
   {
      MESSAGE(ToolbarShowJobsL), MESSAGE(ToolbarHideJobsL),
      MESSAGE(ToolbarCancelJobL), MESSAGE(ToolbarPropertiesL),
      MESSAGE(ToolbarFindL), MESSAGE(ToolbarPrinterListL),
      MESSAGE(ToolbarRefreshL), MESSAGE(ToolbarStartQueueL),
      MESSAGE(ToolbarStopQueueL), MESSAGE(ToolbarOptionsL)
   };
   const char *tips[DTPT_N_COMMANDS] =
   {
      MESSAGE(ToolbarShowJobsTipL), MESSAGE(ToolbarHideJobsTipL),
      MESSAGE(ToolbarCancelJobTipL), MESSAGE(ToolbarPropertiesTipL),
      MESSAGE(ToolbarFindTipL), MESSAGE(ToolbarPrinterListTipL),
      MESSAGE(ToolbarRefreshTipL), MESSAGE(ToolbarStartQueueTipL),
      MESSAGE(ToolbarStopQueueTipL), MESSAGE(ToolbarOptionsTipL)
   };
   const char *printers = MESSAGE(ToolbarGroupPrintersL);
   const char *jobs = MESSAGE(ToolbarGroupJobsL);
   const char *view = MESSAGE(ToolbarGroupViewL);
   const char *groups[DTPT_N_COMMANDS] =
   {
      printers, printers, jobs, jobs, jobs, view, view, printers, printers,
      view
   };

   DtToolbarItem items[DTPT_N_COMMANDS];
   memset(items, 0, sizeof(items));
   int i;
   for (i = 0; i < DTPT_N_COMMANDS; i++)
    {
      items[i].id = DtPrintToolbarIds[i];
      items[i].label = labels[i];
      items[i].tooltip = tips[i];
      items[i].icon = DtPrintToolbarIcons[i];
      items[i].group = groups[i];
      items[i].kind = DtTOOLBAR_PUSH;
      items[i].activate = ActivateCB;
      items[i].item_data = (XtPointer)(long)i;
    }

   DtToolbarCatalog cat = DtToolbarCatalogCreate(app->BaseWidget(),
                                                 "dtprintinfo", "printers",
                                                 window->Name(), items,
                                                 DTPT_N_COMMANDS,
                                                 DtPrintToolbarDefaultLayout,
                                                 0);
   if (!cat)
      return;
   unsigned int available = DtPrintToolbarAvailable(
      app->app_mode == PRINT_MANAGER, queue_admin);
   for (i = 0; i < DTPT_N_COMMANDS; i++)
      DtToolbarCatalogSetItemAvailable(cat, DtPrintToolbarIds[i],
                                       (available & DTPT_BIT(i)) ? True
                                                                 : False);
   DtToolbarCatalogSetHelpProc(cat, HelpCB, window);

   // View menu: Refresh (the toolbar's only command without a menu item
   // until now), then the shared Show Toolbar / Customize Toolbar entries.
   new Sep(window->viewMenu);
   new Button(window->viewMenu, MESSAGE(RefreshChoiceL), PUSH_BUTTON,
              RefreshMenuCB, app, MESSAGE(RefreshMnemonicL),
              MESSAGE(RefreshAcceleratorL),
              MESSAGE(RefreshAcceleratorKeySeq));
   new Sep(window->viewMenu);
   DtToolbarCreateMenuEntries(cat, window->viewMenu->BaseWidget(),
                              DtTOOLBAR_MENU_SHOW_TOOLBAR |
                              DtTOOLBAR_MENU_CUSTOMIZE);

   Widget area = DtToolbarCreateMainWindowArea(window->BaseWidget());
   window->toolbar = DtToolbarCreate(cat, area, "toolbar", (XtPointer)window,
                                     NULL, 0);
   if (!window->toolbar)
      return;
   DtToolbarSetUpdateProc(window->toolbar, Update);
   DtToolbarRequestUpdate(window->toolbar);
}
