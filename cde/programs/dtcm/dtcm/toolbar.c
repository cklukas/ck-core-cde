/*
 * CDE - Common Desktop Environment
 *
 * Calendar main-window toolbar.
 *
 * The toolbar is the shared DtToolbar component of libDtWidget: the library
 * draws the row, loads the icons for the display's DPI, keeps the settings
 * in ~/.dt/toolbars/dtcm.conf [main] and provides the right-click menu and
 * the Customize Toolbar dialog.  This file declares Calendar's catalogue
 * (every command that may appear on the toolbar), the default layout, the
 * dispatch of each command and the state the commands depend on.
 *
 * Every command is also reachable without the toolbar, from a menu or a key
 * in the calendar view; the tooltip names the key.
 *
 * Labels and tooltips come from message set 3 of dtcm.msg.  The message
 * numbers are part of the table so that tests/check-toolbar-catalogue.py can
 * check the table, the default layout, the icons and the catalogue together.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <Xm/Xm.h>
#include <Xm/Form.h>
#include <Dt/HourGlass.h>
#include "toolbar.h"
#include "calendar.h"
#include "help.h"
#include "editor.h"
#include "todo.h"
#include "dayglance.h"
#include "weekglance.h"
#include "monthglance.h"
#include "yearglance.h"
#include "agenda_ui.h"
#include "quick_add.h"
#include "overlay_ui.h"
#include "inspector_drawer.h"
#include "context_menu.h"
#include "undo_stack.h"
#include "ux_helpers.h"
#include "timeops.h"

#define TB_MSG_SET	3

typedef enum {
	TB_NEW_APPOINTMENT, TB_NEW_TODO, TB_QUICK_ADD,
	TB_PREVIOUS, TB_TODAY, TB_NEXT, TB_GO_TO_DATE,
	TB_VIEW_DAY, TB_VIEW_WORKWEEK, TB_VIEW_WEEK, TB_VIEW_MONTH,
	TB_VIEW_YEAR, TB_VIEW_AGENDA,
	TB_APPOINTMENT_LIST, TB_TODO_LIST, TB_FIND, TB_FILTER, TB_CALENDARS,
	TB_PRINT, TB_UNDO, TB_DELETE, TB_TIME_ZONE
} TbCommand;

typedef enum {
	TB_GROUP_NEW, TB_GROUP_GO, TB_GROUP_VIEW, TB_GROUP_LISTS,
	TB_GROUP_EDIT, TB_GROUP_OTHER, TB_GROUP_COUNT
} TbGroup;

/* Palette headings of the Customize dialog: message number, English. */
static const struct { int msg; const char *text; } tb_groups[TB_GROUP_COUNT] = {
	{ 101, "New" },
	{ 102, "Go" },
	{ 103, "View" },
	{ 104, "Lists and Search" },
	{ 105, "Edit" },
	{ 106, "Other" },
};

typedef struct {
	const char		*id;
	int			label_msg;
	const char		*label;
	int			tip_msg;
	const char		*tip;
	const char		*icon;
	TbGroup			group;
	DtToolbarItemKind	kind;
	unsigned int		flags;
	TbCommand		cmd;
} TbDef;

#define TB_ITEM(id, lm, l, tm, t, icon, grp, kind, flags, cmd) \
	{ id, lm, l, tm, t, icon, grp, kind, flags, cmd }

static const TbDef tb_defs[] = {
	TB_ITEM("newAppointment", 1, "New Appointment",
		2, "Create an appointment on the selected day",
		"appointment-new", TB_GROUP_NEW, DtTOOLBAR_PUSH,
		DtTOOLBAR_IMPORTANT, TB_NEW_APPOINTMENT),
	TB_ITEM("newTodo", 3, "New To Do",
		4, "Create a to-do item (Ctrl+T)",
		"task-new", TB_GROUP_NEW, DtTOOLBAR_PUSH, 0, TB_NEW_TODO),
	TB_ITEM("quickAdd", 5, "Quick Add",
		6, "Type an appointment in one line, for example: Lunch tomorrow 12:00-13:00 (Ctrl+N)",
		"list-add", TB_GROUP_NEW, DtTOOLBAR_PUSH, 0, TB_QUICK_ADD),
	TB_ITEM("goPrevious", 7, "Previous",
		8, "Show the previous day, week, month or year (Page Up)",
		"go-previous", TB_GROUP_GO, DtTOOLBAR_PUSH, 0, TB_PREVIOUS),
	TB_ITEM("goToday", 9, "Today",
		10, "Go to today (Home)",
		"go-today", TB_GROUP_GO, DtTOOLBAR_PUSH,
		DtTOOLBAR_IMPORTANT, TB_TODAY),
	TB_ITEM("goNext", 11, "Next",
		12, "Show the next day, week, month or year (Page Down)",
		"go-next", TB_GROUP_GO, DtTOOLBAR_PUSH, 0, TB_NEXT),
	TB_ITEM("goToDate", 13, "Go to Date",
		14, "Type a date to show",
		"go-jump", TB_GROUP_GO, DtTOOLBAR_PUSH, 0, TB_GO_TO_DATE),
	TB_ITEM("viewDay", 15, "Day",
		16, "Show one day (Ctrl+D)",
		"view-calendar-day", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_DAY),
	TB_ITEM("viewWorkWeek", 43, "Work Week",
		44, "Show the work week, Monday to Friday (Ctrl+K)",
		"view-calendar-week", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_WORKWEEK),
	TB_ITEM("viewWeek", 17, "Week",
		18, "Show one week (Ctrl+W)",
		"view-calendar-week", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_WEEK),
	TB_ITEM("viewMonth", 19, "Month",
		20, "Show one month (Ctrl+M)",
		"view-calendar-month", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_MONTH),
	TB_ITEM("viewYear", 21, "Year",
		22, "Show the whole year (Ctrl+Y)",
		"view-calendar-year", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_YEAR),
	TB_ITEM("viewAgenda", 23, "Agenda",
		24, "Show upcoming appointments as a list (A)",
		"view-calendar-agenda", TB_GROUP_VIEW, DtTOOLBAR_RADIO, 0, TB_VIEW_AGENDA),
	TB_ITEM("appointmentList", 25, "Appointment List",
		26, "List the appointments of the current view",
		"view-calendar-list", TB_GROUP_LISTS, DtTOOLBAR_PUSH, 0, TB_APPOINTMENT_LIST),
	TB_ITEM("todoList", 27, "To Do List",
		28, "List your to-do items",
		"view-calendar-tasks", TB_GROUP_LISTS, DtTOOLBAR_PUSH, 0, TB_TODO_LIST),
	TB_ITEM("find", 29, "Find",
		30, "Find appointments by text",
		"edit-find", TB_GROUP_LISTS, DtTOOLBAR_PUSH, 0, TB_FIND),
	TB_ITEM("filter", 31, "Filter",
		32, "Filter the view as you type (Ctrl+/)",
		"view-filter", TB_GROUP_LISTS, DtTOOLBAR_PUSH, 0, TB_FILTER),
	TB_ITEM("calendars", 33, "Calendars",
		34, "Show or hide the calendars sidebar (Ctrl+B)",
		"view-sidebar", TB_GROUP_VIEW, DtTOOLBAR_TOGGLE, 0, TB_CALENDARS),
	TB_ITEM("print", 35, "Print",
		36, "Print the current view",
		"document-print", TB_GROUP_OTHER, DtTOOLBAR_PUSH, 0, TB_PRINT),
	TB_ITEM("undo", 37, "Undo",
		38, "Undo the last change (Ctrl+Z)",
		"edit-undo", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0, TB_UNDO),
	TB_ITEM("deleteAppointment", 39, "Delete",
		40, "Delete the selected appointment (Del)",
		"edit-delete", TB_GROUP_EDIT, DtTOOLBAR_PUSH, 0, TB_DELETE),
	TB_ITEM("timeZone", 41, "Time Zone",
		42, "Show the calendar in another time zone",
		"preferences-system-time", TB_GROUP_OTHER, DtTOOLBAR_PUSH, 0, TB_TIME_ZONE),
};

#define TB_N_ITEMS	(sizeof(tb_defs) / sizeof(tb_defs[0]))

static const char *const tb_default_layout[] = {
	"newAppointment", "newTodo",
	DtTOOLBAR_SEPARATOR,
	"goPrevious", "goToday", "goNext",
	DtTOOLBAR_FLEXIBLE_SPACE,
	"viewDay", "viewWorkWeek", "viewWeek", "viewMonth", "viewYear", "viewAgenda",
	DtTOOLBAR_FLEXIBLE_SPACE,
	"find", "print",
	nullptr
};

/* All toolbar help leads to the Calendar help topic on the toolbar. */
#define TB_HELP_ID	CALENDAR_HELP_TODAY_BUTTON

static DtToolbarCatalog	tb_catalog = nullptr;

/* Is the calendar on display one the user may add entries to? */
static Boolean
tb_calendar_writable(Calendar *c)
{
	return dtcm_calendar_is_writable(c);
}

/* To-do items need data version 2 or later (same test as the menus). */
static Boolean
tb_todo_supported(Calendar *c)
{
	return (c && c->general && c->general->version &&
		c->general->version < DATAVER2) ? False : True;
}

static const char *
tb_view_id(Glance g)
{
	switch (g) {
	case dayGlance:		return "viewDay";
	case workweekGlance:	return "viewWorkWeek";
	case weekGlance:	return "viewWeek";
	case monthGlance:	return "viewMonth";
	case yearGlance:	return "viewYear";
	case agendaGlance:	return "viewAgenda";
	default:		return nullptr;
	}
}

static void
tb_activate(DtToolbarCallbackStruct *cbs, XtPointer item_data)
{
	Calendar *c = (Calendar *)cbs->instance_data;
	Widget w = cbs->widget;
	TbCommand cmd = (TbCommand)(intptr_t)item_data;

	if (!c)
		c = calendar;
	if (!c)
		return;

	switch (cmd) {
	case TB_NEW_APPOINTMENT: {
		Tick base = lowerbound(c->view ? c->view->date : now());
		Tick st = next_nhours(base, 9);
		dtcm_inspector_open_new(c, st, st + 3600);
		break;
	}
	case TB_NEW_TODO:
		appt_cb(w, (XtPointer)2, nullptr);
		break;
	case TB_QUICK_ADD:
		dtcm_quick_add_toggle(c, True);
		break;
	case TB_PREVIOUS:
		prev_button(w, nullptr, nullptr);
		break;
	case TB_TODAY:
		today_button(w, nullptr, nullptr);
		break;
	case TB_NEXT:
		next_button(w, nullptr, nullptr);
		break;
	case TB_GO_TO_DATE:
		goto_cb(w, nullptr, nullptr);
		break;
	/* Radio items: act only on the item that became set. */
	case TB_VIEW_DAY:
		if (cbs->set)
			day_button(w, nullptr, nullptr);
		break;
	case TB_VIEW_WORKWEEK:
		if (cbs->set)
			workweek_button(w, nullptr, nullptr);
		break;
	case TB_VIEW_WEEK:
		if (cbs->set)
			week_button(w, nullptr, nullptr);
		break;
	case TB_VIEW_MONTH:
		if (cbs->set)
			month_button(w, nullptr, nullptr);
		break;
	case TB_VIEW_YEAR:
		if (cbs->set)
			year_button(w, nullptr, nullptr);
		break;
	case TB_VIEW_AGENDA:
		if (cbs->set)
			agenda_button(w, nullptr, nullptr);
		break;
	case TB_APPOINTMENT_LIST:
		_DtTurnOnHourGlass(c->frame);
		show_editor_view(c, c->view->glance);
		_DtTurnOffHourGlass(c->frame);
		break;
	case TB_TODO_LIST:
		_DtTurnOnHourGlass(c->frame);
		show_todo_view(c, VIEW_PENDING);
		_DtTurnOffHourGlass(c->frame);
		break;
	case TB_FIND:
		find_cb(w, nullptr, nullptr);
		break;
	case TB_FILTER:
		dtcm_filter_bar_toggle(c, True);
		break;
	case TB_CALENDARS:
		dtcm_overlay_sidebar_toggle(c, cbs->set);
		break;
	case TB_PRINT:
		print_current(w, nullptr, nullptr);
		break;
	case TB_UNDO:
		dtcm_perform_undo(c);
		break;
	case TB_DELETE:
		dtcm_delete_selected_appt(c);
		break;
	case TB_TIME_ZONE:
		timezone_cb(w, nullptr, nullptr);
		break;
	}
	/* A command may have changed the view, the selection or the undo
	 * history; the update is coalesced, so this is cheap. */
	if (c->main_toolbar)
		DtToolbarRequestUpdate(c->main_toolbar);
}

static void
tb_update_proc(DtToolbar tb, XtPointer instance_data)
{
	Calendar *c = (Calendar *)instance_data;
	if (!c)
		return;
	Boolean writable = tb_calendar_writable(c);
	Boolean todo = tb_todo_supported(c);

	DtToolbarSetSensitive(tb, "newAppointment", writable);
	DtToolbarSetSensitive(tb, "quickAdd", writable);
	DtToolbarSetSensitive(tb, "newTodo", (writable && todo) ? True : False);
	DtToolbarSetSensitive(tb, "todoList", todo);
	DtToolbarSetSensitive(tb, "undo",
			      (writable && dtcm_undo_can_undo()) ? True : False);
	DtToolbarSetSensitive(tb, "deleteAppointment",
			      (writable && dtcm_selected_appt_is_set()) ? True : False);
	DtToolbarSetState(tb, "calendars", dtcm_overlay_sidebar_is_visible());
	if (c->view) {
		const char *v = tb_view_id(c->view->glance);
		if (v)
			DtToolbarSetState(tb, v, True);
	}
	dtcm_sync_menus(c);
}

static void
tb_item_hook(DtToolbar tb, const char *id, Widget button, XtPointer data)
{
	(void)tb; (void)id; (void)data;
	XtAddCallback(button, XmNhelpCallback, help_cb, (XtPointer)TB_HELP_ID);
}

static void
tb_help_proc(DtToolbarCatalog cat, Widget w, const char *id,
	     const char *help_id, XtPointer data)
{
	(void)cat; (void)id; (void)help_id; (void)data;
	help_cb(w, (XtPointer)TB_HELP_ID, nullptr);
}

/* Undo history and selection live in toolkit-free modules; they tell us
 * when they change so that Undo and Delete stay current. */
static void
tb_model_changed(void)
{
	if (calendar) {
		dtcm_toolbar_update(calendar);
		dtcm_sync_menus(calendar);
	}
}

extern DtToolbarCatalog
dtcm_toolbar_catalog(Calendar *c)
{
	if (tb_catalog || !c || !c->frame)
		return tb_catalog;

	DtToolbarItem items[TB_N_ITEMS];
	const char *groups[TB_GROUP_COUNT];

	memset(items, 0, sizeof(items));
	for (int g = 0; g < TB_GROUP_COUNT; g++)
		groups[g] = CATGETS(c->DT_catd, TB_MSG_SET, tb_groups[g].msg,
				    tb_groups[g].text);
	for (size_t i = 0; i < TB_N_ITEMS; i++) {
		const TbDef *d = &tb_defs[i];
		items[i].id = d->id;
		items[i].label = CATGETS(c->DT_catd, TB_MSG_SET, d->label_msg,
					 d->label);
		items[i].tooltip = CATGETS(c->DT_catd, TB_MSG_SET, d->tip_msg,
					   d->tip);
		items[i].icon = d->icon;
		items[i].group = groups[d->group];
		items[i].kind = d->kind;
		items[i].radio_group = d->kind == DtTOOLBAR_RADIO ? "view" : nullptr;
		items[i].flags = d->flags;
		items[i].activate = tb_activate;
		items[i].item_data = (XtPointer)(intptr_t)d->cmd;
		items[i].help_id = TB_HELP_ID;
	}

	tb_catalog = DtToolbarCatalogCreate(c->frame, "dtcm", "main",
		CATGETS(c->DT_catd, TB_MSG_SET, 100, "Calendar"),
		items, TB_N_ITEMS, tb_default_layout, 0);
	if (tb_catalog) {
		DtToolbarCatalogSetItemHook(tb_catalog, tb_item_hook, nullptr);
		DtToolbarCatalogSetHelpProc(tb_catalog, tb_help_proc, nullptr);
	}
	dtcm_undo_set_change_notify(tb_model_changed);
	dtcm_selected_appt_set_change_notify(tb_model_changed);
	dtcm_clipboard_set_change_notify(tb_model_changed);
	return tb_catalog;
}

extern void
dtcm_toolbar_create(Calendar *c)
{
	Arg al[8];
	int ac = 0;

	/*
	 * The area stays managed whether or not the toolbar is shown, so the
	 * views, the filter and quick-add bars, the sidebar and the inspector
	 * can keep attaching below c->toolbar; with the toolbar hidden it has
	 * no managed child and no height.
	 */
	XtSetArg(al[ac], XmNtopAttachment, XmATTACH_WIDGET); ac++;
	XtSetArg(al[ac], XmNtopWidget, c->menu_bar); ac++;
	XtSetArg(al[ac], XmNleftAttachment, XmATTACH_FORM); ac++;
	XtSetArg(al[ac], XmNrightAttachment, XmATTACH_FORM); ac++;
	XtSetArg(al[ac], XmNmarginWidth, 0); ac++;
	XtSetArg(al[ac], XmNmarginHeight, 0); ac++;
	XtSetArg(al[ac], XmNshadowThickness, 0); ac++;
	c->toolbar = XmCreateForm(c->form, "toolbarArea", al, ac);
	XtManageChild(c->toolbar);

	DtToolbarCatalog cat = dtcm_toolbar_catalog(c);
	if (!cat)
		return;
	c->main_toolbar = DtToolbarCreate(cat, c->toolbar, "toolbar", c,
					  nullptr, 0);
	if (c->main_toolbar)
		DtToolbarSetUpdateProc(c->main_toolbar, tb_update_proc);
}

extern void
dtcm_toolbar_add_menu_entries(Calendar *c, Widget pane)
{
	DtToolbarCatalog cat = dtcm_toolbar_catalog(c);
	if (cat)
		DtToolbarCreateMenuEntries(cat, pane,
			DtTOOLBAR_MENU_SHOW_TOOLBAR | DtTOOLBAR_MENU_CUSTOMIZE);
}

extern void
dtcm_toolbar_sync_view(Calendar *c, const char *id)
{
	if (c && c->main_toolbar && id)
		DtToolbarSetState(c->main_toolbar, id, True);
	if (c)
		dtcm_sync_menus(c);
}

extern void
dtcm_toolbar_update(Calendar *c)
{
	if (c && c->main_toolbar)
		DtToolbarRequestUpdate(c->main_toolbar);
}
