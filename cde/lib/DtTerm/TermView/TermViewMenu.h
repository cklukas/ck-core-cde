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
/*
 * $XConsortium: TermViewMenu.h /main/1 1996/04/21 19:20:32 drk $";
 */

/*                                                                      *
 * (c) Copyright 1993, 1994 Hewlett-Packard Company                     *
 * (c) Copyright 1993, 1994 International Business Machines Corp.       *
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.                      *
 * (c) Copyright 1993, 1994 Novell, Inc.                                *
 */


#ifndef	_Dt_TermViewMenu_h
#define	_Dt_TermViewMenu_h

extern Widget
_DtTermViewCreatePulldownMenu
(
    Widget		  termView,
    Widget		  parent,
    Arg			  menuArglist[],
    int			  menuArgcount
);

extern Widget
_DtTermViewCreatePopupMenu
(
    Widget		  termView,
    Widget		  parent,
    Arg			  menuArglist[],
    int			  menuArgcount
);

extern Widget
_DtTermViewCreateCascadeButton
(
    Widget		  parent,
    Widget		  subMenuId,
    char		 *label,
    KeySym		  mnemonic,
    char		 *accelerator,
    char		 *acceleratorText,
    XtCallbackProc	  callback,
    XtPointer		  clientData
);

extern Widget
_DtTermViewCreatePushButton
(
    Widget		  parent,
    char		 *label,
    KeySym		  mnemonic,
    char		 *accelerator,
    char		 *acceleratorText,
    XtCallbackProc	  callback,
    XtPointer		  clientData
);

extern Widget
_DtTermViewCreateToggleButton
(
    Widget		  parent,
    char		 *label,
    KeySym		  mnemonic,
    char		 *accelerator,
    char		 *acceleratorText,
    XtCallbackProc	  callback,
    XtPointer		  clientData
);

extern Widget
_DtTermViewCreateSeparator
(
    Widget		  parent,
    char		 *label
);

extern void
_HptermViewMenuToggleMenuBar
(
    Widget		  w
);

extern int
_DtTermViewGetUserFontListIndex
(
    Widget		  w
);

extern void
_DtTermViewSetUserFontListIndex
(
    Widget		  w,
    long		  i
);

/* Commands the toolbar runs through the same code as the menu items. */
typedef enum {
    _DtTermViewCmdNewWindow = 1,
    _DtTermViewCmdCopy,
    _DtTermViewCmdPaste,
    _DtTermViewCmdSoftReset,
    _DtTermViewCmdTerminalOptions,
    _DtTermViewCmdGlobalOptions
} _DtTermViewMenuCommand;

extern void
_DtTermViewMenuRunCommand
(
    Widget		  termView,
    _DtTermViewMenuCommand cmd,
    XEvent		 *event
);

/* Font Size steps: direction -1 picks the next smaller entry of the
 * Font Size menu, +1 the next larger one, measured against the font the
 * terminal shows now.  Step saves the choice like the menu does. */
extern Boolean
_DtTermViewMenuCanStepFont
(
    Widget		  termView,
    int			  direction
);

extern Boolean
_DtTermViewMenuStepFont
(
    Widget		  termView,
    int			  direction
);

/* Pure helper (unit tested): index of the entry to step to, or -1.
 * heights[i] <= 0 marks an entry that could not be measured; `current`
 * is the active entry or -1 for the Default font. */
extern int
_DtTermViewPickFontStep
(
    const int		 *heights,
    int			  count,
    int			  current,
    int			  currentHeight,
    int			  direction
);

#endif	/* _Dt_TermViewMenu_h */
/* DON'T ADD ANYTHING AFTER THIS #endif... */
