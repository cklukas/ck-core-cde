/*
 * CDE - Common Desktop Environment
 *
 * Overlaid Calendars management dialog + toggleable left Calendars sidebar
 * strip with non-blocking pthread + XtAppAddInput refresh for dtcm.
 */

#include <EUSCompat.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/cursorfont.h>
#include <Xm/Xm.h>
#include <Xm/DrawingA.h>
#include <Xm/Form.h>
#include <Xm/Frame.h>
#include <Xm/LabelG.h>
#include <Xm/List.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/Separator.h>
#include <Xm/TextF.h>
#include <Xm/ToggleB.h>
#include <Xm/DialogS.h>

#include "agenda_ui.h"
#include "calendar.h"
#include "dayglance.h"
#include "misc.h"
#include "monthglance.h"
#include "MonthPanel.h"
#include "overlay_store.h"
#include "overlay_ui.h"
#include "timeops.h"
#include "toolbar.h"
#include "ux_helpers.h"
#include "weekglance.h"
#include "yearglance.h"

static Calendar *g_ovl_cal = nullptr;

/* Left sidebar widgets */
static Widget g_sidebar_form = nullptr;
static Widget g_sidebar_sash = nullptr;
static Widget g_sidebar_mini_cal = nullptr;
static Widget g_sidebar_list_rc = nullptr;
static Boolean g_sidebar_visible = False;
static int g_sidebar_drag_x = 0;
static Dimension g_sidebar_drag_w = 0;
static Dimension g_sidebar_last_w = 0;
static unsigned char g_sidebar_saved_rp = XmRESIZE_ANY;
static Boolean g_sidebar_dragging = False;
static Cursor g_sidebar_cursor = None;
static void repaint_active_view(Calendar *c);

static void
sidebar_sash_expose_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    if (!XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Window win = XtWindow(w);
    if (g_sidebar_cursor == None) {
        g_sidebar_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
    }
    XDefineCursor(dpy, win, g_sidebar_cursor);
    Dimension ww = 0, wh = 0;
    Pixel ts = 0, bs = 0, bg = 0;
    XtVaGetValues(w, XmNwidth, &ww, XmNheight, &wh,
                  XmNtopShadowColor, &ts, XmNbottomShadowColor, &bs,
                  XmNbackground, &bg, nullptr);
    GC gc = XCreateGC(dpy, win, 0, nullptr);
    int cx = (int)ww / 2;
    /* Full-height etched divider line */
    XSetForeground(dpy, gc, bs);
    XDrawLine(dpy, win, gc, cx - 1, 6, cx - 1, (int)wh - 6);
    XSetForeground(dpy, gc, ts);
    XDrawLine(dpy, win, gc, cx, 6, cx, (int)wh - 6);
    /* Classic Motif 3D raised sash grip handle in vertical center */
    if ((int)wh > 48 && (int)ww >= 8) {
        int gh = 36;
        int gw = 6;
        int gx = cx - gw / 2;
        int gy = ((int)wh - gh) / 2;
        XSetForeground(dpy, gc, bg);
        XFillRectangle(dpy, win, gc, gx, gy, (unsigned int)gw, (unsigned int)gh);
        XSetForeground(dpy, gc, ts);
        XDrawLine(dpy, win, gc, gx, gy, gx + gw - 1, gy);
        XDrawLine(dpy, win, gc, gx, gy, gx, gy + gh - 1);
        XSetForeground(dpy, gc, bs);
        XDrawLine(dpy, win, gc, gx + gw - 1, gy, gx + gw - 1, gy + gh - 1);
        XDrawLine(dpy, win, gc, gx, gy + gh - 1, gx + gw - 1, gy + gh - 1);
        /* 3 subtle horizontal grip notches */
        for (int i = -1; i <= 1; i++) {
            int dy = gy + gh / 2 + i * 6;
            XSetForeground(dpy, gc, bs);
            XDrawLine(dpy, win, gc, gx + 1, dy, gx + gw - 2, dy);
            XSetForeground(dpy, gc, ts);
            XDrawLine(dpy, win, gc, gx + 1, dy + 1, gx + gw - 2, dy + 1);
        }
    }
    XFreeGC(dpy, gc);
}

static void
sidebar_sash_event_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)cd; (void)cont;
    if (!g_sidebar_form || !ev || !XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Widget parent = XtParent(w);
    if (ev->type == EnterNotify) {
        if (g_sidebar_cursor == None)
            g_sidebar_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        XDefineCursor(dpy, XtWindow(w), g_sidebar_cursor);
    } else if (ev->type == ButtonPress && ev->xbutton.button == Button1) {
        if (g_sidebar_cursor == None)
            g_sidebar_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        g_sidebar_dragging = True;
        g_sidebar_drag_x = ev->xbutton.x_root;
        XtVaGetValues(g_sidebar_form, XmNwidth, &g_sidebar_drag_w, nullptr);
        g_sidebar_last_w = g_sidebar_drag_w;
        if (parent) {
            XtVaGetValues(parent, XmNresizePolicy, &g_sidebar_saved_rp, nullptr);
            XtVaSetValues(parent, XmNresizePolicy, XmRESIZE_NONE, nullptr);
        }
        XGrabPointer(dpy, XtWindow(w), False,
                     ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None,
                     g_sidebar_cursor, ev->xbutton.time);
    } else if (ev->type == MotionNotify && g_sidebar_dragging) {
        XEvent next;
        while (XCheckTypedWindowEvent(dpy, XtWindow(w), MotionNotify, &next)) {
            *ev = next;
        }
        int nw = (int)g_sidebar_drag_w + (ev->xmotion.x_root - g_sidebar_drag_x);
        if (nw < 160) nw = 160;
        if (nw > 560) nw = 560;
        if ((Dimension)nw != g_sidebar_last_w) {
            g_sidebar_last_w = (Dimension)nw;
            XtVaSetValues(g_sidebar_form, XmNwidth, (Dimension)nw, nullptr);
            XFlush(dpy);
        }
    } else if (ev->type == ButtonRelease && ev->xbutton.button == Button1) {
        if (g_sidebar_dragging) {
            g_sidebar_dragging = False;
            XUngrabPointer(dpy, ev->xbutton.time);
            if (parent)
                XtVaSetValues(parent, XmNresizePolicy, g_sidebar_saved_rp, nullptr);
            if (g_ovl_cal) repaint_active_view(g_ovl_cal);
        }
    }
}

/* Management dialog widgets */
static Widget g_dlg_shell = nullptr;
static Widget g_dlg_list = nullptr;
static Widget g_dlg_name = nullptr;
static Widget g_dlg_url = nullptr;
static Widget g_dlg_color_btns[4] = { nullptr };
static DtcmCategory g_dlg_sel_color = DTCM_CAT_WORK;
static Widget g_dlg_status = nullptr;

/* Async refresh state */
typedef struct {
    int idx;
    char url[1024];
    DtcmIcsEvent *events;
    int count;
    int ok;
    char err[256];
} OverlayFetchJob;

typedef struct {
    int pipe_fd[2];
    XtInputId input_id;
    int count;
    OverlayFetchJob jobs[DTCM_MAX_OVERLAYS];
} OverlayRefreshBatch;

static Boolean g_refresh_in_flight = False;

static void rebuild_sidebar_items(void);
static void rebuild_dialog_list(void);

static void
repaint_active_view(Calendar *c)
{
    if (!c || !c->view || !c->cal_handle)
        return;
    if (c->view->glance == agendaGlance)
        paint_agendaview(c);
    else if (c->view->glance == monthGlance)
        prepare_to_paint_monthview(c, nullptr);
    else if (c->view->glance == weekGlance || c->view->glance == workweekGlance)
        paint_weekview(c, nullptr);
    else if (c->view->glance == dayGlance)
        paint_dayview(c, True, nullptr, False);
}

static void
persist_overlays(void)
{
    char path[1024];
    if (dtcm_overlay_default_path(path, sizeof(path)) == 0)
        (void)dtcm_overlay_save_file(path);
}

static void *
refresh_worker_thread(void *arg)
{
    OverlayRefreshBatch *batch = (OverlayRefreshBatch *)arg;
    for (int i = 0; i < batch->count; i++) {
        OverlayFetchJob *j = &batch->jobs[i];
        int rc = dtcm_overlay_fetch_url(j->url, &j->events, &j->count, j->err, sizeof(j->err));
        j->ok = (rc == 0) ? 1 : 0;
    }
    char done = '1';
    (void)write(batch->pipe_fd[1], &done, 1);
    return nullptr;
}

static void
refresh_pipe_ready_cb(XtPointer cd, int *fd, XtInputId *id)
{
    (void)fd;
    OverlayRefreshBatch *batch = (OverlayRefreshBatch *)cd;
    if (!batch)
        return;
    char buf[16];
    (void)read(batch->pipe_fd[0], buf, sizeof(buf));
    if (id)
        XtRemoveInput(*id);
    close(batch->pipe_fd[0]);
    close(batch->pipe_fd[1]);

    int total_events = 0;
    int errors = 0;
    for (int i = 0; i < batch->count; i++) {
        OverlayFetchJob *j = &batch->jobs[i];
        if (j->ok) {
            dtcm_overlay_replace_events(j->idx, j->events, j->count, "");
            total_events += j->count;
        } else {
            dtcm_ics_free_events(j->events);
            dtcm_overlay_replace_events(j->idx, nullptr, 0, j->err);
            errors++;
        }
    }
    free(batch);
    g_refresh_in_flight = False;

    rebuild_sidebar_items();
    rebuild_dialog_list();
    if (g_ovl_cal) {
        char msg[160];
        if (errors > 0)
            snprintf(msg, sizeof(msg), "Overlaid calendars refreshed (%d events, %d error%s).",
                     total_events, errors, errors == 1 ? "" : "s");
        else
            snprintf(msg, sizeof(msg), "Overlaid calendars refreshed (%d events).", total_events);
        set_message(g_ovl_cal->message_text, msg);
        if (g_dlg_status) {
            XmString s = XmStringCreateLocalized(msg);
            XtVaSetValues(g_dlg_status, XmNlabelString, s, nullptr);
            XmStringFree(s);
        }
        repaint_active_view(g_ovl_cal);
    }
}

void
dtcm_overlay_refresh_async(Calendar *c)
{
    if (!c || !c->xcontext || !c->xcontext->app)
        return;
    g_ovl_cal = c;
    int n = dtcm_overlay_count();
    if (n <= 0 || g_refresh_in_flight)
        return;

    OverlayRefreshBatch *batch = (OverlayRefreshBatch *)calloc(1, sizeof(OverlayRefreshBatch));
    if (!batch)
        return;
    if (pipe(batch->pipe_fd) != 0) {
        free(batch);
        return;
    }
    batch->count = n;
    for (int i = 0; i < n; i++) {
        const DtcmOverlaySource *src = dtcm_overlay_get(i);
        batch->jobs[i].idx = i;
        snprintf(batch->jobs[i].url, sizeof(batch->jobs[i].url), "%s", src ? src->url : "");
    }
    g_refresh_in_flight = True;
    batch->input_id = XtAppAddInput(c->xcontext->app, batch->pipe_fd[0],
                                    (XtPointer)XtInputReadMask,
                                    refresh_pipe_ready_cb, batch);

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, refresh_worker_thread, batch) != 0) {
        XtRemoveInput(batch->input_id);
        close(batch->pipe_fd[0]);
        close(batch->pipe_fd[1]);
        free(batch);
        g_refresh_in_flight = False;
    }
    pthread_attr_destroy(&attr);
}

static void
sidebar_toggle_item_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call_data;
    int idx = (int)(intptr_t)cd;
    if (!cbs)
        return;
    dtcm_overlay_set_enabled(idx, cbs->set ? 1 : 0);
    persist_overlays();
    rebuild_dialog_list();
    dtcm_overlay_sync_minical(g_ovl_cal);
    repaint_active_view(g_ovl_cal);
}

static void
sidebar_minical_step_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)call_data;
    if (!g_ovl_cal || !g_ovl_cal->view || !g_sidebar_mini_cal)
        return;
    int delta = (int)(intptr_t)cd; /* -1 = prev month, +1 = next month */
    Tick cur = g_ovl_cal->view->date ? g_ovl_cal->view->date : now();
    Tick next_d = (delta < 0) ? previousmonth(cur) : nextmonth(cur);
    if (!timeok(next_d))
        return;
    g_ovl_cal->view->olddate = g_ovl_cal->view->date;
    g_ovl_cal->view->date = next_d;
    g_ovl_cal->view->nwks = numwks(next_d);
    invalidate_cache(g_ovl_cal);
    dtcm_overlay_sync_minical(g_ovl_cal);
    repaint_active_view(g_ovl_cal);
}

static void
sidebar_minical_fmt_time(char *out, size_t cap, int h, int m, DisplayType dt)
{
    if (dt == HOUR12) {
        int h12 = h % 12;
        if (h12 == 0) h12 = 12;
        snprintf(out, cap, "%d:%02d%s", h12, m, h >= 12 ? "p" : "a");
    } else {
        snprintf(out, cap, "%02d:%02d", h, m);
    }
}

static void
sidebar_manage_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    dtcm_overlay_show_dialog(g_ovl_cal);
}

static void
sidebar_refresh_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    dtcm_overlay_refresh_async(g_ovl_cal);
}

static Pixel
alloc_category_pixel(Widget w, DtcmCategory cat)
{
    unsigned short r, g, b;
    dtcm_category_rgb(cat, &r, &g, &b);
    XColor xc;
    memset(&xc, 0, sizeof(xc));
    xc.red = r;
    xc.green = g;
    xc.blue = b;
    if (XAllocColor(XtDisplay(w), DefaultColormapOfScreen(XtScreen(w)), &xc))
        return xc.pixel;
    return BlackPixelOfScreen(XtScreen(w));
}

static void
rebuild_sidebar_items(void)
{
    if (!g_sidebar_list_rc)
        return;
    WidgetList children = nullptr;
    Cardinal nchildren = 0;
    XtVaGetValues(g_sidebar_list_rc, XmNchildren, &children, XmNnumChildren, &nchildren, nullptr);
    for (Cardinal i = 0; i < nchildren; i++)
        XtDestroyWidget(children[i]);

    XmString prim_s = XmStringCreateLocalized("Primary Calendar");
    XtVaCreateManagedWidget("ovlPrimary",
        xmToggleButtonWidgetClass, g_sidebar_list_rc,
        XmNlabelString, prim_s,
        XmNset, True,
        XmNsensitive, False,
        XmNalignment, XmALIGNMENT_BEGINNING,
        nullptr);
    XmStringFree(prim_s);

    int n = dtcm_overlay_count();
    for (int i = 0; i < n; i++) {
        const DtcmOverlaySource *src = dtcm_overlay_get(i);
        if (!src) continue;
        char lbl[192];
        snprintf(lbl, sizeof(lbl), "%s (%d)", src->name, src->event_count);
        XmString xs = XmStringCreateLocalized(lbl);
        Pixel px = alloc_category_pixel(g_sidebar_list_rc, src->color);
        Widget tb = XtVaCreateManagedWidget("ovlItem",
            xmToggleButtonWidgetClass, g_sidebar_list_rc,
            XmNlabelString, xs,
            XmNset, src->enabled ? True : False,
            XmNselectColor, px,
            XmNalignment, XmALIGNMENT_BEGINNING,
            nullptr);
        XtAddCallback(tb, XmNvalueChangedCallback, sidebar_toggle_item_cb, (XtPointer)(intptr_t)i);
        XmStringFree(xs);
    }
    if (n == 0) {
        XmString hint = XmStringCreateLocalized("(No overlaid calendars)");
        XtVaCreateManagedWidget("ovlEmpty",
            xmLabelGadgetClass, g_sidebar_list_rc,
            XmNlabelString, hint,
            XmNalignment, XmALIGNMENT_BEGINNING,
            nullptr);
        XmStringFree(hint);
    }
}

static void
sidebar_minical_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd;
    Calendar *c = g_ovl_cal;
    XmMonthPanelCallbackStruct *cbs = (XmMonthPanelCallbackStruct *)call_data;
    if (!c || !cbs) return;
    int mo = 0, yr = 0;
    XtVaGetValues(w, XmNmonth, &mo, XmNyear, &yr, nullptr);
    int day = (cbs->type == DAY_SELECTION && cbs->day >= 1 && cbs->day <= 31) ? cbs->day : 1;
    c->view->olddate = c->view->date;
    c->view->date = monthdayyear(mo, day, yr);
    XmMonthPanelSetSelectedDay(w, day);
    invalidate_cache(c);
    repaint_active_view(c);
}

/* Motif ABI 9 live DPI scaling APIs (libXm.so.9) */
typedef void (*_OvlXmScaleChangeProc)(Widget widget,
				      double old_scale,
				      double new_scale,
				      XtPointer closure);
extern Boolean _XmGetWidgetDpiScale(Widget widget, double *scale);
extern Boolean _XmRegisterScaleChange(Widget widget,
				      _OvlXmScaleChangeProc proc,
				      XtPointer closure);
extern Boolean _XmRenderTableNeedsXftDpi(XmRenderTable table, double dpi);
extern XmRenderTable _XmRenderTableCloneForDpi(XmRenderTable table,
					       Display *display,
					       double dpi);

static void
compute_sidebar_metrics(Calendar *c, double scale, Dimension *out_w, Dimension *out_h)
{
    if (!(scale > 0.0) || !isfinite(scale))
        scale = 1.0;

    Dimension sidebar_w = (Dimension)(220.0 * scale + 0.5);
    Dimension minical_h = (Dimension)(195.0 * scale + 0.5);
    Dimension max_w = (Dimension)(460.0 * scale + 0.5);
    Dimension max_h = (Dimension)(360.0 * scale + 0.5);
    if (max_w > 960) max_w = 960;
    if (max_h > 760) max_h = 760;

    XmFontList fl = nullptr;
    Display *dpy = nullptr;
    if (c && c->message_text) {
        dpy = XtDisplayOfObject(c->message_text);
        XtVaGetValues(c->message_text, XmNfontList, &fl, nullptr);
    }
    if (!fl && c && c->form) {
        dpy = XtDisplayOfObject(c->form);
        XtVaGetValues(c->form, XmNlabelFontList, &fl, nullptr);
    }
    if (fl) {
        XmRenderTable tmp_scaled = nullptr;
        XmFontList measure_fl = fl;
        double target_dpi = scale * 96.0;
        if (dpy && _XmRenderTableNeedsXftDpi(fl, target_dpi)) {
            tmp_scaled = _XmRenderTableCloneForDpi(fl, dpy, target_dpi);
            if (tmp_scaled)
                measure_fl = tmp_scaled;
        }

        XmString s_day = XmStringCreateLocalized("28");
        XmString s_ovl = XmStringCreateLocalized("(No overlaid calendars)");
        XmString s_btn = XmStringCreateLocalized("Manage...  Refresh");
        Dimension dw = XmStringWidth(measure_fl, s_day);
        Dimension dh = XmStringHeight(measure_fl, s_day);
        Dimension ow = XmStringWidth(measure_fl, s_ovl);
        Dimension bw = XmStringWidth(measure_fl, s_btn);
        XmStringFree(s_day);
        XmStringFree(s_ovl);
        XmStringFree(s_btn);
        if (tmp_scaled)
            XmRenderTableFree(tmp_scaled);

        int pad_x = (int)(12.0 * scale + 0.5);
        int pad_y = (int)(7.0 * scale + 0.5);
        int margin_x = (int)(36.0 * scale + 0.5);
        int margin_y = (int)(28.0 * scale + 0.5);
        Dimension cal_w = (Dimension)(7 * ((int)dw + pad_x) + margin_x);
        Dimension need_w = cal_w;
        if (ow + (Dimension)(56.0 * scale + 0.5) > need_w)
            need_w = (Dimension)(ow + (Dimension)(56.0 * scale + 0.5));
        if (bw + (Dimension)(68.0 * scale + 0.5) > need_w)
            need_w = (Dimension)(bw + (Dimension)(68.0 * scale + 0.5));
        if (need_w > sidebar_w) sidebar_w = need_w;
        if (sidebar_w > max_w) sidebar_w = max_w;

        Dimension cal_h = (Dimension)(9 * ((int)dh + pad_y) + margin_y);
        if (cal_h > minical_h) minical_h = cal_h;
        if (minical_h > max_h) minical_h = max_h;
    }

    if (out_w) *out_w = sidebar_w;
    if (out_h) *out_h = minical_h;
}

static void
sidebar_scale_changed_cb(Widget w, double old_scale, double new_scale, XtPointer closure)
{
    (void)w;
    (void)old_scale;
    (void)closure;
    if (!g_sidebar_form || !g_ovl_cal || !(new_scale > 0.0) || !isfinite(new_scale))
        return;

    Dimension sidebar_w = 220, minical_h = 195;
    compute_sidebar_metrics(g_ovl_cal, new_scale, &sidebar_w, &minical_h);
    XtVaSetValues(g_sidebar_form, XmNwidth, sidebar_w, nullptr);
    if (g_sidebar_mini_cal)
        XtVaSetValues(g_sidebar_mini_cal, XmNheight, minical_h, nullptr);
}

static void
ensure_sidebar_widget(Calendar *c)
{
    if (g_sidebar_form || !c || !c->form)
        return;
    g_ovl_cal = c;

    /* Measure font metrics so sidebar & mini-calendar scale cleanly on HiDPI */
    double cur_scale = 1.0;
    (void)_XmGetWidgetDpiScale(c->form, &cur_scale);
    Dimension sidebar_w = 220;
    Dimension minical_h = 195;
    compute_sidebar_metrics(c, cur_scale, &sidebar_w, &minical_h);

    g_sidebar_form = XtVaCreateWidget("calendarsSidebar",
        xmFormWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, c->toolbar,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, c->message_text,
        XmNbottomOffset, 4,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 4,
        XmNrightAttachment, XmATTACH_NONE,
        XmNwidth, sidebar_w,
        XmNresizable, True,
        XmNresizePolicy, XmRESIZE_NONE,
        XmNshadowThickness, 1,
        XmNshadowType, XmSHADOW_ETCHED_IN,
        XmNmarginWidth, 10,
        XmNmarginHeight, 10,
        nullptr);

    g_sidebar_sash = XtVaCreateWidget("calendarsSidebarSash",
        xmDrawingAreaWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, c->toolbar,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, c->message_text,
        XmNbottomOffset, 4,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, g_sidebar_form,
        XmNrightAttachment, XmATTACH_NONE,
        XmNwidth, 10,
        XmNmarginWidth, 0,
        XmNmarginHeight, 0,
        XmNtraversalOn, False,
        nullptr);
    XtAddCallback(g_sidebar_sash, XmNexposeCallback, sidebar_sash_expose_cb, nullptr);
    XtAddEventHandler(g_sidebar_sash,
        EnterWindowMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask,
        False, sidebar_sash_event_cb, nullptr);

    /* Compact Mini-Calendar at top of Persistent Left Sidebar with < / > month steppers */
    {
        Widget nav_form = XtVaCreateManagedWidget("sidebarMiniNav",
            xmFormWidgetClass, g_sidebar_form,
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            XmNmarginWidth, 0,
            XmNmarginHeight, 0,
            nullptr);

        XmString prev_s = XmStringCreateLocalized("<");
        Widget prev_btn = XtVaCreateManagedWidget("sidebarMiniPrev",
            xmPushButtonWidgetClass, nav_form,
            XmNlabelString, prev_s,
            XmNtopAttachment, XmATTACH_FORM,
            XmNbottomAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNmarginWidth, 6,
            XmNmarginHeight, 1,
            nullptr);
        XmStringFree(prev_s);
        XtAddCallback(prev_btn, XmNactivateCallback, sidebar_minical_step_cb, (XtPointer)(intptr_t)-1);

        XmString next_s = XmStringCreateLocalized(">");
        Widget next_btn = XtVaCreateManagedWidget("sidebarMiniNext",
            xmPushButtonWidgetClass, nav_form,
            XmNlabelString, next_s,
            XmNtopAttachment, XmATTACH_FORM,
            XmNbottomAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            XmNmarginWidth, 6,
            XmNmarginHeight, 1,
            nullptr);
        XmStringFree(next_s);
        XtAddCallback(next_btn, XmNactivateCallback, sidebar_minical_step_cb, (XtPointer)(intptr_t)1);

        XmString nav_lbl_s = XmStringCreateLocalized("Month");
        XtVaCreateManagedWidget("sidebarMiniLbl",
            xmLabelGadgetClass, nav_form,
            XmNlabelString, nav_lbl_s,
            XmNalignment, XmALIGNMENT_CENTER,
            XmNtopAttachment, XmATTACH_FORM,
            XmNbottomAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_WIDGET,
            XmNleftWidget, prev_btn,
            XmNrightAttachment, XmATTACH_WIDGET,
            XmNrightWidget, next_btn,
            nullptr);
        XmStringFree(nav_lbl_s);

        Tick dt = (c->view && c->view->date) ? c->view->date : now();
        Arg mal[16];
        int mac = 0;
        XtSetArg(mal[mac], XmNmonth, month(dt)); mac++;
        XtSetArg(mal[mac], XmNyear, year(dt)); mac++;
        XtSetArg(mal[mac], XmNactiveDays, True); mac++;
        XtSetArg(mal[mac], XmNshowPanelHeader, True); mac++;
        XtSetArg(mal[mac], XmNshowSeparator, True); mac++;
        XtSetArg(mal[mac], XmNtopAttachment, XmATTACH_WIDGET); mac++;
        XtSetArg(mal[mac], XmNtopWidget, nav_form); mac++;
        XtSetArg(mal[mac], XmNtopOffset, 2); mac++;
        XtSetArg(mal[mac], XmNleftAttachment, XmATTACH_FORM); mac++;
        XtSetArg(mal[mac], XmNrightAttachment, XmATTACH_FORM); mac++;
        XtSetArg(mal[mac], XmNheight, minical_h); mac++;
        g_sidebar_mini_cal = XmCreateMonthPanel(g_sidebar_form, "sidebarMiniCal", mal, mac);
        XtManageChild(g_sidebar_mini_cal);
        XmMonthPanelSetSelectedDay(g_sidebar_mini_cal, dom(dt));
        XtAddCallback(g_sidebar_mini_cal, XmNactivateCallback, sidebar_minical_cb, nullptr);
    }

    Widget mini_sep = XtVaCreateManagedWidget("sidebarMiniSep",
        xmSeparatorWidgetClass, g_sidebar_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, g_sidebar_mini_cal,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString hdr_s = XmStringCreateLocalized("Calendars");
    Widget hdr = XtVaCreateManagedWidget("sidebarHdr",
        xmLabelGadgetClass, g_sidebar_form,
        XmNlabelString, hdr_s,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, mini_sep,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        XmNalignment, XmALIGNMENT_BEGINNING,
        nullptr);
    XmStringFree(hdr_s);

    Widget btn_rc = XtVaCreateManagedWidget("sidebarBtns",
        xmRowColumnWidgetClass, g_sidebar_form,
        XmNorientation, XmHORIZONTAL,
        XmNspacing, 4,
        XmNbottomAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString m_s = XmStringCreateLocalized("Manage...");
    Widget m_btn = XtVaCreateManagedWidget("sidebarManage",
        xmPushButtonWidgetClass, btn_rc,
        XmNlabelString, m_s,
        nullptr);
    XtAddCallback(m_btn, XmNactivateCallback, sidebar_manage_cb, nullptr);
    XmStringFree(m_s);

    XmString r_s = XmStringCreateLocalized("Refresh");
    Widget r_btn = XtVaCreateManagedWidget("sidebarRefresh",
        xmPushButtonWidgetClass, btn_rc,
        XmNlabelString, r_s,
        nullptr);
    XtAddCallback(r_btn, XmNactivateCallback, sidebar_refresh_cb, nullptr);
    XmStringFree(r_s);

    g_sidebar_list_rc = XtVaCreateManagedWidget("sidebarList",
        xmRowColumnWidgetClass, g_sidebar_form,
        XmNorientation, XmVERTICAL,
        XmNspacing, 4,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, hdr,
        XmNtopOffset, 6,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, btn_rc,
        XmNbottomOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    rebuild_sidebar_items();
    (void)_XmRegisterScaleChange(g_sidebar_form, sidebar_scale_changed_cb, nullptr);
}

void
dtcm_overlay_sync_minical(Calendar *c)
{
    if (!g_sidebar_mini_cal || !c || !c->view)
        return;
    Tick dt = c->view->date ? c->view->date : now();
    int mo = month(dt);
    int yr = year(dt);
    int dy = dom(dt);

    int cur_mo = 0, cur_yr = 0;
    XtVaGetValues(g_sidebar_mini_cal, XmNmonth, &cur_mo, XmNyear, &cur_yr, nullptr);
    if (cur_mo != mo || cur_yr != yr) {
        XtVaSetValues(g_sidebar_mini_cal, XmNmonth, mo, XmNyear, yr, nullptr);
    }
    XmMonthPanelSetSelectedDay(g_sidebar_mini_cal, dy);

    unsigned int busy_mask = 0;
    char day_tips[32][512];
    int day_counts[32];
    memset(day_tips, 0, sizeof(day_tips));
    memset(day_counts, 0, sizeof(day_counts));

    Tick m_start = lowerbound(monthdayyear(mo, 1, yr));
    int ndays = monthlength(dt);
    if (ndays < 28 || ndays > 31) ndays = 31;
    Tick m_end = next_ndays(m_start, ndays) - 1;

    DisplayType disp_t = c->properties ? get_int_prop((Props *)c->properties, CP_DEFAULTDISP) : HOUR24;
    if (c->cal_handle != 0) {
        CSA_attribute *range_attrs = nullptr;
        CSA_enum *ops = nullptr;
        int rcount = 0;
        CSA_uint32 n_entries = 0;
        CSA_entry_handle *list = nullptr;
        setup_range(&range_attrs, &ops, &rcount, m_start, m_end, CSA_TYPE_EVENT,
                    0, B_FALSE, c->general->version);
        CSA_return_code stat = csa_list_entries(c->cal_handle, rcount,
                                                range_attrs, ops,
                                                &n_entries, &list, nullptr);
        free_range(&range_attrs, &ops, rcount);
        if (stat == CSA_SUCCESS && list && n_entries > 0) {
            Dtcm_appointment *appt = allocate_appt_struct(appt_read,
                                                          c->general->version,
                                                          CSA_ENTRY_ATTR_START_DATE_I,
                                                          CSA_ENTRY_ATTR_SUMMARY_I,
                                                          nullptr);
            for (CSA_uint32 i = 0; i < n_entries; i++) {
                if (query_appt_struct(c->cal_handle, list[i], appt) == CSA_SUCCESS &&
                    appt->time && appt->time->value &&
                    appt->time->value->item.date_time_value) {
                    Tick st = 0;
                    _csa_iso8601_to_tick(appt->time->value->item.date_time_value, &st);
                    if (st >= m_start && st <= m_end) {
                        int d = dom(st);
                        if (d >= 1 && d <= 31) {
                            busy_mask |= (1u << d);
                            day_counts[d]++;
                            if (day_counts[d] <= 8) {
                                const char *raw = (appt->what && appt->what->value &&
                                                   appt->what->value->item.string_value)
                                                  ? appt->what->value->item.string_value
                                                  : "(No title)";
                                char sum[48];
                                size_t j = 0;
                                for (; raw[j] && raw[j] != '\n' && raw[j] != '\r' && j < sizeof(sum) - 1; j++)
                                    sum[j] = raw[j];
                                sum[j] = '\0';
                                char line[80];
                                if (magic_time(st)) {
                                    snprintf(line, sizeof(line), "%sAll day  %s",
                                             day_tips[d][0] ? "\n" : "", sum);
                                } else {
                                    char tb[16];
                                    sidebar_minical_fmt_time(tb, sizeof(tb), hour(st), minute(st), disp_t);
                                    snprintf(line, sizeof(line), "%s%s  %s",
                                             day_tips[d][0] ? "\n" : "", tb, sum);
                                }
                                size_t cur = strlen(day_tips[d]);
                                if (cur + strlen(line) + 1 < sizeof(day_tips[d]))
                                    strcat(day_tips[d], line);
                            }
                        }
                    }
                }
            }
            free_appt_struct(&appt);
        }
        if (list) csa_free(list);
    }

    int novl = dtcm_overlay_count();
    for (int oi = 0; oi < novl; oi++) {
        const DtcmOverlaySource *src = dtcm_overlay_get(oi);
        if (!src || !src->enabled) continue;
        for (int ei = 0; ei < src->event_count; ei++) {
            Tick st = (Tick)src->events[ei].start_utc;
            if (st >= m_start && st <= m_end) {
                int d = dom(st);
                if (d >= 1 && d <= 31) {
                    busy_mask |= (1u << d);
                    day_counts[d]++;
                    if (day_counts[d] <= 8) {
                        const char *raw = src->events[ei].summary[0]
                                          ? src->events[ei].summary : "(No title)";
                        char sum[48];
                        size_t j = 0;
                        for (; raw[j] && raw[j] != '\n' && raw[j] != '\r' && j < sizeof(sum) - 1; j++)
                            sum[j] = raw[j];
                        sum[j] = '\0';
                        char line[80];
                        if (src->events[ei].all_day) {
                            snprintf(line, sizeof(line), "%sAll day  %s",
                                     day_tips[d][0] ? "\n" : "", sum);
                        } else {
                            char tb[16];
                            sidebar_minical_fmt_time(tb, sizeof(tb), hour(st), minute(st), disp_t);
                            snprintf(line, sizeof(line), "%s%s  %s",
                                     day_tips[d][0] ? "\n" : "", tb, sum);
                        }
                        size_t cur = strlen(day_tips[d]);
                        if (cur + strlen(line) + 1 < sizeof(day_tips[d]))
                            strcat(day_tips[d], line);
                    }
                }
            }
        }
    }

    XmMonthPanelClearDayTooltips(g_sidebar_mini_cal);
    for (int d = 1; d <= 31; d++) {
        if (day_counts[d] > 0 && day_tips[d][0]) {
            char full[600];
            if (day_counts[d] > 8) {
                snprintf(full, sizeof(full), "%s %d:\n%s\n(+%d more)",
                         months[mo] ? months[mo] : "", d,
                         day_tips[d], day_counts[d] - 8);
            } else {
                snprintf(full, sizeof(full), "%s %d:\n%s",
                         months[mo] ? months[mo] : "", d, day_tips[d]);
            }
            XmMonthPanelSetDayTooltip(g_sidebar_mini_cal, d, full);
        }
    }

    XmMonthPanelSetBusyMask(g_sidebar_mini_cal, busy_mask);
}

Widget
dtcm_overlay_sidebar_widget(void)
{
    return g_sidebar_visible ? (g_sidebar_sash ? g_sidebar_sash : g_sidebar_form) : nullptr;
}

void
dtcm_overlay_set_top_widget(Widget top_w)
{
    if (!top_w) return;
    if (g_sidebar_form) {
        XtVaSetValues(g_sidebar_form,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, top_w,
            XmNtopOffset, 4,
            nullptr);
    }
    if (g_sidebar_sash) {
        XtVaSetValues(g_sidebar_sash,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, top_w,
            XmNtopOffset, 4,
            nullptr);
    }
}

Boolean
dtcm_overlay_sidebar_is_visible(void)
{
    return g_sidebar_visible;
}

void
dtcm_overlay_sidebar_toggle(Calendar *c, Boolean show)
{
    if (!c)
        return;
    ensure_sidebar_widget(c);
    if (!g_sidebar_form)
        return;

    Widget anchor = g_sidebar_sash ? g_sidebar_sash : g_sidebar_form;
    if (show && !g_sidebar_visible) {
        rebuild_sidebar_items();
        XtManageChild(g_sidebar_form);
        if (g_sidebar_sash) XtManageChild(g_sidebar_sash);
        XtVaSetValues(c->canvas,
            XmNleftAttachment, XmATTACH_WIDGET,
            XmNleftWidget, anchor,
            XmNleftOffset, 0,
            nullptr);
        dtcm_agenda_set_left_widget(anchor);
        dtcm_year_set_left_widget(c, anchor);
        g_sidebar_visible = True;
        dtcm_relayout_top_bars(c);
        dtcm_overlay_sync_minical(c);
        repaint_active_view(c);
    } else if (!show && g_sidebar_visible) {
        XtVaSetValues(c->canvas,
            XmNleftAttachment, XmATTACH_FORM,
            XmNleftOffset, 1,
            nullptr);
        dtcm_agenda_set_left_widget(nullptr);
        dtcm_year_set_left_widget(c, nullptr);
        if (g_sidebar_sash) XtUnmanageChild(g_sidebar_sash);
        XtUnmanageChild(g_sidebar_form);
        g_sidebar_visible = False;
        dtcm_relayout_top_bars(c);
        repaint_active_view(c);
    }
    dtcm_toolbar_update(c);	/* the Calendars toggle */
    dtcm_sync_menus(c);
}

/* --- Management Dialog --- */

static void
rebuild_dialog_list(void)
{
    if (!g_dlg_list)
        return;
    XmListDeleteAllItems(g_dlg_list);
    int n = dtcm_overlay_count();
    for (int i = 0; i < n; i++) {
        const DtcmOverlaySource *s = dtcm_overlay_get(i);
        if (!s) continue;
        char line[1280];
        snprintf(line, sizeof(line), "[%s] %s (%s, %d events) - %s%s%s",
                 s->enabled ? "On" : "Off",
                 s->name,
                 dtcm_category_name(s->color),
                 s->event_count,
                 s->url,
                 s->last_error[0] ? " [ERR: " : "",
                 s->last_error[0] ? s->last_error : "");
        XmString xs = XmStringCreateLocalized(line);
        XmListAddItemUnselected(g_dlg_list, xs, 0);
        XmStringFree(xs);
    }
}

static void
dlg_color_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)call_data;
    g_dlg_sel_color = (DtcmCategory)(intptr_t)cd;
}

static void
dlg_add_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    char *name = XmTextFieldGetString(g_dlg_name);
    char *url = XmTextFieldGetString(g_dlg_url);
    int idx = dtcm_overlay_add(name, url, g_dlg_sel_color, 1);
    if (name) XtFree(name);
    if (url) XtFree(url);

    if (idx < 0) {
        if (g_dlg_status) {
            XmString s = XmStringCreateLocalized("Enter a valid https://, webcal://, or local .ics path.");
            XtVaSetValues(g_dlg_status, XmNlabelString, s, nullptr);
            XmStringFree(s);
        }
        return;
    }
    XmTextFieldSetString(g_dlg_name, "");
    XmTextFieldSetString(g_dlg_url, "");
    persist_overlays();
    rebuild_dialog_list();
    rebuild_sidebar_items();
    dtcm_overlay_refresh_async(g_ovl_cal);
}

static int
dlg_selected_index(void)
{
    if (!g_dlg_list) return -1;
    int *pos = nullptr;
    int cnt = 0;
    if (XmListGetSelectedPos(g_dlg_list, &pos, &cnt) && cnt > 0 && pos) {
        int idx = pos[0] - 1;
        XtFree((char *)pos);
        return idx;
    }
    return -1;
}

static void
dlg_toggle_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    int idx = dlg_selected_index();
    const DtcmOverlaySource *s = dtcm_overlay_get(idx);
    if (!s) return;
    dtcm_overlay_set_enabled(idx, !s->enabled);
    persist_overlays();
    rebuild_dialog_list();
    rebuild_sidebar_items();
    dtcm_overlay_sync_minical(g_ovl_cal);
    repaint_active_view(g_ovl_cal);
}

static void
dlg_remove_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    int idx = dlg_selected_index();
    if (idx < 0) return;
    dtcm_overlay_remove(idx);
    persist_overlays();
    rebuild_dialog_list();
    rebuild_sidebar_items();
    dtcm_overlay_sync_minical(g_ovl_cal);
    repaint_active_view(g_ovl_cal);
}

static void
dlg_refresh_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    dtcm_overlay_refresh_async(g_ovl_cal);
}

static void
dlg_close_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    if (g_dlg_shell)
        XtPopdown(g_dlg_shell);
}

void
dtcm_overlay_show_dialog(Calendar *c)
{
    if (!c || !c->frame)
        return;
    g_ovl_cal = c;

    if (!g_dlg_shell) {
        g_dlg_shell = XtVaCreatePopupShell("overlaidCalendarsDialog",
            xmDialogShellWidgetClass, c->frame,
            XmNtitle, "Calendar : Overlaid Calendars",
            XmNdeleteResponse, XmUNMAP,
            nullptr);

        Widget form = XtVaCreateWidget("ovlDlgForm",
            xmFormWidgetClass, g_dlg_shell,
            XmNmarginWidth, 10,
            XmNmarginHeight, 10,
            XmNwidth, 580,
            XmNheight, 380,
            nullptr);

        XmString intro_s = XmStringCreateLocalized(
            "Subscribe to read-only .ics / webcal:// feeds or remote CalDAV calendars:");
        Widget intro = XtVaCreateManagedWidget("ovlIntro",
            xmLabelGadgetClass, form,
            XmNlabelString, intro_s,
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            XmNalignment, XmALIGNMENT_BEGINNING,
            nullptr);
        XmStringFree(intro_s);

        /* Bottom buttons */
        Widget bot_rc = XtVaCreateManagedWidget("ovlBotRC",
            xmRowColumnWidgetClass, form,
            XmNorientation, XmHORIZONTAL,
            XmNspacing, 8,
            XmNbottomAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            nullptr);

        static const struct { const char *lbl; XtCallbackProc cb; } btns[] = {
            { "Toggle On/Off", dlg_toggle_cb },
            { "Remove", dlg_remove_cb },
            { "Refresh Now", dlg_refresh_cb },
            { "Close", dlg_close_cb },
        };
        for (int i = 0; i < 4; i++) {
            XmString bs = XmStringCreateLocalized((char *)btns[i].lbl);
            Widget b = XtVaCreateManagedWidget("ovlBtn",
                xmPushButtonWidgetClass, bot_rc,
                XmNlabelString, bs,
                nullptr);
            XtAddCallback(b, XmNactivateCallback, btns[i].cb, nullptr);
            XmStringFree(bs);
        }

        XmString st_s = XmStringCreateLocalized(" ");
        g_dlg_status = XtVaCreateManagedWidget("ovlStatus",
            xmLabelGadgetClass, form,
            XmNlabelString, st_s,
            XmNbottomAttachment, XmATTACH_WIDGET,
            XmNbottomWidget, bot_rc,
            XmNbottomOffset, 6,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            XmNalignment, XmALIGNMENT_BEGINNING,
            nullptr);
        XmStringFree(st_s);

        /* Add-subscription panel */
        Widget add_form = XtVaCreateManagedWidget("ovlAddForm",
            xmFormWidgetClass, form,
            XmNbottomAttachment, XmATTACH_WIDGET,
            XmNbottomWidget, g_dlg_status,
            XmNbottomOffset, 6,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            nullptr);

        XmString nl_s = XmStringCreateLocalized("Name:");
        Widget nl = XtVaCreateManagedWidget("ovlNameLbl", xmLabelGadgetClass, add_form,
            XmNlabelString, nl_s,
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            nullptr);
        XmStringFree(nl_s);

        g_dlg_name = XtVaCreateManagedWidget("ovlNameTxt", xmTextFieldWidgetClass, add_form,
            XmNcolumns, 18,
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_WIDGET,
            XmNleftWidget, nl,
            XmNleftOffset, 4,
            nullptr);

        Widget col_rc = XtVaCreateManagedWidget("ovlColRC", xmRowColumnWidgetClass, add_form,
            XmNorientation, XmHORIZONTAL,
            XmNradioBehavior, True,
            XmNspacing, 2,
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_WIDGET,
            XmNleftWidget, g_dlg_name,
            XmNleftOffset, 8,
            nullptr);
        static const struct { const char *lbl; DtcmCategory cat; } cols[4] = {
            { "Blue", DTCM_CAT_WORK },
            { "Green", DTCM_CAT_PERSONAL },
            { "Coral", DTCM_CAT_IMPORTANT },
            { "Amber", DTCM_CAT_TRAVEL },
        };
        for (int i = 0; i < 4; i++) {
            XmString cs = XmStringCreateLocalized((char *)cols[i].lbl);
            g_dlg_color_btns[i] = XtVaCreateManagedWidget("ovlColBtn",
                xmToggleButtonWidgetClass, col_rc,
                XmNlabelString, cs,
                XmNindicatorOn, False,
                XmNshadowThickness, 1,
                XmNset, (i == 0) ? True : False,
                nullptr);
            XtAddCallback(g_dlg_color_btns[i], XmNvalueChangedCallback,
                          dlg_color_cb, (XtPointer)(intptr_t)cols[i].cat);
            XmStringFree(cs);
        }

        XmString ul_s = XmStringCreateLocalized("URL / Path:");
        Widget ul = XtVaCreateManagedWidget("ovlUrlLbl", xmLabelGadgetClass, add_form,
            XmNlabelString, ul_s,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, g_dlg_name,
            XmNtopOffset, 6,
            XmNleftAttachment, XmATTACH_FORM,
            nullptr);
        XmStringFree(ul_s);

        XmString add_s = XmStringCreateLocalized("Add");
        Widget add_btn = XtVaCreateManagedWidget("ovlAddBtn", xmPushButtonWidgetClass, add_form,
            XmNlabelString, add_s,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, g_dlg_name,
            XmNtopOffset, 6,
            XmNrightAttachment, XmATTACH_FORM,
            nullptr);
        XtAddCallback(add_btn, XmNactivateCallback, dlg_add_cb, nullptr);
        XmStringFree(add_s);

        g_dlg_url = XtVaCreateManagedWidget("ovlUrlTxt", xmTextFieldWidgetClass, add_form,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, g_dlg_name,
            XmNtopOffset, 6,
            XmNleftAttachment, XmATTACH_WIDGET,
            XmNleftWidget, ul,
            XmNleftOffset, 4,
            XmNrightAttachment, XmATTACH_WIDGET,
            XmNrightWidget, add_btn,
            XmNrightOffset, 6,
            nullptr);

        Arg al[8];
        int ac = 0;
        XtSetArg(al[ac], XmNvisibleItemCount, 8); ac++;
        XtSetArg(al[ac], XmNselectionPolicy, XmSINGLE_SELECT); ac++;
        g_dlg_list = XmCreateScrolledList(form, "ovlList", al, ac);
        XtVaSetValues(XtParent(g_dlg_list),
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, intro,
            XmNtopOffset, 6,
            XmNbottomAttachment, XmATTACH_WIDGET,
            XmNbottomWidget, add_form,
            XmNbottomOffset, 8,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            nullptr);
        XtManageChild(g_dlg_list);
        XtManageChild(form);
    }

    rebuild_dialog_list();
    XtPopup(g_dlg_shell, XtGrabNone);
}

void
dtcm_overlay_ui_init(Calendar *c)
{
    g_ovl_cal = c;
    dtcm_overlay_init();
    if (dtcm_overlay_count() > 0)
        dtcm_overlay_refresh_async(c);
}
