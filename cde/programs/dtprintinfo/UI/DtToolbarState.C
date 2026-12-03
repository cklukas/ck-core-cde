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
 * DtToolbarState.C -- Print Manager toolbar catalogue data and command state
 * (toolkit-free; see DtToolbarState.h).
 */

#include "DtToolbarState.h"

#include <string.h>

const char *const DtPrintToolbarIds[DTPT_N_COMMANDS] =
{
   "showJobs",
   "hideJobs",
   "cancelJob",
   "properties",
   "find",
   "printerList",
   "refresh",
   "startQueue",
   "stopQueue",
   "options"
};

const char *const DtPrintToolbarIcons[DTPT_N_COMMANDS] =
{
   "printer-show-jobs",
   "printer-hide-jobs",
   "process-stop",
   "document-properties",
   "edit-find",
   "view-filter",
   "view-refresh",
   "media-playback-start",
   "media-playback-pause",
   "preferences-system"
};

const char *const DtPrintToolbarDefaultLayout[] =
{
   "showJobs",
   "hideJobs",
   "separator",
   "cancelJob",
   "properties",
   "separator",
   "find",
   "printerList",
   "refresh",
   "space",
   "options",
   0
};

unsigned int DtPrintToolbarAvailable(bool print_manager, bool queue_admin)
{
   unsigned int bits = DTPT_BIT(DTPT_CANCEL_JOB) | DTPT_BIT(DTPT_PROPERTIES) |
                       DTPT_BIT(DTPT_REFRESH) | DTPT_BIT(DTPT_OPTIONS);
   // The single-printer window always shows the jobs of its one printer
   // and has no Find or Modify the Show List.
   if (print_manager)
      bits |= DTPT_BIT(DTPT_SHOW_JOBS) | DTPT_BIT(DTPT_HIDE_JOBS) |
              DTPT_BIT(DTPT_FIND) | DTPT_BIT(DTPT_PRINTER_LIST);
   if (queue_admin)
      bits |= DTPT_BIT(DTPT_START_QUEUE) | DTPT_BIT(DTPT_STOP_QUEUE);
   return bits;
}

unsigned int DtPrintToolbarSensitive(const DtPrintToolbarInput *in)
{
   unsigned int bits = DTPT_BIT(DTPT_REFRESH) | DTPT_BIT(DTPT_OPTIONS) |
                       DTPT_BIT(DTPT_FIND) | DTPT_BIT(DTPT_PRINTER_LIST);
   if (in->have_printer)
    {
      bits |= in->printer_open ? DTPT_BIT(DTPT_HIDE_JOBS)
                               : DTPT_BIT(DTPT_SHOW_JOBS);
      bits |= in->queue_up ? DTPT_BIT(DTPT_STOP_QUEUE)
                           : DTPT_BIT(DTPT_START_QUEUE);
    }
   if (in->have_printer || in->have_job)
      bits |= DTPT_BIT(DTPT_PROPERTIES);
   if (in->have_job && in->job_cancelable)
      bits |= DTPT_BIT(DTPT_CANCEL_JOB);
   return bits & DtPrintToolbarAvailable(in->print_manager, in->queue_admin);
}

bool DtPrintToolbarOwnerMatches(const char *owner, const char *user)
{
   if (!owner || !user || !*owner || !*user)
      return false;
   const char *at = strchr(owner, '@');
   size_t len = (at && at != owner) ? (size_t)(at - owner) : strlen(owner);
   return strlen(user) == len && strncmp(owner, user, len) == 0;
}
