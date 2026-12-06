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
/*********************************************************************************
**  MonthPanel.c
**
**  $XConsortium: MonthPanel.c /main/7 1996/11/21 19:41:55 drk $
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

/*
 * Month Panel widget implementation (class XmMonthPanel)
 *
 * The XmMonthPanel widget is rigged with the Motif widget binary
 * compatibility mechanism.  All Motif-specific changes for this mechanism
 * are preceded by a comment including the string "MotifBc"
 *
 * For a description of the Motif widget binary compatibility mechanism
 * see the reference manual entry on XmResolvePartOffsets().
 *
 */
#include <EUSCompat.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <Xm/ManagerP.h>
#include <Xm/PushB.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Shell.h>
#include <Xm/PushBG.h>
#include <Xm/SeparatoG.h>
#include <Xm/Label.h>
#include <Xm/LabelG.h>
#include "MonthPanelP.h"
#include "timeops.h"
#include "misc.h"

#define XOS_USE_XT_LOCKING
#define X_INCLUDE_TIME_H
#if defined(__linux__)
#undef SVR4
#endif
#include <X11/Xos_r.h>

/*
 * MotifBc - index value for this class is superclass' value + 1
 */
#ifdef MOTIF_BC
#define XmMonthPanelIndex (XmManagerIndex + 1)
#endif /* MOTIF_BC */

/*
 * MotifBc - dynamic offset tables
 */
#ifdef MOTIF_BC
static XmOffsetPtr ipot;	/* Instance part offset table */
static XmOffsetPtr cpot;	/* Constraint part offset table */
#endif /* MOTIF_BC */

/*
 * MotifBc - macros for accessing instance and constraint fields
 */
#ifdef MOTIF_BC
#define Year(w)		XmField(w, ipot, XmMonthPanel, year, int)
#define Month(w)	XmField(w, ipot, XmMonthPanel, month, int)
#define Callback(w)	XmField(w, ipot, XmMonthPanel, callback, XtCallbackList)
#define TitleFormat(w)	XmField(w, ipot, XmMonthPanel, title_format, String)
#define Header(w)	XmField(w, ipot, XmMonthPanel, header, Widget)
#define DayLabels(w)	XmField(w, ipot, XmMonthPanel, day_labels, Widget *)
#define Days(w)		XmField(w, ipot, XmMonthPanel, days, Widget *)
#endif /* MOTIF_BC */


/********    Static Function Declarations    ********/
static void scale_components(XmMonthPanelWidget);

static void ClassPartInitialize(WidgetClass) ;
static void Initialize(Widget, Widget, ArgList, Cardinal *) ;
static void Redisplay(Widget, XEvent *, Region);
static void DoLayout(XmMonthPanelWidget) ;
static void Resize(Widget) ;
static Boolean SetValues(Widget, Widget, Widget, ArgList, Cardinal *) ;
static XtGeometryResult QueryProc(Widget, XtWidgetGeometry*, XtWidgetGeometry*);
static XtGeometryResult GeometryManager( Widget, XtWidgetGeometry *, XtWidgetGeometry *);
static void DayCallback(Widget, XtPointer, XtPointer);
static void MonthCallback(Widget, XtPointer, XtPointer);
static void day_btn_tooltip_cb(Widget, XtPointer, XEvent *, Boolean *);
static void month_panel_tooltip_destroy_cb(Widget, XtPointer, XtPointer);
static void set_header_string(XmMonthPanelWidget);
static void update_today_highlights(XmMonthPanelWidget);
static void day_btn_expose_cb(Widget, XtPointer, XEvent *, Boolean *);
static Boolean clipped(Widget);
static void month_panel_scale_changed(Widget, double, double, XtPointer);

/* Motif ABI 9 live DPI scaling APIs (libXm.so.9) */
typedef void (*_MpXmScaleChangeProc)(Widget widget,
				     double old_scale,
				     double new_scale,
				     XtPointer closure);
extern Boolean _XmGetWidgetDpiScale(Widget widget, double *scale);
extern Boolean _XmRegisterScaleChange(Widget widget,
				      _MpXmScaleChangeProc proc,
				      XtPointer closure);
extern void _XmUnregisterScaleChange(Widget widget,
				     _MpXmScaleChangeProc proc,
				     XtPointer closure);
extern Boolean _XmRenderTableNeedsXftDpi(XmRenderTable table, double dpi);
extern XmRenderTable _XmRenderTableCloneForDpi(XmRenderTable table,
					       Display *display,
					       double dpi);
/********    End Static Function Declarations    ********/


/*
 * These arrays are implemented in calendarA.c.  They are arrays
 * of the local strings for day names and month names.  The day
 * arrays start from 0, the month array starts from 1; no particular
 * reason for this difference that I can see.
 */
extern char *days3[];		/* eg: "S"   */
extern char *months[];		/* eg: "January" */

/*
 * widget instance names for column header labels in panel
 */
static char *col_hdr[] = { "sunday", "monday", "tuesday", "wednesday",
                           "thursday", "friday", "saturday" };


/************************************************************************
 *									*
 * Month Panel Resources						*
 *									*
 ************************************************************************/

static XtResource resources[] = 
{
    { XmNyear, XmCYear, XmRInt, sizeof(int),
        XtOffsetOf( struct _XmMonthPanelRec, month_panel.year),
	XmRImmediate, (XtPointer)nullptr },
    { XmNmonth, XmCMonth, XmRInt, sizeof(int),
        XtOffsetOf( struct _XmMonthPanelRec, month_panel.month),
	XmRImmediate, (XtPointer)nullptr },
    { XmNactivateCallback, XmCCallback, XmRCallback, sizeof(XtCallbackList),
        XtOffsetOf( struct _XmMonthPanelRec, month_panel.callback),
        XmRImmediate, (XtPointer)nullptr },
    { XmNtitleFormat, XmCTitleFormat, XmRString, sizeof(char *),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.title_format),
	XtRString, (XtPointer)"%B %Y" },
    { XmNactiveHeader, XmCActiveHeader, XmRBoolean, sizeof(Boolean),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.active_header),
	XtRImmediate, (XtPointer)False },
    { XmNactiveDays, XmCActiveDays, XmRBoolean, sizeof(Boolean),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.active_days),
	XtRImmediate, (XtPointer)False },
    { XmNshowPanelHeader, XmCShowPanelHeader, XmRBoolean, sizeof(Boolean),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.show_panel_header),
	XtRImmediate, (XtPointer)True },
    { XmNshowColumnHeaders, XmCShowColumnHeaders, XmRBoolean, sizeof(Boolean),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.show_column_headers),
	XtRImmediate, (XtPointer)True },
    { XmNshowSeparator, XmCShowSeparator, XmRBoolean, sizeof(Boolean),
	XtOffsetOf( struct _XmMonthPanelRec, month_panel.show_separator),
	XtRImmediate, (XtPointer)True }
};



/****************************************************************
 *
 * Full class record constant
 *
 ****************************************************************/

externaldef(xmmonthpanelclassrec) XmMonthPanelClassRec
             xmMonthPanelClassRec = {
  {
/* core_class fields      */
    /* superclass         */    (WidgetClass) &xmManagerClassRec,
    /* class_name         */    "XmMonthPanel",
    /* widget_size        */    sizeof(XmMonthPanelRec),
    /* class_initialize   */    nullptr,
    /* class_partinit     */    ClassPartInitialize,
    /* class_inited       */	FALSE,
    /* initialize         */    Initialize,
    /* Init hook	  */    nullptr,
    /* realize            */    XtInheritRealize,
    /* actions		  */	nullptr,
    /* num_actions	  */	0,
    /* resources          */    resources,
    /* num_resources      */    XtNumber(resources),
    /* xrm_class          */    NULLQUARK,
    /* compress_motion	  */	TRUE,
    /* compress_exposure  */	XtExposeCompressMaximal,
    /* compress_enterleave*/	TRUE,
    /* visible_interest   */    FALSE,
    /* destroy            */    nullptr,
    /* resize             */    Resize,
    /* expose             */    Redisplay,
    /* set_values         */    SetValues,
    /* set values hook    */    nullptr,
    /* set values almost  */    XtInheritSetValuesAlmost,
    /* get values hook    */    nullptr,
    /* accept_focus       */    nullptr,
    /* Version            */    XtVersion,
    /* PRIVATE cb list    */    nullptr,
    /* tm_table		  */    XtInheritTranslations,
    /* query_geometry     */    XtInheritQueryGeometry,
    /* display_accelerator*/    nullptr,
    /* extension          */    nullptr,
  },
  {
/* composite_class fields */
    /* geometry_manager   */    GeometryManager,
    /* change_managed     */    XtInheritChangeManaged,
    /* insert_child	  */	XtInheritInsertChild,
    /* delete_child	  */	XtInheritDeleteChild,	/* Inherit from superclass */
    /* Extension          */    nullptr,
  },{
/* Constraint class Init */
    nullptr,
    0,
    0,
    nullptr,
    nullptr,
    nullptr,
    nullptr
      
  },
/* Manager Class */
   {		
      XtInheritTranslations,    		/* translations        */    
      nullptr,					/* get resources      	  */
      0,					/* num get_resources 	  */
      nullptr,					/* get_cont_resources     */
      0,					/* num_get_cont_resources */
      XmInheritParentProcess,                   /* parent_process         */
      nullptr,					/* extension           */    
   },

 {
/* Month Panel class - none */     
     /* mumble */               0
 }	
};

externaldef(xmmonthpanelwidgetclass) WidgetClass
             xmMonthPanelWidgetClass = (WidgetClass)&xmMonthPanelClassRec;




/************************************************************************
 *									*
 *  ClassPartInitialize - Set up the fast subclassing.			*
 *									*
 ************************************************************************/
static void 
ClassPartInitialize( WidgetClass wc )
{
/*
   _XmFastSubclassInit (wc, XmMONTH_PANEL_BIT);
*/
}


/************************************************************************
 *									*
 *  Initialize								*
 *									*
 ************************************************************************/
/* ARGSUSED */
static void 
Initialize( Widget rw, Widget nw, ArgList args, Cardinal *num_args )
{
	int i=0;
	Arg wargs[5];
	Widget header;
	XmString str;
	struct tm *tm_ret;
	time_t timer;
	Tick tmptick;
	_Xltimeparams localtime_buf;
	
        XmMonthPanelWidget request = (XmMonthPanelWidget) rw ;
        XmMonthPanelWidget new_w = (XmMonthPanelWidget) nw ;

        char buf[BUFSIZ];

	new_w->month_panel.display_rows = 6;  /* minimum to show all days */
	new_w->month_panel.selected_day = 0;
	new_w->month_panel.busy_days_mask = 0;
	new_w->month_panel.normal_day_font = nullptr;
	new_w->month_panel.bold_day_font = nullptr;
	new_w->month_panel.colors_cached = False;

/*
 * create and cache panel header ( eg. "January") (depends on format resource)
 *
 * Whether XmLabels or XmPushButton gadgets are used is selectable via
 * the boolean "activeDays" and "activeHeader" resource. True gets you buttons.
 */

	if (new_w->month_panel.active_header) {
	   Arg hargs[2];
	   XtSetArg(hargs[0], XmNhighlightThickness, 0);
	   XtSetArg(hargs[1], XmNshadowThickness, 1);
	   new_w->month_panel.header =
		XmCreatePushButton((Widget)new_w, "header", hargs, 2);
	   XtAddCallback(new_w->month_panel.header, XmNactivateCallback,
		MonthCallback, nullptr);
	   new_w->month_panel.separator = (Widget) nullptr;
	}
	else {
	   new_w->month_panel.header =
		XmCreateLabelGadget((Widget)new_w, "header", nullptr, 0);
	   new_w->month_panel.separator =
		XmCreateSeparatorGadget((Widget)new_w, "separator", nullptr, 0); 
	   /* Managing of separator is switchable */
	   if (new_w->month_panel.show_separator) {
	      XtManageChild(new_w->month_panel.separator);
              /* separator takes another row to display */
              (new_w->month_panel.display_rows)++;
           }
	}

	/* set header label */

/*
**  Problem in set_header_string.  It references month_panel.month
** and month_panel.year, which aren't initialized in when it is called
** in the Initialize function.  Set them to today.
*/
	time (&timer);
	tm_ret = _XLocaltime(&timer, localtime_buf);
	new_w->month_panel.month = tm_ret->tm_mon + 1;
	new_w->month_panel.year = 1900 + tm_ret->tm_year;

	set_header_string(new_w);

	/* Managing of header is switchable */
	if (new_w->month_panel.show_panel_header) {
 	   XtManageChild(new_w->month_panel.header);
           /* header takes another row to display */
           (new_w->month_panel.display_rows)++;
        }

/*
 * create and cache id's of, column header day names
 */
	new_w->month_panel.day_labels =
		(Widget *) XtCalloc(7, sizeof(Widget));
        for (i=0; i < 7; i++) {
           XmString str;
           Widget label;

	   /* I18N:next line: wrap the string & fetch from catalog */
           str = XmStringCreateLocalized(days3[i]);
           XtSetArg(wargs[0], XmNlabelString, str);
           label = XmCreateLabelGadget((Widget) new_w, col_hdr[i], wargs, 1);
	   /* Managing of column headers is switchable */
	   if (new_w->month_panel.show_column_headers)
              XtManageChild(label);
           new_w->month_panel.day_labels[i] = label; /* cache in panel inst. */
           XmStringFree(str);
        }

        /* column headers take another row to display */
        if (new_w->month_panel.show_column_headers)
           (new_w->month_panel.display_rows)++;

/*
 * create and cache id's of, 31 buttons for days
 */
	new_w->month_panel.days = (Widget *) XtCalloc(31, sizeof(Widget));
        for (i=0; i < 31; i++) {
           char buf[BUFSIZ];
           XmString str;
           Widget btn;

           sprintf(buf, "%d", i+1);
           str = XmStringCreateLocalized(buf);
           XtSetArg(wargs[0], XmNlabelString, str);
           sprintf(buf, "day%d", i+1);

/* choose between buttons or labels for day objects */
	   if (new_w->month_panel.active_days) {
		XtSetArg(wargs[1], XmNhighlightThickness, 0);
		XtSetArg(wargs[2], XmNshadowThickness, 1);
		btn = XmCreatePushButton((Widget)new_w, buf, wargs, 3);
		XtAddCallback(btn, XmNactivateCallback, DayCallback,
			(XtPointer) (intptr_t) (i+1));
		XtAddEventHandler(btn, ExposureMask, False, day_btn_expose_cb,
			(XtPointer)new_w);
		XtAddEventHandler(btn,
			EnterWindowMask | LeaveWindowMask | ButtonPressMask,
			False, day_btn_tooltip_cb, (XtPointer)new_w);
	   }
	   else {
		btn = XmCreateLabelGadget((Widget) new_w, buf, wargs, 1);
	   }
	   new_w->month_panel.days[i] = btn;/* cache id in panel instance */
	   XmStringFree(str);
	}
	memset(new_w->month_panel.day_tooltips, 0,
	       sizeof(new_w->month_panel.day_tooltips));
	new_w->month_panel.tooltip_shell = nullptr;
	new_w->month_panel.tooltip_label = nullptr;
	new_w->month_panel.tooltip_timer = 0;
	new_w->month_panel.tooltip_hover_day = 0;
	XtAddCallback((Widget)new_w, XmNdestroyCallback,
	              month_panel_tooltip_destroy_cb, nullptr);
	XtManageChildren((WidgetList)new_w->month_panel.days, 31);

/*
 * Set all these components to the appropriate size for the container
 * Then position them correctly.
 */
	scale_components(new_w);

	DoLayout(new_w);
	update_today_highlights(new_w);
	(void)_XmRegisterScaleChange((Widget)new_w, month_panel_scale_changed, nullptr);
}

static void
day_btn_expose_cb(Widget btn, XtPointer client_data, XEvent *ev, Boolean *cont)
{
	(void)ev;
	(void)cont;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)client_data;
	if (!mw || !btn || !XtIsRealized(btn))
		return;

	if (mw->month_panel.active_days &&
	    (!mw->month_panel.colors_cached ||
	     mw->core.background_pixel != mw->month_panel.cached_bg ||
	     mw->manager.foreground != mw->month_panel.cached_fg)) {
		update_today_highlights(mw);
	}

	if (mw->month_panel.busy_days_mask == 0)
		return;

	int day_idx = -1;
	for (int i = 0; i < 31; i++) {
		if (mw->month_panel.days[i] == btn) {
			day_idx = i;
			break;
		}
	}
	if (day_idx < 0 || !(mw->month_panel.busy_days_mask & (1u << (day_idx + 1))))
		return;

	Dimension bw = 0, bh = 0;
	Pixel bg = 0;
	XtVaGetValues(btn, XmNwidth, &bw, XmNheight, &bh, XmNbackground, &bg, nullptr);
	if (bw < 8 || bh < 8)
		return;

	Display *dpy = XtDisplay(btn);
	Window win = XtWindow(btn);
	Colormap cmap = DefaultColormapOfScreen(XtScreen(btn));

	/* Pick high-contrast underline: bright white/sky on dark or crimson bg, cobalt on light bg */
	XColor bgc;
	memset(&bgc, 0, sizeof(bgc));
	bgc.pixel = bg;
	int luma = 45000;
	if (XQueryColor(dpy, cmap, &bgc))
		luma = (int)((bgc.red * 299UL + bgc.green * 587UL + bgc.blue * 114UL) / 1000UL);

	XColor dot_c;
	memset(&dot_c, 0, sizeof(dot_c));
	if (luma < 32768) {
		dot_c.red = 0xffff; dot_c.green = 0xffff; dot_c.blue = 0xffff;
	} else {
		dot_c.red = 0x1e1e; dot_c.green = 0x5c5c; dot_c.blue = 0xb0b0;
	}
	dot_c.flags = DoRed | DoGreen | DoBlue;
	Pixel dot_px = XAllocColor(dpy, cmap, &dot_c)
		? dot_c.pixel : BlackPixelOfScreen(XtScreen(btn));

	XGCValues gcv;
	gcv.foreground = dot_px;
	GC gc = XtGetGC(btn, GCForeground, &gcv);
	int uw = (bw > 16) ? 12 : (bw - 6);
	if (uw < 4) uw = 4;
	int ux = ((int)bw - uw) / 2;
	int uy = (int)bh - 4;
	XFillRectangle(dpy, win, gc, ux, uy, (unsigned int)uw, 2);
	XtReleaseGC(btn, gc);
}

static XmFontList
month_panel_make_bold_font(Widget ref, XmFontList base_fl, double target_dpi)
{
	const char *family = "sans-serif";
	char family_buf[128];
	int pt_size = 9;
	Arg args[6];
	Cardinal ac = 0;
	XmRendition rend;
	XmRenderTable rt;
	Display *dpy;

	if (!ref)
		return nullptr;
	dpy = XtDisplayOfObject(ref);
	if (!dpy)
		return nullptr;

	if (base_fl) {
		XmStringTag *tags = nullptr;
		int ntags = XmRenderTableGetTags(base_fl, &tags);
		if (ntags > 0 && tags) {
			for (int i = 0; i < ntags; i++) {
				XmRendition r = XmRenderTableGetRendition(base_fl, tags[i]);
				if (r) {
					XmFontType ftype = XmFONT_IS_FONT;
					String fname = nullptr;
					int fsize = 0;
					Arg rargs[3];
					XtSetArg(rargs[0], XmNfontType, &ftype);
					XtSetArg(rargs[1], XmNfontName, &fname);
					XtSetArg(rargs[2], XmNfontSize, &fsize);
					XmRenditionRetrieve(r, rargs, 3);
					if (ftype == XmFONT_IS_XFT) {
						if (fname && fname != (String)XmAS_IS && fname[0]) {
							snprintf(family_buf, sizeof(family_buf), "%s", fname);
							family = family_buf;
						}
						if (fsize > 0 && fsize != XmAS_IS)
							pt_size = fsize;
						XmRenditionFree(r);
						break;
					}
					XmRenditionFree(r);
				}
			}
			for (int i = 0; i < ntags; i++)
				XtFree(tags[i]);
			XtFree((char *)tags);
		}
	}

	XtSetArg(args[ac], XmNfontType, XmFONT_IS_XFT); ac++;
	XtSetArg(args[ac], XmNfontName, (XtArgVal)family); ac++;
	XtSetArg(args[ac], XmNfontSize, pt_size); ac++;
	XtSetArg(args[ac], XmNfontStyle, (XtArgVal)"Bold"); ac++;
	XtSetArg(args[ac], XmNloadModel, XmLOAD_IMMEDIATE); ac++;
	rend = XmRenditionCreate(ref, XmFONTLIST_DEFAULT_TAG, args, ac);
	if (!rend)
		return nullptr;
	rt = XmRenderTableAddRenditions(nullptr, &rend, 1, XmMERGE_NEW);
	XmRenditionFree(rend);
	if (!rt)
		return nullptr;
	if (target_dpi > 0.0 && isfinite(target_dpi) &&
	    _XmRenderTableNeedsXftDpi(rt, target_dpi)) {
		XmRenderTable scaled = _XmRenderTableCloneForDpi(rt, dpy, target_dpi);
		if (scaled) {
			XmRenderTableFree(rt);
			rt = scaled;
		}
	}
	return rt;
}

static void
month_panel_scale_changed(Widget w, double old_scale, double new_scale, XtPointer closure)
{
	XmMonthPanelWidget mw = (XmMonthPanelWidget)w;
	Display *dpy;
	double target_dpi;

	(void)old_scale;
	(void)closure;
	if (!mw || !(new_scale > 0.0) || !isfinite(new_scale))
		return;
	dpy = XtDisplayOfObject(w);
	if (!dpy)
		return;
	target_dpi = new_scale * 96.0;

	if (mw->month_panel.normal_day_font &&
	    _XmRenderTableNeedsXftDpi(mw->month_panel.normal_day_font, target_dpi)) {
		XmRenderTable scaled = _XmRenderTableCloneForDpi(
			mw->month_panel.normal_day_font, dpy, target_dpi);
		if (scaled) {
			XmFontListFree(mw->month_panel.normal_day_font);
			mw->month_panel.normal_day_font = scaled;
		}
	}
	if (mw->month_panel.bold_day_font &&
	    _XmRenderTableNeedsXftDpi(mw->month_panel.bold_day_font, target_dpi)) {
		XmRenderTable scaled = _XmRenderTableCloneForDpi(
			mw->month_panel.bold_day_font, dpy, target_dpi);
		if (scaled) {
			XmFontListFree(mw->month_panel.bold_day_font);
			mw->month_panel.bold_day_font = scaled;
		}
	}

	update_today_highlights(mw);
	scale_components(mw);
	DoLayout(mw);
}

static void
update_today_highlights(XmMonthPanelWidget mw)
{
	Display *dpy = XtDisplay((Widget)mw);
	if (!dpy)
		return;

	time_t timer;
	struct tm *tm_now;
	_Xltimeparams localtime_buf;
	time(&timer);
	tm_now = _XLocaltime(&timer, localtime_buf);
	if (!tm_now)
		return;

	int today_y = 1900 + tm_now->tm_year;
	int today_m = tm_now->tm_mon + 1;
	int today_d = tm_now->tm_mday;
	Boolean is_cur_month = (mw->month_panel.year == today_y &&
				mw->month_panel.month == today_m);

	Pixel def_bg = 0, def_fg = 0;
	Colormap cmap = DefaultColormap(dpy, DefaultScreen(dpy));
	XtVaGetValues((Widget)mw,
		XmNbackground, &def_bg,
		XmNforeground, &def_fg,
		XmNcolormap, &cmap,
		nullptr);
	mw->month_panel.cached_bg = def_bg;
	mw->month_panel.cached_fg = def_fg;
	mw->month_panel.colors_cached = True;

	/* Ensure def_fg actually contrasts with def_bg (e.g. Golden/Lilac Modern
	 * light palettes where a raw ColorSet foreground can lag behind). */
	XColor bg_xc;
	memset(&bg_xc, 0, sizeof(bg_xc));
	bg_xc.pixel = def_bg;
	int bg_luma = 45000;
	if (XQueryColor(dpy, cmap, &bg_xc)) {
		bg_luma = (int)((bg_xc.red * 299UL + bg_xc.green * 587UL + bg_xc.blue * 114UL) / 1000UL);
	}

	XColor white_c, month_c, day_c;
	white_c.red = 0xffff; white_c.green = 0xffff; white_c.blue = 0xffff;
	white_c.flags = DoRed | DoGreen | DoBlue;
	Pixel white_pix = XAllocColor(dpy, cmap, &white_c) ? white_c.pixel : WhitePixel(dpy, DefaultScreen(dpy));

	month_c.red = 0x2c00; month_c.green = 0x6e00; month_c.blue = 0x8a00;
	month_c.flags = DoRed | DoGreen | DoBlue;
	Pixel month_bg = XAllocColor(dpy, cmap, &month_c) ? month_c.pixel : def_bg;

	day_c.red = 0xc000; day_c.green = 0x3900; day_c.blue = 0x2b00;
	day_c.flags = DoRed | DoGreen | DoBlue;
	Pixel day_bg = XAllocColor(dpy, cmap, &day_c) ? day_c.pixel : def_bg;

	if (mw->month_panel.active_header && mw->month_panel.header) {
		if (is_cur_month) {
			XmChangeColor(mw->month_panel.header, month_bg);
			XtVaSetValues(mw->month_panel.header, XmNforeground, white_pix, nullptr);
		} else {
			XmChangeColor(mw->month_panel.header, def_bg);
			XtVaSetValues(mw->month_panel.header, XmNforeground, def_fg, nullptr);
		}
	}

	if (mw->month_panel.active_days && mw->month_panel.days) {
		double cur_scale = 1.0;
		double target_dpi;
		(void)_XmGetWidgetDpiScale((Widget)mw, &cur_scale);
		target_dpi = cur_scale * 96.0;

		/* Capture normal day font once and build/capture a scalable bold Xft font for selected day */
		if (!mw->month_panel.normal_day_font && mw->month_panel.days[0]) {
			XmFontList fl = nullptr;
			XtVaGetValues(mw->month_panel.days[0], XmNfontList, &fl, nullptr);
			if (fl) {
				mw->month_panel.normal_day_font = XmFontListCopy(fl);
				if (mw->month_panel.normal_day_font &&
				    _XmRenderTableNeedsXftDpi(mw->month_panel.normal_day_font, target_dpi)) {
					XmRenderTable scaled = _XmRenderTableCloneForDpi(
						mw->month_panel.normal_day_font, dpy, target_dpi);
					if (scaled) {
						XmFontListFree(mw->month_panel.normal_day_font);
						mw->month_panel.normal_day_font = scaled;
					}
				}
			}
		}
		if (!mw->month_panel.bold_day_font && mw->month_panel.days[0]) {
			mw->month_panel.bold_day_font = month_panel_make_bold_font(
				mw->month_panel.days[0],
				mw->month_panel.normal_day_font,
				target_dpi);
		}
		if (!mw->month_panel.bold_day_font && mw->month_panel.header) {
			XmFontList hfl = nullptr;
			XtVaGetValues(mw->month_panel.header, XmNfontList, &hfl, nullptr);
			if (hfl)
				mw->month_panel.bold_day_font = XmFontListCopy(hfl);
		}
		if (!mw->month_panel.bold_day_font && mw->month_panel.normal_day_font) {
			mw->month_panel.bold_day_font = XmFontListCopy(mw->month_panel.normal_day_font);
		}

		XColor sel_c;
		memset(&sel_c, 0, sizeof(sel_c));
		if (bg_luma < 32768) {
			sel_c.red = 0x3e00; sel_c.green = 0x5600; sel_c.blue = 0x7000;
		} else {
			sel_c.red = 0xa800; sel_c.green = 0xb600; sel_c.blue = 0xc400;
		}
		sel_c.flags = DoRed | DoGreen | DoBlue;
		Pixel sel_bg = XAllocColor(dpy, cmap, &sel_c) ? sel_c.pixel : def_bg;

		for (int i = 0; i < 31; i++) {
			Widget btn = mw->month_panel.days[i];
			if (!btn) continue;
			Boolean is_today = (is_cur_month && (i + 1) == today_d);
			Boolean is_sel = (mw->month_panel.selected_day == (i + 1));

			{
				char dlbl[16];
				snprintf(dlbl, sizeof(dlbl), "%d", i + 1);
				XmString xs = XmStringCreateLocalized(dlbl);
				XtVaSetValues(btn, XmNlabelString, xs, nullptr);
				XmStringFree(xs);
			}

			if (is_today) {
				XmChangeColor(btn, day_bg);
				XtVaSetValues(btn, XmNforeground, white_pix, nullptr);
			} else if (is_sel) {
				XmChangeColor(btn, sel_bg);
				XtVaSetValues(btn, XmNforeground, def_fg, nullptr);
			} else {
				XmChangeColor(btn, def_bg);
				XtVaSetValues(btn, XmNforeground, def_fg, nullptr);
			}

			if (is_sel) {
				/* Swap top & bottom shadow colors for authentic Motif pressed-down bevel */
				Pixel top_sh = 0, bot_sh = 0;
				XtVaGetValues(btn,
					XmNtopShadowColor, &top_sh,
					XmNbottomShadowColor, &bot_sh,
					nullptr);
				XtVaSetValues(btn,
					XmNtopShadowColor, bot_sh,
					XmNbottomShadowColor, top_sh,
					XmNshadowThickness, 2,
					nullptr);
				if (mw->month_panel.bold_day_font) {
					XtVaSetValues(btn, XmNfontList, mw->month_panel.bold_day_font, nullptr);
				}
			} else {
				XtVaSetValues(btn, XmNshadowThickness, 1, nullptr);
				if (mw->month_panel.normal_day_font) {
					XtVaSetValues(btn, XmNfontList, mw->month_panel.normal_day_font, nullptr);
				}
			}
		}
	}
}

void
XmMonthPanelSetSelectedDay(Widget panel, int day)
{
	if (!panel || !XmIsMonthPanel(panel))
		return;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)panel;
	if (day < 0 || day > 31)
		day = 0;
	if (mw->month_panel.selected_day == day)
		return;
	mw->month_panel.selected_day = day;
	update_today_highlights(mw);
}

void
XmMonthPanelSetBusyMask(Widget panel, unsigned int busy_mask)
{
	if (!panel || !XmIsMonthPanel(panel))
		return;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)panel;
	if (mw->month_panel.busy_days_mask == busy_mask)
		return;
	mw->month_panel.busy_days_mask = busy_mask;
	update_today_highlights(mw);
	if (XtIsRealized(panel)) {
		if (mw->month_panel.active_days && mw->month_panel.days) {
			for (int i = 0; i < 31; i++) {
				Widget btn = mw->month_panel.days[i];
				if (btn && XtIsManaged(btn) && XtIsRealized(btn))
					XClearArea(XtDisplay(btn), XtWindow(btn), 0, 0, 0, 0, True);
			}
		} else {
			XClearArea(XtDisplay(panel), XtWindow(panel), 0, 0, 0, 0, True);
		}
	}
}

static void
hide_day_tooltip(XmMonthPanelWidget mw)
{
	if (!mw) return;
	if (mw->month_panel.tooltip_timer) {
		XtRemoveTimeOut(mw->month_panel.tooltip_timer);
		mw->month_panel.tooltip_timer = 0;
	}
	mw->month_panel.tooltip_hover_day = 0;
	if (mw->month_panel.tooltip_shell && XtIsRealized(mw->month_panel.tooltip_shell)) {
		XtPopdown(mw->month_panel.tooltip_shell);
	}
}

static void
show_day_tooltip_timer(XtPointer client_data, XtIntervalId *id)
{
	(void)id;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)client_data;
	if (!mw) return;
	mw->month_panel.tooltip_timer = 0;
	int day = mw->month_panel.tooltip_hover_day;
	if (day < 1 || day > 31 || !mw->month_panel.day_tooltips[day] ||
	    !mw->month_panel.day_tooltips[day][0] || !mw->month_panel.days)
		return;
	Widget btn = mw->month_panel.days[day - 1];
	if (!btn || !XtIsManaged(btn) || !XtIsRealized(btn))
		return;

	if (!mw->month_panel.tooltip_shell) {
		Display *dpy = XtDisplay(btn);
		Screen *scr = XtScreen(btn);
		Colormap cmap = DefaultColormapOfScreen(scr);
		XColor tip_bg;
		tip_bg.red = 0xffff; tip_bg.green = 0xfb00; tip_bg.blue = 0xe600;
		tip_bg.flags = DoRed | DoGreen | DoBlue;
		Pixel bg_px = XAllocColor(dpy, cmap, &tip_bg)
		              ? tip_bg.pixel : WhitePixelOfScreen(scr);
		Pixel fg_px = BlackPixelOfScreen(scr);

		mw->month_panel.tooltip_shell = XtVaCreatePopupShell(
			"monthPanelDayTooltip", overrideShellWidgetClass, (Widget)mw,
			XmNallowShellResize, True,
			XmNsaveUnder, True,
			XmNborderWidth, 1,
			XmNborderColor, fg_px,
			nullptr);
		mw->month_panel.tooltip_label = XtVaCreateManagedWidget(
			"monthPanelDayTooltipLabel", xmLabelWidgetClass,
			mw->month_panel.tooltip_shell,
			XmNbackground, bg_px,
			XmNforeground, fg_px,
			XmNalignment, XmALIGNMENT_BEGINNING,
			XmNmarginWidth, 8,
			XmNmarginHeight, 6,
			nullptr);
	}

	XmString xs = XmStringCreateLtoR(mw->month_panel.day_tooltips[day],
	                                 XmFONTLIST_DEFAULT_TAG);
	XtVaSetValues(mw->month_panel.tooltip_label,
	              XmNlabelString, xs,
	              XmNrecomputeSize, True,
	              nullptr);

	XmFontList tfl = nullptr;
	Dimension sw = 0, sh = 0;
	XtVaGetValues(mw->month_panel.tooltip_label, XmNfontList, &tfl, nullptr);
	if (tfl) {
		XmStringExtent(tfl, xs, &sw, &sh);
	}
	XmStringFree(xs);

	Dimension bw = 0, bh = 0;
	XtVaGetValues(btn, XmNwidth, &bw, XmNheight, &bh, nullptr);
	Position rx = 0, ry = 0;
	XtTranslateCoords(btn, 0, (Position)(bh + 4), &rx, &ry);

	XtRealizeWidget(mw->month_panel.tooltip_shell);
	Dimension tw = (sw > 0) ? (Dimension)(sw + 20) : 0;
	Dimension th = (sh > 0) ? (Dimension)(sh + 16) : 0;
	if (tw == 0 || th == 0) {
		XtVaGetValues(mw->month_panel.tooltip_shell, XmNwidth, &tw, XmNheight, &th, nullptr);
	} else {
		XtVaSetValues(mw->month_panel.tooltip_shell, XmNwidth, tw, XmNheight, th, nullptr);
	}
	int scr_w = WidthOfScreen(XtScreen(btn));
	int scr_h = HeightOfScreen(XtScreen(btn));
	if (rx + (int)tw > scr_w - 8) rx = (Position)(scr_w - (int)tw - 8);
	if (rx < 4) rx = 4;
	if (ry + (int)th > scr_h - 8) {
		Position top_rx = 0, top_ry = 0;
		XtTranslateCoords(btn, 0, 0, &top_rx, &top_ry);
		ry = (Position)(top_ry - (int)th - 4);
		if (ry < 4) ry = 4;
	}
	XtVaSetValues(mw->month_panel.tooltip_shell, XmNx, rx, XmNy, ry, nullptr);
	XtPopup(mw->month_panel.tooltip_shell, XtGrabNone);
}

static void
day_btn_tooltip_cb(Widget btn, XtPointer client_data, XEvent *ev, Boolean *cont)
{
	(void)cont;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)client_data;
	if (!mw || !ev || !mw->month_panel.days) return;
	if (ev->type == EnterNotify) {
		int day = 0;
		for (int i = 0; i < 31; i++) {
			if (mw->month_panel.days[i] == btn) {
				day = i + 1;
				break;
			}
		}
		if (day >= 1 && day <= 31 && mw->month_panel.day_tooltips[day] &&
		    mw->month_panel.day_tooltips[day][0]) {
			if (mw->month_panel.tooltip_timer) {
				XtRemoveTimeOut(mw->month_panel.tooltip_timer);
				mw->month_panel.tooltip_timer = 0;
			}
			if (mw->month_panel.tooltip_shell &&
			    XtIsRealized(mw->month_panel.tooltip_shell) &&
			    mw->month_panel.tooltip_hover_day != day) {
				XtPopdown(mw->month_panel.tooltip_shell);
			}
			mw->month_panel.tooltip_hover_day = day;
			mw->month_panel.tooltip_timer = XtAppAddTimeOut(
				XtWidgetToApplicationContext((Widget)mw),
				220, show_day_tooltip_timer, (XtPointer)mw);
		} else {
			hide_day_tooltip(mw);
		}
	} else if (ev->type == LeaveNotify || ev->type == ButtonPress) {
		hide_day_tooltip(mw);
	}
}

static void
month_panel_tooltip_destroy_cb(Widget w, XtPointer cd, XtPointer call_data)
{
	(void)cd; (void)call_data;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)w;
	if (!mw) return;
	_XmUnregisterScaleChange(w, month_panel_scale_changed, nullptr);
	hide_day_tooltip(mw);
	if (mw->month_panel.normal_day_font) {
		XmFontListFree(mw->month_panel.normal_day_font);
		mw->month_panel.normal_day_font = nullptr;
	}
	if (mw->month_panel.bold_day_font) {
		XmFontListFree(mw->month_panel.bold_day_font);
		mw->month_panel.bold_day_font = nullptr;
	}
	for (int i = 0; i < 32; i++) {
		if (mw->month_panel.day_tooltips[i]) {
			free(mw->month_panel.day_tooltips[i]);
			mw->month_panel.day_tooltips[i] = nullptr;
		}
	}
}

void
XmMonthPanelClearDayTooltips(Widget panel)
{
	if (!panel || !XmIsMonthPanel(panel))
		return;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)panel;
	hide_day_tooltip(mw);
	for (int i = 0; i < 32; i++) {
		if (mw->month_panel.day_tooltips[i]) {
			free(mw->month_panel.day_tooltips[i]);
			mw->month_panel.day_tooltips[i] = nullptr;
		}
	}
}

void
XmMonthPanelSetDayTooltip(Widget panel, int day, const char *text)
{
	if (!panel || !XmIsMonthPanel(panel) || day < 1 || day > 31)
		return;
	XmMonthPanelWidget mw = (XmMonthPanelWidget)panel;
	if (mw->month_panel.day_tooltips[day]) {
		free(mw->month_panel.day_tooltips[day]);
		mw->month_panel.day_tooltips[day] = nullptr;
	}
	if (text && text[0]) {
		mw->month_panel.day_tooltips[day] = strdup(text);
	}
}

static void
Redisplay(Widget w, XEvent *ev, Region region)
{
	XmMonthPanelWidget panel = (XmMonthPanelWidget) w;

	if (panel->month_panel.active_days &&
	    (!panel->month_panel.colors_cached ||
	     panel->core.background_pixel != panel->month_panel.cached_bg ||
	     panel->manager.foreground != panel->month_panel.cached_fg)) {
		update_today_highlights(panel);
	}

	XmeRedisplayGadgets( w, ev, region) ;

	/* Draw clean accent busy-day underline indicators on non-active gadget days
	 * (active XmPushButton days draw their own underlines in day_btn_expose_cb). */
	if (!panel->month_panel.active_days &&
	    panel->month_panel.busy_days_mask != 0 && XtIsRealized(w)) {
		Display *dpy = XtDisplay(w);
		Window win = XtWindow(w);
		Colormap cmap = DefaultColormapOfScreen(XtScreen(w));
		XColor dot_c;
		memset(&dot_c, 0, sizeof(dot_c));
		dot_c.red = 0x2b2b; dot_c.green = 0x6c6c; dot_c.blue = 0xb0b0;
		dot_c.flags = DoRed | DoGreen | DoBlue;
		Pixel dot_px = XAllocColor(dpy, cmap, &dot_c)
			? dot_c.pixel : BlackPixelOfScreen(XtScreen(w));

		XGCValues gcv;
		gcv.foreground = dot_px;
		GC gc = XtGetGC(w, GCForeground, &gcv);
		for (int i = 0; i < 31; i++) {
			if (!(panel->month_panel.busy_days_mask & (1u << (i + 1))))
				continue;
			Widget btn = panel->month_panel.days[i];
			if (!btn || !XtIsManaged(btn))
				continue;
			Position bx = 0, by = 0;
			Dimension bw = 0, bh = 0;
			XtVaGetValues(btn, XmNx, &bx, XmNy, &by, XmNwidth, &bw, XmNheight, &bh, nullptr);
			if (bw >= 8 && bh >= 8) {
				int uw = (bw > 14) ? 10 : (bw - 4);
				int ux = bx + ((int)bw - uw) / 2;
				int uy = by + (int)bh - 4;
				XFillRectangle(dpy, win, gc, ux, uy, (unsigned int)uw, 2);
			}
		}
		XtReleaseGC(w, gc);
	}
}


/************************************************************************
 *									*
 * DoLayout - Layout the month panel.					*
 *                                                                      *
 ************************************************************************/
static void 
DoLayout( XmMonthPanelWidget mw )
{
	XmMonthPanelPart *mpp = &(mw->month_panel);
	Dimension w = mw->core.width;
	Dimension h = mw->core.height;
	int col_w = (int) w/7;
	int row_h;
	Boolean tall_header;
	Position x=0;
	Position y=0;
	int days_in_month = monthlength(monthdayyear(mpp->month,1,mpp->year));
	int first = fdom(monthdayyear(mpp->month,1,mpp->year));
	Widget this_widget;
	int i=0;

   	if (!mw->month_panel.active_days && mw->month_panel.active_header) {
		tall_header = True;
		row_h = (int) h/(mpp->display_rows + 1);
	}
	else {
		tall_header = False;
		row_h = (int) h/(mpp->display_rows);
	}

/* 
 * Make sure the variable buttons are correctly [un]managed.
 * (the "variable" buttons are those for 29th, 30th and 31st)
 */
	for (i=28; i < 31; i++) {
		Widget this_widget = (mpp->days)[i];
		if (days_in_month > i) {
			if (!XtIsManaged(this_widget))
				XtManageChild(this_widget);
		}
		else {
			if (XtIsManaged(this_widget))
				XtUnmanageChild(this_widget);
		}
	}

/*
 * position the panel header
 */
	XtMoveWidget(mpp->header, 0, 0);

/*
 * position the separator, if any
 */
	if (mpp->separator != nullptr) {
		if (tall_header)
			XtMoveWidget(mpp->separator,
				(Position) w/8, (Position) 2 * row_h);
		else
			XtMoveWidget(mpp->separator,
				(Position) w/8, (Position)  row_h);
	}

/*
 * position the day labels
 */
	x = (Position) 0;
	y = (Position) (mw->month_panel.display_rows -
			(tall_header ? 6 : 7)) * row_h;

	i=0;
        while (i < 7) {
		this_widget = mw->month_panel.day_labels[i];
		XtMoveWidget(this_widget, x, y);
		x += col_w;
                i++;
        }

/*
 * position the day buttons
 */
	x = (Position) first * col_w;
	y = (Position) (mw->month_panel.display_rows -
			(tall_header ? 5 : 6)) * row_h;

	i=0;
	while (i < 31){
		this_widget = mw->month_panel.days[i];

		/* don't bother with unmanaged buttons */
		if (XtIsManaged(this_widget))
			XtMoveWidget(this_widget, x, y);
		i++;

		/* take new row after each 7 buttons */
		if ( ( (i+first) % 7 ) == 0 ) {
			x = 0;
			y += row_h;
		}
		else
			x += col_w;
	}

}


/************************************************************************
 *
 * scale_components - Make all the labels, buttons correct size for this
 *                    size space.
 *
 *                    [4/12/94] - Check whether new size causes labels
 *                                to be clipped.  If it does, set labelType
 *                                to PIXMAP.  A suitable labelPixmap should be
 *                                set to indicate "label too small".
 ************************************************************************/

static void
scale_components(XmMonthPanelWidget mw) {

	XmMonthPanelPart *mpp = &(mw->month_panel);
	Dimension w=mw->core.width;
	Dimension h=mw->core.height;
	int row_h;
	Boolean tall_header;
	int col_w = (int) w/7;
	int i=0;
	Widget this_widget;
	unsigned char ltype;
	Pixel fg, bg;
	Pixmap head_pm, col_head_pm, btn_pm;

   	if (!mw->month_panel.active_days && mw->month_panel.active_header) {
		tall_header = True;
		row_h = (int) h/(mpp->display_rows + 1);
	}
	else {
		tall_header = False;
		row_h = (int) h/(mpp->display_rows);
	}

	/******************************************************************
	 * get pixmap in colors needed - used to replace text when clipped.
	 *
	 * NOTE1: Don't need to release the pixmaps, because they come from
	 * the Motif-owned image cache.
	 * 
	 * NOTE2: setting the pixmaps should be in redisplay rather than
	 * here - only done here because this is where labelType is toggled.
	 ******************************************************************/
	XtVaGetValues(XtParent(mw), XmNforeground, &fg, XmNbackground, &bg, nullptr);
	head_pm = XmGetPixmap(XtScreen(mw), "slant_right", fg, bg);
	col_head_pm = XmGetPixmap(XtScreen(mw), "slant_left", fg, bg);
	btn_pm = XmGetPixmap(XtScreen(mw), "50_foreground", fg, bg);


	/*********************************************************************
	 * This algorithm allocates equal header, label and button heights;
	 * equal label and button widths; header spans container width.
	 *********************************************************************/

	/**************************
	 * set panel header size
	 **************************/
	
	if (tall_header)
		XtResizeWidget(mpp->header, w, 2 * row_h, mpp->header->core.border_width);
	else
		XtResizeWidget(mpp->header, w, row_h, mpp->header->core.border_width);

	if (clipped(mpp->header)) {
		XtVaSetValues(mpp->header,
			XmNlabelType, XmPIXMAP,
			XmNlabelPixmap, head_pm,
			nullptr);
	}
	else
		XtVaSetValues(mpp->header,
			XmNlabelType, XmSTRING,
			nullptr);

	/**************************
	 * separator
	 **************************/
	if (mpp->separator != nullptr) {
		XtResizeWidget(mpp->separator, 3*(int)w/4, row_h, 0);
	}
	
	/**************************
	 * set column-heading label sizes
	 **************************/
	for (i=0; i<7; i++) {
		this_widget = (mpp->day_labels)[i];
		XtResizeWidget(this_widget, col_w, row_h, 0);
	}	
	/* display pixmap if clipped, string otherwise */
	this_widget = (mpp->day_labels)[6];
	XtVaGetValues(this_widget, XmNlabelType, &ltype, nullptr);
	if (clipped(this_widget)) {
	   if (ltype == XmSTRING) {
		for (i=0; i<7; i++) {
		   XtVaSetValues((mpp->day_labels)[i],
			XmNlabelType, XmPIXMAP,
			XmNlabelPixmap, col_head_pm,
			nullptr);
		}	
	   }
	}
	else {
	   if (ltype == XmPIXMAP) {
		for (i=0; i<7; i++) {
		   XtVaSetValues((mpp->day_labels)[i], XmNlabelType, XmSTRING, nullptr);
		}	
	   }
	}

	/**************************
	 * Day buttons
	 **************************/
	for (i=0; i<31; i++) {
		this_widget = (mpp->days)[i];
		XtResizeWidget(this_widget, col_w, row_h, 0);
	}	

	/*************************************************************
	 * If any of the button labels are clipped, replace the
	 * entire set with their pixmap equivalents.  The labelPixmap
	 * resource should be set to something that means "not big enough"
	 * (like a dot!)
	 *   This check should really be done in above loop, but it
	 * slows things down to catch the edge case (different fonts
	 * in different labels, so this is thought "good enough".
	 *   28th button picked at random for test - at least it's always a
	 * 2-digit label.
	 *************************************************************/
	this_widget = (mpp->days)[27];
	XtVaGetValues(this_widget, XmNlabelType, &ltype, nullptr);
	if (clipped(this_widget)) {
	   if (ltype == XmSTRING) {
		for (i=0; i<31; i++) {
		   XtVaSetValues((mpp->days)[i],
			XmNlabelType, XmPIXMAP,
			XmNlabelPixmap, btn_pm,
			nullptr);
		}	
	   }
	}
	else {
	   if (ltype == XmPIXMAP) {
		for (i=0; i<31; i++) {
		   XtVaSetValues((mpp->days)[i], XmNlabelType, XmSTRING, nullptr);
		}	
	   }
	}
}

/*
 * Determine whether labelString requires more space
 * than its widget currently has.  This information
 * can be used to display clipped information differently
 */
static Boolean
clipped(Widget w) 
{
	XmString str;
	XmFontList fl;
	Dimension req_w, req_h, act_w, act_h, shd_w, hlt_w;

	return(False);

	XtVaGetValues(w,
		XmNlabelString, &str,
		XmNfontList, &fl,
		XmNhighlightThickness, &hlt_w,
		XmNshadowThickness, &shd_w,
		XmNwidth, &act_w,
		XmNheight, &act_h,
		nullptr);

	XmStringExtent(fl, str, &req_w, &req_h);

	/* adjust actual width/height available for shadow and highlight */
	act_w -= ( (2*hlt_w) + (2*shd_w) );
	act_h -= ( (2*hlt_w) + (2*shd_w) );

	if ((req_w > act_w) || (req_h > act_h))
		return (True);
	else
		return(False);
}

/************************************************************************
 *                                                                      *
 *  Recompute the size of the month panel.				* 
 *									*
 ************************************************************************/
static void 
Resize( Widget wid )
{
    XmMonthPanelWidget mw = (XmMonthPanelWidget) wid ;
    XmManagerWidgetClass super = (XmManagerWidgetClass) xmManagerWidgetClass;

    scale_components(mw);
    DoLayout(mw);
    (*super->core_class.resize)((Widget) mw);
}

/***************************************************************************
 *									   *
 *  Geometry Manager
 *									   *
 ***************************************************************************/
static XtGeometryResult
GeometryManager( Widget w, XtWidgetGeometry *request, XtWidgetGeometry *reply )
{
        return (XtGeometryYes);
}

/***************************************************************************
 *									   *
 *  QueryProc (stub for now)						   *
 *									   *
 ***************************************************************************/
static XtGeometryResult 
QueryProc( Widget w, XtWidgetGeometry *request, XtWidgetGeometry *reply )
{
/*    XmMonthPanelWidget mw = (XmMonthPanelWidget) w;*/
    return(XtGeometryYes);
}


#if 0
/***************************************************************************
 *									   *
 *  CalcSize (stub for now- to be called by QueryProc)			   *
 *									   *
 ***************************************************************************/
static void
CalcSize(XmMonthPanelWidget mw, Dimension *replyWidth , Dimension *replyHeight)
{
    *replyWidth = mw->core.width;
    *replyHeight = mw->core.height;

}
#endif

/************************************************************************
 *									*
 *  SetValues								*
 *									*
 ************************************************************************/
static Boolean 
SetValues( Widget cw, Widget rw, Widget nw, ArgList args, Cardinal *num_args )
{
        XmMonthPanelWidget current = (XmMonthPanelWidget) cw ;
        XmMonthPanelWidget request = (XmMonthPanelWidget) rw ;
        XmMonthPanelWidget new_w = (XmMonthPanelWidget) nw ;
    Boolean relayout = FALSE;
    Boolean new_date = FALSE;

    if (request->month_panel.show_panel_header != current->month_panel.show_panel_header) {
       if (request->month_panel.show_panel_header) {
          XtManageChild(request->month_panel.header);
          (request->month_panel.display_rows)++;
       }
       else {
          XtUnmanageChild(request->month_panel.header);
          (request->month_panel.display_rows)--;
       }
       relayout = TRUE;
    }

    if (request->month_panel.show_column_headers != current->month_panel.show_column_headers) {
       if (request->month_panel.show_column_headers) {
          int col=0;
          while (col < 7) {
             XtManageChild(request->month_panel.day_labels[col]);
             col++;
          }
          (request->month_panel.display_rows)++;
       }
       else {
          int col=0;
          while (col < 7) {
             XtUnmanageChild(request->month_panel.day_labels[col]);
             col++;
          }
          (request->month_panel.display_rows)--;
       }
       relayout = TRUE;
    }
       
    if (request->month_panel.show_separator != current->month_panel.show_separator) {
       if (request->month_panel.show_separator) {
          XtManageChild(request->month_panel.separator);
          (request->month_panel.display_rows)++;
       }
       else {
          XtUnmanageChild(request->month_panel.separator);
          (request->month_panel.display_rows)--;
       }
       relayout = TRUE;
    }

    if (request->month_panel.month != current->month_panel.month) {

	/* range check - quietly force to nearest valid value */
	if (request->month_panel.month < 1)
		new_w->month_panel.month = 1;
	else if (request->month_panel.month > 12)
		new_w->month_panel.month = 12;

	new_date = TRUE;
    }

    if (request->month_panel.year != current->month_panel.year) {

	/* range check - quietly force to nearest valid value */
	if (request->month_panel.year < 1)
		new_w->month_panel.year = 1970;
	else if (request->month_panel.year > 2037)
		new_w->month_panel.year = 2037;
 
	new_date = TRUE;
    }

    if ((request->core.width != current->core.width) ||
	(request->core.height != current->core.height)) {
		relayout = TRUE;
    }

    if (strcmp(request->month_panel.title_format,
		new_w->month_panel.title_format) != 0) {
	set_header_string(new_w);
    }

    if (new_date) {
	set_header_string(new_w);
	update_today_highlights(new_w);
	relayout = TRUE;
    }

    if (relayout)
	DoLayout(new_w);

    return (relayout);
}

/*
 * set_header_string
 *
 * Sets label in month button of panel, according to the
 * setting of the titleFormat resource, which is assumed to
 * be a valid format string for stftime(3)
 */
static void
set_header_string(XmMonthPanelWidget mw)
{
	XmString str;
	struct tm *tm_ret;
	Tick tmptick;
	Arg wargs[3];
	char buf[BUFSIZ];
	_Xltimeparams localtime_buf;

	tmptick =
	   monthdayyear(mw->month_panel.month, 1 ,mw->month_panel.year);
	tm_ret = _XLocaltime(&tmptick, localtime_buf);
	(void) strftime(buf, BUFSIZ, mw->month_panel.title_format, tm_ret);

	str = XmStringCreateLocalized(buf);
	XtSetArg(wargs[0], XmNlabelString, str);
	XtSetValues(mw->month_panel.header, wargs, 1);
	XmStringFree(str);
}


/************************************************************************
 * DayCallback is invoked from day button children.
 * It invokes MonthPanel's own callbac list, setting the type in the
 * callback struct to DAY_SELECTION, and the day field to the index of the
 * button that was pressed.
 *
 ************************************************************************/
static void DayCallback(Widget w, XtPointer client, XtPointer call)
{
   XmMonthPanelWidget mp = (XmMonthPanelWidget) XtParent(w);
   XmMonthPanelCallbackStruct data;

   data.type = DAY_SELECTION;
   data.day = (intptr_t) client;

   XtCallCallbackList((Widget) mp, mp->month_panel.callback, &data);
}

/************************************************************************
 * MonthCallback is invoked from the header button.
 * It invokes MonthPanel's own callback list, setting the type in the
 * callback struct to MONTH_SELECTION, and zeroing out the day field.
 ************************************************************************/
static void MonthCallback(Widget w, XtPointer client, XtPointer call)
{
   XmMonthPanelWidget mp = (XmMonthPanelWidget) XtParent(w);
   XmMonthPanelCallbackStruct data;

   data.type = MONTH_SELECTION;
   data.day = 0;

   XtCallCallbackList((Widget) mp, mp->month_panel.callback, &data);
}

/************************************************************************
 *									*
 * XmCreateMonthPanel - convenience interface to XtCreateWidget.	*
 *									*
 ************************************************************************/
Widget 
XmCreateMonthPanel( Widget parent, char *name, ArgList args, Cardinal argCount )
{

    return ( XtCreateWidget( name, 
			     xmMonthPanelWidgetClass, 
			     parent, 
			     args, 
			     argCount ) );
}
