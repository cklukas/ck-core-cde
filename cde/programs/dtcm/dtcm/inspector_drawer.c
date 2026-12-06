/*
 * CDE - Common Desktop Environment
 *
 * Collapsible right-hand Event Inspector Drawer for dtcm.
 * Docked beside the schedule canvas so events can be created and edited
 * without covering the active Day, Week, Month, or Agenda view.
 */

#include <EUSCompat.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <Xm/Xm.h>
#include <Xm/DrawingA.h>
#include <Xm/Form.h>
#include <Xm/LabelG.h>
#include <Xm/MessageB.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/Separator.h>
#include <Xm/TextF.h>
#include <Xm/ToggleB.h>

#include "inspector_drawer.h"
#include "agenda_ui.h"
#include "caldav_ui.h"
#include "calendar.h"
#include "dayglance.h"
#include "editor.h"
#include "ics_io.h"
#include "misc.h"
#include "monthglance.h"
#include "overlay_ui.h"
#include "timeops.h"
#include "undo_stack.h"
#include "util.h"
#include "ux_helpers.h"
#include "weekglance.h"
#include "yearglance.h"

static Calendar *g_insp_cal = nullptr;
static Widget g_insp_form = nullptr;
static Widget g_insp_sash = nullptr;
static Widget g_insp_title_lbl = nullptr;
static int g_insp_drag_x = 0;
static Dimension g_insp_drag_w = 0;
static Dimension g_insp_last_w = 0;
static unsigned char g_insp_saved_rp = XmRESIZE_ANY;
static Boolean g_insp_dragging = False;
static Cursor g_insp_cursor = None;

static void
insp_sash_expose_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    if (!XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Window win = XtWindow(w);
    if (g_insp_cursor == None) {
        g_insp_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
    }
    XDefineCursor(dpy, win, g_insp_cursor);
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
insp_sash_event_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)cd; (void)cont;
    if (!g_insp_form || !ev || !XtIsRealized(w)) return;
    Display *dpy = XtDisplay(w);
    Widget parent = XtParent(w);
    if (ev->type == EnterNotify) {
        if (g_insp_cursor == None)
            g_insp_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        XDefineCursor(dpy, XtWindow(w), g_insp_cursor);
    } else if (ev->type == ButtonPress && ev->xbutton.button == Button1) {
        if (g_insp_cursor == None)
            g_insp_cursor = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        g_insp_dragging = True;
        g_insp_drag_x = ev->xbutton.x_root;
        XtVaGetValues(g_insp_form, XmNwidth, &g_insp_drag_w, nullptr);
        g_insp_last_w = g_insp_drag_w;
        if (parent) {
            XtVaGetValues(parent, XmNresizePolicy, &g_insp_saved_rp, nullptr);
            XtVaSetValues(parent, XmNresizePolicy, XmRESIZE_NONE, nullptr);
        }
        XGrabPointer(dpy, XtWindow(w), False,
                     ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None,
                     g_insp_cursor, ev->xbutton.time);
    } else if (ev->type == MotionNotify && g_insp_dragging) {
        XEvent next;
        while (XCheckTypedWindowEvent(dpy, XtWindow(w), MotionNotify, &next)) {
            *ev = next;
        }
        int nw = (int)g_insp_drag_w - (ev->xmotion.x_root - g_insp_drag_x);
        if (nw < 220) nw = 220;
        if (nw > 580) nw = 580;
        if ((Dimension)nw != g_insp_last_w) {
            g_insp_last_w = (Dimension)nw;
            XtVaSetValues(g_insp_form, XmNwidth, (Dimension)nw, nullptr);
            XFlush(dpy);
        }
    } else if (ev->type == ButtonRelease && ev->xbutton.button == Button1) {
        if (g_insp_dragging) {
            g_insp_dragging = False;
            XUngrabPointer(dpy, ev->xbutton.time);
            if (parent)
                XtVaSetValues(parent, XmNresizePolicy, g_insp_saved_rp, nullptr);
            if (g_insp_cal) {
                if (g_insp_cal->view->glance == weekGlance ||
                    g_insp_cal->view->glance == workweekGlance)
                    paint_weekview(g_insp_cal, nullptr);
                else if (g_insp_cal->view->glance == dayGlance)
                    paint_dayview(g_insp_cal, False, nullptr, False);
                else if (g_insp_cal->view->glance == monthGlance)
                    prepare_to_paint_monthview(g_insp_cal, nullptr);
            }
        }
    }
}
static Widget g_insp_summary_tf = nullptr;
static Widget g_insp_date_tf = nullptr;
static Widget g_insp_start_tf = nullptr;
static Widget g_insp_end_tf = nullptr;
static Widget g_insp_cat_btns[DTCM_CAT_COUNT] = { nullptr };
static Widget g_insp_save_btn = nullptr;
static Widget g_insp_del_btn = nullptr;
static Widget g_insp_status_lbl = nullptr;

static Boolean g_insp_visible = False;
static Boolean g_insp_edit_mode = False;
static Tick g_orig_start = 0;
static Tick g_orig_end = 0;
static int g_orig_show_time = 1;
static char g_orig_summary[2048] = "";
static char g_orig_location[512] = "";
static char g_orig_desc[1024] = "";
static DtcmCategory g_insp_cat = DTCM_CAT_NONE;

static void
insp_repaint_active(Calendar *c)
{
    dtcm_repaint_current_view(c);
}

static void
insp_set_status(const char *msg)
{
    if (!g_insp_status_lbl)
        return;
    XmString s = XmStringCreateLocalized((char *)(msg ? msg : ""));
    XtVaSetValues(g_insp_status_lbl, XmNlabelString, s, nullptr);
    XmStringFree(s);
}

static int
insp_parse_date_time(const char *date_s, const char *time_s, Tick *out_tick)
{
    int y = 0, m = 0, d = 0, hh = 0, mm = 0;
    if (!date_s || sscanf(date_s, "%d-%d-%d", &y, &m, &d) != 3)
        return -1;
    if (y < 1970 || y > 2037 || m < 1 || m > 12 || d < 1 || d > 31)
        return -1;
    if (!time_s || sscanf(time_s, "%d:%d", &hh, &mm) != 2)
        return -1;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59)
        return -1;
    struct tm t;
    memset(&t, 0, sizeof(t));
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = hh;
    t.tm_min = mm;
    t.tm_sec = 0;
    t.tm_isdst = -1;
    time_t res = mktime(&t);
    if (res == (time_t)-1)
        return -1;
    *out_tick = (Tick)res;
    return 0;
}

static CSA_entry_handle
insp_find_csa_entry(Calendar *c, Tick start_t, const char *summary,
                    CSA_entry_handle **out_list, Boolean *out_recurring)
{
    if (out_recurring) *out_recurring = False;
    if (!c || c->cal_handle == 0 || !out_list)
        return 0;
    *out_list = nullptr;
    Tick day_start = lowerbound(start_t);
    Tick day_end = next_ndays(day_start, 1) - 1;

    CSA_attribute *range_attrs = nullptr;
    CSA_enum *ops = nullptr;
    int rcount = 0;
    CSA_uint32 n_entries = 0;
    CSA_entry_handle *list = nullptr;

    setup_range(&range_attrs, &ops, &rcount, day_start, day_end, CSA_TYPE_EVENT,
                0, B_FALSE, c->general->version);
    CSA_return_code stat = csa_list_entries(c->cal_handle, rcount, range_attrs,
                                            ops, &n_entries, &list, nullptr);
    free_range(&range_attrs, &ops, rcount);
    if (stat != CSA_SUCCESS || !list || n_entries == 0) {
        if (list) csa_free(list);
        return 0;
    }

    CSA_entry_handle found = 0;
    Dtcm_appointment *appt = allocate_appt_struct(appt_read,
                                                  c->general->version,
                                                  CSA_ENTRY_ATTR_START_DATE_I,
                                                  CSA_ENTRY_ATTR_SUMMARY_I,
                                                  CSA_X_DT_ENTRY_ATTR_REPEAT_TYPE_I,
                                                  CSA_ENTRY_ATTR_RECURRENCE_RULE_I,
                                                  nullptr);
    for (CSA_uint32 i = 0; i < n_entries; i++) {
        if (query_appt_struct(c->cal_handle, list[i], appt) == CSA_SUCCESS) {
            Tick st = 0;
            if (appt->time && appt->time->value && appt->time->value->item.date_time_value)
                _csa_iso8601_to_tick(appt->time->value->item.date_time_value, &st);
            const char *sum = (appt->what && appt->what->value && appt->what->value->item.string_value)
                              ? appt->what->value->item.string_value : "";
            if (st == start_t && strcmp(sum, summary ? summary : "") == 0) {
                found = list[i];
                if (out_recurring &&
                    ((appt->repeat_type && appt->repeat_type->value &&
                      appt->repeat_type->value->item.sint32_value != CSA_X_DT_REPEAT_ONETIME) ||
                     (appt->recurrence_rule && appt->recurrence_rule->value &&
                      appt->recurrence_rule->value->item.string_value &&
                      appt->recurrence_rule->value->item.string_value[0]))) {
                    *out_recurring = True;
                }
                break;
            }
        }
    }
    free_appt_struct(&appt);
    if (!found) {
        csa_free(list);
        return 0;
    }
    *out_list = list;
    return found;
}

static void
insp_cat_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call_data;
    if (!cbs || !cbs->set)
        return;
    g_insp_cat = (DtcmCategory)(intptr_t)cd;
}

static void
insp_close_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    dtcm_inspector_close(g_insp_cal);
}

static void
insp_full_editor_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    if (!g_insp_cal) return;
    Tick st = g_orig_start ? g_orig_start : next_nhours(lowerbound(g_insp_cal->view->date), 9);
    Tick en = (g_orig_end > st) ? g_orig_end : st + 3600;
    show_editor(g_insp_cal, st, en, g_orig_show_time ? False : True);
    if (g_insp_edit_mode && g_orig_summary[0]) {
        editor_select_appt(g_insp_cal, g_orig_start, g_orig_summary);
    }
}

typedef struct {
    Calendar *c;
    CSA_entry_handle target;
    CSA_entry_handle *list;
    Tick new_start;
    Tick new_end;
    char final_sum[2048];
    Boolean is_delete;
    Boolean handled;
} InspRecurCtx;

static void
insp_commit_edit(Calendar *c, CSA_entry_handle target, CSA_entry_handle *list,
                 CSA_enum scope, Tick new_start, Tick new_end,
                 const char *final_sum)
{
    char start_iso[BUFSIZ], end_iso[BUFSIZ];
    _csa_tick_to_iso8601(new_start, start_iso);
    _csa_tick_to_iso8601(new_end, end_iso);

    CSA_attribute_value vals[3];
    CSA_attribute attrs[3];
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

    vals[2].type = CSA_VALUE_STRING;
    vals[2].item.string_value = (char *)final_sum;
    attrs[2].name = CSA_ENTRY_ATTR_SUMMARY;
    attrs[2].value = &vals[2];

    CSA_entry_handle updated = 0;
    CSA_return_code stat = csa_update_entry_attributes(c->cal_handle, target, scope,
                                       CSA_FALSE, 3, attrs, &updated, nullptr);
    if (updated) csa_free((CSA_buffer)(uintptr_t)updated);
    if (list) csa_free(list);

    if (stat == CSA_SUCCESS) {
        if (scope == CSA_SCOPE_ONE) {
            dtcm_undo_push_edit(g_orig_start, g_orig_end,
                                new_start, new_end,
                                g_orig_show_time, g_orig_summary, final_sum);
        }
        g_orig_start = new_start;
        g_orig_end = new_end;
        snprintf(g_orig_summary, sizeof(g_orig_summary), "%s", final_sum);
        dtcm_selected_appt_set(-1, new_start, new_end, g_orig_show_time, final_sum);
        dtcm_after_mutation(c);
        insp_set_status("Saved.");
        if (c->message_text)
            set_message(c->message_text, "Event saved.");
    } else {
        insp_set_status("Could not save event.");
    }
}

static void
insp_commit_delete(Calendar *c, CSA_entry_handle target, CSA_entry_handle *list,
                   CSA_enum scope)
{
    CSA_return_code stat = csa_delete_entry(c->cal_handle, target, scope, nullptr);
    if (list) csa_free(list);
    if (stat == CSA_SUCCESS) {
        if (scope == CSA_SCOPE_ONE) {
            dtcm_undo_push_delete(g_orig_start, g_orig_end,
                                  g_orig_show_time, g_orig_summary);
        }
        dtcm_selected_appt_clear();
        dtcm_after_mutation(c);
        if (c->message_text)
            set_message(c->message_text,
                        scope == CSA_SCOPE_ALL
                        ? "All occurrences deleted."
                        : "Event deleted (Ctrl+Z to undo).");
        dtcm_inspector_close(c);
    } else {
        insp_set_status("Delete failed.");
    }
}

static void
insp_recur_destroy_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)call_data;
    InspRecurCtx *ctx = (InspRecurCtx *)cd;
    if (!ctx) return;
    if (!ctx->handled && ctx->list)
        csa_free(ctx->list);
    free(ctx);
}

static void
insp_recur_response_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    InspRecurCtx *ctx = (InspRecurCtx *)cd;
    XmAnyCallbackStruct *cbs = (XmAnyCallbackStruct *)call_data;
    if (ctx && !ctx->handled && cbs) {
        ctx->handled = True;
        if (cbs->reason == XmCR_OK) {
            if (ctx->is_delete)
                insp_commit_delete(ctx->c, ctx->target, ctx->list, CSA_SCOPE_ONE);
            else
                insp_commit_edit(ctx->c, ctx->target, ctx->list, CSA_SCOPE_ONE,
                                 ctx->new_start, ctx->new_end, ctx->final_sum);
        } else if (cbs->reason == XmCR_HELP) {
            if (ctx->is_delete)
                insp_commit_delete(ctx->c, ctx->target, ctx->list, CSA_SCOPE_ALL);
            else
                insp_commit_edit(ctx->c, ctx->target, ctx->list, CSA_SCOPE_ALL,
                                 ctx->new_start, ctx->new_end, ctx->final_sum);
        } else {
            if (ctx->list) csa_free(ctx->list);
        }
        ctx->list = nullptr;
    }
    XtDestroyWidget(XtParent(w));
}

static void
insp_prompt_recurring(Calendar *c, CSA_entry_handle target, CSA_entry_handle *list,
                      Tick new_start, Tick new_end, const char *final_sum,
                      Boolean is_delete)
{
    InspRecurCtx *ctx = (InspRecurCtx *)calloc(1, sizeof(InspRecurCtx));
    if (!ctx) {
        if (list) csa_free(list);
        return;
    }
    ctx->c = c;
    ctx->target = target;
    ctx->list = list;
    ctx->new_start = new_start;
    ctx->new_end = new_end;
    if (final_sum)
        snprintf(ctx->final_sum, sizeof(ctx->final_sum), "%s", final_sum);
    ctx->is_delete = is_delete;

    XmString msg = XmStringCreateLocalized(
        is_delete
        ? "This is a recurring appointment.\nDelete only this occurrence or all occurrences?"
        : "This is a recurring appointment.\nApply changes to only this occurrence or all occurrences?");
    XmString ok_lbl = XmStringCreateLocalized("This Occurrence");
    XmString all_lbl = XmStringCreateLocalized("All Occurrences");
    XmString cancel_lbl = XmStringCreateLocalized("Cancel");
    XmString title = XmStringCreateLocalized(
        is_delete ? "Delete Recurring Appointment" : "Edit Recurring Appointment");
    Widget dlg = XmCreateQuestionDialog(c->frame, "inspRecurDlg", nullptr, 0);
    XtVaSetValues(dlg,
        XmNdialogTitle, title,
        XmNmessageString, msg,
        XmNokLabelString, ok_lbl,
        XmNhelpLabelString, all_lbl,
        XmNcancelLabelString, cancel_lbl,
        XmNdialogStyle, XmDIALOG_PRIMARY_APPLICATION_MODAL,
        nullptr);
    XtAddCallback(dlg, XmNokCallback, insp_recur_response_cb, ctx);
    XtAddCallback(dlg, XmNhelpCallback, insp_recur_response_cb, ctx);
    XtAddCallback(dlg, XmNcancelCallback, insp_recur_response_cb, ctx);
    XtAddCallback(dlg, XmNdestroyCallback, insp_recur_destroy_cb, ctx);
    XtVaSetValues(XtParent(dlg), XmNdeleteResponse, XmDESTROY, nullptr);
    XmStringFree(msg);
    XmStringFree(ok_lbl);
    XmStringFree(all_lbl);
    XmStringFree(cancel_lbl);
    XmStringFree(title);
    XtManageChild(dlg);
}

static void
insp_save_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    Calendar *c = g_insp_cal;
    if (!c || c->cal_handle == 0)
        return;
    if (!dtcm_calendar_is_writable(c)) {
        insp_set_status("Read-only calendar.");
        return;
    }

    char *raw_sum = XmTextFieldGetString(g_insp_summary_tf);
    char *date_s  = XmTextFieldGetString(g_insp_date_tf);
    char *start_s = XmTextFieldGetString(g_insp_start_tf);
    char *end_s   = XmTextFieldGetString(g_insp_end_tf);

    Tick new_start = 0, new_end = 0;
    if (insp_parse_date_time(date_s, start_s, &new_start) != 0 ||
        insp_parse_date_time(date_s, end_s, &new_end) != 0) {
        insp_set_status("Invalid date/time (use YYYY-MM-DD and HH:MM).");
        XtFree(raw_sum); XtFree(date_s); XtFree(start_s); XtFree(end_s);
        return;
    }
    if (new_end <= new_start)
        new_end = new_start + 15 * 60;

    char final_sum[2048];
    const char *trimmed = raw_sum ? raw_sum : "";
    while (*trimmed == ' ') trimmed++;
    if (!trimmed[0]) trimmed = "Untitled Event";

    DtcmIcsEvent ev;
    memset(&ev, 0, sizeof(ev));
    snprintf(ev.summary, sizeof(ev.summary), "%s", trimmed);
    snprintf(ev.location, sizeof(ev.location), "%s", g_orig_location);
    if (g_insp_cat != DTCM_CAT_NONE)
        snprintf(ev.category, sizeof(ev.category), "%s", dtcm_category_name(g_insp_cat));
    snprintf(ev.description, sizeof(ev.description), "%s", g_orig_desc);
    dtcm_ics_compose_what(&ev, final_sum, sizeof(final_sum));

    XtFree(raw_sum); XtFree(date_s); XtFree(start_s); XtFree(end_s);

    if (g_insp_edit_mode) {
        CSA_entry_handle *list = nullptr;
        Boolean is_recurring = False;
        CSA_entry_handle target = insp_find_csa_entry(c, g_orig_start, g_orig_summary,
                                                      &list, &is_recurring);
        if (target == 0) {
            insp_set_status("Event not found.");
            return;
        }
        if (is_recurring) {
            insp_prompt_recurring(c, target, list, new_start, new_end, final_sum, False);
            return;
        }
        insp_commit_edit(c, target, list, CSA_SCOPE_ONE, new_start, new_end, final_sum);
        return;
    }

    char start_iso[BUFSIZ], end_iso[BUFSIZ];
    _csa_tick_to_iso8601(new_start, start_iso);
    _csa_tick_to_iso8601(new_end, end_iso);

    CSA_attribute_value vals[5];
    CSA_attribute attrs[5];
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

    vals[2].type = CSA_VALUE_STRING;
    vals[2].item.string_value = final_sum;
    attrs[2].name = CSA_ENTRY_ATTR_SUMMARY;
    attrs[2].value = &vals[2];

    vals[3].type = CSA_VALUE_UINT32;
    vals[3].item.uint32_value = CSA_TYPE_EVENT;
    attrs[3].name = CSA_ENTRY_ATTR_TYPE;
    attrs[3].value = &vals[3];

    vals[4].type = CSA_VALUE_SINT32;
    vals[4].item.sint32_value = 1;
    attrs[4].name = CSA_X_DT_ENTRY_ATTR_SHOWTIME;
    attrs[4].value = &vals[4];

    CSA_entry_handle added = 0;
    CSA_return_code stat = csa_add_entry(c->cal_handle, 5, attrs, &added, nullptr);
    if (added) csa_free((CSA_buffer)(uintptr_t)added);
    if (stat == CSA_SUCCESS) {
        dtcm_undo_push_add(new_start, new_end, 1, final_sum);
        g_insp_edit_mode = True;
        g_orig_start = new_start;
        g_orig_end = new_end;
        g_orig_show_time = 1;
        snprintf(g_orig_summary, sizeof(g_orig_summary), "%s", final_sum);
        if (g_insp_del_btn) XtSetSensitive(g_insp_del_btn, True);
        XmString hdr = XmStringCreateLocalized("Event Inspector");
        XtVaSetValues(g_insp_title_lbl, XmNlabelString, hdr, nullptr);
        XmStringFree(hdr);
        dtcm_selected_appt_set(-1, new_start, new_end, 1, final_sum);
        dtcm_after_mutation(c);
        insp_set_status("Saved.");
        if (c->message_text)
            set_message(c->message_text, "Event saved.");
    } else {
        insp_set_status("Could not save event.");
    }
}

static void
insp_delete_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    Calendar *c = g_insp_cal;
    if (!c || c->cal_handle == 0 || !g_insp_edit_mode)
        return;
    if (!dtcm_calendar_is_writable(c)) {
        insp_set_status("Read-only calendar.");
        return;
    }

    CSA_entry_handle *list = nullptr;
    Boolean is_recurring = False;
    CSA_entry_handle target = insp_find_csa_entry(c, g_orig_start, g_orig_summary,
                                                  &list, &is_recurring);
    if (target == 0) {
        insp_set_status("Event not found.");
        return;
    }
    if (is_recurring) {
        insp_prompt_recurring(c, target, list, 0, 0, nullptr, True);
        return;
    }
    insp_commit_delete(c, target, list, CSA_SCOPE_ONE);
}

static void
insp_key_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cd; (void)cont;
    if (ev && ev->type == KeyPress) {
        KeySym ks = XLookupKeysym(&ev->xkey, 0);
        if (ks == XK_Escape) {
            dtcm_inspector_close(g_insp_cal);
            if (g_insp_cal && g_insp_cal->canvas)
                XmProcessTraversal(g_insp_cal->canvas, XmTRAVERSE_CURRENT);
        }
    }
}

static void
ensure_inspector_widget(Calendar *c)
{
    if (g_insp_form || !c || !c->form)
        return;
    g_insp_cal = c;

    /* Compute DPI/font-aware initial width so labels & fields never clip */
    Dimension insp_w = 270;
    {
        XmFontList fl = nullptr;
        if (c->message_text)
            XtVaGetValues(c->message_text, XmNfontList, &fl, nullptr);
        if (!fl && c->form)
            XtVaGetValues(c->form, XmNlabelFontList, &fl, nullptr);
        if (fl) {
            XmString s_date = XmStringCreateLocalized("2026-12-01  11:30  13:30");
            XmString s_full = XmStringCreateLocalized("Full Editor...");
            Dimension dw = XmStringWidth(fl, s_date);
            Dimension fw = XmStringWidth(fl, s_full);
            XmStringFree(s_date);
            XmStringFree(s_full);
            Dimension need = (Dimension)(dw + 80);
            if (fw + 120 > need) need = (Dimension)(fw + 120);
            if (need > insp_w) insp_w = need;
            if (insp_w > 480) insp_w = 480;
        }
    }

    g_insp_form = XtVaCreateWidget("inspectorDrawer",
        xmFormWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, c->toolbar,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, c->message_text,
        XmNbottomOffset, 4,
        XmNrightAttachment, XmATTACH_FORM,
        XmNrightOffset, 4,
        XmNleftAttachment, XmATTACH_NONE,
        XmNwidth, insp_w,
        XmNresizable, True,
        XmNresizePolicy, XmRESIZE_NONE,
        XmNshadowThickness, 1,
        XmNshadowType, XmSHADOW_ETCHED_IN,
        XmNmarginWidth, 12,
        XmNmarginHeight, 10,
        nullptr);

    g_insp_sash = XtVaCreateWidget("inspectorDrawerSash",
        xmDrawingAreaWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, c->toolbar,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, c->message_text,
        XmNbottomOffset, 4,
        XmNrightAttachment, XmATTACH_WIDGET,
        XmNrightWidget, g_insp_form,
        XmNleftAttachment, XmATTACH_NONE,
        XmNwidth, 10,
        XmNmarginWidth, 0,
        XmNmarginHeight, 0,
        XmNtraversalOn, False,
        nullptr);
    XtAddCallback(g_insp_sash, XmNexposeCallback, insp_sash_expose_cb, nullptr);
    XtAddEventHandler(g_insp_sash,
        EnterWindowMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask,
        False, insp_sash_event_cb, nullptr);

    XmString close_s = XmStringCreateLocalized("x");
    Widget close_btn = XtVaCreateManagedWidget("inspCloseBtn",
        xmPushButtonWidgetClass, g_insp_form,
        XmNlabelString, close_s,
        XmNtopAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        XmNmarginWidth, 6,
        XmNmarginHeight, 1,
        nullptr);
    XmStringFree(close_s);
    XtAddCallback(close_btn, XmNactivateCallback, insp_close_cb, nullptr);

    XmString hdr_s = XmStringCreateLocalized("Event Inspector");
    g_insp_title_lbl = XtVaCreateManagedWidget("inspTitle",
        xmLabelGadgetClass, g_insp_form,
        XmNlabelString, hdr_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_FORM,
        XmNtopOffset, 3,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_WIDGET,
        XmNrightWidget, close_btn,
        XmNrightOffset, 4,
        nullptr);
    XmStringFree(hdr_s);

    Widget sep = XtVaCreateManagedWidget("inspSep",
        xmSeparatorWidgetClass, g_insp_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, close_btn,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString sl_s = XmStringCreateLocalized("Title:");
    Widget sl = XtVaCreateManagedWidget("inspSumLbl",
        xmLabelGadgetClass, g_insp_form,
        XmNlabelString, sl_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, sep,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(sl_s);

    g_insp_summary_tf = XtVaCreateManagedWidget("inspSumTf",
        xmTextFieldWidgetClass, g_insp_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, sl,
        XmNtopOffset, 3,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString dl_s = XmStringCreateLocalized("Date:");
    Widget dl = XtVaCreateManagedWidget("inspDateLbl",
        xmLabelGadgetClass, g_insp_form,
        XmNlabelString, dl_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, g_insp_summary_tf,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(dl_s);

    g_insp_date_tf = XtVaCreateManagedWidget("inspDateTf",
        xmTextFieldWidgetClass, g_insp_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, dl,
        XmNtopOffset, 3,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    Widget time_form = XtVaCreateManagedWidget("inspTimeForm",
        xmFormWidgetClass, g_insp_form,
        XmNfractionBase, 100,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, g_insp_date_tf,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString stl_s = XmStringCreateLocalized("Start:");
    Widget stl = XtVaCreateManagedWidget("inspStartLbl",
        xmLabelGadgetClass, time_form,
        XmNlabelString, stl_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_POSITION,
        XmNrightPosition, 48,
        nullptr);
    XmStringFree(stl_s);

    XmString enl_s = XmStringCreateLocalized("End:");
    Widget enl = XtVaCreateManagedWidget("inspEndLbl",
        xmLabelGadgetClass, time_form,
        XmNlabelString, enl_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_POSITION,
        XmNleftPosition, 52,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(enl_s);

    g_insp_start_tf = XtVaCreateManagedWidget("inspStartTf",
        xmTextFieldWidgetClass, time_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, stl,
        XmNtopOffset, 3,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_POSITION,
        XmNrightPosition, 48,
        nullptr);

    g_insp_end_tf = XtVaCreateManagedWidget("inspEndTf",
        xmTextFieldWidgetClass, time_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, enl,
        XmNtopOffset, 3,
        XmNleftAttachment, XmATTACH_POSITION,
        XmNleftPosition, 52,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString cl_s = XmStringCreateLocalized("Category:");
    Widget cl = XtVaCreateManagedWidget("inspCatLbl",
        xmLabelGadgetClass, g_insp_form,
        XmNlabelString, cl_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, time_form,
        XmNtopOffset, 10,
        XmNleftAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(cl_s);

    Widget cat_rc = XtVaCreateManagedWidget("inspCatRc",
        xmRowColumnWidgetClass, g_insp_form,
        XmNorientation, XmVERTICAL,
        XmNradioBehavior, True,
        XmNspacing, 2,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, cl,
        XmNtopOffset, 4,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    static const char *cat_labels[DTCM_CAT_COUNT] = {
        "None", "Work", "Personal", "Important", "Travel"
    };
    for (int i = 0; i < DTCM_CAT_COUNT; i++) {
        XmString cs = XmStringCreateLocalized((char *)cat_labels[i]);
        g_insp_cat_btns[i] = XtVaCreateManagedWidget("inspCatBtn",
            xmToggleButtonWidgetClass, cat_rc,
            XmNlabelString, cs,
            XmNset, i == 0 ? True : False,
            XmNalignment, XmALIGNMENT_BEGINNING,
            nullptr);
        XtAddCallback(g_insp_cat_btns[i], XmNvalueChangedCallback,
                      insp_cat_cb, (XtPointer)(intptr_t)i);
        XmStringFree(cs);
    }

    Widget btn_form = XtVaCreateManagedWidget("inspBtnForm",
        xmFormWidgetClass, g_insp_form,
        XmNfractionBase, 100,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, cat_rc,
        XmNtopOffset, 12,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString save_s = XmStringCreateLocalized("Save");
    g_insp_save_btn = XtVaCreateManagedWidget("inspSaveBtn",
        xmPushButtonWidgetClass, btn_form,
        XmNlabelString, save_s,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_POSITION,
        XmNrightPosition, 48,
        nullptr);
    XmStringFree(save_s);
    XtAddCallback(g_insp_save_btn, XmNactivateCallback, insp_save_cb, nullptr);

    XmString del_s = XmStringCreateLocalized("Delete");
    g_insp_del_btn = XtVaCreateManagedWidget("inspDelBtn",
        xmPushButtonWidgetClass, btn_form,
        XmNlabelString, del_s,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_POSITION,
        XmNleftPosition, 52,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(del_s);
    XtAddCallback(g_insp_del_btn, XmNactivateCallback, insp_delete_cb, nullptr);

    XmString full_s = XmStringCreateLocalized("Full Editor...");
    Widget full_btn = XtVaCreateManagedWidget("inspFullBtn",
        xmPushButtonWidgetClass, g_insp_form,
        XmNlabelString, full_s,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, btn_form,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(full_s);
    XtAddCallback(full_btn, XmNactivateCallback, insp_full_editor_cb, nullptr);

    XmString st_s = XmStringCreateLocalized("");
    g_insp_status_lbl = XtVaCreateManagedWidget("inspStatus",
        xmLabelGadgetClass, g_insp_form,
        XmNlabelString, st_s,
        XmNalignment, XmALIGNMENT_BEGINNING,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, full_btn,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(st_s);

    XtAddEventHandler(g_insp_form, KeyPressMask, False, insp_key_cb, nullptr);
    XtAddEventHandler(g_insp_summary_tf, KeyPressMask, False, insp_key_cb, nullptr);
    XtAddEventHandler(g_insp_date_tf, KeyPressMask, False, insp_key_cb, nullptr);
    XtAddEventHandler(g_insp_start_tf, KeyPressMask, False, insp_key_cb, nullptr);
    XtAddEventHandler(g_insp_end_tf, KeyPressMask, False, insp_key_cb, nullptr);
    for (int i = 0; i < DTCM_CAT_COUNT; i++) {
        if (g_insp_cat_btns[i])
            XtAddEventHandler(g_insp_cat_btns[i], KeyPressMask, False, insp_key_cb, nullptr);
    }
    if (g_insp_save_btn)
        XtAddEventHandler(g_insp_save_btn, KeyPressMask, False, insp_key_cb, nullptr);
    if (g_insp_del_btn)
        XtAddEventHandler(g_insp_del_btn, KeyPressMask, False, insp_key_cb, nullptr);
}

static void
insp_show_drawer(Calendar *c)
{
    ensure_inspector_widget(c);
    if (!g_insp_form)
        return;
    Widget anchor = g_insp_sash ? g_insp_sash : g_insp_form;
    if (!g_insp_visible) {
        XtManageChild(g_insp_form);
        if (g_insp_sash) XtManageChild(g_insp_sash);
        XtVaSetValues(c->canvas,
            XmNrightAttachment, XmATTACH_WIDGET,
            XmNrightWidget, anchor,
            XmNrightOffset, 0,
            nullptr);
        dtcm_agenda_set_right_widget(anchor);
        dtcm_year_set_right_widget(c, anchor);
        g_insp_visible = True;
        dtcm_relayout_top_bars(c);
        insp_repaint_active(c);
    }
}

static void
insp_populate_fields(Tick start_t, Tick end_t, const char *summary, Boolean edit_mode)
{
    g_insp_edit_mode = edit_mode;
    g_orig_start = start_t;
    g_orig_end = (end_t > start_t) ? end_t : start_t + 3600;
    if (summary != g_orig_summary)
        snprintf(g_orig_summary, sizeof(g_orig_summary), "%s", summary ? summary : "");

    char clean_sum[512] = "";
    char cat_buf[64] = "";
    g_orig_location[0] = '\0';
    g_orig_desc[0] = '\0';
    dtcm_ics_decompose_what_ex(summary ? summary : "",
                               clean_sum, sizeof(clean_sum),
                               g_orig_location, sizeof(g_orig_location),
                               cat_buf, sizeof(cat_buf),
                               g_orig_desc, sizeof(g_orig_desc));
    DtcmCategory cat = dtcm_category_from_name(cat_buf);
    g_insp_cat = cat;

    XmString hdr = XmStringCreateLocalized(edit_mode ? "Event Inspector" : "New Event");
    XtVaSetValues(g_insp_title_lbl, XmNlabelString, hdr, nullptr);
    XmStringFree(hdr);

    XmTextFieldSetString(g_insp_summary_tf, clean_sum);

    time_t st = (time_t)start_t;
    time_t en = (time_t)g_orig_end;
    struct tm stm, etm;
    char dbuf[32] = "", sbuf[16] = "", ebuf[16] = "";
    if (localtime_r(&st, &stm)) {
        snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d",
                 stm.tm_year + 1900, stm.tm_mon + 1, stm.tm_mday);
        snprintf(sbuf, sizeof(sbuf), "%02d:%02d", stm.tm_hour, stm.tm_min);
    }
    if (localtime_r(&en, &etm)) {
        snprintf(ebuf, sizeof(ebuf), "%02d:%02d", etm.tm_hour, etm.tm_min);
    }
    XmTextFieldSetString(g_insp_date_tf, dbuf);
    XmTextFieldSetString(g_insp_start_tf, sbuf);
    XmTextFieldSetString(g_insp_end_tf, ebuf);

    Boolean writable = dtcm_calendar_is_writable(g_insp_cal);
    for (int i = 0; i < DTCM_CAT_COUNT; i++) {
        if (g_insp_cat_btns[i]) {
            XmToggleButtonSetState(g_insp_cat_btns[i], (i == (int)cat) ? True : False, False);
            XtSetSensitive(g_insp_cat_btns[i], writable);
        }
    }
    if (g_insp_summary_tf) XtVaSetValues(g_insp_summary_tf, XmNeditable, writable, nullptr);
    if (g_insp_date_tf) XtVaSetValues(g_insp_date_tf, XmNeditable, writable, nullptr);
    if (g_insp_start_tf) XtVaSetValues(g_insp_start_tf, XmNeditable, writable, nullptr);
    if (g_insp_end_tf) XtVaSetValues(g_insp_end_tf, XmNeditable, writable, nullptr);
    if (g_insp_save_btn)
        XtSetSensitive(g_insp_save_btn, writable);
    if (g_insp_del_btn)
        XtSetSensitive(g_insp_del_btn, (edit_mode && writable) ? True : False);
    insp_set_status(writable ? "" : "Read-only calendar.");
}

void
dtcm_inspector_open_new(Calendar *c, Tick start_tick, Tick end_tick)
{
    if (!c) return;
    g_insp_cal = c;
    g_orig_show_time = 1;
    insp_show_drawer(c);
    insp_populate_fields(start_tick, end_tick, "", False);
    if (g_insp_summary_tf)
        XmProcessTraversal(g_insp_summary_tf, XmTRAVERSE_CURRENT);
}

void
dtcm_inspector_open_event(Calendar *c, int cache_idx)
{
    if (!c || !c->paint_cache || cache_idx < 0 || cache_idx >= c->paint_cache_size)
        return;
    g_insp_cal = c;
    Paint_cache *pc = &c->paint_cache[cache_idx];
    g_orig_show_time = pc->show_time;
    insp_show_drawer(c);
    insp_populate_fields(pc->start_time, pc->end_time,
                         pc->summary ? pc->summary : "", True);
    if (g_insp_summary_tf)
        XmProcessTraversal(g_insp_summary_tf, XmTRAVERSE_CURRENT);
}

void
dtcm_inspector_notify_rescheduled(Calendar *c, Tick old_start,
                                  Tick new_start, Tick new_end,
                                  const char *summary)
{
    dtcm_inspector_notify_reverted(c, old_start, summary,
                                   new_start, new_end, summary);
}

void
dtcm_inspector_notify_reverted(Calendar *c, Tick prev_start,
                               const char *prev_summary,
                               Tick new_start, Tick new_end,
                               const char *new_summary)
{
    (void)c;
    if (!g_insp_visible || !g_insp_edit_mode)
        return;
    if (g_orig_start == prev_start &&
        strcmp(g_orig_summary, prev_summary ? prev_summary : "") == 0) {
        insp_populate_fields(new_start, new_end, new_summary ? new_summary : "", True);
    }
}

void
dtcm_inspector_close(Calendar *c)
{
    if (!g_insp_visible || !g_insp_form)
        return;
    if (!c) c = g_insp_cal;
    if (c && c->canvas) {
        XtVaSetValues(c->canvas,
            XmNrightAttachment, XmATTACH_FORM,
            XmNrightOffset, 0,
            nullptr);
    }
    dtcm_agenda_set_right_widget(nullptr);
    if (c) dtcm_year_set_right_widget(c, nullptr);
    if (g_insp_sash) XtUnmanageChild(g_insp_sash);
    XtUnmanageChild(g_insp_form);
    g_insp_visible = False;
    if (c) insp_repaint_active(c);
}

Boolean
dtcm_inspector_is_visible(void)
{
    return g_insp_visible;
}

Boolean
dtcm_inspector_is_new_mode(void)
{
    return (g_insp_visible && !g_insp_edit_mode) ? True : False;
}

Widget
dtcm_inspector_widget(void)
{
    return g_insp_visible ? (g_insp_sash ? g_insp_sash : g_insp_form) : nullptr;
}

void
dtcm_inspector_set_top_widget(Widget top_w)
{
    if (!top_w) return;
    if (g_insp_form) {
        XtVaSetValues(g_insp_form,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, top_w,
            XmNtopOffset, 4,
            nullptr);
    }
    if (g_insp_sash) {
        XtVaSetValues(g_insp_sash,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, top_w,
            XmNtopOffset, 4,
            nullptr);
    }
}
