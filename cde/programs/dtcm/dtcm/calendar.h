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
/*******************************************************************************
**
**  calendar.h
**
**  static char sccsid[] = "@(#)calendar.h 1.59 95/02/16 Copyr 1991 Sun Microsystems, Inc."; 
**
**  $TOG: calendar.h /main/5 1999/02/08 17:00:18 mgreess $
**
**  RESTRICTED CONFIDENTIAL INFORMATION:
**
**  The information in this document is subject to special
**  restrictions in a confidential disclosure agreement between
**  HP, IBM, Sun, USL, SCO and Univel.  Do not distribute this
**  document outside HP, IBM, Sun, USL, SCO, or Univel without
**  Sun's specific written approval.  This document and all copies
**  and derivative works thereof must be returned or destroyed at
**  Sun's request.
**
**  Copyright 1993 Sun Microsystems, Inc.  All rights reserved.
**
*******************************************************************************/

/*									*
 * (c) Copyright 1993, 1994 Hewlett-Packard Company			*
 * (c) Copyright 1993, 1994 International Business Machines Corp.	*
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.			*
 * (c) Copyright 1993, 1994 Novell, Inc. 				*
 */

#ifndef _CALENDAR_H
#define _CALENDAR_H

#include <X11/Intrinsic.h>
#include <csa.h>
#include <iso8601.h>
#include <Dt/MsgCatP.h>
#include <Xm/Xm.h>
#include <Dt/Toolbar.h>
#include "util.h"
#include "timeops.h"
#include "props.h"

/* from gettext.h */

#define MSGFILE_ERROR     "SUNW_DESKSET_CM_ERR"
#define MSGFILE_LABEL     "SUNW_DESKSET_CM_LABEL"
#define MSGFILE_MESSAGE   "SUNW_DESKSET_CM_MSG"

/* from graphics.h */

#define DARKGREY        1
#define DIMGREY         2
#define GREY            3
#define LIGHTGREY       4
#define RED                     5
#define MIDGREY 150

#define FAKE_MONOCHROME	1

#define DTCM_CAT	"dtcm"

typedef enum {gr_solid, gr_short_dotted, gr_dotted,
              gr_dot_dashed, gr_short_dashed,
              gr_long_dashed, gr_odd_dashed} GR_Line_Style;

typedef enum {gr_mono, gr_color} GR_depth;

typedef enum {BOLD, MEDIUM} Font_Weight;
 
typedef enum {
	yearGlance, monthGlance, weekGlance, workweekGlance, dayGlance, agendaGlance
} Glance;

typedef enum {
	RENDER_REPAINT, RENDER_CLEAR_FIRST, RENDER_UNMAP
} Render_Type;

typedef struct {
	Tick		start_time;
	Tick		end_time;
	int		show_time;
	char		*summary;
	unsigned int	has_repeat    : 1;
	unsigned int	has_alarm     : 1;
	unsigned int	is_private    : 1;
	unsigned int	is_tentative  : 1;
	unsigned int	has_attendees : 1;
} Paint_cache;

typedef struct {
	Pixel           foreground;     /* X Default Foreground Color */
	Pixel           background;     /* X Default Background Color */
	XID             xid;            /* XID */
	Pixel		hilight_color;	/* Default hilight color */
	/*Drawable        drawable;*/       /* X Drawable */
	XtAppContext	app;
        Display         *display;       /* X Display */

        /*
         * gc is a general purpose GC which is configured on the fly for
         * infrequent operations.  For frequent operations we use one of
         * the pre-configured GCs which we never change.
         */
        GC              gc;             /* X Graphics Context */
        XGCValues       *gcvals;        /* X Graphics Context Values */
        GC              draw_gc;        /* GC for drawing  */
        GC              clear_gc;       /* GC for clearing */
        GC              invert_gc;      /* GC for inverting */

        int             screen_depth;   /* screen depth */
        XColor          colorcell_del[RED+1];/* rgb colors */
} new_XContext;

typedef enum {
	main_win, browser, tempbrowser
} WindowType;


typedef struct {
	int			nwks;
	int			boxh;
	int			boxw;
	int			winw;
	int			winh;
	int			outside_margin;
	int			inside_margin;
	int			topoffset;
	time_t			date;			
	time_t			olddate;
	Glance			glance;
	caddr_t			day_info;	/* in dayglance.c */
	caddr_t			week_info;	/* in weekglance.c */
	caddr_t			month_info;	/* in monthglance.c */
	caddr_t			year_info;	/* in yearglance.c */
	char*			current_calendar; /* in calendarA.c */
	CSA_reminder_reference	*next_alarm;	/* in appt.c */
	CSA_uint32		next_alarm_count;
	int			rings;		/* number of rings to do in reminder */
	int			flashes;	/* number of flashes to do in reminder */
	XtIntervalId		next_alarm_id;
	caddr_t			current_selection; /* in select.c */
	char*			wm_cmdstr;	/* WM_COMMAND format 
						   version of argv list */
	int			wm_cmdstrlen;	/* Size of the wm_cmdstr 
						   buffer */
	char			*sessionfile;	/* file name (if any)
						   provided by -session 
						   parameter */
	XrmDatabase		sessiondb;	/* X database that is 
						   constructed by the 
						   session file */


} View;

typedef struct _Cal_Font {
	XmFontType	cf_type;
	union {
		XFontStruct	*cf_font;
		XFontSet	 cf_fontset;
		XmRenderTable	 cf_rt;
	} f;
	Boolean		cf_owns_rt;
} Cal_Font;

typedef struct {
	Cal_Font  	*labelfont;
	Cal_Font  	*viewfont;
	Cal_Font  	*boldfont;
	Cal_Font  	*iconfont;
	Cal_Font  	*userfont;
} Cal_Fonts;

typedef struct {
	Widget	panel;
	Widget	button1;		/* unused	*/
	Widget	button2;		/* view button  */
	Widget	button3;		/* edit button  */
	Widget	button4;		/* browse button*/
	Widget	button5;		/* print button */
	Widget	button6;		/* unused	*/
	Widget	button7;		/* unused	*/
	Widget	button8;		/* prev button  */
	Widget	button9;		/* today button */
	Widget	button10;		/* next button  */
	Widget	menu_bar;
} Items;

typedef struct {
	int		rc_ts; 			/* timestamp of rc file: browse */
	int		version; 		/* version of cm  */
	WindowType last_canvas_touched; /* either browser or main */
} General; 

/*
 * Datatype for application-defined resources.  This is filled in by Xt during
 * XtVaAppInitialize (for the cmdline args) and during XtGetApplicationResources
 * for the app-defaults values.  An instance of this is carried around in
 * calendar->app_data to provide access to properties data.
 *
 * Historical note: old properties (.desksetdefaults) should be mapped into
 * this, and (if they need to be written out) taken form this.
 */
typedef struct {
        String  	default_view;
        String  	default_calendar;
        String  	default_printer;
	String  	labelfont;
	XmFontList  	labelfontlist;
	XmFontList  	viewfontlist;
	XmFontList  	boldfontlist;
	XmFontList  	iconfontlist;
	String  	userfont;
	XmFontList  	userfontlist;
	String  	systemfont;
	XmFontList  	systemfontlist;
	String  	app_font_family;
	String  	session_file;
	Boolean		debug;
} DtCmAppResources, *DtCmAppResourcesPtr;

typedef struct {
	unsigned int	icon_width;
	unsigned int	icon_height;
	unsigned int	icon_depth;
	Pixmap		icon;
	Pixmap		icon_mask;
} IconInfo;

typedef struct {
	nl_catd		DT_catd;	/* catgets file descriptor */
	CSA_session_handle cal_handle;	/* browsing calendar rpc connection */
	unsigned int	user_access;	/* access wrt current viewing cal */
	CSA_session_handle my_cal_handle; /* my calendar's rpc connection */
	unsigned int	my_access;
	int		my_cal_version;	/* my calendar rpc connection version */
	Widget		frame;
	Widget		panel;
	Items		*items;
	General		*general;	/* stuff general to the calendar */
	Widget		form;		/* main container */
	Widget		toolbar;	/* area under the menu bar holding the
					   toolbar; the views attach below it */
	DtToolbar	main_toolbar;	/* shared DtToolbar (toolbar.c) */
	Widget		canvas;		/* main canvas for graphics*/
	Widget		menu_bar;	/* top of menu hierarchy */
	Widget		browse_menu;	/* cached for quick access */
	Widget		browse_button;	/* for updating browse menu */
	Widget		message_text;	/* status at foot of main window */
	Widget		status_badge;	/* right-aligned connection/sync status badge */
	Widget		todo_edit_menu;	/* Menu access to todo editor */
	Widget		todo_view_menu;	/* Menu access to todo list */
	Widget		month1;		/* month panels in day view */
	Widget		month2;
	Widget		month3;
	Widget		postup;		/* in alarm.c */
	Widget		mainhelpdialog;
	Widget		about_dialog;
	Widget		credits_dialog;
	View		*view;		/* cached info about current display */
	DtCmAppResourcesPtr app_data;	/* Xt-populated, listed above */
	caddr_t		properties;	/* in props.c */
	caddr_t		properties_pu;	/* in props_pu.c */
	caddr_t		editor;		/* in editor.c */
	caddr_t		geditor;	/* in group_editor.c */
	caddr_t		browser;	/* in browser.c */
	caddr_t		browselist;	/* in blist.c */
	caddr_t		todo;		/* in todo.c */
	caddr_t		alist;		/* in alist.c */
	caddr_t		print_opts;	/* in printer.c */
	caddr_t		user;		/* calendar driver */
	char*		calname;	/* calendar name */
	new_XContext	*xcontext;	/* XID, Display, GC, GCVals */
	caddr_t 	find;		/* in find.c */
	caddr_t 	goTo;		/* in goto.c */
	caddr_t 	tempbr;		/* in tempbr.c */
	caddr_t         mail;		/* in mail.c */
	caddr_t		timezone;	/* in timezone.c */
	caddr_t		print_data;	/* in print.c - valid when dialog up */
	char		*tt_procid;	/* Tooltalk process id, used for 
					   tooltalk intiialization */
	Paint_cache	*paint_cache;
	int		paint_cache_size;
	Cal_Fonts	*fonts;
	IconInfo	*icon;
	IconInfo	*icon_inverted;
} Calendar;

extern Calendar	*calendar;

#define MAXBUFLEN               4096

#define CMS_VERS_2  2
#define CMS_VERS_3  3
#define CMS_VERS_4  4

/* define to figure out if two XRectangle structures intersect each other */

#define myrect_intersectsrect(r1,r2) \
        ((int)(r1)->x<=(int)(r2)->x+(int)(r2)->width && \
        (int)(r1)->y<=(int)(r2)->y+(int)(r2)->height &&  \
         (int)(r2)->x<=(int)(r1)->x+(int)(r1)->width && \
         (int)(r2)->y<=(int)(r1)->y+(int)(r1)->height)


extern void		cache_dims(Calendar*, Dimension,
						   Dimension);
extern char*		cm_get_relname(void);
extern Boolean		in_range(time_t, time_t, time_t);
extern int		report_err(char*);
extern void		reset_alarm(Calendar*);
extern CSA_return_code	reset_timer(Calendar*);
extern CSA_return_code	paint_canvas(Calendar*, XRectangle*, 
						   Render_Type);
extern void		switch_it(Calendar*, char*,
						   WindowType);
extern int		yyyerror(char*);
extern void		gr_clear_area(new_XContext*, int, int,
						   Dimension, Dimension);
extern void		gr_clear_box(new_XContext*, int, int, int,
						   int);
extern void		gr_make_grayshade(new_XContext*, int, int, int,
						   int, int);
extern void		gr_make_gray(new_XContext*, int, int, int,
						   int, int);
extern void		gr_make_rgbcolor(new_XContext*, Colormap, int,
						   int, int, int, int, int,
						   int);
extern int		gr_nchars(int, char*, Cal_Font *);
/* Shorten text in buf (size cap) to fit width with a trailing ellipsis
 * at a character boundary; returns 1 if it was shortened. */
extern int		gr_fit_text(char *buf, size_t cap, int width, Cal_Font *);
/* UTF-8 locale and an ISO 10646 primary font: U+2026/U+2013 render. */
extern Boolean		gr_font_is_unicode(Cal_Font *);
extern void		gr_draw_rgb_box	(new_XContext*, int, int, int,
						   int, int, int, Colormap);
extern void		gr_dissolve_box	(new_XContext*, int, int, int,
						   int, int);
extern int		gr_center(int, char*, Cal_Font *);
extern void		gr_text(new_XContext*, int, int,
						   Cal_Font *, char*,
						   XRectangle*);
extern void		gr_text_rgb(new_XContext*, int, int,
						   Cal_Font *, char*, Pixel,
						   Colormap, XRectangle*);
extern void		gr_draw_line(new_XContext*, int, int, int,
						   int, GR_Line_Style,
						   XRectangle*);
extern void		gr_draw_muted_line(new_XContext*, int, int, int,
						   int, GR_Line_Style,
						   XRectangle*);
extern void		gr_draw_box(new_XContext*, int, int, int,
						   int, XRectangle*);
extern void		gr_draw_glyph(new_XContext*, new_XContext*,
						   Pixmap, int, int, int, int);
extern void		gr_set_clip_rectangles(new_XContext*, int, int,
						   XRectangle*, int, int);
extern void		gr_clear_clip_rectangles(new_XContext*);
extern Boolean		gr_init(new_XContext*, Widget);
extern new_XContext	*gr_create_xcontext(Calendar*, Widget, GR_depth,
						   XtAppContext);
extern void		gr_sync_xcontext_colors(new_XContext*, Widget);
extern Boolean		today_inrange(Calendar*, time_t);
extern void		update_browse_menu_names(Calendar*);
extern char*		get_user_calendar(void);
extern void		destroy_paint_cache(Paint_cache *, int);
extern void		invalidate_cache(Calendar *);

extern CSA_return_code	allocate_paint_cache(CSA_entry_handle *, int, Paint_cache **);

extern Boolean 		fontlist_to_font(XmFontList, Cal_Font *);
extern void		cal_font_free	(Cal_Font *);
extern void		cal_font_copy	(const Cal_Font *, Cal_Font *);
extern Boolean		cal_font_create_xft(Widget, const char *, const char *,
					    int, double, Cal_Font *);
extern Boolean		cal_font_rescale_dpi(Display *, Cal_Font *, double);
extern void 		CalTextExtents	(Cal_Font *, char *, int, 
						   int *, int *, int *, int *);
extern void 		CalDrawString	(Display *, Drawable,
						   Cal_Font *, GC, int, int,
						   char *, int);
extern void 		CalFontExtents	(Cal_Font *, 
						   XFontSetExtents *);
extern void		today_button(Widget, XtPointer, XtPointer);
extern void		prev_button(Widget, XtPointer, XtPointer);
extern void		next_button(Widget, XtPointer, XtPointer);
extern void		appt_cb(Widget, XtPointer, XtPointer);
extern void		find_cb(Widget, XtPointer, XtPointer);
extern void		goto_cb(Widget, XtPointer, XtPointer);
extern void		timezone_cb(Widget, XtPointer, XtPointer);
extern void		print_current(Widget, XtPointer, XtPointer);
extern void		dtcm_set_status_badge(Calendar *, const char *);
extern void		dtcm_update_access_badge(Calendar *);
extern void		dtcm_perform_undo(Calendar *);
extern Boolean		dtcm_calendar_is_writable(Calendar *);
extern void		dtcm_sync_menus(Calendar *);
extern void		dtcm_relayout_top_bars(Calendar *);
extern void		dtcm_repaint_current_view(Calendar *);
extern void		dtcm_after_mutation(Calendar *);
extern void		dtcm_format_status_badges(const Paint_cache *pc,
						  char *out, size_t cap);
extern Boolean		dtcm_text_widget_focused(Calendar *);
extern void		dtcm_handle_view_key(Calendar *, XKeyEvent *);
/* " – " in UTF-8 locales, " - " otherwise. */
extern const char	*dtcm_title_sep(void);
/* Window title: base for the user's own calendar, "base – bob" when the
 * window shows someone else's calendar target. */
extern void		dtcm_format_title(Calendar *, const char *base,
					  const char *target, char *out,
					  size_t cap);
/* User-facing name of a calendar target ("bob" or "bob@otherhost"). */
extern void		dtcm_calendar_name(Calendar *, const char *target,
					   char *out, size_t cap);
/* Register a hover tooltip (full title, time, location) for an event
 * drawn at x, y, w, h on the main canvas. raw_what is the CSA summary
 * (location and category are decoded from it unless location is given);
 * source names an overlaid calendar, or is nullptr. */
extern void		dtcm_add_event_tip(Calendar *, int x, int y, int w,
					   int h, Tick start, Tick end,
					   int show_time, const char *raw_what,
					   const char *location,
					   const char *source);
#endif
