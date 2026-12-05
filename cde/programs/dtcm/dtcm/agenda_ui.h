#ifndef DTCM_AGENDA_UI_H
#define DTCM_AGENDA_UI_H

#include <Xm/Xm.h>
#include "calendar.h"

/* Collapsible inline Quick-Filter bar above the main canvas */
void dtcm_filter_bar_create(Calendar *c);
void dtcm_filter_bar_toggle(Calendar *c, Boolean show_and_focus);
Boolean dtcm_filter_bar_is_visible(void);
Widget dtcm_filter_bar_widget(void);
void dtcm_filter_bar_set_top_widget(Widget top_w);
Boolean dtcm_filter_bar_is_active(void);
Boolean dtcm_filter_matches(const char *what);

/* 5th Main View: Agenda (upcoming chronological schedule) */
void dtcm_agenda_set_left_widget(Widget left_w);
void dtcm_agenda_set_right_widget(Widget right_w);
void dtcm_agenda_set_top_widget(Widget top_w);
int dtcm_agenda_days(void);
void agenda_button(Widget w, XtPointer client_data, XtPointer call_data);
void paint_agendaview(Calendar *c);
void cleanup_after_agenda(Calendar *c);

#endif /* DTCM_AGENDA_UI_H */
