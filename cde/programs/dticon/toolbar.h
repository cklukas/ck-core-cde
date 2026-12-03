/*
 * toolbar.h -- the Icon Editor's command toolbar (shared DtToolbar).
 *
 * The toolbar is the row under the menu bar, above the instruction line,
 * the drawing-tool palette and the editing area.  Its catalogue ("dticon",
 * "editor") lists File, Edit and Options commands that also exist in the
 * menus; its settings live in ~/.dt/toolbars/dticon.conf.
 *
 * This library is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 */
#ifndef DTICON_TOOLBAR_H
#define DTICON_TOOLBAR_H

#include <Xm/Xm.h>

/* Create the toolbar of the main window and return the command-window area
 * that holds it (pass it to XmMainWindowSetAreas).  Call once, after the
 * menus exist. */
Widget DticonCreateToolbar(Widget main_window);

/* Widen the not yet realized shell so the toolbar's layout fits without
 * an overflow menu (at most 90% of the screen width).  A -geometry or
 * session geometry still wins. */
void DticonFitToolbarWidth(Widget shell);

/* Add a separator, "Show Toolbar" and "Customize Toolbar..." to the
 * Options menu, which is the Icon Editor's View menu. */
void DticonPopulateOptionsMenuToolbar(Widget options_pane);

/* Copy the sensitivity of the menu items, the grid, magnification and
 * output format to the toolbar.  Call after any of them changed.
 * Coalesced; safe before the toolbar exists. */
void DticonToolbarSync(void);

/* Step the magnification to the next larger (direction > 0) or smaller
 * (direction < 0) entry of Options > Magnification, through that menu's
 * radio toggle, so the menu, New_MagFactor and the toolbar agree. */
void DticonStepMagnification(int direction);

/* Set the menu accelerators of Zoom In (Ctrl++ and Ctrl+=) and Zoom Out
 * (Ctrl+-) for the keyboard map of the display. */
void DticonSetZoomAccelerators(Widget zoom_in, Widget zoom_out);

#endif /* DTICON_TOOLBAR_H */
