/*
 * check-toolbar-state.C -- unit test for the Print Manager toolbar state
 * (UI/DtToolbarState.C).  Built and run by check-toolbar-catalogue.py.
 *
 * With --dump it prints the catalogue (id and icon per line, then the
 * layout) for the static checks of the driver.
 */

#include "DtToolbarState.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond) \
   do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, \
                               __LINE__, #cond); failures++; } } while (0)

static bool has(unsigned int bits, int cmd)
{
   return (bits & DTPT_BIT(cmd)) != 0;
}

static DtPrintToolbarInput none(bool print_manager, bool queue_admin)
{
   DtPrintToolbarInput in;
   memset(&in, 0, sizeof(in));
   in.print_manager = print_manager;
   in.queue_admin = queue_admin;
   return in;
}

int main(int argc, char **argv)
{
   int i;
   if (argc > 1 && !strcmp(argv[1], "--dump"))
    {
      for (i = 0; i < DTPT_N_COMMANDS; i++)
         printf("item %s %s\n", DtPrintToolbarIds[i], DtPrintToolbarIcons[i]);
      for (i = 0; DtPrintToolbarDefaultLayout[i]; i++)
         printf("layout %s\n", DtPrintToolbarDefaultLayout[i]);
      return 0;
    }

   // Availability per window kind.
   unsigned int pm = DtPrintToolbarAvailable(true, false);
   unsigned int single = DtPrintToolbarAvailable(false, false);
   unsigned int admin = DtPrintToolbarAvailable(true, true);
   CHECK(has(pm, DTPT_SHOW_JOBS) && has(pm, DTPT_HIDE_JOBS));
   CHECK(has(pm, DTPT_FIND) && has(pm, DTPT_PRINTER_LIST));
   CHECK(!has(pm, DTPT_START_QUEUE) && !has(pm, DTPT_STOP_QUEUE));
   CHECK(!has(single, DTPT_SHOW_JOBS) && !has(single, DTPT_HIDE_JOBS));
   CHECK(!has(single, DTPT_FIND) && !has(single, DTPT_PRINTER_LIST));
   CHECK(has(single, DTPT_CANCEL_JOB) && has(single, DTPT_PROPERTIES));
   CHECK(has(single, DTPT_REFRESH) && has(single, DTPT_OPTIONS));
   CHECK(has(admin, DTPT_START_QUEUE) && has(admin, DTPT_STOP_QUEUE));

   // Nothing selected: only the window-wide commands.
   DtPrintToolbarInput in = none(true, true);
   unsigned int s = DtPrintToolbarSensitive(&in);
   CHECK(s == (DTPT_BIT(DTPT_FIND) | DTPT_BIT(DTPT_PRINTER_LIST) |
               DTPT_BIT(DTPT_REFRESH) | DTPT_BIT(DTPT_OPTIONS)));

   // A closed, accepting printer.
   in = none(true, true);
   in.have_printer = true;
   in.queue_up = true;
   s = DtPrintToolbarSensitive(&in);
   CHECK(has(s, DTPT_SHOW_JOBS) && !has(s, DTPT_HIDE_JOBS));
   CHECK(has(s, DTPT_PROPERTIES) && !has(s, DTPT_CANCEL_JOB));
   CHECK(has(s, DTPT_STOP_QUEUE) && !has(s, DTPT_START_QUEUE));

   // An open, stopped printer.
   in.printer_open = true;
   in.queue_up = false;
   s = DtPrintToolbarSensitive(&in);
   CHECK(!has(s, DTPT_SHOW_JOBS) && has(s, DTPT_HIDE_JOBS));
   CHECK(has(s, DTPT_START_QUEUE) && !has(s, DTPT_STOP_QUEUE));

   // A job of someone else, then one of ours.
   in.have_job = true;
   s = DtPrintToolbarSensitive(&in);
   CHECK(!has(s, DTPT_CANCEL_JOB) && has(s, DTPT_PROPERTIES));
   in.job_cancelable = true;
   s = DtPrintToolbarSensitive(&in);
   CHECK(has(s, DTPT_CANCEL_JOB) && has(s, DTPT_HIDE_JOBS));

   // Single-printer window: unavailable commands are never sensitive,
   // and queue commands need the admin actions.
   in.print_manager = false;
   in.queue_admin = false;
   s = DtPrintToolbarSensitive(&in);
   CHECK(!has(s, DTPT_HIDE_JOBS) && !has(s, DTPT_FIND) &&
         !has(s, DTPT_PRINTER_LIST) && !has(s, DTPT_START_QUEUE));
   CHECK(has(s, DTPT_CANCEL_JOB) && has(s, DTPT_REFRESH));

   // Job owners as lpstat and remote servers report them.
   CHECK(DtPrintToolbarOwnerMatches("bob", "bob"));
   CHECK(DtPrintToolbarOwnerMatches("bob@printhost", "bob"));
   CHECK(!DtPrintToolbarOwnerMatches("bob@printhost", "bobby"));
   CHECK(!DtPrintToolbarOwnerMatches("bobby@printhost", "bob"));
   CHECK(!DtPrintToolbarOwnerMatches("bobby", "bob"));
   CHECK(!DtPrintToolbarOwnerMatches("alice", "bob"));
   CHECK(!DtPrintToolbarOwnerMatches("@printhost", "bob"));
   CHECK(!DtPrintToolbarOwnerMatches(NULL, "bob"));
   CHECK(!DtPrintToolbarOwnerMatches("bob", NULL));
   CHECK(!DtPrintToolbarOwnerMatches("", ""));

   if (failures)
      return 1;
   printf("check-toolbar-state: ok\n");
   return 0;
}
