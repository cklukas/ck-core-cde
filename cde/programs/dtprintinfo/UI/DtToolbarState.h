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
 * DtToolbarState.h -- Print Manager toolbar catalogue data and command state.
 *
 * Toolkit-free: no X, Motif or libUI types, so tests/check-toolbar-state.C
 * can compile it on its own.  DtToolbarUI.C adds the localized labels and
 * connects the commands to the window.
 */

#ifndef DTTOOLBARSTATE_H
#define DTTOOLBARSTATE_H

enum DtPrintToolbarCommand
{
   DTPT_SHOW_JOBS = 0,
   DTPT_HIDE_JOBS,
   DTPT_CANCEL_JOB,
   DTPT_PROPERTIES,
   DTPT_FIND,
   DTPT_PRINTER_LIST,
   DTPT_REFRESH,
   DTPT_START_QUEUE,
   DTPT_STOP_QUEUE,
   DTPT_OPTIONS,
   DTPT_N_COMMANDS
};

#define DTPT_BIT(cmd) (1U << (cmd))

// Stable ids (stored in ~/.dt/toolbars/dtprintinfo.conf) and icon names.
extern const char *const DtPrintToolbarIds[DTPT_N_COMMANDS];
extern const char *const DtPrintToolbarIcons[DTPT_N_COMMANDS];
// NULL-terminated default layout, with "separator" and "space".
extern const char *const DtPrintToolbarDefaultLayout[];

// What the update procedure knows about the window and its selection.
struct DtPrintToolbarInput
{
   bool print_manager;   // dtprintinfo -all (not the single-printer window)
   bool queue_admin;     // the Queue object offers Start/Stop queuing
   bool have_printer;    // a printer, or a job of that printer, is selected
   bool printer_open;    // that printer's job list is shown
   bool queue_up;        // that printer accepts jobs
   bool have_job;        // a print job is selected
   bool job_cancelable;  // the user may cancel the selected job
};

// Commands this process offers at all (bit per DtPrintToolbarCommand).
unsigned int DtPrintToolbarAvailable(bool print_manager, bool queue_admin);

// Commands that apply to the current selection.
unsigned int DtPrintToolbarSensitive(const DtPrintToolbarInput *in);

// True when the job owner ("user" or "user@host") is `user`.  root may
// cancel every job; the caller decides that.
bool DtPrintToolbarOwnerMatches(const char *owner, const char *user);

#endif // DTTOOLBARSTATE_H
