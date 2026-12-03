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
/* $TOG: UIComponent.C /main/9 1998/07/23 17:57:36 mgreess $ */
/*
 *+SNOTICE
 *
 *	RESTRICTED CONFIDENTIAL INFORMATION:
 *	
 *	The information in this document is subject to special
 *	restrictions in a confidential disclosure agreement bertween
 *	HP, IBM, Sun, USL, SCO and Univel.  Do not distribute this
 *	document outside HP, IBM, Sun, USL, SCO, or Univel wihtout
 *	Sun's specific written approval.  This documment and all copies
 *	and derivative works thereof must be returned or destroyed at
 *	Sun's request.
 *
 *	Copyright 1993 Sun Microsystems, Inc.  All rights reserved.
 *
 *+ENOTICE
 */
///////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//         This example code is from the book:
//
//           Object-Oriented Programming with C++ and OSF/Motif
//         by
//           Douglas Young
//           Prentice Hall, 1992
//           ISBN 0-13-630252-1	
//
//         Copyright 1991 by Prentice Hall
//         All Rights Reserved
//
//  Permission to use, copy, modify, and distribute this software for 
//  any purpose except publication and without fee is hereby granted, provided 
//  that the above copyright notice appear in all copies of the software.
///////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////


///////////////////////////////////////////////////////////////
// UIComponent.C: Base class for all C++/Motif UI components
///////////////////////////////////////////////////////////////
#include <Dt/Wsm.h>
#include "UIComponent.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

UIComponent::UIComponent ( const char *name ) : BasicComponent ( name )
{
    // Empty
    _numPendingTasks = 0;
}


void
UIComponent::widgetDestroyedCallback( Widget, 
				      XtPointer clientData, 
				      XtPointer )
{
    UIComponent * obj = (UIComponent *) clientData;	
    
    obj->widgetDestroyed();
}

void
UIComponent::widgetDestroyed()
{
    _w = NULL;
}

void
UIComponent::installDestroyHandler()
{
    assert ( _w != NULL );
    XtAddCallback ( _w, 
		   XmNdestroyCallback,
		   &UIComponent::widgetDestroyedCallback, 
		   (XtPointer) this );
}

void
UIComponent::manage()
{
    assert ( _w != NULL );
    assert ( XtHasCallbacks ( _w, XmNdestroyCallback ) ==
	    XtCallbackHasSome );
    XtManageChild ( _w );
}

// Ask the window manager to restore, raise and focus a shell that is
// already on screen or minimized.  Mapping the window again is not enough:
// a Wayland compositor minimizes a window without telling the client, so
// only an activation request brings it back.  dtwm handles the same
// _NET_ACTIVE_WINDOW request by normalizing, raising and focusing.
static void
requestActivation(Widget shell)
{
    while (shell && !XtIsShell(shell)) shell = XtParent(shell);
    if (NULL == shell || !XtIsRealized(shell)) return;

    Display *display = XtDisplay(shell);
    XEvent   ev;

    memset(&ev, 0, sizeof(ev));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = XtWindow(shell);
    ev.xclient.message_type = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 2;	/* source: a request made on the user's behalf */
    ev.xclient.data.l[1] = CurrentTime;
    XSendEvent(display, XRootWindowOfScreen(XtScreen(shell)), False,
	       SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(display);
}

void
UIComponent::displayInCurrentWorkspace()
{
    Widget w = baseWidget();
    while (w && !XtIsShell(w)) w = XtParent(w);
    if (w && XtIsShell(w)) displayInCurrentWorkspace(w);
    manage();
    if (w && XtIsShell(w)) requestActivation(w);
}

void
UIComponent::displayInCurrentWorkspace(Widget shell)
{
    while (shell && !XtIsShell(shell)) shell = XtParent(shell);

    // Make sure the shell is popped up and occupying the current workspace.
    if (NULL != shell && XtIsShell(shell))
    {
	Atom     pCurrent;
	Display	*display = XtDisplay(shell);
	Window	window = XtWindow(shell);

        XtVaSetValues(shell, XmNiconic, False, NULL);
	XRaiseWindow(display, window);

	/* Get the current Workspace */
	if (Success == DtWsmGetCurrentWorkspace(
					display,
					XRootWindowOfScreen(XtScreen(shell)),
					&pCurrent))
	{
	    Atom *ws = NULL;
	    unsigned long num = 0;
	    int k;

	    if (Success==DtWsmGetWorkspacesOccupied(display, window, &ws, &num))
	    {
		/* Already in this workspace? */
		for (k = 0; (unsigned long)k < num; k++)
		  if (ws[k] == pCurrent) break;

		/* Add to the workspace; XtRealloc takes a Cardinal byte count */
		if ((unsigned long)k >= num && num < UINT_MAX / sizeof(Atom) - 1)
		{
		    size_t nbytes = sizeof(Atom) * (num+1);
		    ws = (Atom*) XtRealloc((char*) ws, nbytes);
		    ws[num] = pCurrent;
		    DtWsmSetWorkspacesOccupied(display, window, ws, num + 1);
		}

		XFree((char *)ws);
	    }
	    else
	      /* Change the hints to reflect the current workspace */
	      DtWsmSetWorkspacesOccupied(display, window, &pCurrent, 1);
	}
    }
}

UIComponent::~UIComponent()
{
    // Make sure the widget hasn't already been destroyed
    
    if ( _w ) 
    {
	// Remove destroy callback so Xt can't call the callback
	// with a pointer to an object that has already been freed
	
	XtRemoveCallback ( _w, 
			  XmNdestroyCallback,
			  &UIComponent::widgetDestroyedCallback,
			  (XtPointer) this );	
    }
}

void
UIComponent::getResources( const XtResourceList resources, 
			   const int numResources )
{
    // Check for errors
    
    assert ( _w != NULL );
    assert ( resources != NULL );
    
    // Retrieve the requested resources relative to the 
    // parent of this object's base widget
    // Added support for doing getResources on the Application
    
    if ( XtParent( _w ) ) 
	XtGetSubresources ( XtParent( _w ), 
			    (XtPointer) this, 
			    _name,
			    className(),
			    resources, 
			    numResources,
			    NULL, 
			    0 );
    else 
	XtGetSubresources ( _w , 
			    (XtPointer) this, 
			    _name,
			    className(),
			    resources, 
			    numResources,
			    NULL, 
			    0 );
}

#ifndef CAN_INLINE_VIRTUALS
const char *const
UIComponent::className(void)
{
    return "UIComponent";
}
#endif /* ! CAN_INLINE_VIRTUALS */
