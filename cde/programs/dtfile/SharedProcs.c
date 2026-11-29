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
/* $XConsortium: SharedProcs.c /main/7 1996/10/03 14:01:42 drk $ */
/************************************<+>*************************************
 ****************************************************************************
 *
 *   FILE:           SharedProcs.c
 *
 *   COMPONENT_NAME: Desktop File Manager (dtfile)
 *
 *   Description:    Contains the set of functions which are of general
 *                   use to all DT clients.
 *
 *   FUNCTIONS: BuildBufferFileName
 *		RenameCollisions
 *		RenameEntry
 *		RetrieveAndUseNameTemplateInfo
 *		SetBufferFileNames
 *		_DtAddOneSubdialog
 *		_DtBuildActionArgsWithDroppedBuffers
 *		_DtBuildActionArgsWithDroppedFiles
 *		_DtBuildActionArgsWithSelectedFiles
 *		_DtBuildActionArgsWithDTSelectedFiles
 *		_DtBuildFMTitle
 *		_DtBuildPath
 *		_DtChangeTildeToHome
 *		_DtCheckAndFreePixmapData
 *		_DtCheckForDataTypeProperty
 *		_DtCompileActionVector
 *		_DtCopyDroppedFileInfo
 *		_DtDestroySubdialog
 *		_DtDestroySubdialogArray
 *		_DtDuplicateDialogNameList
 *		_DtFollowLink
 *		_DtFreeActionArgs
 *		_DtFreeDroppedBufferInfo
 *		_DtFreeDroppedFileInfo
 *		_DtGenericDestroy
 *		_DtGenericMapWindow
 *		_DtGenericUpdateWindowPosition
 *		_DtGetSelectedFilePath
 *		_DtHideOneSubdialog
 *		_DtIsBufferExecutable
 *		_DtLoadSubdialogArray
 *		_DtMappedCB
 *		_DtPName
 *		_DtPathFromInput
 *		_DtResolveAppManPath
 *		_DtRetrieveDefaultAction
 *		_DtRetrievePixmapData
 *		_DtSaveSubdialogArray
 *		_DtSetDroppedBufferInfo
 *		_DtSetDroppedFileInfo
 *		_DtSpacesInFileNames
 *		_DtStringsAreEquivalent
 *
 *   (c) Copyright 1993, 1994, 1995 Hewlett-Packard Company
 *   (c) Copyright 1993, 1994, 1995 International Business Machines Corp.
 *   (c) Copyright 1993, 1994, 1995 Sun Microsystems, Inc.
 *   (c) Copyright 1993, 1994, 1995 Novell, Inc.
 *
 ****************************************************************************
 ************************************<+>*************************************/

#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <time.h>
#include <pwd.h>
#include <ctype.h>

#include <Xm/Xm.h>
#include <Xm/XmP.h>
#include <Xm/VendorSEP.h>
#include <Xm/MessageB.h>
#include <Xm/RowColumn.h>
#include <Xm/MwmUtil.h>
#include <Xm/Protocols.h>
#include <Xm/DragIcon.h>
#include <X11/ShellP.h>
#include <X11/Shell.h>
#include <X11/Xatom.h>
/* Copied from Xm/BaseClassI.h */
extern XmWidgetExtData _XmGetWidgetExtData( 
                        Widget widget,
#if NeedWidePrototypes
                        unsigned int extType) ;
#else
                        unsigned char extType) ;
#endif /* NeedWidePrototypes */

#include <Dt/DtP.h>
#include <Dt/Connect.h>
#include <Dt/DtNlUtils.h>
#include <Dt/Dts.h>
#include <Dt/Icon.h>
#include <Dt/IconP.h>
#include <Dt/IconFile.h>
#include <Dt/Action.h>
#include <Dt/Dnd.h>
#include <Dt/Utility.h>
#include <Dt/SharedProcs.h>

#include <Tt/tttk.h>
#include <codelibs/pathutils.h>

#include "Encaps.h"
#include "FileMgr.h"
#include "Desktop.h"
#include "Common.h"
#include "Main.h"
#include "SharedProcs.h"

/* Defines */
#define RW_ALL S_IRUSR|S_IWUSR|S_IRGRP|S_IWGRP|S_IROTH|S_IWOTH

/*
 * Compute widget-local drag coordinates from an X event.
 * Uses root coordinates when available, otherwise falls back to the
 * provided widget-relative coordinates.
 */
void
_DtFileComputeDragLocalCoords(
        Widget w,
        XEvent *event,
        int fallback_x,
        int fallback_y,
        int *local_x,
        int *local_y)
{
   Position widget_root_x = 0;
   Position widget_root_y = 0;
   int root_x = -1;
   int root_y = -1;
   int lx = 0;
   int ly = 0;

   if (local_x)
      *local_x = 0;
   if (local_y)
      *local_y = 0;
   if (w == nullptr || event == nullptr)
      return;

   XtTranslateCoords(w, 0, 0, &widget_root_x, &widget_root_y);
   switch (event->type)
   {
      case MotionNotify:
         root_x = event->xmotion.x_root;
         root_y = event->xmotion.y_root;
         break;
      case ButtonPress:
      case ButtonRelease:
         root_x = event->xbutton.x_root;
         root_y = event->xbutton.y_root;
         break;
      default:
         break;
   }

   if (root_x >= 0 || root_y >= 0)
   {
      lx = root_x - (int)widget_root_x;
      ly = root_y - (int)widget_root_y;
   }
   else if (fallback_x >= 0 && fallback_y >= 0)
   {
      lx = fallback_x - (int)XtX(w);
      ly = fallback_y - (int)XtY(w);
   }

   if (lx < 0)
      lx = 0;
   if (ly < 0)
      ly = 0;

   if (local_x)
      *local_x = lx;
   if (local_y)
      *local_y = ly;
}

/*
 * Build a 1-bit drag state icon with a marker centered at the hotspot.
 * Motif uses the state icon hotspot to anchor the drag image, so this keeps
 * the drag pixmap aligned to the actual click point.
 */
Widget
_DtFileCreateDragStateIcon(
        Widget w,
        int hot_x,
        int hot_y,
        int marker_size,
        Dimension source_w,
        Dimension source_h)
{
   static int drag_state_debug_enabled = -1;
   Display *dpy;
   Screen *screen;
   Pixmap pm = None;
   Pixmap mask = None;
   GC gc = 0;
   XGCValues values;
   Arg args[12];
   Cardinal n = 0;
   unsigned int width;
   unsigned int height;
   int rect_x;
   int rect_y;
   unsigned int rect_w;
   unsigned int rect_h;
   Widget icon;
   int half;

   if (w == nullptr || hot_x < 0 || hot_y < 0)
      return nullptr;

   if (drag_state_debug_enabled < 0)
      drag_state_debug_enabled = (getenv("DTFILE_DRAG_DEBUG") != nullptr) ? 1 : 0;

   /* Keep the hotspot anchor invisible in normal operation; only paint the
    * diagnostic square when DTFILE_DRAG_DEBUG is explicitly set. */
   if (!drag_state_debug_enabled)
      marker_size = 1;
   else
   {
      if (marker_size < 1)
         marker_size = 1;
      if ((marker_size % 2) == 0)
         marker_size += 1;
   }

   dpy = XtDisplayOfObject(w);
   screen = XtScreenOfObject(w);
   if (dpy == nullptr || screen == nullptr)
      return nullptr;

   /* Keep this icon small; we offset it relative to the source icon. */
   width = (unsigned int)marker_size;
   height = (unsigned int)marker_size;
   if (width == 0 || height == 0)
      return nullptr;

   pm = XCreatePixmap(dpy, RootWindowOfScreen(screen), width, height, 1);
   mask = XCreatePixmap(dpy, RootWindowOfScreen(screen), width, height, 1);
   if (pm == None || mask == None)
      return nullptr;

   gc = XCreateGC(dpy, pm, 0, (XGCValues *)nullptr);
   if (gc == 0)
      return nullptr;

   values.foreground = 0;
   XChangeGC(dpy, gc, GCForeground, &values);
   XFillRectangle(dpy, pm, gc, 0, 0, width, height);
   XFillRectangle(dpy, mask, gc, 0, 0, width, height);

   half = marker_size / 2;
   if (drag_state_debug_enabled)
   {
      rect_x = 0;
      rect_y = 0;
      if (rect_x < 0)
         rect_x = 0;
      if (rect_y < 0)
         rect_y = 0;
      rect_w = (rect_x + marker_size > (int)width)
                  ? (width - rect_x)
                  : (unsigned int)marker_size;
      rect_h = (rect_y + marker_size > (int)height)
                  ? (height - rect_y)
                  : (unsigned int)marker_size;

      values.foreground = 1;
      XChangeGC(dpy, gc, GCForeground, &values);
      XFillRectangle(dpy, pm, gc, rect_x, rect_y, rect_w, rect_h);
      XFillRectangle(dpy, mask, gc, rect_x, rect_y, rect_w, rect_h);

      values.foreground = 0;
      XChangeGC(dpy, gc, GCForeground, &values);
      XDrawPoint(dpy, pm, gc, half, half);
   }

   XFreeGC(dpy, gc);

   XtSetArg(args[n], XmNpixmap, pm); n++;
   XtSetArg(args[n], XmNmask, mask); n++;
   XtSetArg(args[n], XmNdepth, 1); n++;
   XtSetArg(args[n], XmNhotX, (Position)half); n++;
   XtSetArg(args[n], XmNhotY, (Position)half); n++;
   /*
    * Attach at center and offset so the blended hotspot matches the
    * source icon hotspot (the click point). This avoids Motif's
    * pointer-based placement and keeps snap-back aligned.
    */
   XtSetArg(args[n], XmNattachment, XmATTACH_CENTER); n++;
   XtSetArg(args[n], XmNoffsetX,
            (Position)((int)hot_x - (int)half - (int)(source_w / 2))); n++;
   XtSetArg(args[n], XmNoffsetY,
            (Position)((int)hot_y - (int)half - (int)(source_h / 2))); n++;
   XtSetArg(args[n], XmNwidth, (Dimension)width); n++;
   XtSetArg(args[n], XmNheight, (Dimension)height); n++;
   icon = XmCreateDragIcon(XtParent(w), "drag_state_icon", args, n);

   if (drag_state_debug_enabled < 0)
      drag_state_debug_enabled = (getenv("DTFILE_DRAG_DEBUG") != nullptr) ? 1 : 0;
   if (drag_state_debug_enabled)
   {
      fprintf(stderr,
              "dtfile-dragstate: hot=(%d,%d) src=(%u,%u) marker=%u off=(%d,%d)\n",
              hot_x, hot_y,
              (unsigned)source_w, (unsigned)source_h,
              (unsigned)marker_size,
              (int)((int)hot_x - (int)half - (int)(source_w / 2)),
              (int)((int)hot_y - (int)half - (int)(source_h / 2)));
   }

   return icon;
}


/* Global controlling whether auto-positioning is enabled */
Boolean disableDialogAutoPlacement = False;


/********    Static Function Declarations    ********/

static void SetBufferFileNames (
                        char **file_set,
                        DtDndBuffer *buffers,
                        int num_of_buffers) ;
static char * BuildBufferFileName (
                        char *file_name,
                        int postfix_index,
                        void *buffer,
                        int buffer_size) ;
static char * RetrieveAndUseNameTemplateInfo(
                        void *buffer,
                        int buffer_size,
                        char *template_input) ;
static void RenameEntry(
                        char **name,
                        unsigned int addIndex) ;
static void RenameCollisions(
                        char **list,
                        int count) ;

/********    End Static Function Declarations    ********/


/************************************************************************
 *
 *  _DtPName
 *      Returns the parent directory of its argument.
 *      Does this by looking for the last "/" in the name, and
 *      NULL'ing it out.
 *
 ************************************************************************/

char *
_DtPName(
        char *name )

{
   char * q;
   static char pnam[MAXPATHLEN];
   static char dot[] = ".";

   if (name == nullptr)
      return dot;

   snprintf(pnam, sizeof(pnam), "%s", name);
   q = strrchr(pnam, '/');

   if (q == nullptr)
      q = pnam;
   else if ((q == pnam) &&
#ifdef NLS16
            (mblen(q, MB_CUR_MAX) == 1) &&
#endif
            (*q == '/'))
   {
      q++;
   }

   *q = '\0';

   return(pnam[0] ? pnam : dot);
}


/*
 * Given a filename, follow it to the end of its link.  Returns NULL if
 * a recursive symbolic link is found.
 *
 * Note, the path returned is a static buffer, and should not be freed by
 * the calling function.
 */

char *
_DtFollowLink (
   char * path)
{
   char link_path[MAXPATHLEN];
   static char file[MAXPATHLEN];
   int link_len;
   char * end;
   int history_count;
   int history_size;
   char ** history;
   int i;

   if (path == nullptr)
      return nullptr;

   /* Used to check for symbolic link loops */
   history_count = 0;
   history_size = 100;
   history = (char **)XtCalloc(history_size, sizeof(char *));

   snprintf(file, sizeof(file), "%s", path);

   while ((link_len = readlink(file, link_path, MAXPATHLEN - 1)) > 0)
   {
      link_path[link_len] = 0;

      /* Force the link to be an absolute path, if necessary */
      if (link_path[0] != '/')
      {
         /* Relative paths are relative to the current directory */
         end = strrchr(file, '/');
         if (end != nullptr)
         {
            size_t prefix_len = (size_t)(end - file) + 1;
            if (prefix_len + (size_t)link_len >= sizeof(file))
            {
               for (i = 0; i < history_count; i++)
                  XtFree(history[i]);
               XtFree((char *)history);
               return nullptr;
            }
            memcpy(file + prefix_len, link_path, (size_t)link_len + 1);
         }
         else
         {
            snprintf(file, sizeof(file), "%s", link_path);
         }
      }
      else
         snprintf(file, sizeof(file), "%s", link_path);

      /* Check for a recursive loop; abort if found */
      for (i = 0; i < history_count; i++)
      {
         if (strcmp(file, history[i]) == 0)
         {
            for (i = 0; i < history_count; i++)
               XtFree(history[i]);
            XtFree((char *)history);
            history = nullptr;
            return(nullptr);
         }
      }

      /* Add to the history list */
      if (history_count >= history_size)
      {
         history_size += 100;
         history = (char **)XtRealloc((char *)history,
                                      sizeof(char *) * history_size);
      }
      history[history_count++] = XtNewString(file);
   }

   /* Free up the history list */
   for (i = 0; i < history_count; i++)
      XtFree(history[i]);
   XtFree((char *)history);
   history = nullptr;

   return(file);
}


/************************************************************************
 *
 *  _DtStringsAreEquivalent
 *      Compare two strings and return true if equal.
 *      The comparison is on lower cased strings.  It is the callers
 *      responsibility to ensure that test_str is already lower cased.
 *
 ************************************************************************/

Boolean
_DtStringsAreEquivalent(
        char *in_str,
        char *test_str )
{
#ifdef NLS16
   wchar_t c1;
   wchar_t c2;
   int c1size, c2size;
#endif
   int i;
   int j;

#ifdef NLS16
   if (is_multibyte)
   {
      for (;;)
      {
         /* Convert each character from multibyte to wide format */
         c1size = mbtowc(&c1, in_str, MB_CUR_MAX);
         c2size = mbtowc(&c2, test_str, MB_CUR_MAX);

         /* No match, if the two characters have different byte counts */
         if (c1size != c2size)
            return(False);

         /* Do case conversion only for single byte characters */
         if (c1size == 1)
         {
            if (isupper((int) c1))
               c1 = tolower((int) c1);
         }

         /* See if the two wide characters match */
         if (c1 != c2)
            return(False);

         /* Are we at the end of the string? */
         if (c1 == '\0')
            return(True);

         /* Keep comparing */
         in_str += c1size;
         test_str += c2size;
      }
   }
   else
#endif
   {
      for (;;)
      {
         i = *in_str;
         j = *test_str;

         if (isupper (i)) i = tolower (i);
         if (i != j) return (False);
         if (i == 0) return (True);

         in_str++;
         test_str++;
      }
   }
}



void
_DtDuplicateDialogNameList (
        char ** nameList,
        char ** newNameList,
        int newNameListSize,
        int * nameCount )

{
   int i;

   /*  Get a copy of the name list to be used to build new name lists.  */
   *nameCount = 0;
   while (nameList[*nameCount] != nullptr)
   {
      newNameList[*nameCount] = nameList[*nameCount];
      (*nameCount)++;
   }

   /* NULL out any remaining array entries */
   for (i = (*nameCount); i < newNameListSize; i++)
      newNameList[i] = nullptr;
}


void
_DtLoadSubdialogArray (
        char ** nameList,
        int    nameCount,
        DialogData *** dialogArray,
        int    dialogCount,
        int    dialogId,
        XrmDatabase dataBase,
        int    firstId )

{
   int i;
   static char number[10];

   /* Load sub-dialogs */
   nameList[nameCount] = number;
   nameList[nameCount + 1] = nullptr;

   /* Get text annotation dialogs */
   *dialogArray = (DialogData **) XtCalloc(dialogCount, sizeof(DialogData *));

   for (i = 0; i < dialogCount; i++)
   {
      snprintf(number, 10, "%d", firstId);
      (*dialogArray)[i] = _DtGetResourceDialogData(dialogId, dataBase, nameList);
      firstId++;
   }
}



void
_DtSaveSubdialogArray (
        char ** nameList,
        int    nameCount,
        DialogData ** dialogArray,
        int    dialogCount,
        int    fd,
        int    firstId )

{
   int i;
   static char number[10];

   nameList[nameCount] = number;
   nameList[nameCount + 1] = nullptr;

   for (i = 0; i < dialogCount; i++)
   {
      snprintf(number, 10, "%d", firstId);
      _DtWriteDialogData(dialogArray[i], fd, nameList);
      firstId++;
   }
}


void
_DtDestroySubdialogArray (
        DialogData ** dialogArray,
        int    dialogCount )

{
   int i;

   for (i = 0; i < dialogCount; i++)
   {
      if (_DtIsDialogShowing(dialogArray[i]))
         _DtHideDialog(dialogArray[i], False);

      _DtFreeDialogData(dialogArray[i]);
   }
   XtFree((char *)dialogArray);
}


void
_DtDestroySubdialog (
        DialogData * dialogData )

{
   if (dialogData)
   {
      if (_DtIsDialogShowing(dialogData))
         _DtHideDialog(dialogData, False);
      _DtFreeDialogData(dialogData);
   }
}


void
_DtHideOneSubdialog (
        DialogData * dialogData,
        DialogData *** dialogArray,
        int         * dialogCountPtr )

{
   int i, j;

   for (i = 0; i < *dialogCountPtr; i++)
   {
      if (dialogData == (*dialogArray)[i])
      {
         for (j = i; j < (*dialogCountPtr) - 1; j++)
            (*dialogArray)[j] = (*dialogArray)[j + 1];
         break;
      }
   }

   /*  Free or decrease the size of the dialog data list  */
   (*dialogCountPtr)--;
   if (*dialogCountPtr == 0)
   {
      XtFree((char *)*dialogArray);
      *dialogArray = nullptr;
   }
   else
   {
      *dialogArray = (DialogData **)
         XtRealloc((char *)*dialogArray,
                   sizeof(DialogData *) * (*dialogCountPtr));
   }
}


void
_DtAddOneSubdialog (
        DialogData * dialogData,
        DialogData *** dialogArray,
        int         * dialogCountPtr )

{
   int count;

   count = *dialogCountPtr;
   (*dialogCountPtr)++;
   (*dialogArray) = (DialogData **) XtRealloc((char *)(*dialogArray),
                                  sizeof(DialogData *) * (*dialogCountPtr));
   (*dialogArray)[count] = dialogData;
}


/*
 * This function acts as a frontend to the encapsulator's map callback
 * function.  If we are in the middle of a restore session, then we don't
 * want the map callback to alter the placement of the dialog, so we will
 * not call the encapsulator's function.
 */

void
_DtMappedCB(
         Widget w,
         XtPointer client_data,
         XtPointer call_data )
{
   if (!disableDialogAutoPlacement)
      _DtmapCB(w,client_data,call_data);

   XtRemoveCallback(w, XmNpopupCallback, _DtMappedCB, client_data);
}


/*
 * This is the generic function for registering the map callback.
 */

void
_DtGenericMapWindow (
     Widget parent,
     XtPointer recordPtr)
{
   GenericRecord * genericRecord = (GenericRecord *) recordPtr;

   XtAddCallback (genericRecord->shell, XmNpopupCallback,
                  _DtMappedCB, (XtPointer) parent);
}


/*
 * This is the generic function for destroying a dialog widget hierarchy.
 */

void
_DtGenericDestroy(
        XtPointer recordPtr )

{
   GenericRecord * genericRecord = (GenericRecord *) recordPtr;

   XtDestroyWidget(genericRecord->shell);
   XtFree((char *) genericRecord);
}


/*
 * This is the generic function for updating the shell's x and y, to
 * take the window manager border into consideration.
 */

void
_DtGenericUpdateWindowPosition(
        DialogData * dataPtr )

{
   DialogInstanceData * genericData = (DialogInstanceData *) dataPtr->data;
   GenericRecord * genericRecord;

   /* Do nothing, if the dialog is not displayed */
   if (genericData->displayed == True)
   {
      XmVendorShellExtObject vendorExt;
      XmWidgetExtData        extData;
      Window                 junkWindow;
      int                    t_x, t_y;
      Arg                    args[5];

      genericRecord = (GenericRecord *)_DtGetDialogInstance(dataPtr);

      XtSetArg(args[0], XmNwidth, &genericData->width);
      XtSetArg(args[1], XmNheight, &genericData->height);
      XtGetValues(genericRecord->shell, args, 2);

      XTranslateCoordinates(XtDisplay(genericRecord->shell),
                       XtWindow(genericRecord->shell),
                       RootWindowOfScreen(XtScreen(genericRecord->shell)),
                       0, 0, &t_x, &t_y,
                       &junkWindow);
      genericData->x = (Position) t_x;
      genericData->y = (Position) t_y;

      /* Modify x & y to take into account window mgr frames */
      extData=_XmGetWidgetExtData(genericRecord->shell, XmSHELL_EXTENSION);
      vendorExt = (XmVendorShellExtObject)extData->widget;
      genericData->x -= vendorExt->vendor.xOffset;
      genericData->y -= vendorExt->vendor.yOffset;
   }
}


/*
 * This is a function for building a path from directory and filename
 * parameters.
 */

void
_DtBuildPath(
        char         *path,
        char         *directory,
        char         *fileName)

{
  if (path == nullptr)
    return;

  if (directory)
  {
    if (fileName)
      snprintf(path, MAXPATHLEN, "%s/%s", directory, fileName);
    else
      snprintf(path, MAXPATHLEN, "%s", directory);
  }
  else
  {
    if (fileName)
      snprintf(path, MAXPATHLEN, "%s", fileName);
    else
      path[0] = '\0';
  }
}


/*
 * This is a function for retrieving the pixmap data for a data type.
 */

PixmapData *
_DtRetrievePixmapData(
        char         *dataType,
        char         *fileName,
        char         *directory,
        Widget        shell,
        int           size)

{
  PixmapData *pixmapData;
  char path[MAXPATHLEN];
  char *iconName;

  pixmapData = (PixmapData *) XtMalloc(sizeof(PixmapData));
  if (!pixmapData)
    return nullptr;

  path[0] = 0x0;
  _DtBuildPath(path, directory, fileName);

  pixmapData->size = size;

  /* retrieve host name */
  pixmapData->hostPrefix = DtDtsDataTypeToAttributeValue(dataType,
                                                         DtDTS_DA_DATA_HOST,
                                                         nullptr);

  /*
     retrieve instance icon name if one exists; otherwise, retrieve class
     icon name
  */
  if (path[0] != 0x0)
  {
    pixmapData->instanceIconName = DtDtsDataTypeToAttributeValue(dataType,
                                            DtDTS_DA_INSTANCE_ICON,
                                            path);
  }
  else
    pixmapData->instanceIconName = nullptr;

  if (pixmapData->instanceIconName == nullptr)
  {
    pixmapData->iconName = DtDtsDataTypeToAttributeValue( dataType, 
                                                          DtDTS_DA_ICON, nullptr);
    if( pixmapData->iconName == nullptr )
    {
      if( strcmp( dataType, LT_DIRECTORY ) == 0 )
        pixmapData->iconName = XtNewString( "DtdirB" );
      else
        pixmapData->iconName = XtNewString( "Dtdeflt" );
    }
  }
  else
  {
    pixmapData->iconName = nullptr;
  }

  /* retrieve icon file name */
  if (pixmapData->size == EXTRA_LARGE)
  {
     pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                               pixmapData->instanceIconName,
                                               pixmapData->iconName,
                                               pixmapData->hostPrefix,
                                               DtLARGE);
     if (pixmapData->iconFileName == nullptr)
        pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                               pixmapData->instanceIconName,
                                               pixmapData->iconName,
                                               pixmapData->hostPrefix,
                                               DtMEDIUM);
     if (pixmapData->iconFileName == nullptr)
        pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                               pixmapData->instanceIconName,
                                               pixmapData->iconName,
                                               pixmapData->hostPrefix,
                                               DtTINY);
  }
  else if (pixmapData->size == LARGE)
  {
     pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                               pixmapData->instanceIconName,
                                               pixmapData->iconName,
                                               pixmapData->hostPrefix,
                                               DtMEDIUM);
  }
  else
  {
     pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                               pixmapData->instanceIconName,
                                               pixmapData->iconName,
                                               pixmapData->hostPrefix,
                                               DtTINY);
  }

  /* return pixmap data */
  return(pixmapData);
}


/*
 * This is a function for checking the size, etc of an icon pixmap and
 * freeing the pixmap data for an icon.
 */

void
_DtCheckAndFreePixmapData(
        char         *dataType,
        Widget        shell,
        DtIconGadget  iconGadget,
        PixmapData   *pixmapData)

{
  Arg   args[1];

  if (!pixmapData)
    return;

  /*
     if there was an instance icon name; verify that the pixmap parameters
     do not exceed system limits; if system limits are exceeded, retrieve
     class icon name and set icon gadget image resource to this value
  */
  if (pixmapData->instanceIconName)
  {

    if(! pixmapData->iconFileName && iconGadget->icon.pixmap == 0)
    { /* Try to get pixmap name
      */
      char * tmp, * ptr;

      tmp = XtNewString( pixmapData->instanceIconName );
      if( ptr = strrchr( tmp,'/' ) )
        *(ptr) = 0;
      XmeFlushIconFileCache( tmp );

      if (pixmapData->iconFileName != nullptr)
         XtFree(pixmapData->iconFileName);
      if (pixmapData->size == EXTRA_LARGE)
      {
        pixmapData->iconFileName = _DtGetIconFileName( XtScreen(shell),
                                              pixmapData->instanceIconName,
                                              nullptr,
                                              pixmapData->hostPrefix,
                                              DtLARGE );
        if (pixmapData->iconFileName == nullptr)
          pixmapData->iconFileName = _DtGetIconFileName( XtScreen(shell),
                                                pixmapData->instanceIconName,
                                                nullptr,
                                                pixmapData->hostPrefix,
                                                DtMEDIUM );
        if (pixmapData->iconFileName == nullptr)
          pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                                pixmapData->instanceIconName,
                                                nullptr,
                                                pixmapData->hostPrefix,
                                                DtTINY);
      }
      else if (pixmapData->size == LARGE)
      {
        pixmapData->iconFileName = _DtGetIconFileName( XtScreen(shell),
                                              pixmapData->instanceIconName,
                                              nullptr,
                                              pixmapData->hostPrefix,
                                              DtMEDIUM );
      }
      else
      {
        pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                              pixmapData->instanceIconName,
                                              nullptr,
                                              pixmapData->hostPrefix,
                                              DtTINY);
      }



      XtSetArg(args[0], XmNimageName, pixmapData->iconFileName);
      XtSetValues((Widget) iconGadget, args, 1);

      XtFree( tmp );
    }



    DtDtsFreeAttributeValue(pixmapData->instanceIconName);
    pixmapData->instanceIconName = nullptr;

    if (iconGadget->icon.pixmap == 0                     ||
        iconGadget->icon.pixmap_width == 0               ||
        iconGadget->icon.pixmap_height == 0              ||
        (Dimension)iconGadget->icon.pixmap_width > (Dimension)instanceWidth    ||
        (Dimension)iconGadget->icon.pixmap_height > (Dimension)instanceHeight)
    {

      pixmapData->iconName = DtDtsDataTypeToAttributeValue(
                                             dataType, 
                                             DtDTS_DA_ICON, nullptr);

      /* retrieve icon file name */
      if (pixmapData->iconFileName != nullptr)
      {
         XtFree(pixmapData->iconFileName);
         pixmapData->iconFileName = nullptr;
      }

      if (pixmapData->size == EXTRA_LARGE)
      {
            pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                             pixmapData->instanceIconName,
                                             pixmapData->iconName,
                                             pixmapData->hostPrefix,
                                             DtLARGE);
            if (pixmapData->iconFileName == nullptr)
               pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                             pixmapData->instanceIconName,
                                             pixmapData->iconName,
                                             pixmapData->hostPrefix,
                                             DtMEDIUM);
            if (pixmapData->iconFileName == nullptr)
               pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                             pixmapData->instanceIconName,
                                             pixmapData->iconName,
                                             pixmapData->hostPrefix,
                                             DtTINY);
      }
      else if (pixmapData->size == LARGE)
      {
            pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                             pixmapData->instanceIconName,
                                             pixmapData->iconName,
                                             pixmapData->hostPrefix,
                                             DtMEDIUM);
      }
      else
      {
            pixmapData->iconFileName = _DtGetIconFileName(XtScreen(shell),
                                             pixmapData->instanceIconName,
                                             pixmapData->iconName,
                                             pixmapData->hostPrefix,
                                             DtTINY);
      }



      XtSetArg(args[0], XmNimageName, pixmapData->iconFileName);
      XtSetValues((Widget) iconGadget, args, 1);

      DtDtsFreeAttributeValue(pixmapData->iconName);
      pixmapData->iconName = nullptr;
    }
  }
  else
  {
     DtDtsFreeAttributeValue(pixmapData->iconName);
     pixmapData->iconName = nullptr;
  }

  DtDtsFreeAttributeValue(pixmapData->hostPrefix);
  if (pixmapData->iconFileName)
     XtFree(pixmapData->iconFileName);

  XtFree((char *) pixmapData);
}


/*
 * This is a function for checking for a datatype property.
 */

Boolean
_DtCheckForDataTypeProperty(
        char *dataType,
        char *property)

{
   char *properties;
   char *prop;
   char *props;
   Boolean found = False;


   properties = DtDtsDataTypeToAttributeValue(dataType,
                                              DtDTS_DA_PROPERTIES,
                                              nullptr);

   if (properties)
   {
     props = properties;
     prop = props;
     while (props = DtStrchr(props, ','))
     {
       *props = '\0';
       if (strcmp(prop, property) == 0)
       {
         found = True;
         break;
       }
       *props = ','; 
       props++;
       prop = props;
     }

     if (!props)
     {
       if (strcmp(prop, property) == 0)
         found = True;
     }

     DtDtsFreeAttributeValue(properties);
   }

   return found;
}


/*
 * This is a function for compiling a vectorized action list for a data type.
 */

char **
_DtCompileActionVector(
        char *dataType)

{
   char *actions;
   char **vector = nullptr;

   actions = DtDtsDataTypeToAttributeValue(dataType,
                                           DtDTS_DA_ACTION_LIST,
                                           nullptr);
   if (actions)
     vector = (char **) _DtVectorizeInPlace(actions, ',');

   return(vector);
}


/*
 * This is a generic function for retrieving the default action for a data
 * type.
 */

char *
_DtRetrieveDefaultAction(
        char *dataType)

{
   char *actions;
   char *acts;
   char *default_action = nullptr;

   actions = DtDtsDataTypeToAttributeValue(dataType,
                                           DtDTS_DA_ACTION_LIST,
                                           nullptr);
   if (actions)
   {
     if (acts = DtStrchr(actions, ','))
       *acts = '\0';
     default_action = XtNewString(actions);

     DtDtsFreeAttributeValue(actions);
   }

   return(default_action);
}


/*
 * This is a function for building a title for a File Manager view.
 */

char *
_DtBuildFMTitle(
        FileMgrData *file_mgr_data )

{
   char *title, *ptr, *fileLabel, *fileName;

   if (fileLabel = DtDtsFileToAttributeValue(file_mgr_data->current_directory,
                                             DtDTS_DA_LABEL))
      ptr = fileLabel;
   else if (fileName = strrchr(file_mgr_data->current_directory, '/'))
      ptr = fileName + 1;
   else
      ptr = "";

   if (file_mgr_data->title)
   {
      if (file_mgr_data->toolbox &&
          strcmp(file_mgr_data->current_directory,
                 file_mgr_data->restricted_directory) != 0)
      {
         title = (char *)XtMalloc(strlen(file_mgr_data->title) +
                                  strlen(ptr) +
                                  4); /* Need for blank dash blank NULL */
         sprintf(title, "%s - %s", file_mgr_data->title, ptr);
      }
      else
      {
         title = XtNewString(file_mgr_data->title);
      }
   }
   else
   {
      if (strcmp(file_mgr_data->current_directory, "/") == 0 && !fileLabel)
      {
         title = (char *)XtMalloc(strlen((GETMESSAGE(12, 7, "File Manager"))) +
                                  strlen(file_mgr_data->host) +
                                  strlen(root_title) +
                                  5); /* Need for blank dash blank colon NULL */
         sprintf( title, "%s - %s:%s", (GETMESSAGE(12, 7, "File Manager")),
                                       file_mgr_data->host,
                                       root_title );
      }
      else
      {
         title = (char *)XtMalloc(strlen((GETMESSAGE(12, 7, "File Manager"))) +
                                  strlen(ptr) +
                                  4); /* Need for blank dash blank NULL */
         sprintf( title, "%s - %s", (GETMESSAGE(12, 7, "File Manager")), ptr);
      }
   }

   DtDtsFreeAttributeValue(fileLabel);
   return(title);
}


/*
 * This is a function for building a path from the directory name
 * and file name pieces of a FileViewData structure.
 */

char *
_DtGetSelectedFilePath(
        FileViewData *selected_file )

{
   char *directory;
   char *file;
   char *path;

   directory = ((DirectorySet *)selected_file->directory_set)->name;
   file = selected_file->file_data->file_name;

   if (strcmp(directory, "/") == 0)
   {
      path = XtMalloc(strlen(directory) + strlen(file) + 1);
      sprintf(path, "%s%s", directory, file);
   }
   else
   {
      path = XtMalloc(strlen(directory) + strlen(file) + 2);
      sprintf(path, "%s/%s", directory, file);
   }

   return(path);
}


/*
 * This is a generic function for building action parameters from an array of
 * file view data structures.
 */

void
_DtBuildActionArgsWithSelectedFiles(
        FileViewData **selection_list,
        int selected_count,
        DtActionArg **action_args,
        int *arg_count )

{
   *arg_count = 0;

   *action_args = (DtActionArg *)
                     XtCalloc(1, sizeof(DtActionArg) * selected_count);

   if (*action_args)
   {
      int i;

      for(i = 0; i < selected_count; i++)
      {
         ((*action_args)[(*arg_count)]).argClass = DtACTION_FILE;
         ((*action_args)[(*arg_count)++]).u.file.name =
                         _DtGetSelectedFilePath(selection_list[i]);
      }
   }
}


void
_DtBuildActionArgsWithDTSelectedFiles(
        DesktopRec **selection_list,
        int selected_count,
        DtActionArg **action_args,
        int *arg_count )

{
   *arg_count = 0;

   *action_args = (DtActionArg *)
                     XtCalloc(1, sizeof(DtActionArg) * selected_count);

   if (*action_args)
   {
      int i;

      for(i = 0; i < selected_count; i++)
      {
         ((*action_args)[(*arg_count)]).argClass = DtACTION_FILE;
         ((*action_args)[(*arg_count)++]).u.file.name =
                  _DtGetSelectedFilePath(selection_list[i]->file_view_data);
      }
   }
}


/*
 * This is a generic function for building action parameters from drag and drop
 * file information.
 */

void
_DtBuildActionArgsWithDroppedFiles(
        FileViewData *dropped_on_obj,
        DtDndDropCallbackStruct *drop_parameters,
        DtActionArg **action_args,
        int *arg_count )

{
   *arg_count = 0;

   if (dropped_on_obj)
      *action_args = (DtActionArg *) XtCalloc
        (1, sizeof(DtActionArg) * (drop_parameters->dropData->numItems + 1));
   else
      *action_args = (DtActionArg *) XtCalloc
        (1, sizeof(DtActionArg) * drop_parameters->dropData->numItems);

   if (*action_args)
   {
      int i;

      if (dropped_on_obj)
      {
         ((*action_args)[(*arg_count)]).argClass = DtACTION_FILE;
         ((*action_args)[(*arg_count)++]).u.file.name =
                         _DtGetSelectedFilePath(dropped_on_obj);
      }

      for(i = 0; (Cardinal)i < drop_parameters->dropData->numItems; i++)
      {
         ((*action_args)[(*arg_count)]).argClass = DtACTION_FILE;
         ((*action_args)[(*arg_count)++]).u.file.name =
                         XtNewString(drop_parameters->dropData->data.files[i]);
      }
   }
}


/*
 * This is a generic function for building action parameters from drag and drop
 * buffer information.
 */


void
_DtBuildActionArgsWithDroppedBuffers(
        FileViewData *dropped_on_obj,
        DtDndDropCallbackStruct *drop_parameters,
        DtActionArg **action_args,
        int *arg_count )

{
   *arg_count = 0;

   if (dropped_on_obj)
      *action_args = (DtActionArg *) XtCalloc
        (1, sizeof(DtActionArg) * (drop_parameters->dropData->numItems + 1));
   else
      *action_args = (DtActionArg *) XtCalloc
        (1, sizeof(DtActionArg) * drop_parameters->dropData->numItems);

   if (*action_args)
   {
      int i;
      DtActionBuffer buffer_arg = {nullptr, 0, nullptr, nullptr, False};

      if (dropped_on_obj)
      {
         ((*action_args)[(*arg_count)]).argClass = DtACTION_FILE;
         ((*action_args)[(*arg_count)++]).u.file.name =
                         _DtGetSelectedFilePath(dropped_on_obj);
      }

      for(i = 0; (Cardinal)i < drop_parameters->dropData->numItems; i++)
      {
         buffer_arg.bp = drop_parameters->dropData->data.buffers[i].bp;
         buffer_arg.size = drop_parameters->dropData->data.buffers[i].size;
         buffer_arg.name = drop_parameters->dropData->data.buffers[i].name;

         ((*action_args)[(*arg_count)]).argClass = DtACTION_BUFFER;
         ((*action_args)[(*arg_count)++]).u.buffer = buffer_arg;
      }
   }
}


/*
 * This is a generic function for freeing action parameters.
 */

void
_DtFreeActionArgs(
        DtActionArg *action_args,
        int arg_count )

{
   int i;

   for (i = 0; i < arg_count; i++)
   {
      if (action_args[i].argClass == DtACTION_FILE)
      {
         XtFree(action_args[i].u.file.name);
         action_args[i].u.file.name = nullptr;
      }
   }
   
   XtFree((char *) action_args);
}


/************************************************************************
 * The following functions deal with Buffer Manipulation and Naming
 ************************************************************************/

/*
 * This is a generic function for extracting buffer information from
 * drop input.
 */

void
_DtSetDroppedBufferInfo(char **file_set,
              BufferInfo *buffer_set,
              char **host_set,
              DtDndDropCallbackStruct *drop_parameters)

{

 int num_of_buffers = drop_parameters->dropData->numItems;
 int i;
 DtDndBuffer *buffers = drop_parameters->dropData->data.buffers;


 DPRINTF (("Executing..._DtSetDroppedBufferInfo\n"));

 /* Initialize file_set and ensure of unique file names for unamed buffers*/
 SetBufferFileNames(file_set, buffers, num_of_buffers);

 for (i= 0; i < num_of_buffers; i++)
  {

     (buffer_set[i]).buf_ptr = buffers[i].bp;
     (buffer_set[i]).size    = buffers[i].size;

     host_set[i] = XtNewString(home_host_name);

     DPRINTF(("_DtSetDroppedBufferInfo:\n host_set[%d]=%s,\
              buffer_set[%d].buf_ptr=%p, buffer_set[%d].size=%d\n",
              i, host_set[i], i, buffer_set[i].buf_ptr, i, buffer_set[i].size));
  }
}


/*
 * This is a function for creating file names for a set of buffers.
 */

static void
SetBufferFileNames (char **file_set,
                    DtDndBuffer *buffers,
                    int num_of_buffers)
{
 int null_filenames_count = 0;
 int i;
 int first_nullfile_index = 0;
 Boolean NULL_FILENAMES=FALSE;

 DPRINTF (("Executing...SetBufferFileNames\n"));

 for (i = 0; i < num_of_buffers; i++)
 {
     if (buffers[i].name == nullptr)
     {
       /* generate buffer name using Untitled as a base name */
       file_set[i]=BuildBufferFileName(DEFAULT_BUFFER_FILENAME,
                                       -1,
                                       buffers[i].bp,
                                       buffers[i].size);
     }
     else
     {
        /* file name is supplied by the drag initiator */
       file_set[i] = XtNewString(buffers[i].name);
     }

     DPRINTF(("file_set[%d]=%s\n", i, file_set[i]));

 } /* end for loop */


 /* Rename any collisions to unique names  */
 RenameCollisions(file_set, num_of_buffers);

 return;
}


/*
 * This is a generic function for generating a name for an untitled buffer.
 * A default name (Untitled) is used in conjunction with the name template
 * information from the types database.
 */

static char *
BuildBufferFileName (char   *file_name,
                     int     postfix_index,
                     void   *buffer,
                     int     buffer_size)
{
  const char delim = '_';
  char *new_file_name;


  DPRINTF (("Executing....BuildBufferFileName\n"));

  /* Malloc memory and contruct the new file name */
  new_file_name = (char *) XtMalloc (strlen(file_name) + 1 +
                                     MAX_POSTFIX_LENGTH  + 1);

  DPRINTF (("BuildBufferFileName: Old file name is %s\n", file_name));

  /* determine whether to append post fix name */
  if (postfix_index == -1)
     strcpy(new_file_name, file_name);
  else
     sprintf(new_file_name,"%s%c%d", file_name, delim, postfix_index);

  /* Retrieve the name template if it exists and use it in the filename */
  new_file_name = RetrieveAndUseNameTemplateInfo(buffer,
                                                 buffer_size,
                                                 new_file_name);

  DPRINTF(("BuildBufferFileName: Returning new_file_name=%s\n", new_file_name));

  /* return new file name */
  return (new_file_name);
}



/*
 * This is a function for building a buffer name using predfined input
 * and name template information from the types database.
 * WARNING: template_input MAY be freed. It must point to a char *.
 */

static char *
RetrieveAndUseNameTemplateInfo(
        void *buffer,
        int buffer_size,
        char *template_input)

{
   char *name_template;
   char *buffer_name = nullptr;

   name_template = DtDtsBufferToAttributeValue(buffer,
                                               buffer_size,
                                               DtDTS_DA_NAME_TEMPLATE,
                                               nullptr);
   if (name_template)
      buffer_name = (char *) XtMalloc(strlen(name_template) +
                                      strlen(template_input) +
                                       1);
   if (buffer_name)
   {
      sprintf(buffer_name, name_template, template_input);
      DtDtsFreeAttributeValue(name_template);
      XtFree(template_input);
      return(buffer_name);
   }
   else
   {
      DtDtsFreeAttributeValue(name_template);
      return(template_input);
   }
}


/*
 * This is a function for resolving collisions in a list of buffer names.
 */

static void
RenameCollisions( char ** list, int count )
{
  int i, j, k, l;
  char flg = 0, flg2 = 0;

  for( i = 0; i < count; ++i )
  {
    unsigned int addIndex = 1;

    if( *(list[i]) == 0x0 )
    {
      k = i;
      flg = 1;
    }

    for( j = i+1; j < count; ++j )
    {
      if( strcmp( list[i], list[j] ) == 0 )
      {
        RenameEntry( &(list[j]), ++addIndex );
        l = i;
        flg2 = 1;
      }
    }
    if( flg2 )
    {
      flg2 = 0;
      RenameEntry( &(list[l]), 1 );
    }
  }
  if( flg )
  {
    free( list[k] );
    list[k] = (char *)malloc( strlen( DEFAULT_BUFFER_FILENAME ) + 1 );
    sprintf( list[k], "%s", DEFAULT_BUFFER_FILENAME );
  }
}


/*
 * This is a function for adding an index to a buffer name which has
 * collided.
 */

static void
RenameEntry( char ** name, unsigned int addIndex )
{

#define MAX_INT_SIZE 15

char * tmpPtr, * newName;

  if( *name == 0x0 )
    return;
  else if( **name == 0x0 )
  {
    newName = (char *)XtCalloc(1,strlen(DEFAULT_BUFFER_FILENAME)+ MAX_INT_SIZE);
    sprintf( newName, "%s_%d", DEFAULT_BUFFER_FILENAME, addIndex );
  }
  else
  {
    tmpPtr = strrchr( *name, '.' );

    newName = (char *)XtCalloc( 1, strlen( *name ) + MAX_INT_SIZE );

    if( tmpPtr == nullptr )
      sprintf( newName, "%s_%d", *name, addIndex );
    else if( tmpPtr == *name )
      sprintf( newName, "%d%s", addIndex, *name );
    else
    {
      *tmpPtr = 0x0;
      sprintf( newName, "%s_%d.%s", *name, addIndex, ++tmpPtr);
    }
  }
  free( *name );
  *name = newName;
}


/*
 * This is a generic function for freeing buffer information extracted from
 * drop input.
 */

void
_DtFreeDroppedBufferInfo(char **file_set,
              BufferInfo *buffer_set,
              char **host_set,
              int num_of_buffers)
{
  int i;

  DPRINTF (("Executing..._DtFreeDroppedBufferInfo\n"));

  /* Check for Null pointers */
  if (file_set && buffer_set && host_set )
  {
     for (i=0; i< num_of_buffers; i++ )
     {
       XtFree(file_set[i]);
       XtFree(host_set[i]);
     }

     XtFree((char *)file_set);
     XtFree((char *)host_set);
     XtFree((char *)buffer_set);
  }
}


/*
 * This is a generic function for determining if a buffer is executable.
 */

Boolean
_DtIsBufferExecutable(
        void *buffer,
        int buffer_size)

{
   char *exe_attribute;
   Boolean is_exe = False;

   exe_attribute = DtDtsBufferToAttributeValue(buffer,
                                               buffer_size,
                                               "IS_EXECUTABLE",
                                               nullptr);
   if (exe_attribute)
   {
      if (DtDtsIsTrue(exe_attribute))
         is_exe = True;

      DtDtsFreeAttributeValue(exe_attribute);
   }

   return(is_exe);
}


/*
 * This is a generic function for extracting file information from drop input.
 */

void
_DtSetDroppedFileInfo(
        DtDndDropCallbackStruct *drop_parameters,
        char ***file_set,
        char ***host_set)
{
   int numFiles, i;

   numFiles = drop_parameters->dropData->numItems;

   *file_set = (char **)XtCalloc(numFiles, sizeof(char *));
   *host_set = (char **)XtCalloc(numFiles, sizeof(char *));
   for(i = 0; i < numFiles; i++)
   {
      (*file_set)[i] = XtNewString(drop_parameters->dropData->data.files[i]);
      (*host_set)[i] = home_host_name;

      DPRINTF(("ProcessMoveCopyLink:\n host_set[%d]=%s, file_set[%d]=%s\n",
               i, (*host_set)[i], i, (*file_set)[i]));
   }
}


/*
 * This is a generic function for copying file info extracted from drop input.
 */

void
_DtCopyDroppedFileInfo(
        int num_files,
        char **orig_file_set,
        char **orig_host_set,
        char ***new_file_set,
        char ***new_host_set)
{
   int i;

   *new_file_set = (char **)XtCalloc(num_files, sizeof(char *));
   *new_host_set = (char **)XtCalloc(num_files, sizeof(char *));
   for(i = 0; i < num_files; i++)
   {
      (*new_file_set)[i] = XtNewString(orig_file_set[i]);
      (*new_host_set)[i] = XtNewString(orig_host_set[i]);
   }
}


/*
 * This is a generic function for freeing file info extracted from drop input.
 */

void
_DtFreeDroppedFileInfo(
        int num_files,
        char **file_set,
        char **host_set)
{
   int i;

   for(i = 0; i < num_files; i++)
      XtFree(file_set[i]);

   XtFree((char *)file_set);
   XtFree((char *)host_set);
}


static char *
_DtExpandPathEnvVars(
        const char *input)
{
   const char *p;
   size_t cap;
   size_t len = 0;
   char *out;

   if (input == nullptr)
      return nullptr;

   if (strchr(input, '$') == nullptr)
      return XtNewString(input);

   cap = strlen(input) + 64;
   out = (char *)XtMalloc(cap);
   out[0] = '\0';

   p = input;
   while (*p != '\0')
   {
      if (*p == '$')
      {
         const char *var_start = nullptr;
         size_t var_len = 0;
         const char *next_p = p + 1;

         if (*next_p == '{')
         {
            const char *close_brace = strchr(next_p + 1, '}');
            if (close_brace != nullptr && close_brace > next_p + 1)
            {
               var_start = next_p + 1;
               var_len = (size_t)(close_brace - var_start);
               next_p = close_brace + 1;
            }
         }
         else if (isalpha((unsigned char)*next_p) || *next_p == '_')
         {
            var_start = next_p;
            while (isalnum((unsigned char)*next_p) || *next_p == '_')
               next_p++;
            var_len = (size_t)(next_p - var_start);
         }

         if (var_start != nullptr && var_len > 0)
         {
            char name_buf[256];
            char *heap_name = nullptr;
            const char *var_name;
            const char *val;

            if (var_len < sizeof(name_buf))
            {
               memcpy(name_buf, var_start, var_len);
               name_buf[var_len] = '\0';
               var_name = name_buf;
            }
            else
            {
               heap_name = (char *)XtMalloc(var_len + 1);
               memcpy(heap_name, var_start, var_len);
               heap_name[var_len] = '\0';
               var_name = heap_name;
            }

            val = getenv(var_name);
            if (heap_name != nullptr)
               XtFree(heap_name);

            if (val != nullptr && *val != '\0')
            {
               size_t val_len = strlen(val);
               if (len + val_len + 1 > cap)
               {
                  cap = (len + val_len + 64) * 2;
                  out = (char *)XtRealloc(out, cap);
               }
               memcpy(out + len, val, val_len);
               len += val_len;
               out[len] = '\0';
            }
            p = next_p;
            continue;
         }
      }

      if (len + 2 > cap)
      {
         cap = (cap + 64) * 2;
         out = (char *)XtRealloc(out, cap);
      }
      out[len++] = *p++;
      out[len] = '\0';
   }

   return out;
}

/*
 * This is a generic function for resolving a cannonical path from user input.
 */

void
_DtPathFromInput(
        char *input_string,
        char *current_dir,
        char **host,
        char **rel_path)

{
   char *path;
   char *tmp_path = nullptr;
   char *true_path = nullptr;
   Tt_status tt_status;
   int dir_len;

   /* find host */
   *host = XtNewString(home_host_name);

   /* find relative path */
   tmp_path = path = XtNewString(input_string);

   /* Strip any spaces from name -- input is overwritten */
   path = (char *) _DtStripSpaces(path);

   /* Resolve, if there're any, environment variables without invoking a shell */
   if (path != nullptr && strchr(path, '$') != nullptr)
   {
      char *expanded = _DtExpandPathEnvVars(path);
      if (expanded != nullptr)
      {
         XtFree(path);
         tmp_path = path = expanded;
      }
   }

   /* Resolve '~' -- new memory is allocated, old memory is freed */
   if (path && *path == '~')
      path = _DtChangeTildeToHome(path);

   /* If current dir provided, check for relative path */
   if (path && current_dir)
   {
      if (*path != '/')
      {
         /* file is relative path i.e.      xyz/abc */
         if (strcmp(current_dir, "/") == 0)
         {
            tmp_path = (char *)XtMalloc(strlen(current_dir) + strlen(path) + 1);
            sprintf(tmp_path, "%s%s", current_dir, path);
         }
         else
         {
            tmp_path = (char *)XtMalloc(strlen(current_dir) + strlen(path) + 2);
            sprintf(tmp_path, "%s/%s", current_dir, path);
         }

         XtFree(path);
         path = tmp_path;
         tmp_path = nullptr;
      }
   }
   else if (!path)
   {
     *rel_path = nullptr;
     XtFree(tmp_path);
     return;
   }

   /* Resolve '.' or '..' -- input is overwritten, output may be NULL! */
   /* Save pointer to path to free if output is NULL.                  */
   tmp_path = path;
   path = (char *) DtEliminateDots(path);

   if (path)
   {
      /* Resolve to local pathname */
      true_path = ResolveLocalPathName(*host,
                                       path,
                                       nullptr,
                                       home_host_name,
                                       &tt_status);
      XtFree(path);

      if (true_path != nullptr)
      {
         /* Strip off trailing '/' */
         dir_len = strlen(true_path);
         if (dir_len > 1 && *(true_path + dir_len - 1) == '/')
            *(true_path + dir_len - 1) = '\0';
      }
   }
   else
   {
      true_path = nullptr;
      XtFree(tmp_path);
   }

   *rel_path = true_path;
}


/*
 * This function takes a path name, and resolves any leading '~' to refer
 * to one of the following:
 *
 *   1) if ~ or ~/path, then it resolves to the user's home directory on
 *      their home host.
 *
 *   2) if ~user or ~user/path, then it resolves to the specified user's
 *      home directory on the home host.
 *
 * This function never resolves to any host but the home host, since we
 * have no way of determining a user's home directory on any system other
 * than the home system.
 */

char *
_DtChangeTildeToHome (
        char *input_string)
{
   char *path;
   char *full_path;
   struct passwd * pwInfo;

   if ((input_string[1] != '\0') && (input_string[1] != '/'))
   {
      char *path;

      /* ~user or ~user/path format */

      /* is there a path? */
      path = DtStrchr(input_string, '/');

      /* find user */
      if (path)
         *path = '\0';
      if ((pwInfo = getpwnam(input_string + 1)) == nullptr)
      {
         /* user doesn't exist */
         if (path)
            *path = '/';
         return nullptr;
      }

      if (path)
      {
         /* ~user/path format */

         *path = '/';

         if (strcmp(pwInfo->pw_dir, "/") == 0)
         {
            /* We don't want to end up with double '/' in the path */
            full_path = (char *) XtMalloc(strlen(path) + 1);
            strcpy(full_path, path);
         }
         else
         {
            full_path = (char *) XtMalloc(strlen(pwInfo->pw_dir) +
                                          strlen(path) + 1);
            sprintf(full_path, "%s%s", pwInfo->pw_dir, path);
         }
      }
      else
      {
         /* ~user format */

         full_path = XtMalloc(strlen(pwInfo->pw_dir) + 1);
         strcpy(full_path, pwInfo->pw_dir);
      }
   }
   else if (input_string[1])
   {
      /* ~/path format */

      /* NOTE: users_home_dir has trailing '/' */
      full_path = XtMalloc(strlen(users_home_dir) + strlen(input_string+2) + 1);
      sprintf(full_path, "%s%s", users_home_dir, (input_string + 2));
   }
   else
   {
      /* ~ format */

      full_path = XtMalloc(strlen(users_home_dir) + 1);
      strcpy(full_path, users_home_dir);
   }

   XtFree(input_string);
   return(full_path);
}


/*
 * This function checks for spaces in filenames.
 */
#ifdef _CHECK_FOR_SPACES

Boolean
_DtSpacesInFileNames(
         char **fileNames, 
         int  fileCount )
{
  int i;

  for (i = 0; i < fileCount; i++)
  {
     fileNames[i] = (char *) _DtStripSpaces(fileNames[i]);

     if (DtStrchr (fileNames[i], ' ') != nullptr ||
         DtStrchr (fileNames[i], '\t') != nullptr)
        return(TRUE);
  }

  return(FALSE);
}

#endif

/*
 * This resolves the path for an appmanager object to its true path.
 */

char *
_DtResolveAppManPath(
         char *path,
         char *restricted_dir )
{
   if (path && restricted_dir && strlen(path) > strlen(restricted_dir))
   {
      char *linkDir, *ptr, *tmpPath;

      linkDir = path + strlen(restricted_dir) + 1;
      ptr = DtStrchr(linkDir, '/');
      if (ptr)
      {
         *ptr = '\0';
         linkDir = _DtFollowLink(path);
         *ptr = '/';
         if (linkDir == nullptr)
         {
            XtFree(path);
            return nullptr;
         }
         tmpPath = XtMalloc(strlen(linkDir) + strlen(ptr) + 1);
         sprintf(tmpPath, "%s%s", linkDir, ptr);
         XtFree(path);
         path = tmpPath;
      }
      else
      {
         linkDir = _DtFollowLink(path);
         XtFree(path);
         path = linkDir ? XtNewString(linkDir) : nullptr;
      }
   }

   return(path);
}

Boolean
DtfileLooksLikeImageIcon(
         const char *path,
         unsigned int *out_w,
         unsigned int *out_h)
{
   FILE *fp;
   char buf[4096];
   unsigned int w = 0, h = 0;
   Boolean saw_xpm = False;
   const char *ext = nullptr;

   if (out_w) *out_w = 0;
   if (out_h) *out_h = 0;
   if (path == nullptr || path[0] == '\0')
      return False;

   {
      const char *fname = strrchr(path, '/');
      if (fname && *(fname + 1) != '\0')
         fname++;
      else
         fname = path;
      if (fname)
      {
         size_t fn_len = strlen(fname);
         const char *ext3 = nullptr;
         const char *ext4 = nullptr;

         if (fn_len >= 3)
            ext3 = fname + fn_len - 3;
         if (fn_len >= 4)
            ext4 = fname + fn_len - 4;

         if (!((ext3 && (strcasecmp(ext3, ".pm") == 0 || strcasecmp(ext3, ".bm") == 0)) ||
               (ext4 && (strcasecmp(ext4, ".xbm") == 0 || strcasecmp(ext4, ".xpm") == 0))))
            return False;
      }
      else
      {
         return False;
      }
   }

   fp = fopen(path, "r");
   if (fp == nullptr)
      return False;

   {
      size_t total = 0;
      int lines = 0;
      const size_t max_bytes = 65536;
      const int max_lines = 200;

      while (fgets(buf, sizeof(buf), fp) != nullptr)
      {
         total += strlen(buf);
         lines++;
         if (total > max_bytes || lines > max_lines)
            break;

         if (!saw_xpm && strstr(buf, "XPM") != nullptr)
            saw_xpm = True;

         if (saw_xpm)
         {
            const char *p = strchr(buf, '"');
            if (p != nullptr)
            {
               const char *q = strchr(p + 1, '"');
               if (q != nullptr)
               {
                  char header[128];
                  size_t len = (size_t)(q - (p + 1));
                  if (len >= sizeof(header))
                     len = sizeof(header) - 1;
                  memcpy(header, p + 1, len);
                  header[len] = '\0';
                  if (sscanf(header, "%u %u", &w, &h) == 2 &&
                      w > 0 && h > 0 && w <= 512 && h <= 512)
                  {
                     fclose(fp);
                     if (out_w) *out_w = w;
                     if (out_h) *out_h = h;
                     return True;
                  }
               }
            }
         }
      }
   }

   rewind(fp);
   {
      size_t total = 0;
      int lines = 0;
      const size_t max_bytes = 65536;
      const int max_lines = 200;

      while (fgets(buf, sizeof(buf), fp) != nullptr)
      {
         const char *p = strstr(buf, "#define");

         total += strlen(buf);
         lines++;
         if (total > max_bytes || lines > max_lines)
            break;

         if (p != nullptr)
         {
            unsigned int val = 0;
            char macro[128];
            if (sscanf(p, "#define %127s %u", macro, &val) == 2)
            {
               size_t mlen = strlen(macro);
               if (mlen >= 6 && strcmp(macro + (mlen - 6), "_width") == 0)
                  w = val;
               else if (mlen >= 7 && strcmp(macro + (mlen - 7), "_height") == 0)
                  h = val;
               if (w > 0 && h > 0)
                  break;
            }
         }
      }
   }
   fclose(fp);
   if (w > 0 && h > 0 && w <= 512 && h <= 512)
   {
      if (out_w) *out_w = w;
      if (out_h) *out_h = h;
      return True;
   }

   return False;
}

Boolean
DtfileShouldRenderImageIcon(
         const char *path,
         Boolean enabled,
         unsigned int *out_w,
         unsigned int *out_h)
{
   if (!enabled)
      return False;
   return DtfileLooksLikeImageIcon(path, out_w, out_h);
}
