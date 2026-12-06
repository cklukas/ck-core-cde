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
 * (c) Copyright 1989, 1990, 1991, 1992 OPEN SOFTWARE FOUNDATION, INC. 
 * ALL RIGHTS RESERVED 
*/ 
/* 
 * Motif Release 1.2.1
*/
/*
 * (c) Copyright 1987, 1988, 1989, 1990 HEWLETT-PACKARD COMPANY */

/*
 * Included Files:
 */

#include "WmGlobal.h"
#include "WmICCC.h"
#include "WmProtocol.h"
#include "WmIPC.h"


/*
 * include extern functions
 */

#include "WmCDecor.h"
#include "WmCDInfo.h"
#include "WmFunction.h"
#include "WmIDecor.h"
#include "WmIPlace.h"
#include "WmIconBox.h"
#include "WmKeyFocus.h"
#include "WmPanelP.h"  /* for typedef in WmManage.h */
#include "WmManage.h"
#include "WmProperty.h"
#include "WmWinInfo.h"
#include "WmWinList.h"
#include "WmWinConf.h"
#include "WmWrkspace.h"
#include "UI.h"
#include <X11/Xatom.h>
#include <unistd.h>
#include <stdlib.h>


/*
 * Function Declarations:
 */

#include "WmMultiHead.h"
#include "WmWinState.h"
static void SlideWindowOut (ClientData *pCD);
static void UnmapClients (ClientData *pCD, unsigned int event_mask);
static void SetupWindowStateWithEventMask (ClientData *pCD, int newState, Time setTime, unsigned int event_mask);
typedef struct {
    int x;
    int y;
    unsigned int width;
    unsigned int height;
} WmAnimRect;

static Boolean GetWindowAnimRect (Window win, Window root, WmAnimRect *rect);
static Boolean GetClientFrameAnimRect (ClientData *pCD, WmAnimRect *rect);
static Boolean GetClientIconAnimRect (ClientData *pCD, WmAnimRect *rect);
static void AnimateWindowRect (WmScreenData *pSD, const WmAnimRect *startRect,
			       const WmAnimRect *endRect, unsigned char animMode);

static Boolean
IsOpenIconEligible (ClientData *pCD)
{
    Atom typeAtom;
    Atom actualType;
    int actualFormat;
    unsigned long nitems;
    unsigned long bytesAfter;
    Atom *typeList = nullptr;
    Atom skipTypes[6];
    int i;

    if (!pCD)
    {
        return False;
    }

    /* Skip transients / secondary windows */
    if (pCD->transientLeader || pCD->transientFor || pCD->bPseudoTransient)
    {
        return False;
    }

    /* Require icon image decoration */
    if (!(ICON_DECORATION(pCD) & ICON_IMAGE_PART))
    {
        return False;
    }

    /* Only iconize windows that can be minimized */
    if (!(pCD->clientFunctions & MWM_FUNC_MINIMIZE))
    {
        return False;
    }

    /* Best-effort EWMH type filter (utility/dialog/popup/etc.) */
    typeAtom = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE", True);
    if (typeAtom != None)
    {
        if (XGetWindowProperty(DISPLAY, pCD->client, typeAtom, 0L, 32L, False,
                               XA_ATOM, &actualType, &actualFormat, &nitems,
                               &bytesAfter, (unsigned char **)&typeList) == Success)
        {
            if (actualType == XA_ATOM && actualFormat == 32 && nitems > 0 && typeList)
            {
                skipTypes[0] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_DIALOG", True);
                skipTypes[1] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_UTILITY", True);
                skipTypes[2] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_POPUP_MENU", True);
                skipTypes[3] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU", True);
                skipTypes[4] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_TOOLTIP", True);
                skipTypes[5] = XInternAtom(DISPLAY, "_NET_WM_WINDOW_TYPE_SPLASH", True);

                for (i = 0; i < (int)nitems; i++)
                {
                    int j;
                    for (j = 0; j < 6; j++)
                    {
                        if (skipTypes[j] != None && typeList[i] == skipTypes[j])
                        {
                            XFree((char *)typeList);
                            return False;
                        }
                    }
                }
            }
            if (typeList)
            {
                XFree((char *)typeList);
            }
        }
    }

    return True;
}



/*
 * Global Variables:
 */
extern int firstTime;

static Boolean
GetWindowAnimRect (Window win, Window root, WmAnimRect *rect)
{
    XWindowAttributes attr;
    Window child;
    int rootX = 0;
    int rootY = 0;

    if (!win || !rect)
    {
        return False;
    }

    if (!XGetWindowAttributes (DISPLAY, win, &attr))
    {
        return False;
    }

    if (!XTranslateCoordinates (DISPLAY, win, root, 0, 0, &rootX, &rootY, &child))
    {
        return False;
    }

    rect->x = rootX;
    rect->y = rootY;
    rect->width = (unsigned int)attr.width;
    rect->height = (unsigned int)attr.height;
    return True;
}

static Boolean
GetClientFrameAnimRect (ClientData *pCD, WmAnimRect *rect)
{
    if (!pCD || !pCD->clientFrameWin)
    {
        return False;
    }
    return GetWindowAnimRect (pCD->clientFrameWin, ROOT_FOR_CLIENT(pCD), rect);
}

static Boolean
GetClientIconAnimRect (ClientData *pCD, WmAnimRect *rect)
{
    if (!pCD || !ICON_FRAME_WIN(pCD))
    {
        return False;
    }
    return GetWindowAnimRect (ICON_FRAME_WIN(pCD), ROOT_FOR_CLIENT(pCD), rect);
}

static void
AnimateWindowRect (WmScreenData *pSD, const WmAnimRect *startRect,
		   const WmAnimRect *endRect, unsigned char animMode)
{
    int dx, dy;
    int dw, dh;
    int maxDelta;
    int steps;
    int i;
    int x, y;
    unsigned int w, h;
    unsigned int startH, endH;
    long totalUsec;

    if (!pSD || !startRect || !endRect || animMode == WM_ANIM_NONE)
    {
        return;
    }

    startH = startRect->height;
    endH = endRect->height;
    if (animMode == WM_ANIM_TITLEBAR)
    {
        if (startH > 28) startH = 26;
        if (endH > 28) endH = 26;
        if (pSD->animSpeedMode == WM_ANIM_SPEED_VERY_QUICK)
            totalUsec = 95000L;
        else if (pSD->animSpeedMode == WM_ANIM_SPEED_SLOW)
            totalUsec = 310000L;
        else
            totalUsec = 175000L;
    }
    else
    {
        if (pSD->animSpeedMode == WM_ANIM_SPEED_VERY_QUICK)
            totalUsec = 120000L;
        else if (pSD->animSpeedMode == WM_ANIM_SPEED_SLOW)
            totalUsec = 380000L;
        else
            totalUsec = 220000L;
    }

    dx = endRect->x - startRect->x;
    dy = endRect->y - startRect->y;
    dw = (int)endRect->width - (int)startRect->width;
    dh = (int)endH - (int)startH;

    maxDelta = abs(dx);
    if (abs(dy) > maxDelta) maxDelta = abs(dy);
    if (abs(dw) > maxDelta) maxDelta = abs(dw);
    if (abs(dh) > maxDelta) maxDelta = abs(dh);

    steps = maxDelta / ((pSD->animSpeedMode == WM_ANIM_SPEED_SLOW) ? 18 : 25);
    if (animMode == WM_ANIM_TITLEBAR)
    {
        int maxSteps = (pSD->animSpeedMode == WM_ANIM_SPEED_SLOW) ? 40 : 28;
        if (steps < 8) steps = 8;
        if (steps > maxSteps) steps = maxSteps;
    }
    else
    {
        int maxSteps = (pSD->animSpeedMode == WM_ANIM_SPEED_SLOW) ? 60 : 50;
        if (steps < 10) steps = 10;
        if (steps > maxSteps) steps = maxSteps;
    }

    for (i = 0; i <= steps; i++)
    {
        x = startRect->x + (dx * i) / steps;
        y = startRect->y + (dy * i) / steps;
        w = (unsigned int)((int)startRect->width + (dw * i) / steps);
        h = (unsigned int)((int)startH + (dh * i) / steps);

        if (w == 0) w = 1;
        if (h == 0) h = 1;

        WindowOutline (x, y, w, h);
        XSync (DISPLAY, False);
        usleep ((useconds_t)(totalUsec / steps));
    }

    WindowOutline (0, 0, 0, 0);
    XSync (DISPLAY, False);
}


/******************************<->*************************************
 *
 *  SetClientState (pCD, newState, setTime)
 *
 *
 *  Description:
 *  -----------
 *  This function is used to change the state of a client window (between
 *  withdrawn, normal, minimized, maximized).
 *
 *
 *  Inputs:
 *  ------
 *  pCD = This is a pointer to the window data for the window that
 *        is to have its state changed. The fields that are used
 *        are clientState, ...
 *
 *  newState = This is the state that the client window is to be changed to.
 *
 *  setTime = timestamp for state setting operations
 *
 * 
 *  Outputs:
 *  -------
 *  pCD.clientState = new client state
 *
 ******************************<->***********************************/

void SetClientState (ClientData *pCD, int newState, Time setTime)
{
	SetClientStateWithEventMask(pCD, newState, setTime, (unsigned int)0);
} /* END OF FUNCTION SetClientState */

void SetClientStateWithEventMask (ClientData *pCD, int newState, Time setTime, unsigned int event_mask)
{
    ClientData *pcdLeader;
    int currentState;
    WmScreenData *pSD = PSD_FOR_CLIENT(pCD);
    Boolean notShowing = (newState & UNSEEN_STATE);

    currentState = pCD->clientState;
    if (currentState == newState)
    {
	/* no change in state */
	return;
    }


    /*
     * Undo the old state and setup the new state.  If this is a transient
     * window then insure that it is put in a state that is compatible
     * with its transient leader (e.g., it cannot be minimized separately).
     */

    pcdLeader = (pCD->transientLeader) ? FindTransientTreeLeader (pCD) : pCD;
    SetClientWsIndex (pCD);

    if (pCD->transientLeader)
    {
	if ((pcdLeader->clientState == MINIMIZED_STATE) &&
	    (newState != WITHDRAWN_STATE))
	{
	    newState = MINIMIZED_STATE;
	    if (notShowing)
	    {
		newState |= UNSEEN_STATE;
	    }
	}
	else if ((newState == MINIMIZED_STATE) &&
		 (pcdLeader->clientState != MINIMIZED_STATE))
	{
	    if (currentState == WITHDRAWN_STATE)
	    {
		newState = NORMAL_STATE;
	    if (notShowing)
	    {
		newState |= UNSEEN_STATE;
	    }
	    }
	    else
	    {
		newState = currentState;
	    if (notShowing)
	    {
		newState |= UNSEEN_STATE;
	    }
	    }
	}
	if (newState == currentState)
	{
	    return;
	}
    }

    switch (newState)
    {

        case UNSEEN_STATE | WITHDRAWN_STATE:
	{
	    /*
	     * Free window manager resources (frame and icon).  The
	     * WM_STATE property is set in WithdrawWindow.
	     */

	    UnManageWindow (pCD);
	    break;
	}

	case NORMAL_STATE:
	case MAXIMIZED_STATE:
	{
	    WmAnimRect startRect;
	    WmAnimRect frameRect;
	    Boolean doAnimate = False;
	    unsigned char animMode = WM_ANIM_NONE;

	    if ((currentState == MINIMIZED_STATE) &&
		(pSD->minAnimMode != WM_ANIM_NONE))
	    {
		animMode = pSD->minAnimMode;
		doAnimate = GetClientIconAnimRect (pCD, &startRect);
	    }
	    else if (((currentState == NORMAL_STATE) ||
		      (currentState == MAXIMIZED_STATE)) &&
		     (currentState != newState) &&
		     (pSD->maxAnimMode != WM_ANIM_NONE) &&
		     !(pCD->clientFlags & WM_INITIALIZATION) &&
		     !firstTime)
	    {
		animMode = pSD->maxAnimMode;
		doAnimate = GetClientFrameAnimRect (pCD, &startRect);
	    }

	    SetupWindowStateWithEventMask (pCD, newState, setTime, event_mask);

	    if (doAnimate &&
		GetClientFrameAnimRect (pCD, &frameRect))
	    {
		AnimateWindowRect (pSD, &startRect, &frameRect, animMode);
	    }
	    XMapWindow (DISPLAY, pCD->client);
	    XMapWindow (DISPLAY, pCD->clientFrameWin);
            WmStopWaiting();   /* in WmIPC.c */
	    break;
	}

	case MINIMIZED_STATE:
	{
	    Boolean clientHasFocus;
	    WmAnimRect frameRect;
	    WmAnimRect iconRect;
	    Boolean doAnimate = False;

	    /*
	     * Transient windows are minimized with the rest of the transient
	     * tree, including the transient leader.
	     */

	    if ((pCD->clientState == NORMAL_STATE) ||
		(pCD->clientState == MAXIMIZED_STATE))
	    {
		if (pSD->minAnimMode != WM_ANIM_NONE)
		{
		    doAnimate = (GetClientFrameAnimRect (pCD, &frameRect) &&
				 GetClientIconAnimRect (pCD, &iconRect));
		}

		if ((wmGD.keyboardFocus == pCD) ||
		    (pCD->transientChildren && wmGD.keyboardFocus &&
		     (pCD == FindTransientTreeLeader (wmGD.keyboardFocus))))
		{
		    clientHasFocus = True;
		}
		else
		{
		    clientHasFocus = False;
		}

		if (clientHasFocus ||
		  ((wmGD.nextKeyboardFocus == pCD) ||
		   (pCD->transientChildren && wmGD.keyboardFocus &&
		    (pCD == FindTransientTreeLeader (wmGD.nextKeyboardFocus)))))
	    	{
		    /*
		     * Give up the keyboard focus when minimized (including
		     * the case in which an associated transient window has
		     * the focus).  Immediately remove the focus indication
		     * from the window being minimized.
		     */

		    if (wmGD.autoKeyFocus &&
			(wmGD.keyboardFocusPolicy == KEYBOARD_FOCUS_EXPLICIT))
		    {
			AutoResetKeyFocus (pcdLeader, setTime);
		    }
		    else
		    {
		        Do_Focus_Key (nullptr, setTime, 
				ALWAYS_SET_FOCUS | WORKSPACE_IF_NULL);
		    }

		    if (clientHasFocus)
		    {
			SetKeyboardFocus (nullptr, 0);
		    }
		}

		/* unmap main client and all transients */
		UnmapClients (pCD, event_mask);
	    }

	    if (doAnimate)
	    {
		AnimateWindowRect (pSD, &frameRect, &iconRect, pSD->minAnimMode);
	    }

	    /*
	     * Display the icon for the minimized client.
	     */

	    if (ICON_FRAME_WIN(pCD)) 
	    {
		if (pCD->clientState & UNSEEN_STATE)
		{
		    if (pCD->iconWindow)
		    {
			XMapWindow (DISPLAY, pCD->iconWindow);
		    }
		    XMapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
		}

		ShowAllIconsForMinimizedClient (pCD);
	    }

	    if ((pSD->minAnimMode != WM_ANIM_NONE) &&
		!(pCD->clientFlags & WM_INITIALIZATION) &&
		!firstTime)
	    {
		StartMinimizeIconBlink(pCD);
	    }

	    SetClientWMState (pCD, IconicState, MINIMIZED_STATE);

	    if ((pSD->useIconBox) && P_ICON_BOX(pCD))
	    {
		if ((pCD->clientFlags & ICON_BOX) && ACTIVE_ICON_TEXT_WIN)
		{
		    /*
		     * Hide active icon text window and reparent it to
		     * root
		     */
		    HideActiveIconText((WmScreenData *)nullptr);
		    pSD->activeLabelParent = ACTIVE_ROOT;
		    XReparentWindow(DISPLAY, ACTIVE_ICON_TEXT_WIN , 
				ACTIVE_ROOT, 0, 0 );
		}
		if (ICON_FRAME_WIN(pCD))
		{
		    /* 
		     * force icon appearance in icon box to change 
		     */
		    IconExposureProc (pCD, True);
		}
	    }
	    break;
	}


        case UNSEEN_STATE | NORMAL_STATE:
        case UNSEEN_STATE | MAXIMIZED_STATE:
        case UNSEEN_STATE | MINIMIZED_STATE:
	{
	    if (wmGD.keyboardFocus == pCD)
	    {
		/*
		 * Give up the keyboard focus 
		 */
		Do_Focus_Key ((ClientData *)nullptr, 
			CurrentTime, ALWAYS_SET_FOCUS);
		SetKeyboardFocus (nullptr, 0);
	    }

	    if (!(pCD->clientState & UNSEEN_STATE) &&
		 (((pCD->clientState & ~UNSEEN_STATE) == NORMAL_STATE) ||
		  ((pCD->clientState & ~UNSEEN_STATE) == MAXIMIZED_STATE)))
	    {
		/* unmap main client and all transients */
		UnmapClients (pcdLeader, event_mask);

	    }
      
	    if (pCD->clientFrameWin) 
	    {
		if (!P_ICON_BOX(pCD))
		{
		    if (ICON_FRAME_WIN(pCD))
		    {
			XUnmapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
		    }
		    if (pCD->iconWindow)
			XUnmapWindow (DISPLAY, pCD->iconWindow);
		} 
	    }

	    switch (newState & ~UNSEEN_STATE)
	    {
	    case MINIMIZED_STATE:
		SetClientWMState (pCD, IconicState, newState);
		break;

	    case NORMAL_STATE:
	    case MAXIMIZED_STATE:
	    default:
		SetClientWMState (pCD, NormalState, newState);
		break;
	    }
        }
	break;
    }

    WmFpUpdateTrashOpenIcon (DISPLAY);

} /* END OF FUNCTION SetClientStateWithEventMask */



/*************************************<->*************************************
 *
 *  SetupWindowStateWithEventMask (pCD, newState, setTime, event_mask)
 *
 *
 *  Description:
 *  -----------
 *  This function is used to setup a client window in the Normal or Maximized
 *  state.
 *
 *
 *  Inputs:
 *  ------
 *  pCD = This is a pointer to the window data for the window that
 *        is to have its state changed.
 *
 *  newState = This is the state that the client window is to be changed to.
 *
 *  setTime = timestamp for state setting operations
 *
 *  event_mask = what to grab to prevent stray events going somewhere
 * 
 *  Outputs:
 *  -------
 *  pCD.clientState = new client state
 *
 *************************************<->***********************************/

static void SetupWindowStateWithEventMask (ClientData *pCD, int newState, 
	Time setTime, unsigned int event_mask)
{
    int currentState;
    int wsI, iplace;
    WmWorkspaceData *pWS_i;
    WmScreenData *pSD = PSD_FOR_CLIENT(pCD);

    currentState = pCD->clientState;

    /*
     * A transient window is not restored or maximized if the transient leader
     * is minimized.
     */

    if (newState == NORMAL_STATE)
    {
	if (pCD->maxConfig == True)
	{
	    /*
	     * The configuration function uses maxConfig to determine
	     * what the current configuration is (and then resets
	     * maxConfig) and uses the state paramenter to determine
	     * what the new configuration is.
	     */

	    ConfigureNewState (pCD); 
	}
    }
    else /* MAXIMIZED_STATE */
    {
	if (pCD->maxConfig == False)
	{
	    ConfigureNewState (pCD); 
        }
    }

    if (currentState == MINIMIZED_STATE)
    {
	Boolean clearIconFocus;

	/*
	 * give up keyboard focus 
	 */

	if ((wmGD.keyboardFocus == pCD) ||
	    (wmGD.nextKeyboardFocus == pCD))
	{
	    Do_Focus_Key (nullptr, setTime, ALWAYS_SET_FOCUS | WORKSPACE_IF_NULL);
	}

	if (wmGD.keyboardFocus == pCD)
	{
	    clearIconFocus = True;
	}
	else
	{
	    clearIconFocus = False;
	}

	/*
	 * The wm icon frame window and the client icon window
	 * (if it is being used) are mapped and the client window and
	 * client frame are unmapped.
	 */

	if (ICON_FRAME_WIN(pCD))
	{
	    if (pSD->useIconBox && P_ICON_BOX(pCD) && 
		!(pCD->clientFlags & ICON_BOX))
	    {
	        ShowClientIconState(pCD, newState);
	    }
	    else 
	    {
		if (!pSD->showOpenWindowIcons)
		{
		    Boolean doGrab = False;
    		    if (event_mask)
			doGrab = (Success == XGrabPointer 
				(DISPLAY, DefaultRootWindow(DISPLAY),
				False, event_mask, GrabModeAsync, GrabModeAsync,
				None, None, CurrentTime));
	            XUnmapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
	            if (pCD->iconWindow)
	            {
		        XUnmapWindow (DISPLAY, pCD->iconWindow);
	            }
    		    if (event_mask && doGrab)
		    {
			    XEvent event;
			    XMaskEvent(DISPLAY, event_mask, &event);
			    XUngrabPointer(DISPLAY,CurrentTime);
		    }
	            if (wmGD.iconAutoPlace) 
	            {
                        for (wsI = 0; wsI < pCD->numInhabited; wsI++)
		        {
			    iplace = pCD->pWsList[wsI].iconPlace;
			    if (iplace != NO_ICON_PLACE)
			    {
			        pWS_i = GetWorkspaceData (pCD->pSD,
						    pCD->pWsList[wsI].wsID);
			        pWS_i->IPData.placeList[iplace].pCD = 
				        nullptr;
			    }
		        }
	            }
		}
		else
		{
		    XMapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
		    if (pCD->iconWindow)
		    {
			XMapWindow (DISPLAY, pCD->iconWindow);
		    }
		    IconExposureProc (pCD, True);
		}
	    }

	    if (clearIconFocus)
	    {
		ClearFocusIndication (pCD, False /*no refresh*/);
		wmGD.keyboardFocus = nullptr;
	    }
	}
    }
    if ((currentState != NORMAL_STATE) && (currentState != MAXIMIZED_STATE))
    {
	/*
	 * Note that maximized state is considered a NormalState in
	 * the ICCC.  SetClientWMState also sets the state in the
	 * client data.
	 */

	if (currentState == MINIMIZED_STATE)
	{
	    /*
	     * Raise the window(s) when they are deiconified.
	     */

	    pCD->clientState = newState;
		    wmGD.bSuspendSecondaryRestack = True;
	    F_Raise (nullptr, pCD, nullptr);
		    wmGD.bSuspendSecondaryRestack = False;
	}

	if ( (!(pCD->clientFlags & ICON_BOX)) || 
	     ((pCD->clientFlags & ICON_BOX) && (!(firstTime))) )
	{
	  if ((currentState == WITHDRAWN_STATE) && 
	      (pCD->dtwmBehaviors & DtWM_BEHAVIOR_SUBPANEL) &&
	      !(pCD->transientChildren))
	  {
	      if (pCD->dtwmBehaviors & DtWM_BEHAVIOR_SUB_RESTORED)
	      {
		  pCD->dtwmBehaviors &= ~DtWM_BEHAVIOR_SUB_RESTORED;
		  pCD->dtwmBehaviors &= ~DtWM_BEHAVIOR_SUBPANEL;
		  XMapWindow (DISPLAY, pCD->client);
		  XMapWindow (DISPLAY, pCD->clientFrameWin);
	      }
	      else
	      {
		  SlideWindowOut (pCD);
	      }
	  }
	  else
	    MapClientWindows (pCD);
	}


	/*
	 * Set the WM_STATE property of the window and any associated
	 * transients, along with the clientState value.  The call
	 * is made with an indication of NORMAL_STATE to insure
	 * that transient window clientState values are setup
	 * correctly.  The top-level window clientState is set later.
	 */

	SetClientWMState (pCD, NormalState, NORMAL_STATE);
    }
    pCD->clientState = newState;

    if ((wmGD.keyboardFocusPolicy == KEYBOARD_FOCUS_EXPLICIT) &&
	(currentState == MINIMIZED_STATE) && wmGD.deiconifyKeyFocus)
    {
	ClientData *pcdFocus;

	pcdFocus = FindTransientFocus (pCD);
	if (pcdFocus)
	{
	    Do_Focus_Key (pcdFocus, setTime, ALWAYS_SET_FOCUS);
	}
    }

    if ( pSD->useIconBox &&  P_ICON_BOX(pCD) &&
	 (!(pCD->clientFlags & ICON_BOX)) && (ICON_FRAME_WIN(pCD)))
    {
	/* 
	 * force icon appearance in icon box to change 
	 */

	IconExposureProc (pCD, True);
    }
    else if (ICON_FRAME_WIN(pCD) && !(newState & UNSEEN_STATE) &&
	     pSD->showOpenWindowIcons)
    {
	/* force icon appearance change for root icons on state transitions */
	IconExposureProc (pCD, True);
    }

    if (pSD->showOpenWindowIcons &&
	((newState & ~UNSEEN_STATE) == NORMAL_STATE ||
	 (newState & ~UNSEEN_STATE) == MAXIMIZED_STATE) &&
	!(newState & UNSEEN_STATE))
    {
	ShowAllIconsForOpenClient (pCD);
    }

} /* END OF FUNCTION SetupWindowStateWithEventMask */




/*************************************<->*************************************
 *
 *  ConfigureNewState (pcd)
 *
 *
 *  Description:
 *  -----------
 *  Configure the window to a new state
 *
 *
 *  Inputs:
 *  ------
 *  pcd		- pointer to client data
 * 
 *  Outputs:
 *  -------
 *
 *
 *  Comments:
 *  --------
 *  o This is only good for going between NORMAL and MAXIMIZED state.
 * 
 *************************************<->***********************************/

void ConfigureNewState (ClientData *pcd)
{
    Atom hints[3] = {
	wmGD.xa__NET_WM_STATE_FULLSCREEN,
	wmGD.xa__NET_WM_STATE_MAXIMIZED_VERT,
	wmGD.xa__NET_WM_STATE_MAXIMIZED_HORZ
    };

    if (pcd->maxConfig && !pcd->fullscreen)
    {
	pcd->maxConfig = FALSE;
	RegenerateClientFrame(pcd);
	XResizeWindow (DISPLAY, pcd->client,
			   (unsigned int) pcd->clientWidth, 
			   (unsigned int) pcd->clientHeight);
    }
    else
    {
	long decor = pcd->decor;

	if (pcd->fullscreen)
	{
	    pcd->decor = WM_DECOR_NONE;
	    SetClientOffset (pcd);
	}

	GetMaxInfo (pcd, &pcd->maxX, &pcd->maxY, &pcd->maxWidth,
		    &pcd->maxHeight);

	XResizeWindow (DISPLAY, pcd->client,
			   (unsigned int) pcd->maxWidth, 
			   (unsigned int) pcd->maxHeight);
	pcd->maxConfig = TRUE;
	RegenerateClientFrame(pcd);

	if (pcd->fullscreen)
	{
	    pcd->decor = decor;
	    SetClientOffset (pcd);
	}
    }

    UpdateNetWmState (pcd->client, hints, sizeof(hints) / sizeof(hints[0]),
		      _NET_WM_STATE_REMOVE);

    if (pcd->maxConfig)
    {
	unsigned long offset, nhints;

	if (pcd->fullscreen)
	{
	    offset = 0;
	    nhints = 1;
	}
	else
	{
	    offset = 1;
	    nhints = 2;
	}

	UpdateNetWmState (pcd->client, &hints[offset], nhints,
			  _NET_WM_STATE_ADD);
    }

    SendConfigureNotify (pcd);

    if ((pcd->clientFlags & ICON_BOX) && pcd->thisIconBox)
    {
	XSync (DISPLAY, False);
	CheckIconBoxResize (pcd, CWWidth | CWHeight,
			    pcd->maxConfig ? pcd->maxWidth : pcd->clientWidth,
			    pcd->maxConfig ? pcd->maxHeight : pcd->clientHeight);
    }

    /*
     * Force repaint if size doesn't change to update frame appearance.
     */

    if ((pcd->clientWidth == pcd->maxWidth) &&
        (pcd->clientHeight == pcd->maxHeight))
    {
	FrameExposureProc (pcd);
    }

} /* END OF FUNCTION ConfigureNewState */



/*************************************<->*************************************
 *
 *  UnmapClients (pCD, event_mask)
 *
 *
 *  Description:
 *  -----------
 *  Unmap the window(s).  The indicated client may be the head of a transient
 *  tree - if it is unmap all windows in the transient tree.
 *
 *
 *  Inputs:
 *  ------
 *  pCD = pointer to client data of window(s) to be unmapped
 *  event_mask = what to grab to prevent stray events going somewhere. Our
 *	passive grab has just been activated -- but it is dropped when the
 * 	window is unmapped and the ButtonRelease event can go to the window
 *	now exposed. Avoid this by grabbing the ButtonRelease before the unmap
 *	and swallowing it.
 *	Also done for icon being unmapped.
 *
 *************************************<->***********************************/

static void UnmapClients (ClientData *pCD, unsigned int event_mask)
{
    ClientData *pNext;
    Boolean doGrab = False;

    pNext = pCD->transientChildren;
    while (pNext)
    {
	/* unmap all children first */
	if (pNext->transientChildren)
	    UnmapClients (pNext, (unsigned int) 0);

	/* then unmap all siblings at this level */
	XUnmapWindow (DISPLAY, pNext->clientFrameWin);
	XUnmapWindow (DISPLAY, pNext->client);
	pNext->wmUnmapCount++;
	pNext = pNext->transientSiblings;
    }

    if (event_mask)
	doGrab = (Success == XGrabPointer (DISPLAY, DefaultRootWindow(DISPLAY),
		False, event_mask, GrabModeAsync, GrabModeAsync,
		None, None, CurrentTime));
    /* unmap this primary window */
    XUnmapWindow (DISPLAY, pCD->clientFrameWin); 
    XUnmapWindow (DISPLAY, pCD->client);
    if (event_mask && doGrab)
	{
	XEvent event;
	XMaskEvent(DISPLAY, event_mask, &event);
	XUngrabPointer(DISPLAY,CurrentTime);
	}
    pCD->wmUnmapCount++;

} /* END OF FUNCTION UnmapClients */



/*************************************<->*************************************
 *
 *  SetClientWMState (pCD, wmState, mwmState)
 *
 *
 *  Description:
 *  -----------
 *  Set a new window manage state for a client window or a tree of transient
 *  client windows.
 *
 *  Inputs:
 *  ------
 *  pCD	= pointer to  client data
 *
 *  wmState = new state for WM_STATE property
 *
 *  mwmState = mwm client state
 *
 *************************************<->***********************************/

void SetClientWMState (ClientData *pCD, int wmState, int mwmState)
{
    ClientData *pNext;
    Boolean bToUnseen;

    bToUnseen = (mwmState & UNSEEN_STATE) != 0;
    mwmState &= ~UNSEEN_STATE;

    SetClientWsIndex (pCD);
    pNext = pCD->transientChildren;
    while (pNext)
    {
	if (pNext->transientChildren)
	{
	    SetClientWMState (pNext, wmState, mwmState);
	}

        SetClientWsIndex (pNext);
	SetWMState (pNext->client, wmState, ICON_FRAME_WIN(pNext));
	if (pNext->maxConfig && mwmState == NORMAL_STATE)
	{
	    pNext->clientState = MAXIMIZED_STATE;
	}
	else if (!pNext->maxConfig && mwmState == MAXIMIZED_STATE)
	{
	    pNext->clientState = NORMAL_STATE;
	}
	else
	{
	    pNext->clientState = mwmState;
	}
	if (bToUnseen)
	    pNext->clientState |= UNSEEN_STATE;
	pNext = pNext->transientSiblings;
    }

    SetWMState (pCD->client, wmState, ICON_FRAME_WIN(pCD));
    pCD->clientState = mwmState;
    if (bToUnseen)
	pCD->clientState |= UNSEEN_STATE;

} /* END OF FUNCTION SetClientWMState */

#define SLIDE_UP_PERCENTAGE	5
#define SLIDE_UP_DIVISOR	(100/SLIDE_UP_PERCENTAGE)
#define SLIDE_UP_INTERVAL	15

/******************************<->*************************************
 *
 * void SlideOutTimerProc (client_data, id)
 *
 *  Description:
 *  -----------
 *  An XtTimerCallbackProc to process slide up mapping of a panel
 *
 *  Inputs:
 *  ------
 *  client_data = pointer to a SlideOutRec
 * 
 *  Outputs:
 *  -------
 *  
 *
 *  Comments:
 *  --------
 ******************************<->***********************************/
void
CancelSlideOut (ClientData *pCD)
{
    SlideOutRec *pSOR;

    if (pCD == nullptr || pCD->pSOR == nullptr)
    {
	return;
    }

    pSOR = pCD->pSOR;
    pCD->pSOR = nullptr;

    if (pSOR->timerId != (XtIntervalId)0)
    {
	XtRemoveTimeOut (pSOR->timerId);
	pSOR->timerId = (XtIntervalId)0;
    }
    if (pSOR->coverWin != None)
    {
	XDestroyWindow (DISPLAY, pSOR->coverWin);
	pSOR->coverWin = None;
    }
    if (wmGD.iSlideUpsInProgress > 0)
    {
	wmGD.iSlideUpsInProgress -= 1;
    }
    XtFree ((char *)pSOR);
}

void
SlideOutTimerProc ( XtPointer client_data, XtIntervalId *id)
{
    SlideOutRec *pSOR = (SlideOutRec *) client_data;
    Boolean bDone = False;

    (void)id;
    if (pSOR)
    {
	pSOR->timerId = (XtIntervalId)0;
	if (pSOR->pCD == nullptr)
	{
	    if (pSOR->coverWin != None)
	    {
		XDestroyWindow (DISPLAY, pSOR->coverWin);
	    }
	    XtFree ((char *)pSOR);
	    if (wmGD.iSlideUpsInProgress > 0)
	    {
		wmGD.iSlideUpsInProgress -= 1;
	    }
	    return;
	}
	/*
	 * compute next increment;
	 */
	switch (pSOR->direction)
	{
	    case SLIDE_NORTH:
		if (pSOR->mapping)
		{
		    pSOR->currY -= pSOR->incHeight;
		    pSOR->currHeight += pSOR->incHeight;
		    if ((pSOR->currY < pSOR->pCD->frameInfo.y) ||
			(pSOR->currHeight > pSOR->pCD->frameInfo.height))
		    {
			pSOR->currY = pSOR->pCD->frameInfo.y;
			pSOR->currHeight = pSOR->pCD->frameInfo.height;
		    }
		    bDone = (pSOR->currY == pSOR->pCD->frameInfo.y);
		}
		else 
		{
		    pSOR->currY += pSOR->incHeight;
		    if (pSOR->incHeight >= pSOR->currHeight)
		    {
			pSOR->currHeight = 0;
			bDone = True;
		    }
		    else
		    {
			pSOR->currHeight -= pSOR->incHeight;
		    }
		}
		break;

	    case SLIDE_SOUTH:
		if (pSOR->mapping)
		{
		    pSOR->currHeight += pSOR->incHeight;
		    if (pSOR->currHeight > pSOR->pCD->frameInfo.height)
		    {
			pSOR->currHeight = pSOR->pCD->frameInfo.height;
		    }
		    bDone = 
		      (pSOR->currHeight == pSOR->pCD->frameInfo.height);
		}
		else
		{
		    if (pSOR->incHeight >= pSOR->currHeight)
		    {
			pSOR->currHeight = 0;
			bDone = True;
		    }
		    else
		    {
			pSOR->currHeight -= pSOR->incHeight;
		    }
		}
		break;
	}

	/*
	 * do next slide-up
	 */
	if (pSOR->currHeight > 0)
	{
	    XMoveResizeWindow (DISPLAY, pSOR->coverWin, 
		pSOR->currX, pSOR->currY,
		pSOR->currWidth, pSOR->currHeight);

	    XMoveResizeWindow (DISPLAY, pSOR->pCD->clientFrameWin, 
	        pSOR->currX, pSOR->currY, 
		pSOR->currWidth, pSOR->currHeight);
	}
	
	/*
	 * See if we need to continue
	 */
	if (bDone)
	{
	    ClientData *pCD = pSOR->pCD;
	    Boolean wasMapping = pSOR->mapping;
	    Widget wSubpanel = pSOR->wSubpanel;
	    Window coverWin = pSOR->coverWin;

	    /*
	     * Detach and clean up before unmanaging or notifying, because
	     * XtUnmanageChild() may withdraw and free pCD.
	     */
	    if (pCD != nullptr && pCD->pSOR == pSOR)
	    {
		pCD->pSOR = nullptr;
	    }
	    if (coverWin != None)
	    {
		XDestroyWindow (DISPLAY, coverWin);
	    }
	    XtFree ((char *)pSOR);
	    if (wmGD.iSlideUpsInProgress > 0)
	    {
		wmGD.iSlideUpsInProgress -= 1;
	    }

	    if (!wasMapping)
	    {
		/* Time to really unmanage the slide-up */
		if (wSubpanel != nullptr)
		{
		    XtUnmanageChild (wSubpanel);
		}
	    }
	    else if (pCD != nullptr)
	    {
		WmSubpanelPosted (DISPLAY1, pCD->client);
		SendConfigureNotify(pCD);
	    }
	}
	else
	{
	    /* re-arm the timer */
	    pSOR->timerId = XtAppAddTimeOut(wmGD.mwmAppContext, pSOR->interval,
			    SlideOutTimerProc, (XtPointer)pSOR);
	    XSync (DISPLAY, False);
	}
    }

} /* END OF FUNCTION SlideOutTimerProc */



/*************************************<->*************************************
 *
 *  SlideWindowOut (pCD)
 *
 *
 *  Description:
 *  -----------
 *  Maps a window with a slide-out effect.
 *
 *
 *  Inputs:
 *  ------
 *  pCD	= pointer to  client data
 *
 *  Comment:
 *  -------
 *  Only supports slide-up or slide-down 
 * 
 *************************************<->***********************************/

static void
SlideWindowOut (ClientData *pCD)
{
    SlideOutRec *pSOR;

    if (pCD->pSOR)
    {
	pSOR = pCD->pSOR;

	/*
	 *  Hmmm. We're already sliding this window.
	 *  If we're supposed to go in the other direction,
	 *  then turn it around.
	 */
	if (pSOR->mapping == True)
	{
	    /*
	     * We're already mapping this guy, ignore this
	     * and finish what we've already got going.
	     */
	    return;
	}
	else
	{
	    /*
	     * We're not mapping this guy. Reverse course!!
	     */
	    pSOR->mapping = True;

	    /* insure the client window is mapped */
	    XMapWindow (DISPLAY, pCD->client);

	    /* handle the rest on the next timeout */
	    return;
	}
    }

    /* map the primary window */
    XMapWindow (DISPLAY, pCD->client);
    pSOR = (SlideOutRec *) XtMalloc (sizeof(SlideOutRec));
    if (pSOR)
    {
	/*
	 * Compute this ahead of time so we can check against
	 * the window size. If the window is short, we'll
	 * just map it, avoiding a lot of processing.
	 */
	pSOR->incHeight = (Dimension) (DisplayHeight(DISPLAY, 
			SCREEN_FOR_CLIENT(pCD))/SLIDE_UP_DIVISOR);
    }

    if ((pCD->slideDirection != SLIDE_NOT) && pSOR &&
	(pSOR->incHeight < pCD->frameInfo.height))
    {
	XSetWindowAttributes window_attribs;
	XWindowChanges window_changes;
	unsigned long mask;

	/* 
	 * Set up data for processing slide up
	 */
	pSOR->pCD = pCD;
	pSOR->coverWin = None;
	pSOR->interval = SLIDE_UP_INTERVAL;
	pSOR->direction = pCD->slideDirection;
	pSOR->mapping = True;
	pSOR->wSubpanel = nullptr;
	pSOR->timerId = (XtIntervalId)0;
	pSOR->pCD->pSOR = pSOR;
	
	switch (pSOR->direction)
	{
	    case SLIDE_NORTH:
		pSOR->incWidth = 0;
		pSOR->currWidth = pCD->frameInfo.width;
		pSOR->currHeight = pSOR->incHeight;
		pSOR->currX = pCD->frameInfo.x;
		pSOR->currY = pCD->frameInfo.y + 
		    (pCD->frameInfo.height - pSOR->currHeight);
		break;

	    case SLIDE_SOUTH:
		pSOR->incWidth = 0;
		pSOR->currWidth = pCD->frameInfo.width;
		pSOR->currHeight = pSOR->incHeight;
		pSOR->currX = pCD->frameInfo.x;
		pSOR->currY = pCD->frameInfo.y;
		break;
	}

	/*
	 * Create screening window to hide the slide-up from button
	 * events until it is all the way up.
	 */
	mask = CWOverrideRedirect;
	window_attribs.override_redirect = True;
	pSOR->coverWin = XCreateWindow(DISPLAY,
			    RootWindow (DISPLAY, SCREEN_FOR_CLIENT(pCD)),
			    pSOR->currX, pSOR->currY, 
			    pSOR->currWidth, pSOR->currHeight, 0,
			    CopyFromParent,InputOnly,CopyFromParent,
			    mask, &window_attribs);

	/* 
	 * Put screen window above the slide-up client
	 */
        mask = CWStackMode | CWSibling;
        window_changes.stack_mode = Above;
        window_changes.sibling = pCD->clientFrameWin;
        XConfigureWindow (DISPLAY, pSOR->coverWin, mask, &window_changes);

	/*
	 * Start slide-up processing
	 */ 
	XMoveResizeWindow (DISPLAY, pSOR->coverWin, pSOR->currX, pSOR->currY,
	    pSOR->currWidth, pSOR->currHeight);
	XMoveResizeWindow (DISPLAY, pCD->clientFrameWin, 
	    pSOR->currX, pSOR->currY, pSOR->currWidth, pSOR->currHeight);
	XMapWindow (DISPLAY, pSOR->coverWin);
	XMapWindow (DISPLAY, pCD->clientFrameWin);
	XSync (DISPLAY, False);

	pSOR->timerId = XtAppAddTimeOut(wmGD.mwmAppContext, pSOR->interval,
			SlideOutTimerProc, (XtPointer)pSOR);
	
	wmGD.iSlideUpsInProgress += 1;

    }
    else
    {
	/*
	 * Not sliding because no direction specified or our window
	 * is just a little guy.
	 */
	XMapWindow (DISPLAY, pCD->clientFrameWin);
	if (pSOR) 
	{
	    XtFree ((char *) pSOR);
	    pCD->pSOR = nullptr;
	}
    }

} /* END OF FUNCTION SlideOutWindow */



/*************************************<->*************************************
 *
 *  SlideSubpanelBackIn (pCD, wSubpanel)
 *
 *
 *  Description:
 *  -----------
 *  Slides a subpanel back in
 *
 *
 *  Inputs:
 *  ------
 *  pCD	= pointer to  client data
 *  wSubpanel = subpanel widget to unmanage
 *
 *  Comment:
 *  -------
 * 
 *************************************<->***********************************/

void
SlideSubpanelBackIn (ClientData *pCD, Widget wSubpanel)
{
    SlideOutRec *pSOR;

    if (pCD->pSOR)
    {
	pSOR = pCD->pSOR;

	/*
	 *  Hmmm. We're already sliding this window.
	 *  If we're supposed to go in the other direction,
	 *  then turn it around.
	 */
	if (pSOR->mapping == False)
	{
	    /*
	     * We're already unmapping this guy, ignore this
	     * and finish what we've already got going.
	     */
	    return;
	}
	else
	{
	    /*
	     * We're mapping this guy. Reverse course!!
	     */
	    pSOR->mapping = False;
	    pSOR->wSubpanel = wSubpanel;

	    /* handle the rest on the next timeout */
	    return;
	}
    }

    pSOR = (SlideOutRec *) XtMalloc (sizeof(SlideOutRec));
    if (pSOR)
    {
	/*
	 * Compute this ahead of time to check if our window
	 * is short. If it is, we'll just unmap it, avoiding
	 * a lot of extra work.
	 */
	pSOR->incHeight = (Dimension) (DisplayHeight(DISPLAY, 
		SCREEN_FOR_CLIENT(pCD))/SLIDE_UP_DIVISOR);
    }

    if ((pCD->slideDirection != SLIDE_NOT) && pSOR &&
	(pSOR->incHeight < pCD->frameInfo.height))
    {
	XSetWindowAttributes window_attribs;
	XWindowChanges window_changes;
	unsigned long mask;

	/* 
	 * Set up data for processing slide up
	 */
	pSOR->pCD = pCD;
	pSOR->coverWin = None;
	pSOR->interval = SLIDE_UP_INTERVAL;
	pSOR->direction = pCD->slideDirection;
	pSOR->mapping = False;
	pSOR->wSubpanel = wSubpanel;
	pSOR->timerId = (XtIntervalId)0;
	pSOR->pCD->pSOR = pSOR;
	
	pSOR->incWidth = 0;
	pSOR->currWidth = pCD->frameInfo.width;
	pSOR->currHeight = pCD->frameInfo.height;
	pSOR->currX = pCD->frameInfo.x;
	pSOR->currY = pCD->frameInfo.y;

	switch (pSOR->direction)
	{
	    case SLIDE_NORTH:
		pSOR->currHeight -= pSOR->incHeight;
		pSOR->currY += pSOR->incHeight;
		break;

	    case SLIDE_SOUTH:
		pSOR->currHeight -= pSOR->incHeight;
		break;
	}

	/*
	 * Create screening window to hide the slide-up from button
	 * events until it is all the way up.
	 */
	mask = CWOverrideRedirect;
	window_attribs.override_redirect = True;
	pSOR->coverWin = XCreateWindow(DISPLAY,
			    RootWindow (DISPLAY, SCREEN_FOR_CLIENT(pCD)),
			    pSOR->currX, pSOR->currY, 
			    pSOR->currWidth, pSOR->currHeight, 0,
			    CopyFromParent,InputOnly,CopyFromParent,
			    mask, &window_attribs);

	/* 
	 * Put screen window above the slide-up client
	 */
	mask = CWStackMode | CWSibling;
	window_changes.stack_mode = Above;
	window_changes.sibling = pCD->clientFrameWin;
	XConfigureWindow (DISPLAY, pSOR->coverWin, mask, &window_changes);

	/*
	 * Start slide-up processing
	 */ 
	XMapWindow (DISPLAY, pSOR->coverWin);

	if (pSOR->currHeight > 0)
	{
	    XMoveResizeWindow (DISPLAY, pCD->clientFrameWin, 
		pSOR->currX, pSOR->currY, 
		pSOR->currWidth, pSOR->currHeight);

	    XMoveResizeWindow (DISPLAY, pSOR->coverWin, 
		pSOR->currX, pSOR->currY, 
		pSOR->currWidth, pSOR->currHeight);

	    XSync (DISPLAY, False);
	}

	pSOR->timerId = XtAppAddTimeOut(wmGD.mwmAppContext, pSOR->interval,
			SlideOutTimerProc, (XtPointer)pSOR);

	wmGD.iSlideUpsInProgress += 1;

    }
    else
    {
	/*
	 * Not sliding because no direction specified or our window
	 * is just a little guy.
	 */
	/* Just unmanage the slide-up */
	XtUnmanageChild (wSubpanel);
	if (pSOR) 
	{
	    XtFree ((char *) pSOR);
	    pCD->pSOR = nullptr;
	}
    }

} /* END OF FUNCTION SlideOutWindow */


/*************************************<->*************************************
 *
 *  MapClientWindows (pCD)
 *
 *
 *  Description:
 *  -----------
 *  Maps the window.  If this is a transient tree then all the windows in
 *  the transient tree are mapped.
 *
 *
 *  Inputs:
 *  ------
 *  pCD	= pointer to  client data
 * 
 *************************************<->***********************************/

void MapClientWindows (ClientData *pCD)
{
    ClientData *pNext;


    pNext = pCD->transientChildren;
    while (pNext)
    {
	/* map all transient children first */
	if (pNext->transientChildren)
	{
	    MapClientWindows (pNext);
	}

	/* then map all siblings at this level */
	XMapWindow (DISPLAY, pNext->client);
	XMapWindow (DISPLAY, pNext->clientFrameWin);

	pNext = pNext->transientSiblings;
    }

    /* map the primary window */
    XMapWindow (DISPLAY, pCD->client);
    XMapWindow (DISPLAY, pCD->clientFrameWin);

} /* END OF FUNCTION MapClientWindows */



/*************************************<->*************************************
 *
 *  ShowIconForMinimizedClient (pWS, pCD)
 *
 *
 *  Description:
 *  -----------
 *  This function shows the icon for the specified client.  If the icon
 *  is in an icon box then the "minimized" icon is displayed.  If the icon
 *  is on the root window it is mapped.
 * 
 *
 *  Inputs:
 *  ------
 *  pWS = pointer to workspace data
 *  pCD	= pointer to  client data
 *
 *************************************<->***********************************/

void ShowIconForMinimizedClient (WmWorkspaceData *pWS, ClientData *pCD)
{
    WmScreenData *pSD = PSD_FOR_CLIENT(pCD);

    /*
     * Handle auto-placement for root icons (icons not in an icon
     * box).
     */
    if (wmGD.iconAutoPlace && !P_ICON_BOX(pCD))
    {
        if ((ICON_PLACE(pCD) == NO_ICON_PLACE) ||
	    ((pWS->IPData.placeList[ICON_PLACE(pCD)].pCD) &&
	     (pWS->IPData.placeList[ICON_PLACE(pCD)].pCD != pCD)))
        {
            /*
             * Icon place not defined or occupied by another client,
	     * find a free place to put the icon.
             */

	    if ((ICON_PLACE(pCD) = GetNextIconPlace (&pWS->IPData)) 
		== NO_ICON_PLACE)
	    {
	        ICON_PLACE(pCD) = 
		    CvtIconPositionToPlace (&pWS->IPData,
							 pCD->clientX,
			               	                 pCD->clientY);
	    }
	    CvtIconPlaceToPosition (&pWS->IPData, ICON_PLACE(pCD), 
				    &ICON_X(pCD), &ICON_Y(pCD));

        }

        pWS->IPData.placeList[ICON_PLACE(pCD)].pCD = pCD;
    }

    /*
     * If icon on root window and this workspace is active, the
     * make sure it's in the right place.
     */
    if ((pWS == pSD->pActiveWS) && !P_ICON_BOX(pCD))
    {
	XResizeWindow (DISPLAY, ICON_FRAME_WIN(pCD),
	    (unsigned int) ICON_WIDTH(pCD),
	    (unsigned int) ICON_HEIGHT(pCD));
	XMoveWindow (DISPLAY, ICON_FRAME_WIN(pCD), 
	    ICON_X(pCD), ICON_Y(pCD));
    }

    if (pCD->iconWindow)
    {
        XMapWindow (DISPLAY, pCD->iconWindow);
    }

    if ((pSD->useIconBox) && P_ICON_BOX(pCD))
    {
        ShowClientIconState (pCD, MINIMIZED_STATE );
    }
    else
    {
	XWindowChanges windowChanges;

	/*
	 * Map the icon on the screen at the appropriate place in the 
	 * window stack.
	 */

	if (wmGD.lowerOnIconify)
	{
	    if ((&pCD->iconEntry != pSD->lastClient) &&
		(pSD->lastClient))
	    {
		if (pSD->lastClient->type == MINIMIZED_STATE)
		{
		    windowChanges.sibling = 
			ICON_FRAME_WIN(pSD->lastClient->pCD);
		}
		else
		{
		    windowChanges.sibling =
			pSD->lastClient->pCD->clientFrameWin;
		}
		windowChanges.stack_mode = Below;
		XConfigureWindow (DISPLAY, ICON_FRAME_WIN(pCD),
		    		  (CWSibling | CWStackMode), &windowChanges);
		MoveEntryInList (pWS, &pCD->iconEntry, 
		    False /*on bottom*/, nullptr);
	    }
	}
	else
	{
	    windowChanges.sibling = pCD->clientFrameWin;
	    windowChanges.stack_mode = Below;
	    XConfigureWindow (DISPLAY, ICON_FRAME_WIN(pCD),
	    		      (CWSibling | CWStackMode), &windowChanges);
	    MoveEntryInList (pWS, &pCD->iconEntry, False /*below*/,
			     &pCD->clientEntry);
	}

	if (pWS == pSD->pActiveWS)
	{
	    XMapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
	    IconExposureProc (pCD, True);
	    UpdateNetWmIconGeometry (pCD);
	}
    }

} /* END OF FUNCTION ShowIconForMinimizedClient */

/*************************************<->*************************************
 *
 *  ShowAllIconsForMinimizedClient (pCD)
 *
 *
 *  Description:
 *  -----------
 *  This function places icons in all the workspaces for the minimized
 *  client. Since there is only one clientState per client (not per
 *  workspace), this loops over all workspace in which the client
 *  resides and places an icon in each.
 * 
 *
 *  Inputs:
 *  ------
 *  pCD	= pointer to  client data
 *
 *  Comments:
 *  ---------
 *  This operates by setting up the currentWsc index for each workspace
 *  and calling ShowIconForMinimizedClient, which makes heavy use of
 *  the macros that use the currentWsc index.
 *
 *************************************<->***********************************/

void ShowAllIconsForMinimizedClient (ClientData *pCD)
{
    int saveWsc = pCD->currentWsc;
    int tmpWsc;
    WmWorkspaceData *pWS;

    for (tmpWsc = 0; tmpWsc < pCD->numInhabited; tmpWsc++)
    {
	pCD->currentWsc = tmpWsc;
	pWS = GetWorkspaceData (PSD_FOR_CLIENT(pCD),
				    pCD->pWsList[tmpWsc].wsID);
	ShowIconForMinimizedClient(pWS, pCD);
    }
    
    pCD->currentWsc = saveWsc;

} /* END OF FUNCTION ShowAllIconsForMinimizedClient */


/*************************************<->*************************************
 *
 *  ShowIconForOpenClient (pWS, pCD)
 *
 *  Description:
 *  -----------
 *  This function shows the icon for a non-minimized client when the
 *  showOpenWindowIcons resource is enabled. It shares placement with
 *  the minimized icon so iconify simply restyles the same icon.
 *
 *************************************<->***********************************/

void ShowIconForOpenClient (WmWorkspaceData *pWS, ClientData *pCD)
{
    WmScreenData *pSD = PSD_FOR_CLIENT(pCD);

    if (!pSD->showOpenWindowIcons || (pCD->clientState & UNSEEN_STATE))
    {
	return;
    }

    if (!IsOpenIconEligible(pCD))
    {
        return;
    }

    if (pSD->useIconBox && P_ICON_BOX(pCD))
    {
        ShowClientIconState (pCD, (pCD->clientState & ~UNSEEN_STATE));
	return;
    }

    if (wmGD.iconAutoPlace && !P_ICON_BOX(pCD))
    {
        if ((ICON_PLACE(pCD) == NO_ICON_PLACE) ||
	    ((pWS->IPData.placeList[ICON_PLACE(pCD)].pCD) &&
	     (pWS->IPData.placeList[ICON_PLACE(pCD)].pCD != pCD)))
        {
	    if ((ICON_PLACE(pCD) = GetNextIconPlace (&pWS->IPData))
		== NO_ICON_PLACE)
	    {
		ICON_PLACE(pCD) =
		    CvtIconPositionToPlace (&pWS->IPData,
					    pCD->clientX,
					    pCD->clientY);
	    }
	    CvtIconPlaceToPosition (&pWS->IPData, ICON_PLACE(pCD),
				    &ICON_X(pCD), &ICON_Y(pCD));
        }

        pWS->IPData.placeList[ICON_PLACE(pCD)].pCD = pCD;
    }

    if ((pWS == pSD->pActiveWS) && ICON_FRAME_WIN(pCD))
    {
	XResizeWindow (DISPLAY, ICON_FRAME_WIN(pCD),
	    (unsigned int) ICON_WIDTH(pCD),
	    (unsigned int) ICON_HEIGHT(pCD));
	XMoveWindow (DISPLAY, ICON_FRAME_WIN(pCD),
	    ICON_X(pCD), ICON_Y(pCD));
	XMapWindow (DISPLAY, ICON_FRAME_WIN(pCD));
	if (pCD->iconWindow)
	{
	    XMapWindow (DISPLAY, pCD->iconWindow);
	}
	IconExposureProc (pCD, True);
	UpdateOpenIconIndicator (pCD, False, -1);
    }
    UpdateNetWmIconGeometry (pCD);
}


/*************************************<->*************************************
 *
 *  ShowAllIconsForOpenClient (pCD)
 *
 *  Description:
 *  -----------
 *  Places icons for non-minimized clients across all inhabited
 *  workspaces when showOpenWindowIcons is enabled.
 *
 *************************************<->***********************************/

void ShowAllIconsForOpenClient (ClientData *pCD)
{
    int saveWsc = pCD->currentWsc;
    int tmpWsc;
    WmWorkspaceData *pWS;

    for (tmpWsc = 0; tmpWsc < pCD->numInhabited; tmpWsc++)
    {
	pCD->currentWsc = tmpWsc;
	pWS = GetWorkspaceData (PSD_FOR_CLIENT(pCD),
				    pCD->pWsList[tmpWsc].wsID);
	ShowIconForOpenClient (pWS, pCD);
    }

    pCD->currentWsc = saveWsc;
}
