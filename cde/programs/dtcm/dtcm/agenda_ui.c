/*
 * CDE - Common Desktop Environment
 *
 * Inline Quick-Filter bar (search + category chips) and 5th main view
 * (Agenda / Upcoming Schedule) for Calendar Manager (dtcm).
 */

#include <EUSCompat.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <X11/keysym.h>
#include <Xm/Xm.h>
#include <Xm/Form.h>
#include <Xm/LabelG.h>
#include <Xm/List.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/TextF.h>
#include <Xm/ToggleB.h>
#include <Xm/ToggleBG.h>

#include "agenda_ui.h"
#include "calendar.h"
#include "context_menu.h"
#include "toolbar.h"
#include "dayglance.h"
#include "editor.h"
#include "ics_io.h"
#include "inspector_drawer.h"
#include "misc.h"
#include "monthglance.h"
#include "overlay_store.h"
#include "overlay_ui.h"
#include "ux_helpers.h"
#include "weekglance.h"
#include "yearglance.h"

static Calendar *g_cal = nullptr;
static Widget g_filter_form = nullptr;
static Widget g_filter_text = nullptr;
static Widget g_filter_cat_btns[DTCM_CAT_COUNT] = { nullptr };
static char g_query[256] = "";
static int g_cat_filter = -1; /* -1 = All, 1..4 = specific DtcmCategory */
static Boolean g_filter_visible = False;

/* Agenda view widgets (occupies canvas slot when glance == agendaGlance) */
static Widget g_agenda_form = nullptr;
static Widget g_agenda_list = nullptr;
static Widget g_agenda_range_btns[3] = { nullptr };
static Widget g_agenda_left_widget = nullptr;
static Widget g_agenda_right_widget = nullptr;
static int g_agenda_days = 30;

typedef struct {
    Tick start_time;
    Tick end_time;
    int show_time;
    int is_overlay;
    unsigned int has_repeat    : 1;
    unsigned int has_alarm     : 1;
    unsigned int is_private    : 1;
    unsigned int is_tentative  : 1;
    unsigned int has_attendees : 1;
    char source_name[128];
    char summary[1024];
} AgendaRow;

static AgendaRow *g_rows = nullptr;
static int g_row_count = 0;
static int g_row_cap = 0;

/* Maps 0-based XmList item index -> index in g_rows, or -1 for group header/empty rows */
static int *g_item_to_row = nullptr;
static int g_item_count = 0;
static int g_item_cap = 0;

static void
agenda_item_map_push(int row_idx)
{
    if (g_item_count == g_item_cap) {
        int ncap = g_item_cap ? g_item_cap * 2 : 64;
        int *nm = (int *)realloc(g_item_to_row, (size_t)ncap * sizeof(int));
        if (!nm) return;
        g_item_to_row = nm;
        g_item_cap = ncap;
    }
    g_item_to_row[g_item_count++] = row_idx;
}

static int
ci_contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0])
        return 1;
    if (!hay || !hay[0])
        return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, nlen) == 0)
            return 1;
    }
    return 0;
}

Boolean
dtcm_filter_bar_is_active(void)
{
    return (g_query[0] != '\0' || g_cat_filter > 0) ? True : False;
}

Boolean
dtcm_filter_matches(const char *what)
{
    if (!dtcm_filter_bar_is_active())
        return True;
    char sum[512], loc[256], cat[64];
    dtcm_ics_decompose_what_ex(what ? what : "",
                               sum, sizeof(sum),
                               loc, sizeof(loc),
                               cat, sizeof(cat),
                               nullptr, 0);
    if (g_cat_filter > 0) {
        DtcmCategory c = dtcm_category_from_name(cat);
        if ((int)c != g_cat_filter)
            return False;
    }
    if (g_query[0]) {
        if (!ci_contains(sum, g_query) &&
            !ci_contains(loc, g_query) &&
            !ci_contains(cat, g_query) &&
            !ci_contains(what, g_query))
            return False;
    }
    return True;
}

static void
refresh_current_view(Calendar *c)
{
    if (!c || !c->view)
        return;
    if (c->view->glance == agendaGlance) {
        paint_agendaview(c);
    } else if (c->view->glance == monthGlance) {
        prepare_to_paint_monthview(c, nullptr);
    } else if (c->view->glance == weekGlance || c->view->glance == workweekGlance) {
        paint_weekview(c, nullptr);
    } else if (c->view->glance == dayGlance) {
        paint_dayview(c, True, nullptr, False);
    }
}

static void
filter_text_changed_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    char *s = XmTextFieldGetString(w);
    snprintf(g_query, sizeof(g_query), "%s", s ? s : "");
    if (s) XtFree(s);
    refresh_current_view(g_cal);
}

static void
filter_cat_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)call_data;
    int idx = (int)(intptr_t)cd;
    g_cat_filter = (idx <= 0) ? -1 : idx;
    refresh_current_view(g_cal);
}

static void
filter_close_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    g_query[0] = '\0';
    g_cat_filter = -1;
    if (g_filter_text)
        XmTextFieldSetString(g_filter_text, "");
    dtcm_filter_bar_toggle(g_cal, False);
    refresh_current_view(g_cal);
}

static void
filter_key_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cd; (void)cont;
    if (ev && ev->type == KeyPress) {
        KeySym ks = XLookupKeysym(&ev->xkey, 0);
        if (ks == XK_Escape) {
            filter_close_cb(w, nullptr, nullptr);
            if (g_cal && g_cal->canvas)
                XmProcessTraversal(g_cal->canvas, XmTRAVERSE_CURRENT);
        }
    }
}

void
dtcm_filter_bar_create(Calendar *c)
{
    if (!c || !c->form || g_filter_form)
        return;
    g_cal = c;

    g_filter_form = XtVaCreateWidget("filterBar",
        xmFormWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, c->toolbar,
        XmNtopOffset, 4,
        XmNbottomAttachment, XmATTACH_NONE,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 4,
        XmNrightAttachment, XmATTACH_FORM,
        XmNrightOffset, 4,
        XmNshadowThickness, 1,
        XmNshadowType, XmSHADOW_ETCHED_IN,
        XmNmarginWidth, 8,
        XmNmarginHeight, 6,
        nullptr);

    XmString lbl_s = XmStringCreateLocalized("Filter:");
    Widget lbl = XtVaCreateManagedWidget("filterLbl",
        xmLabelGadgetClass, g_filter_form,
        XmNlabelString, lbl_s,
        XmNleftAttachment, XmATTACH_FORM,
        XmNleftOffset, 4,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        nullptr);
    XmStringFree(lbl_s);

    g_filter_text = XtVaCreateManagedWidget("filterText",
        xmTextFieldWidgetClass, g_filter_form,
        XmNcolumns, 20,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, lbl,
        XmNleftOffset, 6,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        nullptr);
    XtAddCallback(g_filter_text, XmNvalueChangedCallback, filter_text_changed_cb, nullptr);
    XtAddEventHandler(g_filter_text, KeyPressMask, False, filter_key_cb, nullptr);

    Widget cat_rc = XtVaCreateManagedWidget("filterCatRC",
        xmRowColumnWidgetClass, g_filter_form,
        XmNorientation, XmHORIZONTAL,
        XmNradioBehavior, True,
        XmNspacing, 6,
        XmNmarginHeight, 0,
        XmNmarginWidth, 0,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, g_filter_text,
        XmNleftOffset, 10,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        nullptr);

    static const char *cat_names[DTCM_CAT_COUNT] = {
        "All", "Work", "Personal", "Important", "Travel"
    };
    for (int i = 0; i < DTCM_CAT_COUNT; i++) {
        XmString cs = XmStringCreateLocalized((char *)cat_names[i]);
        g_filter_cat_btns[i] = XtVaCreateManagedWidget("fcatBtn",
            xmToggleButtonWidgetClass, cat_rc,
            XmNlabelString, cs,
            XmNindicatorOn, False,
            XmNshadowThickness, 2,
            XmNmarginWidth, 10,
            XmNmarginHeight, 4,
            XmNset, (i == 0) ? True : False,
            nullptr);
        XtAddCallback(g_filter_cat_btns[i], XmNvalueChangedCallback,
                      filter_cat_cb, (XtPointer)(intptr_t)i);
        XmStringFree(cs);
    }

    XmString close_s = XmStringCreateLocalized("X");
    Widget close_btn = XtVaCreateManagedWidget("filterClose",
        xmPushButtonWidgetClass, g_filter_form,
        XmNlabelString, close_s,
        XmNmarginWidth, 8,
        XmNmarginHeight, 4,
        XmNrightAttachment, XmATTACH_FORM,
        XmNrightOffset, 4,
        XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        nullptr);
    XtAddCallback(close_btn, XmNactivateCallback, filter_close_cb, nullptr);
    XmStringFree(close_s);

    /* Size filter bar height from active font metrics so it never collapses or clips */
    {
        XmFontList fl = nullptr;
        Dimension filter_h = 44;
        XtVaGetValues(g_filter_text, XmNfontList, &fl, nullptr);
        if (fl) {
            XmString probe = XmStringCreateLocalized("Ag");
            Dimension fh = XmStringHeight(fl, probe);
            XmStringFree(probe);
            if (fh + 26 > filter_h) filter_h = (Dimension)(fh + 26);
        }
        XtVaSetValues(g_filter_form,
            XmNheight, filter_h,
            XmNresizePolicy, XmRESIZE_NONE,
            nullptr);
    }
}

Boolean
dtcm_filter_bar_is_visible(void)
{
    return g_filter_visible;
}

Widget
dtcm_filter_bar_widget(void)
{
    return g_filter_visible ? g_filter_form : nullptr;
}

void
dtcm_filter_bar_set_top_widget(Widget top_w)
{
    if (!g_filter_form || !top_w) return;
    XtVaSetValues(g_filter_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, top_w,
        XmNtopOffset, 4,
        nullptr);
}

void
dtcm_filter_bar_toggle(Calendar *c, Boolean show_and_focus)
{
    if (!c)
        return;
    if (!g_filter_form)
        dtcm_filter_bar_create(c);
    if (!g_filter_form)
        return;

    if (show_and_focus && !g_filter_visible) {
        g_filter_visible = True;
        XtManageChild(g_filter_form);
        dtcm_relayout_top_bars(c);
        XmProcessTraversal(g_filter_text, XmTRAVERSE_CURRENT);
    } else if (!show_and_focus && g_filter_visible) {
        g_filter_visible = False;
        XtUnmanageChild(g_filter_form);
        dtcm_relayout_top_bars(c);
    } else if (show_and_focus && g_filter_visible) {
        XmProcessTraversal(g_filter_text, XmTRAVERSE_CURRENT);
    }
    dtcm_sync_menus(c);
}

int
dtcm_agenda_days(void)
{
    return g_agenda_days;
}

void
dtcm_agenda_set_top_widget(Widget top_w)
{
    if (!g_agenda_form || !top_w) return;
    XtVaSetValues(g_agenda_form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, top_w,
        XmNtopOffset, 4,
        nullptr);
}

static void
agenda_range_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w;
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call_data;
    if (cbs && !cbs->set)
        return;
    g_agenda_days = (int)(intptr_t)cd;
    paint_agendaview(g_cal);
}

static void
agenda_select_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd;
    XmListCallbackStruct *cbs = (XmListCallbackStruct *)call_data;
    if (!cbs || !g_cal)
        return;
    int pos = cbs->item_position - 1;
    if (pos < 0 || pos >= g_item_count) {
        dtcm_selected_appt_clear();
        return;
    }
    int ridx = g_item_to_row[pos];
    if (ridx < 0 || ridx >= g_row_count) {
        dtcm_selected_appt_clear();
        return;
    }
    AgendaRow *r = &g_rows[ridx];
    if (r->start_time <= 0 || r->is_overlay) {
        dtcm_selected_appt_clear();
        return;
    }
    dtcm_selected_appt_set(-1, r->start_time, r->end_time, r->show_time, r->summary);
}

static void
agenda_activate_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd;
    XmListCallbackStruct *cbs = (XmListCallbackStruct *)call_data;
    if (!cbs || !g_cal)
        return;
    int pos = cbs->item_position - 1;
    if (pos < 0 || pos >= g_item_count)
        return;
    int ridx = g_item_to_row[pos];
    if (ridx < 0 || ridx >= g_row_count)
        return;
    AgendaRow *r = &g_rows[ridx];
    if (r->start_time <= 0 || r->is_overlay)
        return;
    g_cal->view->olddate = g_cal->view->date;
    g_cal->view->date = r->start_time;
    show_editor(g_cal, r->start_time, r->end_time, r->show_time ? False : True);
    editor_select_appt(g_cal, r->start_time, r->summary);
}

static void
agenda_button_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)cd; (void)cont;
    if (!ev || ev->type != ButtonPress || ev->xbutton.button != Button3 || !g_cal)
        return;
    int pos = XmListYToPos(w, ev->xbutton.y);
    int ridx = (pos >= 1 && pos <= g_item_count) ? g_item_to_row[pos - 1] : -1;
    if (ridx >= 0 && ridx < g_row_count && !g_rows[ridx].is_overlay) {
        XmListSelectPos(w, pos, False);
        AgendaRow *r = &g_rows[ridx];
        dtcm_selected_appt_set(-1, r->start_time, r->end_time, r->show_time, r->summary);
        dtcm_context_menu_popup_appt(g_cal, &ev->xbutton, r->start_time,
                                     r->start_time, r->end_time, r->show_time,
                                     r->summary, True);
    } else {
        dtcm_context_menu_popup_appt(g_cal, &ev->xbutton, g_cal->view->date,
                                     0, 0, 1, "", False);
    }
}

static void
agenda_key_cb(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cd; (void)cont;
    if (!ev || ev->type != KeyPress || !g_cal)
        return;
    dtcm_handle_view_key(g_cal, &ev->xkey);
}

static void
ensure_agenda_widgets(Calendar *c)
{
    if (g_agenda_form)
        return;
    g_cal = c;

    g_agenda_form = XtVaCreateWidget("agendaForm",
        xmFormWidgetClass, c->form,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, g_filter_visible ? g_filter_form : c->toolbar,
        XmNleftAttachment, g_agenda_left_widget ? XmATTACH_WIDGET : XmATTACH_FORM,
        XmNleftWidget, g_agenda_left_widget,
        XmNrightAttachment, g_agenda_right_widget ? XmATTACH_WIDGET : XmATTACH_FORM,
        XmNrightWidget, g_agenda_right_widget,
        XmNbottomAttachment, XmATTACH_WIDGET,
        XmNbottomWidget, c->message_text,
        XmNmarginWidth, 6,
        XmNmarginHeight, 6,
        nullptr);

    Widget hdr_rc = XtVaCreateManagedWidget("agendaHdr",
        xmRowColumnWidgetClass, g_agenda_form,
        XmNorientation, XmHORIZONTAL,
        XmNspacing, 6,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        nullptr);

    XmString title_s = XmStringCreateLocalized("Upcoming Schedule:");
    XtVaCreateManagedWidget("agendaTitle", xmLabelGadgetClass, hdr_rc,
                            XmNlabelString, title_s, nullptr);
    XmStringFree(title_s);

    Widget range_rc = XtVaCreateManagedWidget("agendaRangeRC",
        xmRowColumnWidgetClass, hdr_rc,
        XmNorientation, XmHORIZONTAL,
        XmNradioBehavior, True,
        XmNspacing, 4,
        XmNmarginWidth, 0,
        XmNmarginHeight, 0,
        nullptr);

    static const struct { const char *lbl; int days; } ranges[] = {
        { "14 Days", 14 }, { "30 Days", 30 }, { "90 Days", 90 }
    };
    for (int i = 0; i < 3; i++) {
        XmString rs = XmStringCreateLocalized((char *)ranges[i].lbl);
        g_agenda_range_btns[i] = XtVaCreateManagedWidget("agendaRangeBtn",
            xmToggleButtonWidgetClass, range_rc,
            XmNlabelString, rs,
            XmNindicatorOn, False,
            XmNshadowThickness, 2,
            XmNmarginWidth, 8,
            XmNmarginHeight, 3,
            XmNset, (ranges[i].days == g_agenda_days) ? True : False,
            nullptr);
        XtAddCallback(g_agenda_range_btns[i], XmNvalueChangedCallback, agenda_range_cb,
                      (XtPointer)(intptr_t)ranges[i].days);
        XmStringFree(rs);
    }

    Arg al[8];
    int ac = 0;
    XtSetArg(al[ac], XmNselectionPolicy, XmBROWSE_SELECT); ac++;
    XtSetArg(al[ac], XmNscrollBarDisplayPolicy, XmAS_NEEDED); ac++;
    g_agenda_list = XmCreateScrolledList(g_agenda_form, "agendaList", al, ac);
    XtVaSetValues(XtParent(g_agenda_list),
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, hdr_rc,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        nullptr);
    XtAddCallback(g_agenda_list, XmNbrowseSelectionCallback, agenda_select_cb, nullptr);
    XtAddCallback(g_agenda_list, XmNdefaultActionCallback, agenda_activate_cb, nullptr);
    XtAddEventHandler(g_agenda_list, ButtonPressMask, False, agenda_button_cb, nullptr);
    XtAddEventHandler(g_agenda_list, KeyPressMask, False, agenda_key_cb, nullptr);
    XtManageChild(g_agenda_list);
}

static int
cmp_agenda_row(const void *a, const void *b)
{
    const AgendaRow *ra = (const AgendaRow *)a;
    const AgendaRow *rb = (const AgendaRow *)b;
    if (ra->start_time < rb->start_time) return -1;
    if (ra->start_time > rb->start_time) return 1;
    return strcmp(ra->summary, rb->summary);
}

void
paint_agendaview(Calendar *c)
{
    if (!c)
        return;
    ensure_agenda_widgets(c);
    if (g_agenda_form && !XtIsManaged(g_agenda_form)) {
        dtcm_relayout_top_bars(c);
        XtManageChild(g_agenda_form);
        if (!dtcm_text_widget_focused(c) && g_agenda_list)
            XmProcessTraversal(g_agenda_list, XmTRAVERSE_CURRENT);
    }
    dtcm_toolbar_sync_view(c, "viewAgenda");

    Tick start = lowerbound(c->view->date);
    Tick lookup_start = (Tick)dtcm_multiday_lookup_start((time_t)start, 31);
    Tick range_end = next_ndays(start, g_agenda_days);
    Tick stop = range_end - 1;
    CSA_attribute *range_attrs = nullptr;
    CSA_enum *ops = nullptr;
    int rcount = 0;
    CSA_uint32 n_entries = 0;
    CSA_entry_handle *list = nullptr;
    CSA_return_code stat = CSA_E_FAILURE;

    if (c->cal_handle != 0) {
        setup_range(&range_attrs, &ops, &rcount, lookup_start, stop, CSA_TYPE_EVENT,
                    0, B_FALSE, c->general->version);
        stat = csa_list_entries(c->cal_handle, rcount, range_attrs, ops,
                                &n_entries, &list, nullptr);
        free_range(&range_attrs, &ops, rcount);
    }

    g_row_count = 0;
    if (stat == CSA_SUCCESS && list && n_entries > 0) {
        Dtcm_appointment *appt = allocate_appt_struct(appt_read,
            c->general->version,
            CSA_ENTRY_ATTR_START_DATE_I,
            CSA_ENTRY_ATTR_END_DATE_I,
            CSA_ENTRY_ATTR_SUMMARY_I,
            CSA_X_DT_ENTRY_ATTR_SHOWTIME_I,
            CSA_X_DT_ENTRY_ATTR_REPEAT_TYPE_I,
            CSA_ENTRY_ATTR_RECURRENCE_RULE_I,
            CSA_ENTRY_ATTR_AUDIO_REMINDER_I,
            CSA_ENTRY_ATTR_FLASHING_REMINDER_I,
            CSA_ENTRY_ATTR_MAIL_REMINDER_I,
            CSA_ENTRY_ATTR_POPUP_REMINDER_I,
            CSA_ENTRY_ATTR_CLASSIFICATION_I,
            CSA_ENTRY_ATTR_STATUS_I,
            nullptr);
        for (CSA_uint32 i = 0; i < n_entries; i++) {
            if (query_appt_struct(c->cal_handle, list[i], appt) != CSA_SUCCESS)
                continue;
            Tick st = 0, et = 0;
            if (appt->time && appt->time->value && appt->time->value->item.date_time_value)
                _csa_iso8601_to_tick(appt->time->value->item.date_time_value, &st);
            if (appt->end_time && appt->end_time->value && appt->end_time->value->item.date_time_value)
                _csa_iso8601_to_tick(appt->end_time->value->item.date_time_value, &et);
            Tick eff_end = et > st ? et : st;
            if (!dtcm_event_overlaps_range((time_t)st, (time_t)et,
                                           (time_t)start, (time_t)range_end))
                continue;
            const char *what = (appt->what && appt->what->value && appt->what->value->item.string_value)
                               ? appt->what->value->item.string_value : "";
            if (!dtcm_filter_matches(what))
                continue;
            if (g_row_count == g_row_cap) {
                int ncap = g_row_cap ? g_row_cap * 2 : 64;
                AgendaRow *nr = (AgendaRow *)realloc(g_rows, (size_t)ncap * sizeof(AgendaRow));
                if (!nr) break;
                g_rows = nr;
                g_row_cap = ncap;
            }
            AgendaRow *r = &g_rows[g_row_count++];
            memset(r, 0, sizeof(*r));
            r->start_time = st;
            r->end_time = eff_end;
            r->show_time = (appt->show_time && appt->show_time->value)
                           ? appt->show_time->value->item.sint32_value : 1;
            if ((appt->repeat_type && appt->repeat_type->value &&
                 appt->repeat_type->value->item.sint32_value != CSA_X_DT_REPEAT_ONETIME) ||
                (appt->recurrence_rule && appt->recurrence_rule->value &&
                 appt->recurrence_rule->value->item.string_value &&
                 appt->recurrence_rule->value->item.string_value[0]))
                r->has_repeat = 1;
            if ((appt->beep && appt->beep->value) ||
                (appt->flash && appt->flash->value) ||
                (appt->mail && appt->mail->value) ||
                (appt->popup && appt->popup->value))
                r->has_alarm = 1;
            if (appt->private && appt->private->value &&
                (appt->private->value->item.uint32_value == CSA_CLASS_CONFIDENTIAL ||
                 appt->private->value->item.uint32_value == CSA_CLASS_PRIVATE))
                r->is_private = 1;
            if (appt->state && appt->state->value &&
                appt->state->value->item.uint32_value == CSA_STATUS_TENTATIVE)
                r->is_tentative = 1;
            if (strstr(what, "Attendees:") || strstr(what, "Organizer:"))
                r->has_attendees = 1;
            snprintf(r->summary, sizeof(r->summary), "%s", what);
        }
        free_appt_struct(&appt);
        csa_free(list);
    }

    /* Merge enabled overlaid calendar occurrences */
    DtcmOverlayOccurrence ovl[128];
    int novl = dtcm_overlay_query_range((time_t)start, (time_t)stop, ovl, 128);
    for (int i = 0; i < novl; i++) {
        char composed[1024];
        snprintf(composed, sizeof(composed), "%s%s%s",
                 ovl[i].summary,
                 ovl[i].location[0] ? "\n\tLocation: " : "",
                 ovl[i].location);
        if (!dtcm_filter_matches(composed))
            continue;
        if (g_row_count == g_row_cap) {
            int ncap = g_row_cap ? g_row_cap * 2 : 64;
            AgendaRow *nr = (AgendaRow *)realloc(g_rows, (size_t)ncap * sizeof(AgendaRow));
            if (!nr) break;
            g_rows = nr;
            g_row_cap = ncap;
        }
        AgendaRow *r = &g_rows[g_row_count++];
        memset(r, 0, sizeof(*r));
        r->start_time = (Tick)ovl[i].start_utc;
        r->end_time = (Tick)ovl[i].end_utc;
        r->show_time = ovl[i].all_day ? 0 : 1;
        r->is_overlay = 1;
        snprintf(r->source_name, sizeof(r->source_name), "%s", ovl[i].source_name);
        snprintf(r->summary, sizeof(r->summary), "%s", composed);
    }

    if (g_row_count > 1)
        qsort(g_rows, (size_t)g_row_count, sizeof(AgendaRow), cmp_agenda_row);

    XmListDeleteAllItems(g_agenda_list);
    g_item_count = 0;
    DisplayType dt_disp = get_int_prop((Props *)c->properties, CP_DEFAULTDISP);
    time_t cur_now = now();
    if (g_row_count == 0) {
        XmString empty_s = XmStringCreateLocalized(
            dtcm_filter_bar_is_active()
            ? "No matching appointments in this range."
            : "No upcoming appointments in this range.");
        XmListAddItemUnselected(g_agenda_list, empty_s, 0);
        agenda_item_map_push(-1);
        XmStringFree(empty_s);
    } else {
        int prev_year = -1, prev_yday = -1;
        for (int i = 0; i < g_row_count; i++) {
            AgendaRow *r = &g_rows[i];
            struct tm tm_s, tm_e;
            localtime_r(&r->start_time, &tm_s);
            localtime_r(&r->end_time, &tm_e);

            /* Day-group header whenever calendar date changes */
            if (tm_s.tm_year != prev_year || tm_s.tm_yday != prev_yday) {
                char hdr_date[64], hdr_line[96];
                strftime(hdr_date, sizeof(hdr_date), "%A, %b %d, %Y", &tm_s);
                if (dtcm_is_same_day((time_t)r->start_time, cur_now))
                    snprintf(hdr_line, sizeof(hdr_line), "--- Today (%s) ---", hdr_date);
                else
                    snprintf(hdr_line, sizeof(hdr_line), "--- %s ---", hdr_date);
                XmString hs = XmStringCreateLocalized(hdr_line);
                XmListAddItemUnselected(g_agenda_list, hs, 0);
                agenda_item_map_push(-1);
                XmStringFree(hs);
                prev_year = tm_s.tm_year;
                prev_yday = tm_s.tm_yday;
            }

            char time_buf[40];
            if (r->show_time) {
                if (dt_disp == HOUR12) {
                    int hs12 = tm_s.tm_hour % 12; if (hs12 == 0) hs12 = 12;
                    int he12 = tm_e.tm_hour % 12; if (he12 == 0) he12 = 12;
                    snprintf(time_buf, sizeof(time_buf), "%2d:%02d%s-%2d:%02d%s",
                             hs12, tm_s.tm_min, tm_s.tm_hour >= 12 ? "p" : "a",
                             he12, tm_e.tm_min, tm_e.tm_hour >= 12 ? "p" : "a");
                } else {
                    snprintf(time_buf, sizeof(time_buf), "%02d:%02d-%02d:%02d",
                             tm_s.tm_hour, tm_s.tm_min, tm_e.tm_hour, tm_e.tm_min);
                }
            } else {
                snprintf(time_buf, sizeof(time_buf), "All Day    ");
            }
            char sum[256], loc[128], cat[64];
            dtcm_ics_decompose_what_ex(r->summary, sum, sizeof(sum),
                                       loc, sizeof(loc), cat, sizeof(cat),
                                       nullptr, 0);
            Paint_cache tmp_pc;
            memset(&tmp_pc, 0, sizeof(tmp_pc));
            tmp_pc.has_repeat = r->has_repeat;
            tmp_pc.has_alarm = r->has_alarm;
            tmp_pc.is_private = r->is_private;
            tmp_pc.is_tentative = r->is_tentative;
            tmp_pc.has_attendees = r->has_attendees;
            char badges[32] = "";
            dtcm_format_status_badges(&tmp_pc, badges, sizeof(badges));
            int is_past = (r->end_time > 0 && r->end_time < (Tick)cur_now) ? 1 : 0;

            char line[700];
            snprintf(line, sizeof(line), "  %s%s  %s%s%s%s%s%s%s%s%s%s%s",
                     is_past ? "(past) " : "",
                     time_buf,
                     sum[0] ? sum : r->summary,
                     badges[0] ? " " : "", badges,
                     loc[0] ? "  @ " : "", loc,
                     cat[0] ? "  [" : "", cat, cat[0] ? "]" : "",
                     r->is_overlay ? "  (" : "",
                     r->is_overlay ? r->source_name : "",
                     r->is_overlay ? ")" : "");
            XmString xs = XmStringCreateLocalized(line);
            XmListAddItemUnselected(g_agenda_list, xs, 0);
            agenda_item_map_push(i);
            XmStringFree(xs);
        }
    }

    char status[128];
    snprintf(status, sizeof(status), "Agenda: %d appointment(s) over next %d days",
             g_row_count, g_agenda_days);
    set_message(c->message_text, status);
}

void
dtcm_agenda_set_left_widget(Widget left_w)
{
    g_agenda_left_widget = left_w;
    if (g_agenda_form) {
        if (left_w) {
            XtVaSetValues(g_agenda_form,
                XmNleftAttachment, XmATTACH_WIDGET,
                XmNleftWidget, left_w,
                XmNleftOffset, 2,
                nullptr);
        } else {
            XtVaSetValues(g_agenda_form,
                XmNleftAttachment, XmATTACH_FORM,
                XmNleftOffset, 0,
                nullptr);
        }
    }
}

void
dtcm_agenda_set_right_widget(Widget right_w)
{
    g_agenda_right_widget = right_w;
    if (g_agenda_form) {
        if (right_w) {
            XtVaSetValues(g_agenda_form,
                XmNrightAttachment, XmATTACH_WIDGET,
                XmNrightWidget, right_w,
                XmNrightOffset, 2,
                nullptr);
        } else {
            XtVaSetValues(g_agenda_form,
                XmNrightAttachment, XmATTACH_FORM,
                XmNrightOffset, 0,
                nullptr);
        }
    }
}

void
cleanup_after_agenda(Calendar *c)
{
    if (g_agenda_form && XtIsManaged(g_agenda_form))
        XtUnmanageChild(g_agenda_form);
    if (c && c->canvas)
        XtMapWidget(c->canvas);
}

void
agenda_button(Widget w, XtPointer client_data, XtPointer call_data)
{
    (void)w; (void)client_data; (void)call_data;
    Calendar *c = calendar;
    if (!c)
        return;
    if (c->view->glance == agendaGlance) {
        paint_agendaview(c);
        return;
    }

    XtUnmapWidget(c->canvas);
    switch (c->view->glance) {
    case dayGlance:   cleanup_after_dayview(c);   break;
    case weekGlance:
    case workweekGlance: cleanup_after_weekview(c);  break;
    case monthGlance: cleanup_after_monthview(c); break;
    case yearGlance:  cleanup_after_yearview(c);  break;
    default: break;
    }
    c->view->glance = agendaGlance;
    dtcm_toolbar_sync_view(c, "viewAgenda");
    dtcm_sync_menus(c);

    ensure_agenda_widgets(c);
    dtcm_relayout_top_bars(c);
    XtManageChild(g_agenda_form);
    paint_agendaview(c);
}
