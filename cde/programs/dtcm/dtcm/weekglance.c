/*
 * CDE - Common Desktop Environment
 *
 * Copyright (c) 1993-2012, The Open Group. All rights reserved.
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
/* $XConsortium: weekglance.c /main/13 1996/11/21 19:43:24 drk $ */
/*
 *  (c) Copyright 1993, 1994 Hewlett-Packard Company
 *  (c) Copyright 1993, 1994 International Business Machines Corp.
 *  (c) Copyright 1993, 1994 Novell, Inc.
 *  (c) Copyright 1993, 1994 Sun Microsystems, Inc.
 */

#include <EUSCompat.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/param.h> /* MAXPATHLEN defined here */
#ifdef SVR4
#include <sys/utsname.h> /* SYS_NMLN */
#endif /* SVR4 */
#include <dirent.h>
#include <ctype.h>
#include <string.h>
#include <sys/time.h>
#if defined(sun) && defined(_XOPEN_SOURCE)
#include <time.h>
#endif
#include <rpc/rpc.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <X11/Xlib.h>
#include <Xm/Xm.h>
#include <Xm/PushB.h>
#include <Xm/Text.h>
#include <Xm/ToggleBG.h>
#include <Dt/HourGlass.h>
#include "calendar.h"
#include "toolbar.h"
#include "util.h"
#include "timeops.h"
#include "format.h"
#include "datefield.h"
#include "x_graphics.h"
#include "props.h"
#include "select.h"
#include "editor.h"
#include "group_editor.h"
#include "browser.h"
#include "blist.h"
#include "dayglance.h"
#include "monthglance.h"
#include "yearglance.h"
#include "weekglance.h"
#include "todo.h"
#include "find.h"
#include "goto.h"
#include "tempbr.h"
#include "ics_io.h"
#include "ux_helpers.h"
#include "undo_stack.h"
#include "context_menu.h"
#include "agenda_ui.h"
#include "inspector_drawer.h"
#include "overlay_store.h"
#include "overlay_ui.h"
#include "caldav_ui.h"
#include <X11/cursorfont.h>

#define XOS_USE_XT_LOCKING
#define X_INCLUDE_TIME_H
#if defined(__linux__)
#undef SVR4
#endif
#include <X11/Xos_r.h>

/* Motif ABI 9 live DPI scaling API (libXm.so.9) */
extern Boolean _XmGetWidgetDpiScale(Widget widget, double *scale);

static int
week_num_days(Calendar *c)
{
	return (c && c->view && c->view->glance == workweekGlance) ? 5 : 7;
}

static Tick week_xytoclock(Week *w, int x, int y);
static int week_xytohour(Week *w, int x, int y);
static void fill_day(Calendar *, Week *, int, int, int, Paint_cache *, int,
		     XRectangle *);
static void draw_week(Calendar *, XRectangle *, Boundary);
static void draw_chart(Calendar *, Week *, XRectangle *);
static void quick_button_cb(Widget, XtPointer, XtPointer);
static void display_hot_btn(Calendar *, int, int);
static void clear_hot_btn(Calendar *, int);
static void allocator(Calendar *);
static void deallocator(Calendar *);
static Boolean print_week (Calendar *c,
			   int num_page, 
			   void *xp,
			   Tick first_date, 
			   Props *p, 
			   Boolean first);


#define WEEK_GUTTER_W 74
#define WEEK_ALLDAY_H 22

#define inchart(w, x, y) \
                ((x) >= (w)->chart_x && (x) < ((w)->chart_x + (w)->chart_width) && \
                 (y) >= (w)->chart_y && (y) <= ((w)->chart_y + (w)->chart_height))

#define inweek(w, x, y) \
                ((x) >= (w)->chart_x && (x) < ((w)->chart_x + (w)->chart_width) && \
                 (y) >= (w)->y && (y) <= ((w)->chart_y + (w)->chart_height))

static void
format_week_header_for_glance(Tick date, OrderingType order, Glance glance, char *buf)
{
        Calendar *c = calendar;
	struct tm *tm;
	_Xltimeparams localtime_buf;

	(void)order;
	tm = _XLocaltime(&date, localtime_buf);

	if (glance == workweekGlance) {
		strftime(buf, 80, "Work Week Starting %A, %B %e, %Y", tm);
		return;
	}

	/* NL_COMMENT
	   Attention Translator:

	   This string is used in the calendar week view.  In the C locale
	   it has the form: 

			Monday, January 16, 1995

	   strftime conversion string: "%A, %B %e, %Y" is used.  The string
	   will be used in a label that looks like this:

			Week Starting Monday, January 16, 1995

	   Use the appropriate strftime conversion for your locale.
	*/
	strftime(buf, 80, 
		CATGETS(c->DT_catd, 1, 993, "Week Starting %A, %B %e, %Y"), tm);
}

extern void
format_week_header(Tick date, OrderingType order, char *buf)
{
	format_week_header_for_glance(date, order, weekGlance, buf);
}
 
static int
count_week_pages (Calendar *c, int lines_per_page, Tick start_date)
{
	time_t start, stop;
        CSA_return_code stat;
        CSA_entry_handle *list;
        CSA_attribute *range_attrs;
	CSA_enum *ops;
	CSA_uint32 a_total;
        int num_appts, i, j, max = 0, pages;

        /* count the times and text of appts */
        for (i = 1; i <= 7; i++)
        {
                /* setup a time limit for appts searched */
                start = (time_t) lowerbound (start_date);
                stop = (time_t) next_ndays(start_date, 1) - 1;
		setup_range(&range_attrs, &ops, &j, start, stop,
			    CSA_TYPE_EVENT, 0, B_FALSE, c->general->version);
		csa_list_entries(c->cal_handle, j, range_attrs, ops, &a_total, &list, nullptr);
		free_range(&range_attrs, &ops, j);

                num_appts = count_multi_appts(list, a_total, c);
                if (num_appts > max)
                        max = num_appts;
 
                start_date = nextday(start_date);
                csa_free(list);
        }
 
        pages = max / lines_per_page;
        if ((max % lines_per_page) > 0)
                pages++;

        return(pages);
}

static Boolean
print_week (Calendar *c, 
	int num_page, 
	void *xp,
	Tick first_date, 
	Props *p, 
	Boolean first)
{
        Boolean more, done = False, all_done = True;
        int num_appts, day_of_week;
        char    buf[128];
        int     i, j;
	OrderingType ot = get_int_prop(p, CP_DATEORDERING);
	time_t start, stop;
        CSA_return_code stat;
        CSA_entry_handle *list;
        CSA_attribute *range_attrs;
	CSA_enum *ops;
        CSA_uint32 a_total;
	int lines_per_page;
        static Tick start_date = 0;
	static int total_pages;
 
        static char *days[] = {
                (char *)nullptr, (char *)nullptr, (char *)nullptr,
                (char *)nullptr, (char *)nullptr, (char *)nullptr, (char *)nullptr
        };

	if (days[0] == (char *)nullptr)
	{
	  days[0] = XtNewString(CATGETS(c->DT_catd, 1, 596, "Monday %d"));
	  days[1] = XtNewString(CATGETS(c->DT_catd, 1, 597, "Tuesday %d"));
	  days[2] = XtNewString(CATGETS(c->DT_catd, 1, 598, "Wednesday %d"));
	  days[3] = XtNewString(CATGETS(c->DT_catd, 1, 599, "Thursday %d"));
	  days[4] = XtNewString(CATGETS(c->DT_catd, 1, 600, "Friday %d"));
	  days[5] = XtNewString(CATGETS(c->DT_catd, 1, 601, "Saturday %d"));
	  days[6] = XtNewString(CATGETS(c->DT_catd, 1, 602, "Sunday %d"));
	}

	x_init_printer(xp, LANDSCAPE);
	x_init_week(xp);
	lines_per_page = x_get_week_lines_per_page(xp);

	if (first)
	  start_date = first_date;

	if (num_page > 1)
	{
	  start_date = prevweek(start_date);
	  if (!timeok(start_date))
	    start_date = get_bot();
	}
	else
	  total_pages = (lines_per_page > 0) ?
	    count_week_pages(c, lines_per_page, start_date) : 1;

	format_week_header(start_date, ot, buf);

	x_print_header(xp, buf, num_page, total_pages);
	x_week_appt_boxes(xp);
	x_week_sched_boxes(xp);

	/* print the times and text of appts */
	for (i = (dow(start_date) + 6) % 7; i < 7; i++)
	{
	  /* print <Weekday DD> centered at top of appt box */
	  x_week_sched_init(xp);

	  sprintf(buf, days[i], dom(start_date));

	  /* setup a time limit for appts searched */
	  start = (time_t) lowerbound (start_date);
	  stop = (time_t) next_ndays(start_date, 1) - 1;
	  setup_range(&range_attrs, &ops, &j, start, stop,
		      CSA_TYPE_EVENT, 0, B_FALSE, c->general->version);
	  csa_list_entries(c->cal_handle, j, range_attrs,
			   ops, &a_total, &list, nullptr);
	  free_range(&range_attrs, &ops, j);

	  num_appts = count_multi_appts(list, a_total, c);

	  if ((lines_per_page > 0) &&
	      (num_appts > (lines_per_page * num_page)))
	    more = True;
	  else
	    more = False;

	  x_week_daynames(xp, buf, i, more);

	  /* print out times and appts */
	  if (lines_per_page > 0)
	    done = x_print_multi_appts(xp, list, a_total,
				       num_page, weekGlance);
	  else done = True;

	  if (!done)
	    all_done = False;

	  x_week_sched_draw(xp, i);

	  start_date = nextday(start_date);
	  csa_free(list);
	}

	x_finish_printer(xp);

        return(all_done);
}

extern void
print_week_range(Calendar * c, Tick start_tick, Tick end_tick)
{

        Props 		*p = (Props *)c->properties;
        Tick 	first_date = start_tick;
        int 		num_weeks;
        Boolean 	done = False, first = True;
        int 		num_page = 1;
	void *xp = (void *)nullptr;

        /* get number of weeks needed to print */

	num_weeks = ((end_tick - start_tick)/wksec) + 1;

        if (num_weeks <= 0)
                num_weeks = 1;

	first_date = first_dow(first_date);
	if (!timeok(first_date))
	  first_date = get_bot();

	if ((xp = x_open_file(c)) == (void *)nullptr)
	  return;

        for (; num_weeks > 0; num_weeks--) {
	  while (!done) {
	    done = print_week(c, num_page, xp, first_date, p, first);
	    num_page++;
	    first = False;
	  }
	  done = False;
	  num_page = 1;
        }

	x_print_file(xp, c);
}

extern int
count_multi_appts(CSA_entry_handle *list, int num_entries, Calendar *c)
{
  CSA_return_code stat;
  Dtcm_appointment *appt;
  int count = 0, i, meoval;
  Props *pr = (Props*)c->properties;
  Lines *lines, *l_ptr;
 
  meoval = get_int_prop(pr, CP_PRINTPRIVACY);

  appt = allocate_appt_struct(appt_read,
			      c->general->version,
			      CSA_ENTRY_ATTR_CLASSIFICATION_I,
			      CSA_X_DT_ENTRY_ATTR_SHOWTIME_I,
			      CSA_ENTRY_ATTR_SUMMARY_I,
			      nullptr);
  for (i = 0; i < num_entries; i++) {

    stat = query_appt_struct(c->cal_handle, list[i], appt);

    if (stat != CSA_SUCCESS) {
      free_appt_struct(&appt);
      return 0;
    }

    if ((privacy_set(appt) == CSA_CLASS_PUBLIC) && !(meoval & PRINT_PUBLIC))
      continue;
    else if ((privacy_set(appt) == CSA_CLASS_CONFIDENTIAL) &&
	     !(meoval & PRINT_SEMIPRIVATE))
      continue;
    else if ((privacy_set(appt) == CSA_CLASS_PRIVATE) &&
	     !(meoval & PRINT_PRIVATE))
      continue;

    if (showtime_set(appt)) {
      count++;
    }
    l_ptr = lines = text_to_lines(appt->what->value->item.string_value, 10);
    while (lines != nullptr) {
      count++;
      lines = lines->next;
    }
    destroy_lines(l_ptr);
  }        
  free_appt_struct(&appt);
  return(count);
}        
 
/*
 * handler for week / work-week view menu items and toolbar buttons.
 */
static void
switch_to_week_view(Calendar *c, Glance target)
{
	if (!c || !c->view)
		return;
	if (c->view->glance == target)
		return;

	switch (c->view->glance) {
		case weekGlance:
		case workweekGlance:
			c->view->glance = target;
			invalidate_cache(c);
			if (c->view->week_info != nullptr) {
				Boundary b;
				resize_weekview(c, &b);
			}
			paint_weekview(c, nullptr);
			dtcm_sync_menus(c);
			break;
		case dayGlance:
			c->view->glance = target;
			cleanup_after_dayview(c);
			paint_weekview(c, nullptr);
			dtcm_sync_menus(c);
			break;
		case yearGlance:
			c->view->glance = target;
			cleanup_after_yearview(c);
			XtMapWidget(c->canvas);
			dtcm_sync_menus(c);
			break;
		case monthGlance:
			c->view->glance = target;
			cleanup_after_monthview(c);
			dtcm_sync_menus(c);
			break;
		case agendaGlance:
			c->view->glance = target;
			cleanup_after_agenda(c);
			dtcm_sync_menus(c);
			break;
		default:
			c->view->glance = target;
			paint_weekview(c, nullptr);
			dtcm_sync_menus(c);
			break;
	}
}

void
week_button (Widget widget, XtPointer data, XtPointer cbs)
{
	(void)widget; (void)data; (void)cbs;
	switch_to_week_view(calendar, weekGlance);
}

void
workweek_button (Widget widget, XtPointer data, XtPointer cbs)
{
	(void)widget; (void)data; (void)cbs;
	switch_to_week_view(calendar, workweekGlance);
}

/*
 * Clean up anything left around that won't be removed on
 * switching to another view, such as the hot buttons for
 * navigation to day view.
 */
extern void
cleanup_after_weekview(Calendar *c)
{
	int n;
        Week *w = (Week *)c->view->week_info;

	invalidate_cache(c);
	set_message(c->message_text, "");

	XtUnmanageChildren(w->hot_button, 7);

	/*
	 * Deallocating everything causes all this view's memory to be
	 * freed (at least all we have allocated in this application)
	 * at the expense of rebuilding the view next time it is used.
	 * Commenting it out improves usability and avoids any risk
	 * of memory leakage from Xt and Motif.
	 */
/*
	deallocator(c);
*/
}

/*
 * allocate storage & subwidgets used by week view
 */
static void
week_hot_btn_key_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
	(void)w; (void)cont;
	Calendar *c = (Calendar *)cd;
	if (!c || !ev || ev->type != KeyPress)
		return;
	dtcm_handle_view_key(c, &ev->xkey);
}

static void 
allocator(Calendar *c)
{
	int n;
        Week *w;
	Arg args[1];

	/* main storage for other week data */
	calendar->view->week_info = (caddr_t) ckalloc(sizeof(Week));
	w = (Week *)c->view->week_info;

	/* navigation buttons to day view */
	w->hot_button = (Widget *) ckalloc(7 * sizeof(Widget));

	/* Set the recomputeSize of the PushButtons to False, to prevent a loop 
	   where a SetValues is done on the PushButton's width from the 
	   exposeCallback of the DrawingArea */
	XtSetArg(args[0], XmNrecomputeSize, False); 	

	for (n=0; n<7; n++) {
		w->hot_button[n] =
			XmCreatePushButton(c->canvas, "week2day", args, 1);
		XtAddCallback(w->hot_button[n],XmNactivateCallback, 
			quick_button_cb, (XtPointer) (intptr_t) n);
		XtAddEventHandler(w->hot_button[n], KeyPressMask, False,
			week_hot_btn_key_cb, (XtPointer) c);
	}

	/* selection info (and init its permanent attributes) */
	w->current_selection = ckalloc(sizeof(Selection));
	((Selection*)w->current_selection)->row = 0;
	((Selection*)w->current_selection)->nunits = 1;
}

/*
 * allocate storage & subwidgets used by week view
 */
static void 
deallocator(Calendar *c)
{
        Week *w = (Week *)c->view->week_info;
	int n;

	/* hot buttons */
	for (n=0; n<7; n++)
		XtDestroyWidget(w->hot_button[n]);

	/* array that held navigation buttons */
	free(w->hot_button);

	/* selection info */
	free(w->current_selection);

	/* allocated in init_week */
        if (w->time_array != nullptr)
                free(w->time_array);

	/* structure holding week information */
	free(w);
	c->view->week_info = nullptr;
}

/*
 * Set up data needed to draw this particular week
 */
static void
init_week(Calendar *c, Boundary *boundary)
{
        Week *w = (Week *)c->view->week_info;
        int     char_width, char_height;
        Props   *p;
        int     num_hrs,        day_of_week;
        int     empty_space, day_box;
	int	skip_days = 0;
	int	ndays = week_num_days(c);
	double	scale = 1.0;
	XFontSetExtents regfontextents, boldfontextents;

	*boundary = okay;
	w->num_days = ndays;
	if (c->frame || c->canvas)
		(void)_XmGetWidgetDpiScale(c->frame ? c->frame : c->canvas, &scale);
	if (!(scale > 0.0))
		scale = 1.0;

        /*
         * The week view starts on Monday.  Map Sunday to the last day of the
         * week
         */
        if ((day_of_week = dow(c->view->date)) == 0)
                day_of_week = 6;
        else
                day_of_week--;

        ((Selection*)w->current_selection)->col =
                (day_of_week < ndays) ? day_of_week : (ndays - 1);

        w->start_date = lowerbound(c->view->date - (day_of_week * daysec));
	/* make sure date is within bounds */
	if (w->start_date == -1) {
		if (year(c->view->date) == year(get_bot())) {
			w->start_date = get_bot();
			*boundary = lower;
		}
	}
	else if (year(next_ndays(w->start_date, ndays)) > year(get_eot())) {
			*boundary = upper;
	}

        /*
         * Set up a bunch of variables which are needed to draw and fill
         * the week at a glance screen
         */
	XtVaGetValues(c->canvas, 
			XmNwidth, &w->canvas_w, 
			XmNheight, &w->canvas_h, 
			nullptr);

        w->font = c->fonts->labelfont;
        w->small_font = c->fonts->viewfont;
        w->small_bold_font = c->fonts->boldfont;
	CalFontExtents(w->font, &regfontextents);
	CalFontExtents(w->small_bold_font, &boldfontextents);

        w->x = c->view->outside_margin;
        w->y = 2 * (int) boldfontextents.max_logical_extent.height;

	char_height = regfontextents.max_logical_extent.height;
        char_width = regfontextents.max_logical_extent.width;

        /* Size the day header buttons from the actual scaled font height and
         * the PushButton widget's own renderTable + shadow/highlight/margin
         * chrome so weekday labels are never vertically clipped at 100-200%+ DPI. */
        {
                int btn_req_h = (int)(24.0 * scale + 0.5);
                int min_from_font = char_height + (int)(16.0 * scale + 0.5);
                if (min_from_font > btn_req_h)
                        btn_req_h = min_from_font;
                if (w->hot_button && w->hot_button[0]) {
                        Dimension shadow_t = 0, hl_t = 0, margin_h = 0,
                                  margin_t = 0, margin_b = 0;
                        XmRenderTable btn_rt = nullptr;
                        XtVaGetValues(w->hot_button[0],
                                      XmNshadowThickness, &shadow_t,
                                      XmNhighlightThickness, &hl_t,
                                      XmNmarginHeight, &margin_h,
                                      XmNmarginTop, &margin_t,
                                      XmNmarginBottom, &margin_b,
                                      XmNrenderTable, &btn_rt,
                                      nullptr);
                        int text_h = char_height;
                        if (btn_rt) {
                                XmString sample = XmStringCreateLocalized("Mon 30");
                                if (sample) {
                                        Dimension sh = XmStringHeight(btn_rt, sample);
                                        XmStringFree(sample);
                                        if ((int)sh > text_h)
                                                text_h = (int)sh;
                                }
                        }
                        int chrome_h = 2 * ((int)shadow_t + (int)hl_t + (int)margin_h) +
                                       (int)margin_t + (int)margin_b;
                        int min_chrome = (int)(12.0 * scale + 0.5);
                        if (chrome_h < min_chrome)
                                chrome_h = min_chrome;
                        int needed_btn_h = text_h + chrome_h + (int)(4.0 * scale + 0.5);
                        if (needed_btn_h + 2 > btn_req_h)
                                btn_req_h = needed_btn_h + 2;
                }
                w->label_height = btn_req_h;
        }

        p = (Props *)c->properties;
        w->begin_hour = get_int_prop(p, CP_DAYBEGIN);
        w->end_hour = get_int_prop(p, CP_DAYEND);
        num_hrs = w->end_hour - w->begin_hour;
        if (num_hrs < 1) num_hrs = 1;

        /* Unified 5- or 7-column proportional week grid (Mon..Fri or Mon..Sun)
         * Compute left time-gutter width dynamically from actual font metrics
         * so HiDPI fonts never overlap the grid border or All-Day label. */
        int time_lbl_w = 0, dummy = 0;
        CalTextExtents(w->small_bold_font, "12:00", 5, &dummy, &dummy, &time_lbl_w, &dummy);
        int gutter_w = max((int)(WEEK_GUTTER_W * scale + 0.5),
                           time_lbl_w + (int)(22.0 * scale + 0.5));
        w->chart_x = w->x + gutter_w;
        int avail_w = (int)w->canvas_w - w->chart_x - w->x;
        if (avail_w < ndays * 20) avail_w = ndays * 20;
        w->chart_day_width = avail_w / ndays;
        if (w->chart_day_width < 20) w->chart_day_width = 20;
        w->day_width = w->chart_day_width;
        w->chart_width = w->chart_day_width * ndays;
        w->width = w->chart_width;

        int allday_h = max((int)(WEEK_ALLDAY_H * scale + 0.5),
                           char_height + (int)(10.0 * scale + 0.5));
        w->chart_y = w->y + w->label_height + allday_h;
        int avail_h = (int)w->canvas_h - w->chart_y - 10;
        if (avail_h < num_hrs * 18) avail_h = num_hrs * 18;
        w->chart_hour_height = avail_h / num_hrs;
        if (w->chart_hour_height < 18) w->chart_hour_height = 18;
        w->add_pixels = 0;
        w->chart_height = w->chart_hour_height * num_hrs;
        w->day_height = w->label_height + allday_h + w->chart_height;
        w->height = w->day_height;

        w->segs_in_array = BOX_SEG * num_hrs * ndays;
        if (w->time_array != nullptr)
                free(w->time_array);
        w->time_array = (char*)ckalloc(w->segs_in_array);

        c->view->outside_margin = w->x;
        c->view->topoffset = w->y;
}

static Boolean g_week_preview_active = False;
static Boolean g_week_preview_dragging = False;
static int g_week_preview_col = 0;
static int g_week_preview_start_min = 0;
static int g_week_preview_end_min = 0;

static void
paint_week_create_preview(Calendar *c, Week *w, XRectangle *rect)
{
	if (!g_week_preview_active || !c || !w || !c->xcontext || !c->xcontext->display)
		return;
	if (!g_week_preview_dragging && !dtcm_inspector_is_new_mode()) {
		g_week_preview_active = False;
		return;
	}
	int max_col = (w->num_days > 0 ? w->num_days : 7) - 1;
	if (g_week_preview_col < 0 || g_week_preview_col > max_col)
		return;

	int day_start = w->begin_hour * 60;
	int day_end = w->end_hour * 60;
	int s = g_week_preview_start_min;
	int en = g_week_preview_end_min;
	if (s < day_start) s = day_start;
	if (en > day_end) en = day_end;
	if (en <= s) en = s + 15;

	int px = w->chart_x + g_week_preview_col * w->chart_day_width + 2;
	int pw = w->chart_day_width - 4;
	if (pw < 8) return;
	int py = w->chart_y + (int)(((double)(s - day_start) / 60.0) * (double)w->chart_hour_height);
	int pe = w->chart_y + (int)(((double)(en - day_start) / 60.0) * (double)w->chart_hour_height);
	int ph = pe - py;
	if (ph < 18) ph = 18;

	new_XContext *xc = c->xcontext;
	Display *dpy = xc->display;
	GC gc = xc->gc;
	Pixel fill_px = 0, border_px = 0, text_px = BlackPixel(dpy, DefaultScreen(dpy));
	Colormap cmap = DefaultColormap(dpy, DefaultScreen(dpy));
	XColor col;
	col.red = 0xd600; col.green = 0xe800; col.blue = 0xff00; col.flags = DoRed | DoGreen | DoBlue;
	fill_px = XAllocColor(dpy, cmap, &col) ? col.pixel : WhitePixel(dpy, DefaultScreen(dpy));
	col.red = 0x2500; col.green = 0x6300; col.blue = 0xeb00; col.flags = DoRed | DoGreen | DoBlue;
	border_px = XAllocColor(dpy, cmap, &col) ? col.pixel : text_px;

	if (rect)
		XSetClipRectangles(dpy, gc, 0, 0, rect, 1, Unsorted);
	XSetForeground(dpy, gc, fill_px);
	XFillRectangle(dpy, xc->xid, gc, px, py, (unsigned int)pw, (unsigned int)ph);
	/* Bold blue left accent bar */
	XSetForeground(dpy, gc, border_px);
	XFillRectangle(dpy, xc->xid, gc, px, py, 4, (unsigned int)ph);
	/* Crisp blue border */
	XDrawRectangle(dpy, xc->xid, gc, px, py, (unsigned int)(pw - 1), (unsigned int)(ph - 1));

	/* Time range + "New Event" label clipped inside card */
	XRectangle card_clip;
	card_clip.x = (short)(px + 6);
	card_clip.y = (short)(py + 1);
	card_clip.width = (unsigned short)(pw > 8 ? pw - 8 : 1);
	card_clip.height = (unsigned short)(ph > 2 ? ph - 2 : 1);
	XSetClipRectangles(dpy, gc, 0, 0, &card_clip, 1, Unsorted);
	XSetForeground(dpy, gc, text_px);

	char tbuf[32];
	snprintf(tbuf, sizeof(tbuf), "%02d:%02d - %02d:%02d", s / 60, s % 60, en / 60, en % 60);
	Cal_Font *bf = w->small_bold_font ? w->small_bold_font : c->fonts->viewfont;
	Cal_Font *rf = w->small_font ? w->small_font : c->fonts->viewfont;
	int tw = 0, th = 0, nop = 0;
	CalTextExtents(bf, tbuf, (int)strlen(tbuf), &nop, &nop, &tw, &th);
	int line_h = (th > 0 ? th : 12);
	CalDrawString(dpy, xc->xid, bf, gc, px + 7, py + line_h + 3, tbuf, (int)strlen(tbuf));
	if (ph >= line_h * 2 + 10) {
		const char *lbl = "New Event";
		CalDrawString(dpy, xc->xid, rf, gc, px + 7, py + line_h * 2 + 6, lbl, (int)strlen(lbl));
	}

	XSetForeground(dpy, gc, xc->foreground);
	XSetClipMask(dpy, gc, None);
}

extern void
paint_weekview(
	Calendar 	*c, 
	XRectangle 	*rect)
{
	Boundary 	 boundary;
	Glance		 target = (c->view->glance == workweekGlance)
				  ? workweekGlance : weekGlance;

	if (target == workweekGlance)
		dtcm_toolbar_sync_view(c, "viewWorkWeek");
	else
		dtcm_toolbar_sync_view(c, "viewWeek");
        c->view->glance = target;

	/* allocate weekview storage if it's never been used before */
	if (c->view->week_info == nullptr) {
		allocator(c);
		resize_weekview(c, &boundary);
	} else 
        	init_week(c, &boundary);

        draw_week(c, rect, boundary);
        calendar_select(c, weekdaySelect, nullptr);
        paint_week_create_preview(c, (Week *)c->view->week_info, rect);
}

static void
cm_update_segs(Week *w, 
	Tick tick, 
	Tick dur, 
	int *start_index, 
	int *end_index, 
	Boolean addto)
{
        int     num_segs, i, start, start_hour, duration, nday;
 
        start_hour = hour(tick);
       
        if (start_hour >= w->end_hour) {
                *start_index = -1;
                *end_index = -1;
                return;
        }
 
        if (start_hour < w->begin_hour) {
                start = 0;
                duration = dur - ((w->begin_hour -
                 (start_hour + (double)minute(tick)/(double)60))
                        * hrsec);
        } else{
                start = ((start_hour - w->begin_hour) * 60 + minute(tick));
                duration = dur;
        }
 
        if (duration <= 0) {
                *start_index = -1;
                *end_index = -1;
                return;
        }

        nday = (nday=dow(tick))==0? 6: nday-1;
        num_segs = (double)start / (double)MINS_IN_SEG;
        *start_index = (double)start / (double)MINS_IN_SEG + (nday * (w->segs_in_array/7));
        if (start - (num_segs * MINS_IN_SEG) > 7)
                (*start_index)++;
        num_segs = ((double)duration / (double)60 / (double)MINS_IN_SEG);
        *end_index = num_segs + *start_index;
        if (((double)duration/(double)60-MINS_IN_SEG*num_segs) > 7)
                (*end_index)++;

        if (*end_index > (i = ((nday + 1) * (w->segs_in_array / 7))) )
                *end_index = i;

        for (i = *start_index; i < *end_index; i++)
                if (addto)
                        w->time_array[i]++;
                else      
                        w->time_array[i]--;
}        

static void
add_extra_pixels(int i, int num_pixels, int *h)
{
        if (((i+1) % BOX_SEG) == 0)
                *h += num_pixels;
}

static void
chart_draw_appts(Week *w, int start, int end)
{
        int x, y, h, i, segs_in_col, no_boxes;
        Calendar *c = calendar;
        int col_remainder, boxseg_h;
	Colormap cms;

        XtVaGetValues(c->canvas, XmNcolormap, &cms, nullptr);
        h = boxseg_h = (double)w->chart_hour_height / (double)BOX_SEG;
        segs_in_col = (w->segs_in_array / 7);
        /* find starting segment in column */
        col_remainder =  (start % segs_in_col);

        no_boxes = (double)(col_remainder+1) / (double)BOX_SEG;
        y = w->chart_y + ((double)col_remainder * (double)boxseg_h) +
                        ((double)w->add_pixels * (double)no_boxes) + 1;
        x = w->chart_x + ((double)start / (double)segs_in_col *
                        (double)w->chart_day_width);
 
        for (i = start; i < end; i++) {
                if (w->time_array[i] == 0) {
                        /* batch up repaints */
                        if ( (i+1) < w->segs_in_array &&
                                w->time_array[i+1] == 0 &&
                                ((i+1) % segs_in_col) != 0 ) {
                                h += boxseg_h;
                                add_extra_pixels(i, w->add_pixels, &h);
                                continue;
                        }
                        add_extra_pixels(i, w->add_pixels, &h);
                        gr_clear_area(c->xcontext, x, y, w->chart_day_width, h);
                }
                else if (w->time_array[i] == 1) {
                        /* batch up for one repaint */
                        if ( (i+1) < w->segs_in_array
                                 && w->time_array[i+1] == 1 &&
                                 ((i+1) % segs_in_col) != 0 ) {
                                h += boxseg_h;
                                add_extra_pixels(i, w->add_pixels, &h);
                                continue;
                        }
                        add_extra_pixels(i, w->add_pixels, &h);
                        if ((c->xcontext->screen_depth < 8) || FAKE_MONOCHROME)
                                gr_make_gray(c->xcontext, x, y,
                                        w->chart_day_width, h, 25);
                        else
                                gr_make_grayshade(c->xcontext, x, y,
                                        w->chart_day_width, h, LIGHTGREY);
                }
                else if (w->time_array[i] == 2) {
                        /* batch up for one repaint */
                        if ( (i+1) < w->segs_in_array
                                 && w->time_array[i+1] == 2 &&
                                 ((i+1) % segs_in_col) != 0 ) {
                                h += boxseg_h;
                                add_extra_pixels(i, w->add_pixels, &h);
                                continue;
                        }
                        add_extra_pixels(i, w->add_pixels, &h);
                        if ((c->xcontext->screen_depth < 8) || FAKE_MONOCHROME)
                                gr_make_gray(c->xcontext, x, y,
                                        w->chart_day_width, h, 50);
                        else
                                gr_make_rgbcolor(c->xcontext, cms, x, y,
                                        w->chart_day_width, h,
                                        MIDGREY, MIDGREY, MIDGREY);
                }
                else if (w->time_array[i] >= 3) {
                        /* batch up for one repaint */
                        if ( (i+1) < w->segs_in_array
                                && w->time_array[i+1] >= 3 &&
                                ((i+1) % segs_in_col) != 0 ) {
                                h += boxseg_h;
                                add_extra_pixels(i, w->add_pixels, &h);
                                continue;
                        }
                        add_extra_pixels(i, w->add_pixels, &h);
                        if ((c->xcontext->screen_depth < 8) || FAKE_MONOCHROME)
                                gr_make_gray(c->xcontext, x, y,
                                        w->chart_day_width, h, 75);
                        else
                                gr_make_grayshade(c->xcontext, x, y,
                                        w->chart_day_width, h, DIMGREY);
                }
                if (i != 0 && (((i+1) % segs_in_col) == 0)) {
                        x += w->chart_day_width;
                        y = w->chart_y + 1;
                        h = ((double)w->chart_hour_height/(double)BOX_SEG);
                }
                else {
                        y += h;
                        h = boxseg_h;
                }
        }
}

extern void
resize_weekview(
	Calendar	*c,
	Boundary	*boundary)
{
        int     x, y;
	int	 n;
	Week 		*w = (Week *)c->view->week_info;

	/* allocate weekview storage if it's never been used before */
	if (c->view->week_info == nullptr) {
		allocator(c);
		w = (Week *)c->view->week_info;
	}

        init_week(c, boundary);

	int ndays = w->num_days > 0 ? w->num_days : week_num_days(c);
	y = w->y;
	x = w->chart_x;

        for (n = 0; n < ndays; n++)  {
		XtVaSetValues(w->hot_button[n],
				XmNx,		x + 1,
				XmNy,		y + 1,
				XmNwidth,	w->day_width > 2 ? w->day_width - 2 : w->day_width,
				XmNheight,	w->label_height > 2 ? w->label_height - 2 : w->label_height,
				nullptr);
                x += w->day_width;
        }
        for (n = ndays; n < 7; n++) {
                clear_hot_btn(c, n);
        }
}

static Pixel
week_alloc_blended_pixel(new_XContext *xc,
                         unsigned short tr, unsigned short tg, unsigned short tb,
                         double blend)
{
        Colormap cmap = DefaultColormap(xc->display, DefaultScreen(xc->display));
        XColor bgc;
        memset(&bgc, 0, sizeof(bgc));
        bgc.pixel = xc->background;
        if (!XQueryColor(xc->display, cmap, &bgc))
                return xc->background;
        bgc.red   = (unsigned short)(bgc.red   * (1.0 - blend) + tr * blend);
        bgc.green = (unsigned short)(bgc.green * (1.0 - blend) + tg * blend);
        bgc.blue  = (unsigned short)(bgc.blue  * (1.0 - blend) + tb * blend);
        bgc.flags = DoRed | DoGreen | DoBlue;
        return XAllocColor(xc->display, cmap, &bgc) ? bgc.pixel : xc->background;
}

static DtcmCategory
week_category_for_summary(const char *summary)
{
        if (!summary || !summary[0])
                return DTCM_CAT_NONE;
        char cat_buf[64] = "";
        dtcm_ics_decompose_what_ex(summary, nullptr, 0, nullptr, 0,
                                   cat_buf, sizeof(cat_buf), nullptr, 0);
        return dtcm_category_from_name(cat_buf);
}

static void
week_draw_event_card(Calendar *c, Week *w, int cx, int cy, int cw, int ch,
                     DtcmCategory cat, Boolean selected, Boolean is_past,
                     const char *badges,
                     const char *time_str, const char *summary,
                     XRectangle *rect)
{
        new_XContext *xc = c->xcontext;
        Colormap cmap = DefaultColormap(xc->display, DefaultScreen(xc->display));
        unsigned short pr, pg, pb, ar, ag, ab;
        dtcm_category_pastel_rgb(cat, &pr, &pg, &pb);
        dtcm_category_rgb(cat, &ar, &ag, &ab);
        if (is_past) {
                /* Slightly muted fill & accent for past events */
                pr = (unsigned short)((pr * 3 + 0xe800) / 4);
                pg = (unsigned short)((pg * 3 + 0xe800) / 4);
                pb = (unsigned short)((pb * 3 + 0xe800) / 4);
                ar = (unsigned short)((ar + 0x9000) / 2);
                ag = (unsigned short)((ag + 0x9000) / 2);
                ab = (unsigned short)((ab + 0x9000) / 2);
        }

        XColor fill_c, acc_c;
        memset(&fill_c, 0, sizeof(fill_c));
        fill_c.red = pr; fill_c.green = pg; fill_c.blue = pb;
        fill_c.flags = DoRed | DoGreen | DoBlue;
        Pixel fill_px = XAllocColor(xc->display, cmap, &fill_c) ? fill_c.pixel : xc->background;

        memset(&acc_c, 0, sizeof(acc_c));
        acc_c.red = ar; acc_c.green = ag; acc_c.blue = ab;
        acc_c.flags = DoRed | DoGreen | DoBlue;
        Pixel acc_px = XAllocColor(xc->display, cmap, &acc_c) ? acc_c.pixel : xc->hilight_color;

        if (cw < 8) cw = 8;
        if (ch < 14) ch = 14;

        XRectangle card_clip;
        card_clip.x = (short)cx;
        card_clip.y = (short)cy;
        card_clip.width = (unsigned short)cw;
        card_clip.height = (unsigned short)ch;
        XSetClipRectangles(xc->display, xc->gc, 0, 0, &card_clip, 1, Unsorted);

        /* Pastel card body */
        XSetForeground(xc->display, xc->gc, fill_px);
        XFillRectangle(xc->display, xc->xid, xc->gc, cx, cy, (unsigned int)cw, (unsigned int)ch);

        /* 4px saturated category left stripe */
        XSetForeground(xc->display, xc->gc, acc_px);
        XFillRectangle(xc->display, xc->xid, xc->gc, cx, cy, 4, (unsigned int)ch);

        /* Crisp card border (thicker when selected) */
        XDrawRectangle(xc->display, xc->xid, xc->gc, cx, cy, (unsigned int)(cw - 1), (unsigned int)(ch - 1));
        if (selected && cw > 4 && ch > 4) {
                XDrawRectangle(xc->display, xc->xid, xc->gc, cx + 1, cy + 1,
                               (unsigned int)(cw - 3), (unsigned int)(ch - 3));
        }

        /* Card text (muted dark gray for past events, crisp black for upcoming) */
        Pixel ink_px = BlackPixel(xc->display, DefaultScreen(xc->display));
        if (is_past) {
                XColor ic;
                memset(&ic, 0, sizeof(ic));
                ic.red = 0x5500; ic.green = 0x5500; ic.blue = 0x5c00;
                ic.flags = DoRed | DoGreen | DoBlue;
                if (XAllocColor(xc->display, cmap, &ic))
                        ink_px = ic.pixel;
        }
        XSetForeground(xc->display, xc->gc, ink_px);
        XFontSetExtents fe;
        CalFontExtents(w->small_font, &fe);
        int fh = fe.max_logical_extent.height;
        if (fh < 10) fh = 12;
        int tx = cx + 7;
        int tw = cw - 9;
        if (tw > 10) {
                int ty = cy + fh;
                if (time_str && time_str[0] && ch >= fh * 2 + 4) {
                        char tbuf[80];
                        if (badges && badges[0])
                                snprintf(tbuf, sizeof(tbuf), "%s %s", time_str, badges);
                        else
                                snprintf(tbuf, sizeof(tbuf), "%s", time_str);
                        (void)gr_fit_text(tbuf, sizeof(tbuf), tw, c->fonts->boldfont);
                        CalDrawString(xc->display, xc->xid, c->fonts->boldfont,
                                      xc->gc, tx, ty, tbuf, (int)strlen(tbuf));
                        ty += fh;
                }
                if (summary && summary[0]) {
                        char sbuf[300];
                        /* Show the title only; location and category
                         * encoded in the CSA "what" text go to the tooltip. */
                        dtcm_ics_decompose_what_ex(summary, sbuf, sizeof(sbuf),
                                                   nullptr, 0, nullptr, 0,
                                                   nullptr, 0);
                        if (!sbuf[0])
                                snprintf(sbuf, sizeof(sbuf), "%s", summary);
                        if (badges && badges[0] && !(time_str && time_str[0] && ch >= fh * 2 + 4)) {
                                size_t sl = strlen(sbuf);
                                if (sl + strlen(badges) + 2 < sizeof(sbuf)) {
                                        sbuf[sl] = ' ';
                                        snprintf(sbuf + sl + 1, sizeof(sbuf) - sl - 1, "%s", badges);
                                }
                        }
                        for (char *p = sbuf; *p; p++)
                                if (*p == '\n' || *p == '\r') *p = ' ';
                        (void)gr_fit_text(sbuf, sizeof(sbuf), tw, w->small_font);
                        CalDrawString(xc->display, xc->xid, w->small_font,
                                      xc->gc, tx, ty, sbuf, (int)strlen(sbuf));
                }
        }

        XSetForeground(xc->display, xc->gc, xc->foreground);
        XSetClipMask(xc->display, xc->gc, None);
        (void)rect;
}

static void
draw_week(Calendar *c, XRectangle *rect, Boundary boundary)
{
        Week *w = (Week *)c->view->week_info;
        int n;
        int x, y;
        int char_height;
        int start_date;
        char label[80];
        new_XContext *xc = c->xcontext;
        Props *p = (Props *)c->properties;
        OrderingType ot = get_int_prop(p, CP_DATEORDERING);
        DisplayType dt = get_int_prop(p, CP_DEFAULTDISP);
        time_t start, stop;
        CSA_entry_handle *list;
        CSA_attribute *range_attrs;
        CSA_enum *ops;
        CSA_uint32 a_total;
        int i;
        XFontSetExtents regfontextents;

        int ndays = w->num_days > 0 ? w->num_days : week_num_days(c);

        CalFontExtents(w->font, &regfontextents);
        char_height = regfontextents.max_logical_extent.height;
        start_date = w->start_date;

        start = (time_t)lowerbound(start_date);
        stop = (time_t)next_ndays(start, ndays) - 1;

        if (c->paint_cache == nullptr) {
                time_t lookup_start = dtcm_multiday_lookup_start(start, 31);
                setup_range(&range_attrs, &ops, &i, lookup_start, stop, CSA_TYPE_EVENT,
                            0, B_FALSE, c->general->version);
                csa_list_entries(c->cal_handle, i, range_attrs, ops,
                                 &a_total, &list, nullptr);
                free_range(&range_attrs, &ops, i);
                allocate_paint_cache(list, a_total, &c->paint_cache);
                c->paint_cache_size = a_total;
                csa_free(list);
        }

        gr_clear_box(xc, 0, 0, w->canvas_w, w->canvas_h);
        dtcm_hittest_clear();

        int cur_allday_h = w->chart_y - (w->y + w->label_height);
        if (cur_allday_h < WEEK_ALLDAY_H) cur_allday_h = WEEK_ALLDAY_H;

        /* Week / Work Week title header */
        format_week_header_for_glance(start_date, ot, c->view->glance, label);
        gr_text(xc, w->chart_x, w->y - char_height / 2, w->font, label, rect);

        /* Subtle weekend column tint (Saturday = col 5, Sunday = col 6; 7-day view only) */
        if (ndays > 5) {
                Pixel wknd_px = week_alloc_blended_pixel(xc, 0x7070, 0x7878, 0x8888, 0.10);
                XSetForeground(xc->display, xc->gc, wknd_px);
                XFillRectangle(xc->display, xc->xid, xc->gc,
                               w->chart_x + 5 * w->day_width,
                               w->y + w->label_height,
                               (unsigned int)((ndays - 5) * w->day_width),
                               (unsigned int)(cur_allday_h + w->chart_height));
                XSetForeground(xc->display, xc->gc, xc->foreground);
        }

        /* Subtle Today column wash + crisp Today header accent bar */
        time_t cur_now = now();
        int today_col = -1;
        for (n = 0; n < ndays; n++) {
                Tick day_t = start_date + (Tick)n * daysec;
                if (dtcm_is_same_day(day_t, cur_now)) {
                        today_col = n;
                        Pixel wash_px = week_alloc_blended_pixel(xc, 0x2b2b, 0x6c6c, 0xb0b0, 0.07);
                        XSetForeground(xc->display, xc->gc, wash_px);
                        XFillRectangle(xc->display, xc->xid, xc->gc,
                                       w->chart_x + n * w->day_width,
                                       w->y + w->label_height,
                                       (unsigned int)w->day_width,
                                       (unsigned int)(cur_allday_h + w->chart_height));
                        XSetForeground(xc->display, xc->gc, xc->foreground);
                        break;
                }
        }

        /* Position and display 5 or 7 unified day header buttons (Mon..Fri or Mon..Sun) */
        for (n = 0; n < ndays; n++) {
                Tick day_t = start_date + (Tick)n * daysec;
                XtVaSetValues(w->hot_button[n],
                              XmNx, w->chart_x + n * w->day_width + 1,
                              XmNy, w->y + 1,
                              XmNwidth, w->day_width > 2 ? w->day_width - 2 : w->day_width,
                              XmNheight, w->label_height > 2 ? w->label_height - 2 : w->label_height,
                              nullptr);
                if (boundary == okay)
                        display_hot_btn(c, n, dom(day_t));
                else
                        clear_hot_btn(c, n);
        }
        for (n = ndays; n < 7; n++) {
                clear_hot_btn(c, n);
        }

        /* Muted horizontal hour & half-hour gridlines + time gutter labels */
        int num_hrs = w->end_hour - w->begin_hour;
        if (num_hrs < 1) num_hrs = 1;
        {
                char ad_lbl[16] = "All";
                int ad_w = 0, dummy = 0;
                CalTextExtents(w->small_font, ad_lbl, (int)strlen(ad_lbl),
                               &dummy, &dummy, &ad_w, &dummy);
                int ad_x = w->chart_x - ad_w - 8;
                if (ad_x < w->x) ad_x = w->x;
                gr_text(xc, ad_x, w->y + w->label_height + (cur_allday_h + char_height) / 2 - 3,
                        w->small_font, ad_lbl, rect);
        }
        gr_draw_muted_line(xc, w->chart_x, w->y + w->label_height,
                           w->chart_x + w->chart_width, w->y + w->label_height,
                           gr_solid, rect);
        gr_draw_muted_line(xc, w->chart_x, w->chart_y,
                           w->chart_x + w->chart_width, w->chart_y,
                           gr_solid, rect);

        for (n = 0; n <= num_hrs; n++) {
                int hr = w->begin_hour + n;
                int hy = w->chart_y + n * w->chart_hour_height;
                gr_draw_muted_line(xc, w->chart_x, hy,
                                   w->chart_x + w->chart_width, hy,
                                   gr_solid, rect);
                if (n < num_hrs && w->chart_hour_height >= 26) {
                        int half_y = hy + w->chart_hour_height / 2;
                        gr_draw_muted_line(xc, w->chart_x, half_y,
                                           w->chart_x + w->chart_width, half_y,
                                           gr_short_dotted, rect);
                }
                if (n < num_hrs) {
                        char hlbl[16];
                        if (dt == HOUR12) {
                                int h12 = hr % 12;
                                if (h12 == 0) h12 = 12;
                                snprintf(hlbl, sizeof(hlbl), "%2d%s", h12, hr >= 12 ? "pm" : "am");
                        } else {
                                snprintf(hlbl, sizeof(hlbl), "%02d:00", hr);
                        }
                        int tw = 0, dummy = 0;
                        CalTextExtents(w->small_bold_font, hlbl, (int)strlen(hlbl),
                                       &dummy, &dummy, &tw, &dummy);
                        int tx = w->chart_x - tw - 8;
                        if (tx < w->x) tx = w->x;
                        gr_text(xc, tx, hy + char_height, w->small_bold_font, hlbl, rect);
                }
        }

        /* Muted vertical day column dividers */
        for (n = 1; n < ndays; n++) {
                int vx = w->chart_x + n * w->day_width;
                gr_draw_muted_line(xc, vx, w->y + w->label_height,
                                   vx, w->chart_y + w->chart_height,
                                   gr_solid, rect);
        }

        /* Outer frame around unified 5- or 7-column grid */
        gr_draw_box(xc, w->chart_x, w->y, w->chart_width,
                    w->label_height + cur_allday_h + w->chart_height, rect);

        /* Today crimson accent bar under Today's header */
        if (today_col >= 0) {
                XColor tcol;
                tcol.red = 0xc000; tcol.green = 0x3900; tcol.blue = 0x2b00;
                tcol.flags = DoRed | DoGreen | DoBlue;
                Colormap cmap = DefaultColormap(xc->display, DefaultScreen(xc->display));
                Pixel tpix = XAllocColor(xc->display, cmap, &tcol) ? tcol.pixel : xc->hilight_color;
                XSetForeground(xc->display, xc->gc, tpix);
                XFillRectangle(xc->display, xc->xid, xc->gc,
                               w->chart_x + today_col * w->day_width + 1,
                               w->y + w->label_height - 2,
                               (unsigned int)(w->day_width > 2 ? w->day_width - 2 : w->day_width), 3);
                XSetForeground(xc->display, xc->gc, xc->foreground);
        }

        /* Render events per day column: All-Day pills (+N overflow) + proportional overlapping timed cards */
        int grid_start_min = w->begin_hour * 60;
        int grid_end_min = w->end_hour * 60;
        DtcmOverlayOccurrence ovl_week[128];
        int novl_week = dtcm_overlay_query_range(start, stop, ovl_week, 128);
        for (n = 0; n < ndays; n++) {
                Tick day_t = start_date + (Tick)n * daysec;
                Tick day_lo = lowerbound(day_t);
                Tick day_hi = next_ndays(day_lo, 1);
                int col_x = w->chart_x + n * w->day_width;
                int allday_drawn = 0;
                int earlier_cnt = 0;
                int later_cnt = 0;

                DtcmDayBlock blocks[128];
                int bcount = 0;

                for (i = 0; i < c->paint_cache_size; i++) {
                        Paint_cache *pc = &c->paint_cache[i];
                        Tick eff_end = (pc->end_time > pc->start_time) ? pc->end_time : pc->start_time;
                        if (!dtcm_event_overlaps_range((time_t)pc->start_time, (time_t)pc->end_time,
                                                       (time_t)day_lo, (time_t)day_hi))
                                continue;
                        if (!dtcm_filter_matches(pc->summary))
                                continue;

                        if (!pc->show_time || magic_time(pc->start_time)) {
                                if (allday_drawn == 0) {
                                        DtcmCategory cat = week_category_for_summary(pc->summary);
                                        Boolean sel = dtcm_selected_appt_matches(pc->start_time, pc->summary) ? True : False;
                                        Boolean past = (eff_end > 0 && eff_end < (Tick)cur_now) ? True : False;
                                        char badges[32] = "";
                                        dtcm_format_status_badges(pc, badges, sizeof(badges));
                                        int px = col_x + 2;
                                        int py = w->y + w->label_height + 2;
                                        int pw = w->day_width - 4;
                                        int ph = cur_allday_h - 4;
                                        week_draw_event_card(c, w, px, py, pw, ph, cat, sel, past, badges, "",
                                                             pc->summary ? pc->summary : "", rect);
                                        dtcm_hittest_add(px, py, pw, ph, i, day_lo);
                                        dtcm_add_event_tip(c, px, py, pw, ph,
                                                pc->start_time, pc->end_time,
                                                0, pc->summary, nullptr, nullptr);
                                }
                                allday_drawn++;
                                continue;
                        }

                        int sm = 0, em = 0;
                        if (!dtcm_day_event_minutes((time_t)pc->start_time, (time_t)pc->end_time,
                                                    (time_t)day_lo, (time_t)day_hi, &sm, &em))
                                continue;
                        if (em <= grid_start_min) {
                                earlier_cnt++;
                                continue;
                        }
                        if (sm >= grid_end_min) {
                                later_cnt++;
                                continue;
                        }
                        if (bcount >= 128)
                                continue;
                        blocks[bcount].cache_idx = i;
                        blocks[bcount].start_min = sm;
                        blocks[bcount].end_min = em;
                        blocks[bcount].col = 0;
                        blocks[bcount].num_cols = 1;
                        bcount++;
                }

                /* Merge overlaid calendar events (both all-day and timed overlap layout) */
                for (int oi = 0; oi < novl_week; oi++) {
                        time_t ov_end = (ovl_week[oi].end_utc > ovl_week[oi].start_utc)
                                        ? ovl_week[oi].end_utc : ovl_week[oi].start_utc;
                        if (!dtcm_event_overlaps_range(ovl_week[oi].start_utc, ovl_week[oi].end_utc,
                                                       (time_t)day_lo, (time_t)day_hi))
                                continue;
                        if (!dtcm_filter_matches(ovl_week[oi].summary))
                                continue;
                        if (ovl_week[oi].all_day) {
                                if (allday_drawn == 0) {
                                        int px = col_x + 2;
                                        int py = w->y + w->label_height + 2;
                                        int pw = w->day_width - 4;
                                        int ph = cur_allday_h - 4;
                                        Boolean past = (ov_end > 0 && ov_end < cur_now) ? True : False;
                                        week_draw_event_card(c, w, px, py, pw, ph, ovl_week[oi].color,
                                                             False, past, "", "", ovl_week[oi].summary, rect);
                                        dtcm_add_event_tip(c, px, py, pw, ph,
                                                (Tick)ovl_week[oi].start_utc, (Tick)ovl_week[oi].end_utc,
                                                0, ovl_week[oi].summary, ovl_week[oi].location,
                                                ovl_week[oi].source_name);
                                }
                                allday_drawn++;
                                continue;
                        }
                        int sm = 0, em = 0;
                        if (!dtcm_day_event_minutes(ovl_week[oi].start_utc, ovl_week[oi].end_utc,
                                                    (time_t)day_lo, (time_t)day_hi, &sm, &em))
                                continue;
                        if (em <= grid_start_min) {
                                earlier_cnt++;
                                continue;
                        }
                        if (sm >= grid_end_min) {
                                later_cnt++;
                                continue;
                        }
                        if (bcount >= 128)
                                continue;
                        blocks[bcount].cache_idx = -(oi + 1);
                        blocks[bcount].start_min = sm;
                        blocks[bcount].end_min = em;
                        blocks[bcount].col = 0;
                        blocks[bcount].num_cols = 1;
                        bcount++;
                }

                /* All-day overflow indicator ("+N more") */
                if (allday_drawn > 1) {
                        char more_s[24];
                        snprintf(more_s, sizeof(more_s), "+%d more", allday_drawn - 1);
                        int mw = 0, dummy = 0;
                        CalTextExtents(w->small_bold_font, more_s, (int)strlen(more_s),
                                       &dummy, &dummy, &mw, &dummy);
                        int bx = col_x + w->day_width - mw - 6;
                        int by = w->y + w->label_height + 2;
                        if (bx > col_x + 4) {
                                Pixel badge_bg = week_alloc_blended_pixel(xc, 0x3000, 0x5000, 0x8000, 0.25);
                                XSetForeground(xc->display, xc->gc, badge_bg);
                                XFillRectangle(xc->display, xc->xid, xc->gc,
                                               bx - 2, by + 1, (unsigned int)(mw + 4),
                                               (unsigned int)(cur_allday_h - 6));
                                XSetForeground(xc->display, xc->gc, xc->foreground);
                                gr_text(xc, bx, by + cur_allday_h - 7, w->small_bold_font, more_s, rect);
                        }
                }

                if (bcount > 0) {
                        dtcm_layout_day_events(blocks, bcount);
                        for (int b = 0; b < bcount; b++) {
                                int cidx = blocks[b].cache_idx;
                                int sm = blocks[b].start_min;
                                int em = blocks[b].end_min;
                                if (sm < grid_start_min) sm = grid_start_min;
                                if (em > grid_end_min) em = grid_end_min;

                                int cy = w->chart_y + ((sm - grid_start_min) * w->chart_hour_height) / 60;
                                int cy2 = w->chart_y + ((em - grid_start_min) * w->chart_hour_height) / 60;
                                int ch = cy2 - cy;
                                if (ch < 16) ch = 16;
                                if (cy + ch > w->chart_y + w->chart_height)
                                        ch = (w->chart_y + w->chart_height) - cy;

                                int nc = blocks[b].num_cols > 0 ? blocks[b].num_cols : 1;
                                int sub_w = (w->day_width - 4) / nc;
                                if (sub_w < 12) sub_w = 12;
                                int cx = col_x + 2 + blocks[b].col * sub_w;
                                int cw = (blocks[b].col == nc - 1)
                                         ? ((col_x + w->day_width - 2) - cx)
                                         : (sub_w - 2);

                                if (cidx >= 0) {
                                        Paint_cache *pc = &c->paint_cache[cidx];
                                        char tstr[32];
                                        int h1 = hour(pc->start_time), m1 = minute(pc->start_time);
                                        if (dt == HOUR12) {
                                                int h12 = h1 % 12; if (h12 == 0) h12 = 12;
                                                snprintf(tstr, sizeof(tstr), "%d:%02d%s", h12, m1, h1 >= 12 ? "p" : "a");
                                        } else {
                                                snprintf(tstr, sizeof(tstr), "%02d:%02d", h1, m1);
                                        }
                                        DtcmCategory cat = week_category_for_summary(pc->summary);
                                        Boolean sel = dtcm_selected_appt_matches(pc->start_time, pc->summary) ? True : False;
                                        Tick eff_e = (pc->end_time > pc->start_time) ? pc->end_time : pc->start_time;
                                        Boolean past = (eff_e > 0 && eff_e < (Tick)cur_now) ? True : False;
                                        char badges[32] = "";
                                        dtcm_format_status_badges(pc, badges, sizeof(badges));
                                        week_draw_event_card(c, w, cx, cy, cw, ch, cat, sel, past, badges, tstr,
                                                             pc->summary ? pc->summary : "", rect);
                                        dtcm_hittest_add(cx, cy, cw, ch, cidx, day_lo);
                                        dtcm_add_event_tip(c, cx, cy, cw, ch,
                                                pc->start_time, pc->end_time,
                                                pc->show_time, pc->summary,
                                                nullptr, nullptr);
                                } else {
                                        int oi = -cidx - 1;
                                        Boolean past = (ovl_week[oi].end_utc > 0 && ovl_week[oi].end_utc < cur_now) ? True : False;
                                        week_draw_event_card(c, w, cx, cy, cw, ch, ovl_week[oi].color,
                                                             False, past, "", "", ovl_week[oi].summary, rect);
                                        dtcm_add_event_tip(c, cx, cy, cw, ch,
                                                (Tick)ovl_week[oi].start_utc, (Tick)ovl_week[oi].end_utc,
                                                1, ovl_week[oi].summary, ovl_week[oi].location,
                                                ovl_week[oi].source_name);
                                }
                        }
                }

                /* Off-hours indicators so events outside CP_DAYBEGIN..CP_DAYEND never vanish silently */
                if (earlier_cnt > 0 || later_cnt > 0) {
                        XFontSetExtents sfe;
                        CalFontExtents(w->small_bold_font, &sfe);
                        int sfh = sfe.max_logical_extent.height;
                        if (sfh < 10) sfh = 12;
                        int pill_h = sfh + 3;
                        Pixel pill_bg = week_alloc_blended_pixel(xc, 0x2a00, 0x4b00, 0x7c00, 0.22);
                        int max_tw = w->day_width - 10;
                        if (earlier_cnt > 0 && max_tw > 16) {
                                char ebuf[32];
                                snprintf(ebuf, sizeof(ebuf), "Earlier (+%d)", earlier_cnt);
                                int tw = 0, dummy = 0;
                                CalTextExtents(w->small_bold_font, ebuf, (int)strlen(ebuf),
                                               &dummy, &dummy, &tw, &dummy);
                                if (tw > max_tw) {
                                        snprintf(ebuf, sizeof(ebuf), "+%d early", earlier_cnt);
                                        CalTextExtents(w->small_bold_font, ebuf, (int)strlen(ebuf),
                                                       &dummy, &dummy, &tw, &dummy);
                                }
                                if (tw > max_tw) {
                                        snprintf(ebuf, sizeof(ebuf), "+%d", earlier_cnt);
                                        CalTextExtents(w->small_bold_font, ebuf, (int)strlen(ebuf),
                                                       &dummy, &dummy, &tw, &dummy);
                                }
                                (void)gr_fit_text(ebuf, sizeof(ebuf), max_tw, w->small_bold_font);
                                CalTextExtents(w->small_bold_font, ebuf, (int)strlen(ebuf),
                                               &dummy, &dummy, &tw, &dummy);
                                int px = col_x + w->day_width - tw - 7;
                                if (px < col_x + 2) px = col_x + 2;
                                int py = w->chart_y + 1;
                                XSetForeground(xc->display, xc->gc, pill_bg);
                                XFillRectangle(xc->display, xc->xid, xc->gc,
                                               px, py, (unsigned int)(tw + 6), (unsigned int)pill_h);
                                XSetForeground(xc->display, xc->gc, xc->foreground);
                                XDrawRectangle(xc->display, xc->xid, xc->gc,
                                               px, py, (unsigned int)(tw + 6), (unsigned int)pill_h);
                                gr_text(xc, px + 3, py + sfh, w->small_bold_font, ebuf, rect);
                        }
                        if (later_cnt > 0 && max_tw > 16) {
                                char lbuf[32];
                                snprintf(lbuf, sizeof(lbuf), "Later (+%d)", later_cnt);
                                int tw = 0, dummy = 0;
                                CalTextExtents(w->small_bold_font, lbuf, (int)strlen(lbuf),
                                               &dummy, &dummy, &tw, &dummy);
                                if (tw > max_tw) {
                                        snprintf(lbuf, sizeof(lbuf), "+%d late", later_cnt);
                                        CalTextExtents(w->small_bold_font, lbuf, (int)strlen(lbuf),
                                                       &dummy, &dummy, &tw, &dummy);
                                }
                                if (tw > max_tw) {
                                        snprintf(lbuf, sizeof(lbuf), "+%d", later_cnt);
                                        CalTextExtents(w->small_bold_font, lbuf, (int)strlen(lbuf),
                                                       &dummy, &dummy, &tw, &dummy);
                                }
                                (void)gr_fit_text(lbuf, sizeof(lbuf), max_tw, w->small_bold_font);
                                CalTextExtents(w->small_bold_font, lbuf, (int)strlen(lbuf),
                                               &dummy, &dummy, &tw, &dummy);
                                int px = col_x + w->day_width - tw - 7;
                                if (px < col_x + 2) px = col_x + 2;
                                int py = w->chart_y + w->chart_height - pill_h - 2;
                                XSetForeground(xc->display, xc->gc, pill_bg);
                                XFillRectangle(xc->display, xc->xid, xc->gc,
                                               px, py, (unsigned int)(tw + 6), (unsigned int)pill_h);
                                XSetForeground(xc->display, xc->gc, xc->foreground);
                                XDrawRectangle(xc->display, xc->xid, xc->gc,
                                               px, py, (unsigned int)(tw + 6), (unsigned int)pill_h);
                                gr_text(xc, px + 3, py + sfh, w->small_bold_font, lbuf, rect);
                        }
                }
        }

        /* Live red "Now" indicator line + left dot across Today's column */
        if (today_col >= 0) {
                struct tm *now_tm = localtime(&cur_now);
                if (now_tm && now_tm->tm_hour >= w->begin_hour && now_tm->tm_hour < w->end_hour) {
                        int now_y = w->chart_y +
                                    (now_tm->tm_hour - w->begin_hour) * w->chart_hour_height +
                                    (now_tm->tm_min * w->chart_hour_height) / 60;
                        int col_x = w->chart_x + today_col * w->day_width;
                        XColor tcol;
                        tcol.red = 0xd000; tcol.green = 0x2800; tcol.blue = 0x2400;
                        tcol.flags = DoRed | DoGreen | DoBlue;
                        Colormap cmap = DefaultColormap(xc->display, DefaultScreen(xc->display));
                        Pixel tpix = XAllocColor(xc->display, cmap, &tcol) ? tcol.pixel : xc->hilight_color;
                        XSetForeground(xc->display, xc->gc, tpix);
                        XFillArc(xc->display, xc->xid, xc->gc, col_x - 3, now_y - 3, 7, 7, 0, 360 * 64);
                        XFillRectangle(xc->display, xc->xid, xc->gc,
                                       col_x + 1, now_y - 1,
                                       (unsigned int)(w->day_width > 2 ? w->day_width - 2 : w->day_width), 2);
                        XSetForeground(xc->display, xc->gc, xc->foreground);
                }
        }
}
/*
 *  Format 2 lines of appt data
 */
static void
format_entry(Paint_cache *cache_entry, char *buf1, char *buf2,
	     DisplayType display) {
        Tick    tick, end_tick = 0;
        int     hour1, min1, hour2, min2;
        Lines   *lines;
        char    *s1, *s2;
        struct tm *tm;
	_Xltimeparams localtime_buf;

        if (cache_entry == nullptr || cache_entry->summary == nullptr) return;

	tick = cache_entry->start_time;
	end_tick = cache_entry->end_time;
 
        /*
         * Extract an appointment and format it into 2 lines of no more
         * then maxchars
         */
        *buf1 = *buf2 = '\0';
        tm = _XLocaltime(&tick, localtime_buf);
        hour1 = tm->tm_hour;
        min1  = tm->tm_min;
 
        if (!cache_entry->show_time || magic_time(tick)) {
                lines = (Lines *) text_to_lines(cache_entry->summary, 1); 
                if (lines==nullptr) return;
                strncpy(buf2, lines->s, 256);
                destroy_lines(lines);
                return;
        }
 
        s1 = s2 = "am";
        if (display == HOUR12 && !adjust_hour(&hour1))
                s1="pm";
	if (end_tick) {
        	hour2 = hour(end_tick);
        	min2 = minute(end_tick);
        	if (display == HOUR12 && !adjust_hour(&hour2))
                        s2="pm";
	}

        if (end_tick == 0 ||
	    (hour1 == hour2 && min1 == min2 && (strcmp(s1, s2) == 0))) {
                if (display == HOUR24)
                        sprintf(buf1, "%02d%.2d", hour1, min1);
                else
                        sprintf(buf1, "%d:%.2d%s", hour1, min1, s1);
        }
        else {
                if (display == HOUR12)
                        sprintf(buf1, "%d:%.2d%s-%d:%.2d%s", hour1, min1, s1,
                                 hour2, min2, s2);
                else
                        sprintf(buf1, "%02d%02d-%02d%02d", hour1, min1,
                                 hour2, min2);
        }

          
        lines = (Lines *) text_to_lines(cache_entry->summary, 1);
         
        if (lines == nullptr || lines->s == nullptr ||                        
                (cm_strlen(lines->s) == 1 && lines->s[0] == ' '))
                buf2[0] = '\0';
        else
                sprintf(buf2, " %s", lines->s);
        destroy_lines(lines);
}

static int
paint_entry(Calendar *c, int x, int y, int maxchars, Paint_cache *cache_entry, XRectangle *rect)
{
	XFontSetExtents	fontextents;
        Props *p = (Props*)c->properties;
        int             nlines = 0, dt = get_int_prop(p, CP_DEFAULTDISP);
        new_XContext        *xc = c->xcontext;
        char            buf1[50], buf2[WHAT_LEN+1];
        Week            *w = (Week *)c->view->week_info;
	Tick		tick;
 
        /*
         * Write an appointment entry into a day
         */
 
        if (maxchars >= 40)             /* maxed out possible=40 */
                maxchars = 40;
                 
        buf1[0] = '\0'; buf2[0] = '\0';
 
        format_entry(cache_entry, buf1, buf2, dt);

	tick = cache_entry->start_time;
 
        if (cache_entry->show_time && !magic_time(tick) && (buf1[0] != '\0')) {
                (void)gr_fit_text(buf1, sizeof(buf1), w->day_width - 7,
                                  c->fonts->boldfont);
                gr_text(xc, x, y, c->fonts->boldfont, buf1, rect);
                nlines++;
		CalFontExtents(c->fonts->boldfont, &fontextents);
		y += fontextents.max_logical_extent.height;;
        }
        if (buf2[0] != '\0') {
                (void)gr_fit_text(buf2, sizeof(buf2), w->day_width - 7,
                                  c->fonts->viewfont);
                gr_text(xc, x, y, c->fonts->viewfont, buf2, rect);
                nlines++;
        }
 
        return(nlines);
}

static void
fill_day(Calendar *c, Week *w, int x, int y, int day, 
		Paint_cache *cache, int a_total, XRectangle *rect)
{
	CSA_return_code stat;
	Dtcm_appointment *appt;
        int    lower = (int)lowerbound(day);
        int    upper = (int)next_ndays(day, 1);
        int    i, loop, n;
        int    nlines = 0;
	XFontSetExtents fontextents;
        int	char_width;
	int 	char_height;
        int     maxlines;
        int     maxchars;
	Tick	tick;
 
	CalFontExtents(w->small_font, &fontextents);
        char_width = fontextents.max_logical_extent.width;
	char_height = fontextents.max_logical_extent.height;
        maxlines = ((w->day_height - w->label_height) / char_height)- 1;
        maxchars = (w->day_width / char_width);
#if 0
        x += char_width;
#endif
        x += 3;
        y += (w->label_height + char_height);
 
        /*
         * Fill in a day with appointments
         */

	/* loop thru twice, first displaying "no time" appointments, 
	   and then the others. */

	for (loop = 0; loop < 2; loop++) {
		for (i = 0; i < a_total; i++) {
	
			if ((cache[i].start_time < lower) || (cache[i].start_time >= upper))
				continue;
	
			if (cache[i].show_time != loop)
				continue;
	
	                if (nlines < maxlines) {
	                        n = paint_entry(c, x, y, maxchars, &cache[i], rect);
	                        dtcm_hittest_add(x, y - char_height,
	                                         w->day_width > 6 ? w->day_width - 6 : w->day_width,
	                                         (n > 0 ? n : 1) * char_height,
	                                         i, day);
	                        dtcm_add_event_tip(c, x, y - char_height,
	                                         w->day_width > 6 ? w->day_width - 6 : w->day_width,
	                                         (n > 0 ? n : 1) * char_height,
	                                         cache[i].start_time, cache[i].end_time,
	                                         cache[i].show_time, cache[i].summary,
	                                         nullptr, nullptr);
	                        y += n * char_height;
	                        nlines += n;
	                }
	        }        
	}
} 
 
static void
draw_chart(Calendar *c, Week *w, XRectangle *rect)
{
        int    x, y;
        int     n;
	XFontSetExtents fontextents;
	int 	char_height;
        char    label[12];
        new_XContext *xc = c->xcontext;
        Props *p = (Props*)c->properties;
	DisplayType dt = get_int_prop(p, CP_DEFAULTDISP);

	CalFontExtents(w->font, &fontextents);
	char_height = fontextents.max_logical_extent.height;
 
        /*
         * Draw chart. We first draw all the lines, then the labels
         * so that Xlib can batch the lines into 1 X request
         */
 
        /* Draw horizontal lines for time */
        x = w->chart_x;
        y = w->chart_y;
        for (n = w->begin_hour; n <= w->end_hour; n++) {
                gr_draw_line(xc, x, y, x + w->chart_width, y, gr_solid, rect);                y += w->chart_hour_height + w->add_pixels;
        }
 
        /* Draw vertical lines for days */
        y = w->chart_y;
        for (n = 0; n < 7; n++) {
                gr_draw_line(xc, w->chart_x + (w->chart_day_width * n),
                        y, w->chart_x + (w->chart_day_width * n),
                        y + w->chart_height, gr_solid, rect);
        }
 
        /*
         * Draw box around the whole thing.
         */
        gr_draw_box(xc, w->chart_x, w->chart_y, w->chart_width,
                    w->chart_height, rect);
        gr_draw_box(xc, w->chart_x - 1, w->chart_y - 1,
                    w->chart_width + 2, w->chart_height + 2, rect);
        /* Label horizontal lines with time of day */
        x = w->chart_x;
        y = w->chart_y;
        for (n = w->begin_hour; n <= w->end_hour; n++) {
                if (dt == HOUR12)
                        sprintf(label, "%2d", n > 12 ? n - 12 : n);
                else
                        sprintf(label, "%2d", n);
                gr_text(xc, w->x - 8, y+3,
                        w->small_bold_font, label, rect);
                y += w->chart_hour_height + w->add_pixels;
        }
 
        /* Label  vertical lines with day labels */
        y = w->chart_y;
        for (n = 0; n < 7; n++) {
                x = gr_center(w->chart_day_width, days3[n+1], w->font);
                gr_text(xc, w->chart_x + (w->chart_day_width * n) + x,
                        y - char_height / 2, w->font, days3[n+1], rect);
        }

        /* Live current-time indicator line across Today's column in week chart */
        {
                time_t cur = now();
                for (n = 0; n < 7; n++) {
                        if (dtcm_is_same_day(w->start_date + (Tick)n * daysec, cur)) {
                                struct tm *now_tm = localtime(&cur);
                                int hr_h = w->chart_hour_height + w->add_pixels;
                                if (now_tm && now_tm->tm_hour >= w->begin_hour &&
                                    now_tm->tm_hour < w->end_hour && hr_h > 0) {
                                        int now_y = w->chart_y +
                                                (now_tm->tm_hour - w->begin_hour) * hr_h +
                                                (now_tm->tm_min * hr_h) / 60;
                                        int col_x = w->chart_x + w->chart_day_width * n;
                                        XColor tcol;
                                        tcol.red = 0xc000; tcol.green = 0x3900; tcol.blue = 0x2b00;
                                        tcol.flags = DoRed | DoGreen | DoBlue;
                                        Colormap cmap = DefaultColormap(xc->display, DefaultScreen(xc->display));
                                        Pixel tpix = XAllocColor(xc->display, cmap, &tcol) ? tcol.pixel : xc->hilight_color;
                                        if (rect)
                                                XSetClipRectangles(xc->display, xc->gc, 0, 0, rect, 1, Unsorted);
                                        XSetForeground(xc->display, xc->gc, tpix);
                                        XFillRectangle(xc->display, xc->xid, xc->gc,
                                                col_x + 1, now_y - 1,
                                                w->chart_day_width > 2 ? w->chart_day_width - 2 : w->chart_day_width, 2);
                                        XSetForeground(xc->display, xc->gc, xc->foreground);
                                        if (rect)
                                                XSetClipMask(xc->display, xc->gc, None);
                                }
                                break;
                        }
                }
        }
}

static int
week_y_to_minutes(Week *w, int y)
{
        if (!w || w->chart_hour_height <= 0)
                return w ? w->begin_hour * 60 : 9 * 60;
        int rel = y - w->chart_y;
        if (rel < 0) rel = 0;
        if (rel > w->chart_height) rel = w->chart_height;
        int raw = w->begin_hour * 60 + (rel * 60) / w->chart_hour_height;
        int snapped = dtcm_snap_minutes(raw, 15);
        if (snapped < w->begin_hour * 60) snapped = w->begin_hour * 60;
        if (snapped > w->end_hour * 60) snapped = w->end_hour * 60;
        return snapped;
}

static Boolean
reschedule_week_appt_times(Calendar *c, int cache_idx, Tick new_start, Tick new_end)
{
        if (!c || c->cal_handle == 0 || !c->paint_cache ||
            cache_idx < 0 || cache_idx >= c->paint_cache_size)
                return False;

        Paint_cache *pc = &c->paint_cache[cache_idx];
        if (new_end <= new_start)
                new_end = new_start + 15 * 60;
        if (new_start == pc->start_time && new_end == pc->end_time)
                return False;

        Tick src_day = lowerbound(pc->start_time);
        Tick start = src_day;
        Tick stop = next_ndays(src_day, 1) - 1;
        CSA_attribute *range_attrs = nullptr;
        CSA_enum *ops = nullptr;
        int rcount = 0;
        CSA_uint32 n_entries = 0;
        CSA_entry_handle *list = nullptr;

        setup_range(&range_attrs, &ops, &rcount, start, stop, CSA_TYPE_EVENT,
                    0, B_FALSE, c->general->version);
        CSA_return_code stat = csa_list_entries(c->cal_handle, rcount,
                                                range_attrs, ops, &n_entries, &list, nullptr);
        free_range(&range_attrs, &ops, rcount);
        if (stat != CSA_SUCCESS || !list || n_entries == 0) {
                if (list) csa_free(list);
                return False;
        }

        CSA_entry_handle target = 0;
        Dtcm_appointment *appt = allocate_appt_struct(appt_read,
                                                      c->general->version,
                                                      CSA_ENTRY_ATTR_START_DATE_I,
                                                      CSA_ENTRY_ATTR_END_DATE_I,
                                                      CSA_ENTRY_ATTR_SUMMARY_I,
                                                      nullptr);
        for (CSA_uint32 i = 0; i < n_entries; i++) {
                if (query_appt_struct(c->cal_handle, list[i], appt) == CSA_SUCCESS) {
                        Tick st = 0;
                        if (appt->time && appt->time->value && appt->time->value->item.date_time_value)
                                _csa_iso8601_to_tick(appt->time->value->item.date_time_value, &st);
                        const char *sum = (appt->what && appt->what->value && appt->what->value->item.string_value)
                                          ? appt->what->value->item.string_value : "";
                        if (st == pc->start_time &&
                            strcmp(sum, pc->summary ? pc->summary : "") == 0) {
                                target = list[i];
                                break;
                        }
                }
        }
        free_appt_struct(&appt);
        if (target == 0) {
                csa_free(list);
                return False;
        }

        char start_iso[BUFSIZ], end_iso[BUFSIZ];
        _csa_tick_to_iso8601(new_start, start_iso);
        _csa_tick_to_iso8601(new_end, end_iso);

        CSA_attribute_value vals[2];
        CSA_attribute attrs[2];
        memset(vals, 0, sizeof(vals));
        memset(attrs, 0, sizeof(attrs));
        vals[0].type = CSA_VALUE_DATE_TIME;
        vals[0].item.date_time_value = start_iso;
        attrs[0].name = CSA_ENTRY_ATTR_START_DATE;
        attrs[0].value = &vals[0];
        vals[1].type = CSA_VALUE_DATE_TIME;
        vals[1].item.date_time_value = end_iso;
        attrs[1].name = CSA_ENTRY_ATTR_END_DATE;
        attrs[1].value = &vals[1];

        CSA_entry_handle updated = 0;
        stat = csa_update_entry_attributes(c->cal_handle, target, CSA_SCOPE_ONE,
                                           CSA_FALSE, 2, attrs, &updated, nullptr);
        if (updated) csa_free((CSA_buffer)(uintptr_t)updated);
        csa_free(list);
        if (stat == CSA_SUCCESS) {
                dtcm_undo_push_reschedule(pc->start_time, pc->end_time,
                                          new_start, new_end,
                                          pc->show_time, pc->summary);
                return True;
        }
        return False;
}

enum {
        WEEK_DRAG_NONE = 0,
        WEEK_DRAG_MOVE,
        WEEK_DRAG_RESIZE,
        WEEK_DRAG_CREATE
};

extern void
week_event(XEvent *event)
{
        Calendar *c = calendar;
        static int lastdate;
        static XEvent lastevent;
        static int drag_mode = WEEK_DRAG_NONE;
        static Boolean drag_active = False;
        static int drag_cache_idx = -1;
        static int drag_start_x = 0, drag_start_y = 0;
        static int drag_start_min = 0;
        static int drag_grab_offset_min = 0;
        static Tick drag_source_day = 0;
        static Cursor move_cursor = None;
        static Cursor resize_cursor = None;
        static Cursor create_cursor = None;
        int x = event->xbutton.x;
        int y = event->xbutton.y;
        Week *w = (Week *)c->view->week_info;
        if (!w) return;
        Selection *wsel = (Selection *)w->current_selection;

        switch (event->type) {
        case MotionNotify:
                if (drag_mode != WEEK_DRAG_NONE) {
                        XEvent next_ev;
                        while (XCheckTypedWindowEvent(XtDisplay(c->canvas), XtWindow(c->canvas),
                                                      MotionNotify, &next_ev)) {
                                x = next_ev.xmotion.x;
                                y = next_ev.xmotion.y;
                        }
                        if (!drag_active && (abs(x - drag_start_x) >= 6 || abs(y - drag_start_y) >= 6)) {
                                drag_active = True;
                                if (drag_mode == WEEK_DRAG_RESIZE) {
                                        if (resize_cursor == None)
                                                resize_cursor = XCreateFontCursor(XtDisplay(c->canvas), XC_sb_v_double_arrow);
                                        XDefineCursor(XtDisplay(c->canvas), XtWindow(c->canvas), resize_cursor);
                                } else if (drag_mode == WEEK_DRAG_MOVE) {
                                        if (move_cursor == None)
                                                move_cursor = XCreateFontCursor(XtDisplay(c->canvas), XC_fleur);
                                        XDefineCursor(XtDisplay(c->canvas), XtWindow(c->canvas), move_cursor);
                                } else if (drag_mode == WEEK_DRAG_CREATE) {
                                        if (create_cursor == None)
                                                create_cursor = XCreateFontCursor(XtDisplay(c->canvas), XC_crosshair);
                                        XDefineCursor(XtDisplay(c->canvas), XtWindow(c->canvas), create_cursor);
                                        g_week_preview_dragging = True;
                                        g_week_preview_active = True;
                                        int dcol = dow(drag_source_day);
                                        g_week_preview_col = (dcol == 0) ? 6 : dcol - 1;
                                        g_week_preview_start_min = -1;
                                        g_week_preview_end_min = -1;
                                }
                        }
                        if (drag_active) {
                                int cur_min = week_y_to_minutes(w, y);
                                char msg[128];
                                if (drag_mode == WEEK_DRAG_RESIZE) {
                                        snprintf(msg, sizeof(msg), "Resize end -> %02d:%02d",
                                                 cur_min / 60, cur_min % 60);
                                } else if (drag_mode == WEEK_DRAG_MOVE) {
                                        Tick tday = week_xytoclock(w, x, y);
                                        int dcol = (tday > 0) ? ((dow(tday) == 0) ? 6 : dow(tday) - 1) : 0;
                                        int tgt_min = dtcm_snap_minutes(cur_min - drag_grab_offset_min, 15);
                                        if (tgt_min < w->begin_hour * 60) tgt_min = w->begin_hour * 60;
                                        if (tgt_min > w->end_hour * 60 - 15) tgt_min = w->end_hour * 60 - 15;
                                        snprintf(msg, sizeof(msg), "Move -> %s %02d:%02d",
                                                 days[dcol == 6 ? 0 : dcol + 1],
                                                 tgt_min / 60, tgt_min % 60);
                                } else {
                                        int s = drag_start_min < cur_min ? drag_start_min : cur_min;
                                        int en = drag_start_min < cur_min ? cur_min : drag_start_min;
                                        if (en < s + 15) en = s + 15;
                                        snprintf(msg, sizeof(msg), "New event: %02d:%02d - %02d:%02d",
                                                 s / 60, s % 60, en / 60, en % 60);
                                        if (s != g_week_preview_start_min || en != g_week_preview_end_min) {
                                                g_week_preview_start_min = s;
                                                g_week_preview_end_min = en;
                                                paint_weekview(c, nullptr);
                                                XFlush(XtDisplay(c->canvas));
                                        }
                                }
                                if (c->message_text)
                                        set_message(c->message_text, msg);
                        }
                }
                break;

        case ButtonPress: {
                Tick j = week_xytoclock(w, x, y);
                if (j <= 0)
                        return;
                if (event->xbutton.button == Button3) {
                        const DtcmHitBox *hb3 = dtcm_hittest_find(x, y);
                        int hidx = (hb3 && hb3->cache_idx >= 0) ? hb3->cache_idx : -1;
                        if (hidx >= 0 && c->paint_cache && hidx < c->paint_cache_size) {
                                Paint_cache *pc = &c->paint_cache[hidx];
                                dtcm_selected_appt_set(hidx, pc->start_time, pc->end_time,
                                                       pc->show_time, pc->summary);
                        }
                        dtcm_context_menu_popup(c, &event->xbutton, j, hidx);
                        break;
                }

                drag_mode = WEEK_DRAG_NONE;
                drag_active = False;
                drag_cache_idx = -1;
                if (g_week_preview_active) {
                        g_week_preview_active = False;
                        g_week_preview_dragging = False;
                        paint_weekview(c, nullptr);
                }

                if (event->xbutton.button == Button1) {
                        const DtcmHitBox *hb1 = dtcm_hittest_find(x, y);
                        drag_start_x = x;
                        drag_start_y = y;
                        drag_start_min = week_y_to_minutes(w, y);
                        drag_source_day = lowerbound(j);
                        if (hb1 && hb1->cache_idx >= 0 && c->paint_cache &&
                            hb1->cache_idx < c->paint_cache_size) {
                                Paint_cache *pc = &c->paint_cache[hb1->cache_idx];
                                dtcm_selected_appt_set(hb1->cache_idx, pc->start_time, pc->end_time,
                                                       pc->show_time, pc->summary);
                                drag_cache_idx = hb1->cache_idx;
                                if (!pc->show_time || magic_time(pc->start_time)) {
                                        drag_grab_offset_min = 0;
                                        drag_mode = WEEK_DRAG_MOVE;
                                } else {
                                        int ev_start_min = hour(pc->start_time) * 60 + minute(pc->start_time);
                                        drag_grab_offset_min = drag_start_min - ev_start_min;
                                        if (drag_grab_offset_min < 0) drag_grab_offset_min = 0;
                                        drag_mode = (y >= hb1->y + hb1->h - 7 && hb1->h >= 16)
                                                    ? WEEK_DRAG_RESIZE : WEEK_DRAG_MOVE;
                                }
                        } else if (inchart(w, x, y)) {
                                drag_mode = WEEK_DRAG_CREATE;
                        }
                }

                if (ds_is_double_click(&lastevent, event)) {
                        drag_mode = WEEK_DRAG_NONE;
                        drag_active = False;
                        int hr = inchart(w, x, y) ? week_xytohour(w, x, y) : w->begin_hour;
                        if (drag_cache_idx >= 0) {
                                dtcm_inspector_open_event(c, drag_cache_idx);
                        } else {
                                dtcm_inspector_open_new(c, next_nhours(j, hr), next_nhours(j, hr + 1));
                        }
                        drag_cache_idx = -1;
                } else {
                        calendar_deselect(c);
                        int col = dow(j);
                        wsel->col = (col == 0) ? 6 : col - 1;
                        wsel->row = inchart(w, x, y) ? (y - w->chart_y) / max(1, w->chart_hour_height) : 0;
                        c->view->olddate = c->view->date;
                        c->view->date = j;
                        calendar_select(c, weekdaySelect, nullptr);
                }
                lastdate = c->view->date;
                break;
        }

        case ButtonRelease:
                if (event->xbutton.button == Button1 && drag_mode != WEEK_DRAG_NONE) {
                        if (drag_active)
                                XUndefineCursor(XtDisplay(c->canvas), XtWindow(c->canvas));
                        int cur_min = week_y_to_minutes(w, y);
                        Tick drop_day = week_xytoclock(w, x, y);
                        if (drop_day <= 0) drop_day = drag_source_day;
                        Tick drop_base = lowerbound(drop_day);

                        if (drag_active && drag_mode == WEEK_DRAG_MOVE && drag_cache_idx >= 0 &&
                            c->paint_cache && drag_cache_idx < c->paint_cache_size) {
                                Paint_cache *pc = &c->paint_cache[drag_cache_idx];
                                Tick old_start = pc->start_time;
                                char sum_copy[1024];
                                snprintf(sum_copy, sizeof(sum_copy), "%s", pc->summary ? pc->summary : "");
                                Tick new_start, new_end;
                                if (!pc->show_time || magic_time(pc->start_time)) {
                                        Tick day_delta = drop_base - lowerbound(pc->start_time);
                                        new_start = pc->start_time + day_delta;
                                        new_end = (pc->end_time > pc->start_time)
                                                  ? (pc->end_time + day_delta) : (new_start + 3600);
                                } else {
                                        Tick dur = (pc->end_time > pc->start_time) ? (pc->end_time - pc->start_time) : 3600;
                                        int tgt_min = dtcm_snap_minutes(cur_min - drag_grab_offset_min, 15);
                                        if (tgt_min < w->begin_hour * 60) tgt_min = w->begin_hour * 60;
                                        if (tgt_min > w->end_hour * 60 - 15) tgt_min = w->end_hour * 60 - 15;
                                        new_start = drop_base + (Tick)tgt_min * 60;
                                        new_end = new_start + dur;
                                }
                                if (reschedule_week_appt_times(c, drag_cache_idx, new_start, new_end)) {
                                        dtcm_after_mutation(c);
                                        dtcm_inspector_notify_rescheduled(c, old_start, new_start, new_end, sum_copy);
                                        if (c->message_text)
                                                set_message(c->message_text, "Appointment moved (Ctrl+Z to undo).");
                                }
                        } else if (drag_active && drag_mode == WEEK_DRAG_RESIZE && drag_cache_idx >= 0 &&
                                   c->paint_cache && drag_cache_idx < c->paint_cache_size) {
                                Paint_cache *pc = &c->paint_cache[drag_cache_idx];
                                Tick old_start = pc->start_time;
                                char sum_copy[1024];
                                snprintf(sum_copy, sizeof(sum_copy), "%s", pc->summary ? pc->summary : "");
                                Tick src_base = lowerbound(pc->start_time);
                                Tick new_end = src_base + (Tick)cur_min * 60;
                                if (new_end < pc->start_time + 15 * 60)
                                        new_end = pc->start_time + 15 * 60;
                                if (reschedule_week_appt_times(c, drag_cache_idx, pc->start_time, new_end)) {
                                        dtcm_after_mutation(c);
                                        dtcm_inspector_notify_rescheduled(c, old_start, old_start, new_end, sum_copy);
                                        if (c->message_text)
                                                set_message(c->message_text, "Appointment duration updated (Ctrl+Z to undo).");
                                }
                        } else if (drag_active && drag_mode == WEEK_DRAG_CREATE) {
                                int s = drag_start_min < cur_min ? drag_start_min : cur_min;
                                int en = drag_start_min < cur_min ? cur_min : drag_start_min;
                                if (en < s + 15) en = s + 15;
                                g_week_preview_dragging = False;
                                g_week_preview_active = True;
                                g_week_preview_start_min = s;
                                g_week_preview_end_min = en;
                                if (c->message_text) set_message(c->message_text, "");
                                dtcm_inspector_open_new(c, drag_source_day + (Tick)s * 60,
                                                        drag_source_day + (Tick)en * 60);
                                paint_weekview(c, nullptr);
                        } else if (!drag_active && drag_cache_idx >= 0 &&
                                   c->paint_cache && drag_cache_idx < c->paint_cache_size) {
                                /* Single click on event card opens Right-hand Inspector Drawer */
                                dtcm_inspector_open_event(c, drag_cache_idx);
                        }
                        drag_mode = WEEK_DRAG_NONE;
                        drag_active = False;
                        drag_cache_idx = -1;
                }
                break;

        default:
                break;
        }
        if (event->type == ButtonPress && event->xbutton.button == Button1)
                lastevent = *event;
}

static int
week_xytohour(Week *w, int x, int y)
{
        if (!inchart(w, x, y) || w->chart_hour_height <= 0)
                return w ? w->begin_hour : 9;
        return w->begin_hour + (y - w->chart_y) / w->chart_hour_height;
}

static Tick
week_xytoclock(Week *w, int x, int y)
{
        int col;
        int max_col;
        if (!w || w->day_width <= 0 || !inweek(w, x, y))
                return 0;
        max_col = (w->num_days > 0 ? w->num_days : 7) - 1;
        col = (x - w->chart_x) / w->day_width;
        if (col < 0) col = 0;
        if (col > max_col) col = max_col;
        return w->start_date + (Tick)col * daysec;
}


/*
 * Handler for "hot" buttons to navigate to day view
 */
static void
quick_button_cb(Widget widget, XtPointer client, XtPointer call)
{
        Calendar *c = calendar;
        Week    *w = (Week *)c->view->week_info;
	int dow = (int) (intptr_t) client;
	char buf[BUFSIZ];

	if (c->view->date != get_bot()) {
		c->view->olddate = c->view->date;
		c->view->date = w->start_date + dow * daysec;
	}
	calendar_select(c, weekhotboxSelect, nullptr);
 
	cleanup_after_weekview(c);

	c->view->glance = dayGlance;
        init_mo(c);
        (void)init_dayview(c);

        paint_day(c);

}

/*
 * Handle labeling, positioning and managing of a given hotbutton
 */
static void
display_hot_btn(
	Calendar 	*c,
	int 		 n,	/* which button (0..6) */
	int 		 date)	/* what day in month */
{
	Week 		*w = (Week *)c->view->week_info;
	Widget 		 btn = w->hot_button[n];
	XmString 	 str;
	char 		 buf[BUFSIZ];

	double		 scale = 1.0;

	if (c->frame || c->canvas)
		(void)_XmGetWidgetDpiScale(c->frame ? c->frame : c->canvas, &scale);
	if (!(scale > 0.0))
		scale = 1.0;

	/* REVISIT: I18N wrap the string for day name */
	const char *dname = (n == 6) ? days[0] : days[n + 1];
	if (w->day_width > 0 && w->day_width < (int)(70.0 * scale + 0.5) && strlen(dname) > 2)
		snprintf(buf, sizeof(buf), "%.2s %d", dname, date);
	else
		snprintf(buf, sizeof(buf), "%s %d", dname, date);

	str = XmStringCreateLocalized(buf);
	XtVaSetValues(btn, XmNlabelString, str, XmNmarginWidth, 1, nullptr);
	XmStringFree(str);

	if (!XtIsManaged(btn)) {
		XtManageChild(btn);
	}
}

/*
 * Clear previous hot buttons because we can't display dates
 *  prior to Jan 1, 1970
 */
static void
clear_hot_btn(Calendar *c,
                int n)                  /* which button (0..6) */
{
        Week *w = (Week *)c->view->week_info;
        Widget btn = w->hot_button[n];
 
        if (XtIsManaged(btn)) {
                XtUnmanageChild(btn);
        }
}

