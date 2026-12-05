/*
 * CDE - Common Desktop Environment
 *
 * Collapsible right-hand Event Inspector Drawer for dtcm.
 * Lets users create or edit events without covering the schedule canvas.
 */

#ifndef DTCM_INSPECTOR_DRAWER_H
#define DTCM_INSPECTOR_DRAWER_H

#include <Xm/Xm.h>
#include "calendar.h"

void dtcm_inspector_open_new(Calendar *c, Tick start_tick, Tick end_tick);
void dtcm_inspector_open_event(Calendar *c, int cache_idx);
void dtcm_inspector_notify_rescheduled(Calendar *c, Tick old_start,
                                       Tick new_start, Tick new_end,
                                       const char *summary);
void dtcm_inspector_notify_reverted(Calendar *c, Tick prev_start,
                                    const char *prev_summary,
                                    Tick new_start, Tick new_end,
                                    const char *new_summary);
void dtcm_inspector_close(Calendar *c);
Boolean dtcm_inspector_is_visible(void);
Boolean dtcm_inspector_is_new_mode(void);
Widget dtcm_inspector_widget(void);
void dtcm_inspector_set_top_widget(Widget top_w);

#endif /* DTCM_INSPECTOR_DRAWER_H */
