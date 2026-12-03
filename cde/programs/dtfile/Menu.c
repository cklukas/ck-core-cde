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
/* $XConsortium: Menu.c /main/4 1995/11/02 14:41:53 rswiston $ */
/************************************<+>*************************************
 ****************************************************************************
 *
 *   FILE:           Menu.c
 *
 *   COMPONENT_NAME: Desktop File Manager (dtfile)
 *
 *   Description:    Contains the menu creation code for the file manager
 *                   main window, and the simpler callback functions.
 *
 *   FUNCTIONS: ActivateMultipleSelect
 *		ActivateNoSelect
 *		ActivateSingleSelect
 *		ChangeToHome
 *		ChangeToParent
 *		CreateMenu
 *		GetHomeDir
 *		GetMainMenuData
 *		NewView
 *		RereadDirectoryMenu
 *		RestoreMenuSensitivity
 *		SelectAll
 *		SetMenuSensitivity
 *		ShowTrash
 *		TerminalCWD
 *		TrashFiles
 *		UnmanageAllActionItems
 *		UnselectAll
 *
 *   (c) Copyright 1993, 1994, 1995 Hewlett-Packard Company
 *   (c) Copyright 1993, 1994, 1995 International Business Machines Corp.
 *   (c) Copyright 1993, 1994, 1995 Sun Microsystems, Inc.
 *   (c) Copyright 1993, 1994, 1995 Novell, Inc.
 *
 ****************************************************************************
 ************************************<+>*************************************/

#include "SyncFeature.h"
#include <cde_config.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <signal.h>
#include <pwd.h>
#include <sys/stat.h>

#include <Xm/XmP.h>
#include <Xm/CascadeBG.h>
#include <Xm/TextF.h>
#include <Xm/PushBG.h>
#include <Xm/RowColumn.h>
#include <Xm/SeparatoG.h>
#include <Xm/ToggleBG.h>
#include <Xm/MessageB.h>
#include <Xm/MenuShellP.h>

#include <Xm/XmPrivate.h> /* _XmGetActiveTopLevelMenu */

#include <X11/ShellP.h>
#include <X11/StringDefs.h>

#include <Dt/DtP.h>
#include <Dt/DtNlUtils.h>
#include <Dt/Action.h>
#include <Dt/ActionP.h>
#include <Dt/Connect.h>
#include <Dt/Indicator.h>
#include <Dt/FileM.h>
#include <Dt/SharedProcs.h>

#include "Encaps.h"
#include "SharedProcs.h"
#include "MultiView.h"

#include "FileMgr.h"
#include "Desktop.h"
#include "Main.h"
#include "Help.h"
#include "SharedMsgs.h"
#include "Shelf.h"
#include "Mounts.h"
#include "OpenWith.h"
#include "Archive.h"
#include "Devices.h"
#include "ClipboardUndo.h"
#include "BrowserErgonomics.h"
#include "Toolbar.h"

#include <stdarg.h>

#define INDICATOR_TIME 12

#if defined(ADD_SHOW_TRASH)
static int menuItemCount = 74;
#else
static int menuItemCount = 73;
#endif
#if DTFILE_SYNC_FEATURE_ENABLED
static Widget * synchronizeFoldersBtn = nullptr;
static Boolean synchronizeLaunchPending = False;
#endif
static MenuDesc * mainMenu = nullptr;
static Widget * actionsPaneId = nullptr;
static Widget * goBackBtn = nullptr;
static Widget * goForwardBtn = nullptr;
static Widget * viewPaneId = nullptr;
static char * homeDir = nullptr;

/********    Static Function Declarations    ********/
#if DTFILE_SYNC_FEATURE_ENABLED
static void SynchronizeFolders(Widget w, XtPointer client_data,
                              XtPointer call_data);
#endif
static void GetMainMenuData (
                        Widget mbar,
                        XtPointer * mainRecordPtr,
                        MenuDesc ** menuDescPtr,
                        int * menuItemCountPtr,
                        unsigned int ** globalMenuStatesPtr,
                        unsigned int ** viewMenuStatesPtr) ;
static void RereadDirectoryMenu(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void ShowTrash(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void NewView(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void SetMenuSensitivity(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void RestoreMenuSensitivity(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void TerminalCWD (
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
void AddToShelfMenuCB(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
void AddToShelfPopupCB(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;

/********    End Static Function Declarations    ********/


/************************************************************************
 *
 *  CreateMenu
 *	Create the pull down menuing system for the program.
 *
 ************************************************************************/ 

Widget
CreateMenu(
        Widget main,
        FileMgrRec *file_mgr_rec )
{
   static Boolean createSharedComponents = True;
   static Widget * actionsId;
   static Widget * directoryBarBtn;
   int i, j;
   Widget menu_bar;
   Arg args[5];

   if (createSharedComponents)
   {
#if DTFILE_SYNC_FEATURE_ENABLED
      ++menuItemCount;
#endif
      mainMenu = (MenuDesc *)XtCalloc(sizeof(MenuDesc) * menuItemCount, 1);
      j = 0;

      for (i = 0; i < menuItemCount; i++)
      {
         mainMenu[i].helpCallback = HelpRequestCB;
         mainMenu[i].helpData = nullptr;
         mainMenu[i].activateCallback = nullptr;
         mainMenu[i].activateData = nullptr;
         mainMenu[i].maskBit = 0;
         mainMenu[i].isHelpBtn = False;
         mainMenu[i].label = nullptr;
         mainMenu[i].mnemonic = nullptr;
      }


      /*************************************/
      /* Create the 'File' menu components */
      /*************************************/

      mainMenu[j].type = MENU_PULLDOWN_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 1, "File");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 2, "F");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].name = "file";
      mainMenu[j++].helpData = HELP_FILE_MENU_STR;

      mainMenu[j].type = SHARED_MENU_PANE;
      mainMenu[j].name = "fileMenu";
      mainMenu[j++].helpData = HELP_FILE_MENU_STR;

      create_directoryBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = CREATE_DIR;
      mainMenu[j].label = GETMESSAGE(20, 130, "New Folder...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 131, "N");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "newFolder";
      mainMenu[j++].activateCallback = ShowMakeFileDialog;

      create_dataBtn = &(mainMenu[j].widget);
      mainMenu[j].maskBit = CREATE_FILE;
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 132, "New File...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 133, "w");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "newFile";
      mainMenu[j++].activateCallback = ShowMakeFileDialog;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("New Tab");
      mainMenu[j].mnemonic = XtNewString("T");
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "newTab";
      mainMenu[j++].activateCallback = DtfileNewTabMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Close Tab");
      mainMenu[j].mnemonic = XtNewString("b");
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "closeTab";
      mainMenu[j++].activateCallback = DtfileCloseTabMenuCB;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 200, "Add to Shelf");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 201, "A");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "addToShelf";
      mainMenu[j++].activateCallback = AddToShelfMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Connect to Server...");
      mainMenu[j].mnemonic = XtNewString("S");
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "connectServer";
      mainMenu[j++].activateCallback = ShowConnectServerDialog;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Connected Mounts & Devices...");
      mainMenu[j].mnemonic = XtNewString("M");
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "fileMounts";
      mainMenu[j++].activateCallback = ShowMountsDialog;

      findBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = FIND;
      mainMenu[j].label = GETMESSAGE(20, 18, "Find...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 19, "F");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "find";
      mainMenu[j++].activateCallback = ShowFindDialog;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Search in Window...");
      mainMenu[j].mnemonic = XtNewString("W");
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "searchInWindow";
      mainMenu[j++].activateCallback = DtfileSearchWindowMenuCB;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

#if defined(ADD_SHOW_TRASH)
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 136, "Open Trash");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 112, "O");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "openTrash";
      mainMenu[j++].activateCallback = ShowTrash;
#endif
      if (!restrictMode)
      {
         terminalBtn = &(mainMenu[j].widget);
         mainMenu[j].type = MENU_BUTTON;
         mainMenu[j].label = GETMESSAGE(20,146, "Open Terminal");
         mainMenu[j].label = XtNewString(mainMenu[j].label);
         mainMenu[j].mnemonic = GETMESSAGE(20,147, "O");
         mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
         mainMenu[j].helpData = HELP_FILE_MENU_STR;
         mainMenu[j].name = "openTerminal";
         mainMenu[j++].activateCallback = TerminalCWD;
#if DTFILE_SYNC_FEATURE_ENABLED
         synchronizeFoldersBtn = &(mainMenu[j].widget);
         mainMenu[j].type = MENU_BUTTON;
         mainMenu[j].label = XtNewString(GETMESSAGE(20, 204, "Synchronize Folders..."));
         mainMenu[j].mnemonic = XtNewString(GETMESSAGE(20, 205, "y"));
         mainMenu[j].helpData = HELP_FILE_MENU_STR;
         mainMenu[j].name = "synchronizeFolders";
         mainMenu[j++].activateCallback = SynchronizeFolders;
#endif
      }
      else
      {
         --menuItemCount;
#if DTFILE_SYNC_FEATURE_ENABLED
         --menuItemCount;
#endif
      }

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 117, "Close");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 118, "C");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "close";
      mainMenu[j++].activateCallback = Close;

      /***************************************/
      /* Create the 'Action' menu components */
      /***************************************/

      actionsId = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_PULLDOWN_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 7, "Selected");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 8, "S");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].name = "actions";
      mainMenu[j++].helpData = HELP_SELECTED_MENU_STR;

      actionsPaneId = &(mainMenu[j].widget);
      mainMenu[j].type = SHARED_MENU_PANE;
      mainMenu[j].name = "actionMenu";
      mainMenu[j++].helpData = HELP_SELECTED_MENU_STR;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Undo");
      mainMenu[j].mnemonic = XtNewString("U");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "undoAction";
      mainMenu[j++].activateCallback = DtfileUndoMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = CLIP_CUT;
      mainMenu[j].label = XtNewString("Cut");
      mainMenu[j].mnemonic = XtNewString("t");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "cutSelection";
      mainMenu[j++].activateCallback = DtfileCutMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = CLIP_COPY;
      mainMenu[j].label = XtNewString("Copy");
      mainMenu[j].mnemonic = XtNewString("y");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "copySelection";
      mainMenu[j++].activateCallback = DtfileCopyMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Paste");
      mainMenu[j].mnemonic = XtNewString("a");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "pasteClipboard";
      mainMenu[j++].activateCallback = DtfilePasteMenuCB;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = OPEN_WITH;
      mainMenu[j].label = XtNewString("Open With...");
      mainMenu[j].mnemonic = XtNewString("O");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "openWith";
      mainMenu[j++].activateCallback = OpenWithMenuCB;

      moveBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = MOVE;
      mainMenu[j].label = GETMESSAGE(20, 152, "Move to...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 125, "M");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_MOVE_AS_COMMAND_STR;
      mainMenu[j].name = "move";
      mainMenu[j++].activateCallback = ShowMoveFileDialog;

      duplicateBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = DUPLICATE;
      mainMenu[j].label = GETMESSAGE(20, 153, "Copy to...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 145, "C");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_COPY_AS_COMMAND_STR;
      mainMenu[j].name = "copy";
      mainMenu[j++].activateCallback = ShowCopyFileDialog;

      linkBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = LINK;
      mainMenu[j].label = GETMESSAGE(20, 154, "Copy As Link...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 127, "L");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_LINK_AS_COMMAND_STR;
      mainMenu[j].name = "link";
      mainMenu[j++].activateCallback = ShowLinkFileDialog;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].maskBit = PUT_ON_DESKTOP;
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,84, "Put in Workspace");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,85, "W");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_PUT_ON_DT_COMMAND_STR;
      mainMenu[j].name = "putInWorkspace";
      mainMenu[j++].activateCallback = PutOnDTCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = TRASH;
      mainMenu[j].label = GETMESSAGE(20,151, "Put in Trash");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 91, "T");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_TRASH_FILES_COMMAND_STR;
      mainMenu[j].name = "putInTrash";
      mainMenu[j++].activateCallback = TrashFiles;

      renameBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = RENAME;
      mainMenu[j].label = GETMESSAGE(20, 137, "Rename...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 110, "R");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_RENAME_COMMAND_STR;
      mainMenu[j].name = "rename";
      mainMenu[j++].activateCallback = ShowRenameFileDialog;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = MODIFY;
      mainMenu[j].label = GETMESSAGE(20, 150, "Change Permissions...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 17, "P");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_PROPERTIES_COMMAND_STR;
      mainMenu[j].name = "permissions";
      mainMenu[j++].activateCallback = ShowModAttrDialog;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = EXTRACT_ARCHIVE;
      mainMenu[j].label = XtNewString("Extract Here");
      mainMenu[j].mnemonic = XtNewString("E");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "extractHere";
      mainMenu[j++].activateCallback = ExtractHereMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = EXTRACT_ARCHIVE;
      mainMenu[j].label = XtNewString("Extract To...");
      mainMenu[j].mnemonic = XtNewString("x");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "extractTo";
      mainMenu[j++].activateCallback = ExtractToMenuCB;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = COMPRESS_FILES;
      mainMenu[j].label = XtNewString("Compress...");
      mainMenu[j].mnemonic = XtNewString("z");
      mainMenu[j].helpData = HELP_SELECTED_MENU_STR;
      mainMenu[j].name = "compress";
      mainMenu[j++].activateCallback = CompressMenuCB;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 48, "Select All");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 51, "S");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_SELECT_ALL_COMMAND_STR;
      mainMenu[j].name = "selectAll";
      mainMenu[j++].activateCallback = SelectAll;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 52, "Deselect All");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 55, "D");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_UNSELECT_ALL_COMMAND_STR;
      mainMenu[j].name = "deselectAll";
      mainMenu[j++].activateCallback = UnselectAll;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      /*************************************/
      /* Create the 'View' menu components */
      /*************************************/

      directoryBarBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_PULLDOWN_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 5, "View");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 6, "V");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].name = "view";
      mainMenu[j++].helpData = HELP_VIEW_MENU_STR;

      viewPaneId = &(mainMenu[j].widget);
      mainMenu[j].type = SHARED_MENU_PANE;
      mainMenu[j].name = "viewMenu";
      mainMenu[j++].helpData = HELP_VIEW_MENU_STR;

      if(openDirType == CURRENT)
      {
         newViewBtn = &(mainMenu[j].widget);
         mainMenu[j].type = MENU_BUTTON;
         mainMenu[j].label = GETMESSAGE(20, 138, "Open New View");
         mainMenu[j].label = XtNewString(mainMenu[j].label);
         mainMenu[j].mnemonic = GETMESSAGE(20, 139, "O");
         mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
         mainMenu[j].helpData = HELP_NEW_VIEW_COMMAND_STR;
         mainMenu[j].name = "new";
         mainMenu[j++].activateCallback = NewView;
      }
      else 
         menuItemCount--;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      preferencesBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = PREFERENCES;
      mainMenu[j].label = GETMESSAGE(20, 141, "Set View Options...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 6, "V");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_PREFERENCES_COMMAND_STR;
      mainMenu[j].name = "setViewOptions";
      mainMenu[j++].activateCallback = ShowPreferencesDialog;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString("Mounts & Devices...");
      mainMenu[j].mnemonic = XtNewString("M");
      mainMenu[j].helpData = HELP_VIEW_MENU_STR;
      mainMenu[j].name = "mounts";
      mainMenu[j++].activateCallback = ShowMountsDialog;

      defaultEnvBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = SETTINGS;
      mainMenu[j].label = GETMESSAGE(20, 142, "Save As Default Options...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 143, "S");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_SAVE_SETTINGS_COMMAND_STR;
      mainMenu[j].name = "saveViewOptions";
      mainMenu[j++].activateCallback = SaveSettingsCB;

      showHiddenMenu = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_TOGGLE_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,156, "Show Hidden Objects");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,102, "H");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_SHOW_HIDDEN_COMMAND_STR;
      mainMenu[j].name = "showHiddenObjects";
      mainMenu[j++].activateCallback = ShowHiddenFiles;

      filterBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = FILTER;
      mainMenu[j].label = GETMESSAGE(20,144, "Set Filter Options...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 104, "F");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILTER_COMMAND_STR;
      mainMenu[j].name = "setFilterOptions";
      mainMenu[j++].activateCallback = ShowFilterDialog;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      cleanUpBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = CLEAN_UP;
      mainMenu[j].label = GETMESSAGE(20,99, "Clean Up");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,100, "C");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_CLEAN_UP_COMMAND_STR;
      mainMenu[j].name = "cleanUp";
      mainMenu[j++].activateCallback = CleanUp;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 30, "Update");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 33, "U");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_REREAD_COMMAND_STR;
      mainMenu[j].name = "refresh";
      mainMenu[j++].activateCallback = RereadDirectoryMenu;

      /***********************************/
      /* Create the 'Go' menu components */
      /***********************************/

      mainMenu[j].type = MENU_PULLDOWN_BUTTON;
      mainMenu[j].label = XtNewString(GETMESSAGE(20, 210, "Go"));
      mainMenu[j].mnemonic = XtNewString(GETMESSAGE(20, 211, "G"));
      mainMenu[j].name = "go";
      mainMenu[j++].helpData = HELP_FILE_MENU_STR;

      mainMenu[j].type = SHARED_MENU_PANE;
      mainMenu[j].name = "goMenu";
      mainMenu[j++].helpData = HELP_FILE_MENU_STR;

      goBackBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString(GETMESSAGE(20, 212, "Back"));
      mainMenu[j].mnemonic = XtNewString(GETMESSAGE(20, 213, "B"));
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "goBack";
      mainMenu[j++].activateCallback = DtfileGoBackMenuCB;

      goForwardBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = XtNewString(GETMESSAGE(20, 214, "Forward"));
      mainMenu[j].mnemonic = XtNewString(GETMESSAGE(20, 215, "F"));
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "goForward";
      mainMenu[j++].activateCallback = DtfileGoForwardMenuCB;

      upBarBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].maskBit = MOVE_UP;
      mainMenu[j].label = GETMESSAGE(20, 216, "Up");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,94, "U");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "goUp";
      mainMenu[j++].activateCallback = ChangeToParent;

      homeBarBtn = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 217, "Home");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 41, "H");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "goHome";
      mainMenu[j++].activateCallback = ChangeToHome;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      change_directoryBtn = &(mainMenu[j].widget);
      mainMenu[j].maskBit = CHANGEDIR;
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 218, "Location...");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 219, "L");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_FILE_MENU_STR;
      mainMenu[j].name = "changeTo";
      mainMenu[j++].activateCallback = DtfileGoLocationMenuCB;


      /*************************************/
      /* Create the 'Help' menu components */
      /*************************************/

      mainMenu[j].type = MENU_PULLDOWN_BUTTON;
      mainMenu[j].isHelpBtn = True;
      mainMenu[j].label = GETMESSAGE(20, 123, "Help");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 9, "H");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].name = "help";
      mainMenu[j++].helpData = HELP_HELP_MENU_STR;

      mainMenu[j].type = SHARED_MENU_PANE;
      mainMenu[j].name = "helpMenu";
      mainMenu[j++].helpData = HELP_HELP_MENU_STR;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 105, "Overview");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 106, "v");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "introduction";
      mainMenu[j++].activateData = HELP_HOME_TOPIC;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 148, "Table Of Contents");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 149, "C");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "toc";
      mainMenu[j++].activateData = HELP_TOC_STR;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20, 107, "Tasks");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20, 108, "T");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "tasks";
      mainMenu[j++].activateData = HELP_TASKS_STR;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,109, "Reference");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,110, "R");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "reference";
      mainMenu[j++].activateData = HELP_REFERENCE_STR;

      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,111, "On Item");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,112, "O");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "onItem";
      mainMenu[j++].activateData = HELP_HELP_MODE_STR;

      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      usingHelp = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,113, "Using Help");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,114, "U");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "usingHelp";
      mainMenu[j++].activateData = HELP_HOME_TOPIC;
   
      mainMenu[j].type = MENU_SEPARATOR;
      mainMenu[j].name = "separator";
      mainMenu[j++].helpCallback = nullptr;

      fileManagerHelp = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,115, "About File Manager");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,116, "A");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "version";
      mainMenu[j++].activateData = HELP_ABOUT_STR;

      applicationManagerHelp = &(mainMenu[j].widget);
      mainMenu[j].type = MENU_BUTTON;
      mainMenu[j].label = GETMESSAGE(20,157, "About Application Manager");
      mainMenu[j].label = XtNewString(mainMenu[j].label);
      mainMenu[j].mnemonic = GETMESSAGE(20,116, "A");
      mainMenu[j].mnemonic = XtNewString(mainMenu[j].mnemonic);
      mainMenu[j].helpData = HELP_HELP_MENU_STR;
      mainMenu[j].activateCallback = HelpRequestCB;
      mainMenu[j].name = "version";
      mainMenu[j++].activateData = HELP_ABOUT_STR;
   }

   menu_bar = _DtCreateMenuSystem(main, "mainMenu", HelpRequestCB, 
                               HELP_HELP_MENU_STR, createSharedComponents, 
                               mainMenu, menuItemCount, GetMainMenuData,
                               SetMenuSensitivity, RestoreMenuSensitivity);

   /* Fine tune the menubar */
   XtSetArg(args[0], XmNmarginWidth, 2);
   XtSetArg(args[1], XmNmarginHeight, 2);
   XtSetValues(menu_bar, args, 2);

   /* View > Show Toolbar and Customize Toolbar..., once in the shared
    * pane, as their own group before Set View Options... */
   if (createSharedComponents && viewPaneId && *viewPaneId)
      DtfileToolbarCreateMenuEntries(*viewPaneId,
                                     preferencesBtn ? *preferencesBtn : nullptr);

   file_mgr_rec->actions = *actionsId;
   file_mgr_rec->action_pane = *actionsPaneId;
   file_mgr_rec->directoryBarBtn = *directoryBarBtn;

   file_mgr_rec->create_directoryBtn_child= nullptr;
   file_mgr_rec->create_dataBtn_child= nullptr;

   ActivateNoSelect (file_mgr_rec);

   createSharedComponents = False;

   return (menu_bar);
}


static void 
GetMainMenuData (
   Widget mbar,
   XtPointer * mainRecordPtr,
   MenuDesc ** menuDescPtr,
   int * menuItemCountPtr,
   unsigned int ** globalMenuStatesPtr,
   unsigned int ** viewMenuStatesPtr )

{
   Arg args[1];
   FileMgrRec * fileMgrRec;

   XtSetArg(args[0], XmNuserData, &fileMgrRec);
   XtGetValues(mbar, args, 1);
   *mainRecordPtr = (XtPointer) fileMgrRec;
   *menuDescPtr = mainMenu;
   *menuItemCountPtr = menuItemCount;
   *globalMenuStatesPtr = &currentMenuStates;
   *viewMenuStatesPtr = &fileMgrRec->menuStates;
   *actionsPaneId = fileMgrRec->action_pane;
}


void
GetHomeDir(void)
{
  struct passwd * pwInfo;

  if( homeDir == nullptr )
  {
    if ((homeDir = getenv("HOME_CLIENT")) == nullptr)
    {
      if ((homeDir = getenv("HOME")) == nullptr)
      {
        pwInfo = getpwuid (getuid());
        homeDir = pwInfo->pw_dir;
      }
    }
  }
}


/************************************************************************
 *
 *  ActivateSingleSelect
 *	Activate the menu items that are to be active upon a
 *	single selection.
 *
 ************************************************************************/

void
ActivateSingleSelect(
        FileMgrRec *file_mgr_rec,
        char *file_type )
{
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;

   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   if ((strcmp(file_mgr_data->selection_list[0]->file_data->file_name, ".." ) == 0 )
       || (strcmp(file_mgr_data->selection_list[0]->file_data->file_name, "." ) == 0 ) )
   {
     file_mgr_rec->menuStates |= TRASH | MODIFY | PUT_ON_DESKTOP;
     file_mgr_rec->menuStates &= ~(RENAME | OPEN_WITH | EXTRACT_ARCHIVE | COMPRESS_FILES);
   }
   else if (file_mgr_data->selection_list[0]->file_data->physical_type == DtDIRECTORY)
   {
     file_mgr_rec->menuStates |= RENAME | TRASH | MODIFY | PUT_ON_DESKTOP | COMPRESS_FILES;
     file_mgr_rec->menuStates &= ~(OPEN_WITH | EXTRACT_ARCHIVE);
   }
   else
   {
     file_mgr_rec->menuStates |= RENAME | TRASH | MODIFY | PUT_ON_DESKTOP | OPEN_WITH | COMPRESS_FILES;
     if (!file_mgr_data->toolbox &&
         DtfileIsArchiveFile(file_mgr_data->selection_list[0]->file_data->file_name))
       file_mgr_rec->menuStates |= EXTRACT_ARCHIVE;
     else
       file_mgr_rec->menuStates &= ~EXTRACT_ARCHIVE;
   }

   if ((strcmp(file_type, LT_BROKEN_LINK) != 0)
       && (strcmp(file_type, LT_RECURSIVE_LINK) != 0)
/*
       && (file_mgr_data->selection_list[0]->file_data->physical_type !=
        DtDIRECTORY)
*/
       )
   {
      file_mgr_rec->menuStates |= MOVE | DUPLICATE | LINK;
   }
   else
      file_mgr_rec->menuStates &= ~(MOVE | DUPLICATE | LINK);

   /*  Update the action menu pane defined for the file type  */
   /*  of the selected file.                                  */

   file_mgr_rec->menuStates |= CLIP_CUT | CLIP_COPY;

   UpdateActionMenuPane ((XtPointer)file_mgr_data, file_mgr_rec, file_type, 
                   NOT_DESKTOP, 0, (Widget)nullptr, 
                   file_mgr_data->selection_list[0]->file_data->physical_type);
   DtfileToolbarRequestUpdate (file_mgr_rec);
}



static void
UnmanageAllActionItems(
        FileMgrRec *file_mgr_rec )
{
  int i, children;
  XmManagerWidget action_pane;

  action_pane = (XmManagerWidget) file_mgr_rec->action_pane;

  for (i = SELECTED_MENU_MAX; (Cardinal)i < action_pane->composite.num_children; ++i)
  {
    XtUnmanageChild (action_pane->composite.children[i]);
  }
}

/************************************************************************
 *
 *  ActivateMultipleSelect
 *	Activate (deactivate) the appropriate menu items when multiple
 *	files are selected.
 *
 *
 ************************************************************************/

void
ActivateMultipleSelect(
        FileMgrRec *file_mgr_rec )
{
   file_mgr_rec->menuStates |= TRASH | PUT_ON_DESKTOP | OPEN_WITH | COMPRESS_FILES |
                               CLIP_CUT | CLIP_COPY;
   file_mgr_rec->menuStates &= ~(RENAME | MOVE | DUPLICATE | LINK |
                                 MODIFY | EXTRACT_ARCHIVE);

   UnmanageAllActionItems (file_mgr_rec);
   DtfileToolbarRequestUpdate (file_mgr_rec);
}




/************************************************************************
 *
 *  ActivateNoSelect
 *	Activate (deactivate) the appropriate menu items when no
 *	files are selected.
 *
 ************************************************************************/

void
ActivateNoSelect(
        FileMgrRec *file_mgr_rec )
{
   file_mgr_rec->menuStates &= ~(RENAME | MOVE | DUPLICATE | LINK | TRASH |
                                 MODIFY | PUT_ON_DESKTOP | OPEN_WITH |
                                 EXTRACT_ARCHIVE | COMPRESS_FILES |
                                 CLIP_CUT | CLIP_COPY);

   UnmanageAllActionItems (file_mgr_rec);
   DtfileToolbarRequestUpdate (file_mgr_rec);
}



/************************************************************************
 *
 *  UnselectAll
 *	Unselect all of the selected files.
 *
 ************************************************************************/

void
UnselectAll(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   Arg args[1];
   Widget mbar;

   if ((int)(XtArgVal) client_data == FM_POPUP)
     mbar = XtParent(w);
   else
     mbar = XmGetPostedFromWidget(XtParent(w));

   XmUpdateDisplay (w);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   DeselectAllFiles (file_mgr_data);
   ActivateNoSelect (file_mgr_rec);

   if( file_mgr_data == trashFileMgrData )
     SensitizeTrashBtns();
}




/************************************************************************
 *
 *  SelectAll
 *	Select all of file displayed.
 *
 ************************************************************************/

void
SelectAll(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   Arg args[1];
   Widget mbar;

   if ((int)(XtArgVal)client_data == FM_POPUP)
     mbar = XtParent(w);
   else
     mbar = XmGetPostedFromWidget(XtParent(w));

   XmUpdateDisplay (w);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   SelectAllFiles (file_mgr_data);

   if( file_mgr_data == trashFileMgrData )
     SensitizeTrashBtns();
}




/************************************************************************
 *
 *  RereadDirectoryMenu
 *	Callback function invoked from the Reread Directory
 *	menu item.  This function calls the file manager functions
 *	which rereads and processes the directory.
 *
 ************************************************************************/

static void
RereadDirectoryMenu(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   Arg args[1];
   Widget mbar = XmGetPostedFromWidget(XtParent(w));
   FileMgrRec * file_mgr_rec;

   XmUpdateDisplay (w);

   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   DtfileRereadForRec (file_mgr_rec);
}

/* View > Update for a window (also the toolbar's Refresh). */
void
DtfileRereadForRec(
        FileMgrRec *file_mgr_rec )
{
   DialogData * dialog_data;

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;

   UnpostTextPath( (FileMgrData *) dialog_data->data );

   /* force this directory to be updated */
   FileMgrReread (file_mgr_rec);
}


/************************************************************************
 *
 *  ShowTrash
 *	Display the Trash can.
 *
 ************************************************************************/ 
#if defined(ADD_SHOW_TRASH)

static void
ShowTrash(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   XmUpdateDisplay (w);

   TrashDisplayHandler (nullptr, nullptr, nullptr, nullptr, 0);
}
#endif


/************************************************************************
 *
 *  TrashFiles
 *	Send the selected set of files to the trash.
 *
 ************************************************************************/ 

void
TrashFiles(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   FileViewData * file_view_data;
   Arg args[1];
   Widget mbar;
   DtActionArg * action_args;
   int arg_count;
   int i;

   if (!TrashIsInitialized())
   {
     char *title, *msg;

     title = XtNewString(GetSharedMessage(TRASH_ERROR_TITLE));

     msg = XtMalloc( strlen( GETMESSAGE(27,95, "Unable to access the Trash directory:\n   %s\n   All trash operations will not be performed.\n   The most common causes are:\n     - Network authentication.\n     - Insufficient disk space.\n     - Wrong permissions.") )
                     + strlen( trash_dir )
                     + 1 );

     sprintf( msg, GETMESSAGE(27, 95, "Unable to access the Trash directory:\n   %s\n   All trash operations will not be performed.\n   The most common causes are:\n     - Network authentication.\n     - Insufficient disk space.\n     - Wrong permissions."), trash_dir );

     _DtMessage(toplevel, title, msg, nullptr, HelpRequestCB);
     XtFree(title);
     XtFree(msg);
     return;
   }

   XmUpdateDisplay (w);

   if((int)(XtArgVal)client_data == 0)
      mbar = XmGetPostedFromWidget(XtParent(w));
   else
      mbar =  XtParent(w);

   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Ignore accelerators when we're insensitive */
   if(client_data == nullptr)
      if ((file_mgr_rec->menuStates & TRASH) == 0)
         return;

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   /* 'widget_dragged' is set in InitiateIconDrag() and
      is never set to NULL.  Because of this, after doing a desktop drag
      if you do a 'PutInTrash' on the File Manager window object, in
      TrashRemoveHandler() in Trash.c, it displays an incorrect message,
      So set it to NULL here. */

   widget_dragged = nullptr;

   /* get the file_view_data object from which the menu was invoked */
   if (client_data == nullptr)
     file_view_data = nullptr;
   else
   {
     file_view_data = file_mgr_data->popup_menu_icon;
     /* The following test makes sure that the it is not the case of 
        multiple selected files */
     if (!file_mgr_data->selected_file_count && file_view_data == nullptr)
       /* the object has gone away (probably deleted) */
       return;

     file_mgr_data->popup_menu_icon = nullptr;

     if(file_view_data)
     {
       for(i = 0; i < file_mgr_data->selected_file_count; i++)
       {
          if(file_mgr_data->selection_list[i] == file_view_data)
          {
             file_view_data = nullptr;
             break;
          }
       }
     }
   }

   if(file_view_data)
      _DtBuildActionArgsWithSelectedFiles(&file_view_data, 1,
                                          &action_args, &arg_count);
   else
      _DtBuildActionArgsWithSelectedFiles(file_mgr_data->selection_list,
                                          file_mgr_data->selected_file_count,
                                          &action_args, &arg_count);

   if (arg_count > 0 && action_args != nullptr)
   {
      const char **orig_paths =
         (const char **)XtCalloc((Cardinal)arg_count, sizeof(const char *));
      int valid_cnt = 0;
      for (i = 0; i < arg_count; i++)
      {
         if (action_args[i].argClass == DtACTION_FILE &&
             action_args[i].u.file.name != nullptr)
         {
            orig_paths[valid_cnt++] = action_args[i].u.file.name;
         }
      }
      if (valid_cnt > 0)
         DtfileUndoRecordTrashBatch(orig_paths, valid_cnt);
      XtFree((char *)orig_paths);
   }

   DtActionInvoke(file_mgr_rec->shell, TRASH_ACTION,
                  action_args, arg_count, nullptr, nullptr,
                  trash_dir, True, nullptr, nullptr);

   _DtFreeActionArgs(action_args, arg_count);
}




/************************************************************************
 *
 *  NewView
 *	Create a new view of the currently display directory
 *
 ************************************************************************/ 

static void
NewView(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   Arg args[1];
   Widget mbar = XmGetPostedFromWidget(XtParent(w));


   XmUpdateDisplay (w);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   initiating_view = (XtPointer) file_mgr_data;
   if(file_mgr_data->restricted_directory != nullptr)
   {
      special_view = True;
      special_treeType = file_mgr_data->show_type;
      special_viewType = file_mgr_data->view;
      special_orderType = file_mgr_data->order;
      special_directionType = file_mgr_data->direction;
      special_randomType = file_mgr_data->positionEnabled;
      special_restricted = XtNewString(file_mgr_data->restricted_directory);
      if(file_mgr_data->title == nullptr)
         special_title = nullptr;
      else
         special_title = XtNewString(file_mgr_data->title);
      special_helpVol = XtNewString(file_mgr_data->helpVol);

      if(file_mgr_data->toolbox)
         GetNewView (file_mgr_data->host, file_mgr_data->current_directory,
                     file_mgr_data->restricted_directory, nullptr, 0);
      else
         GetNewView (file_mgr_data->host, file_mgr_data->current_directory,
                     nullptr, nullptr, 0);
   }
   else
      GetNewView (file_mgr_data->host, file_mgr_data->current_directory, nullptr,
                  nullptr, 0);
   initiating_view = (XtPointer) nullptr;
}




/************************************************************************
 *
 *  ChangeToHome
 *	Update the current view to show the home directory.
 *
 ************************************************************************/ 

void
ChangeToHome(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   char *host;
   char *ptr, *ptr1;
   Arg args[1];
   Widget mbar = XmGetPostedFromWidget(XtParent(w));
   Boolean found;

   XmUpdateDisplay (w);
   if((int)(XtArgVal)client_data == FM_POPUP)
      mbar = XtParent(w);
   else
      mbar = XmGetPostedFromWidget(XtParent(w));

   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

  /* Ignore accelerators when we're insensitive */
   if ((file_mgr_rec->menuStates & HOME) == 0)
      return;

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   found = False;

   if( homeDir == nullptr )
     GetHomeDir( );

   if((ptr = DtStrchr(homeDir, ':')) != nullptr)
   {
      ptr1 = DtStrchr(homeDir, '/');
      if(strlen(ptr) > strlen(ptr1))
      {
         *ptr = '\0';
         host = XtNewString(homeDir);
         ptr1 = ptr;
         ptr++;
         homeDir = ptr;
         *ptr1 = ':';
         found = True;
      }
      else
         host = home_host_name;
   }
   else
      host = home_host_name;

   if (file_mgr_data->cd_select != nullptr)
   {
      XtFree (file_mgr_data->cd_select);
      file_mgr_data->cd_select = nullptr;
   }

   ShowNewDirectory( file_mgr_data, host, homeDir );

   if( found )
      XtFree(host);
}




/************************************************************************
 *
 *  ChangeToParent
 *	Update the current view to show the parent directory.
 *
 ************************************************************************/ 

void
ChangeToParent(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec * file_mgr_rec;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   Arg args[1];
   Widget mbar = XmGetPostedFromWidget(XtParent(w));
   char host_name[MAX_PATH];
   Widget focus_widget;

   XmUpdateDisplay (w);
   if((int)(XtArgVal)client_data == FM_POPUP)
      mbar = XtParent(w);
   else
      mbar = XmGetPostedFromWidget(XtParent(w));

   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

  /* Ignore accelerators when we're insensitive */
   if ((file_mgr_rec->menuStates & MOVE_UP) == 0)
      return;

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;

   focus_widget = XmGetFocusWidget(file_mgr_rec->file_window);
   if (focus_widget)
   {
      if (focus_widget == file_mgr_rec->current_directory_text)
      {
         XmTextFieldReplace(focus_widget,
                            (XmTextPosition) 0,
                            XmTextFieldGetInsertionPosition(focus_widget),
                            "");
         return;
      }
      else if (strcmp(focus_widget->core.name, "nameChangeT") == 0)
      {
         XmTextReplace(focus_widget,
                       (XmTextPosition) 0,
                       XmTextFieldGetInsertionPosition(focus_widget),
                       "");
         return;
      }
   }

   file_mgr_data = (FileMgrData *) dialog_data->data;

   if (strcmp (file_mgr_data->current_directory, "/") == 0)
      return;

   strcpy(host_name, file_mgr_data->host);

   if (file_mgr_data->cd_select != nullptr)
   {
      XtFree (file_mgr_data->cd_select);
      file_mgr_data->cd_select = nullptr;
   }

   ShowNewDirectory (file_mgr_data, host_name,
                     _DtPName (file_mgr_data->current_directory));

   if(strcmp(file_mgr_data->current_directory,
                   file_mgr_data->restricted_directory) == 0)
   {
      _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, False, &currentMenuStates);
      file_mgr_rec->menuStates &= ~(MOVE_UP);
   }
   else
   {
      file_mgr_rec->menuStates |= MOVE_UP;
      _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, True, &currentMenuStates);
   }
}




/************************************************************************
 *
 *  SetMenuSensitivity
 *	Called before each menupane is posted; it will correctly set
 *      the menu button sensitivity for the view from which the menu
 *      is being posted; this is necessary because the menupanes are
 *      shared.  Only those buttons whose state is different than that
 *      of the current menu will be changed.
 *
 ************************************************************************/ 

static void
SetMenuSensitivity(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   Arg args[1];
   Widget mbar;
   FileMgrRec * file_mgr_rec;
   XmMenuShellWidget mshell = (XmMenuShellWidget) w;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data = nullptr;

   _XmGetActiveTopLevelMenu(mshell->composite.children[0], &mbar);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Enable the appropriate menu widgets based on the view type */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) != nullptr)
   {
      struct stat file_info;

      file_mgr_data = (FileMgrData *) dialog_data->data;

#if DTFILE_SYNC_FEATURE_ENABLED
      if (synchronizeFoldersBtn != nullptr)
         XtSetSensitive(*synchronizeFoldersBtn,
                        !synchronizeLaunchPending &&
                        file_mgr_data->restricted_directory == nullptr &&
                        !file_mgr_data->toolbox);
#endif

      if( stat( file_mgr_data->current_directory, &file_info ) == 0 )
      {
        if( ! (file_info.st_mode & S_IXUSR)
            || ! (file_info.st_mode & S_IWUSR) )
        {
          file_mgr_rec->menuStates &= ~(CREATE_DIR) & ~(CREATE_FILE);
          _DtGlobalUpdateMenuItemState(*create_dataBtn, CREATE_FILE, False, &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*create_directoryBtn, CREATE_DIR, False, &currentMenuStates);
        }
        else if( ! ( file_mgr_data->toolbox ) ||
                   ( file_mgr_data->toolbox && geteuid() == root_user ) )
        {
          file_mgr_rec->menuStates |= CREATE_DIR | CREATE_FILE;
          _DtGlobalUpdateMenuItemState(*create_dataBtn, CREATE_FILE, True, &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*create_directoryBtn, CREATE_DIR, True, &currentMenuStates);
        }
      }

      if (goBackBtn && *goBackBtn)
         XtSetSensitive(*goBackBtn, DtfileHistoryCanStep(file_mgr_data, -1));
      if (goForwardBtn && *goForwardBtn)
         XtSetSensitive(*goForwardBtn, DtfileHistoryCanStep(file_mgr_data, +1));

      if (!PositioningEnabledInView(file_mgr_data))
         file_mgr_rec->menuStates &= ~(CLEAN_UP);
      else
         file_mgr_rec->menuStates |= CLEAN_UP;

      XtManageChild(*defaultEnvBtn);
      if(file_mgr_data->restricted_directory == nullptr)
      {
        if(strcmp(file_mgr_data->current_directory, "/") == 0)
        {
          file_mgr_rec->menuStates &= ~(MOVE_UP);
          _DtGlobalUpdateMenuItemState( *upBarBtn, MOVE_UP,
                                        False,&currentMenuStates);
        }
        else
        {
          file_mgr_rec->menuStates |= MOVE_UP;
          _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, True,&currentMenuStates);
        }

        if( homeDir == nullptr )
          GetHomeDir( );

        if( homeDir != nullptr
            && strcmp( homeDir, file_mgr_data->current_directory ) != 0 )
        {
          file_mgr_rec->menuStates |= HOME;
          _DtGlobalUpdateMenuItemState(*homeBarBtn, HOME, True,
                                       &currentMenuStates);
        }
        else
        {
          file_mgr_rec->menuStates &= ~(HOME);
          _DtGlobalUpdateMenuItemState(*homeBarBtn, HOME, False,
                                       &currentMenuStates);
        }

        file_mgr_rec->menuStates |= CHANGE_DIR;
        _DtGlobalUpdateMenuItemState(*change_directoryBtn, CHANGE_DIR, True, 
                                     &currentMenuStates);
        XtManageChild(*change_directoryBtn);
      }
      else
      {
         if(strcmp(file_mgr_data->current_directory, 
                         file_mgr_data->restricted_directory) == 0)
         {
            _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, False, 
                                      &currentMenuStates);
            file_mgr_rec->menuStates &= ~(MOVE_UP);
         }
         else
         {
            file_mgr_rec->menuStates |= MOVE_UP;
            _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, True,
                                      &currentMenuStates);
         }
         _DtGlobalUpdateMenuItemState(*homeBarBtn, HOME, False,&currentMenuStates);
         file_mgr_rec->menuStates &= ~(HOME);
         _DtGlobalUpdateMenuItemState(*change_directoryBtn, CHANGE_DIR, False, 
                                   &currentMenuStates);
         file_mgr_rec->menuStates &= ~(CHANGE_DIR);
      }

      if(!restrictMode)
      {
/*
         if(file_mgr_data->restricted_directory == NULL)
         {
*/
            _DtGlobalUpdateMenuItemState(*terminalBtn, TERMINAL, True,
                                      &currentMenuStates);
            file_mgr_rec->menuStates |= TERMINAL;
/*
         }
         else
         {
            _DtGlobalUpdateMenuItemState(*terminalBtn, TERMINAL, False,
                                      &currentMenuStates);
            file_mgr_rec->menuStates &= ~(TERMINAL);
         }
*/
         XtManageChild(*terminalBtn);
      }

      XtManageChild(*preferencesBtn);
      XtManageChild(*filterBtn);
      if(openDirType == CURRENT)
         XtManageChild(*newViewBtn);
      XtManageChild(*showHiddenMenu);

/*    Obsolete code.
      if(restrictMode)
      {
         char *ptr;

         ptr = strrchr(users_home_dir, '/');
         *ptr = '\0';
         if(strcmp(file_mgr_data->current_directory, users_home_dir) == 0)
            file_mgr_rec->menuStates &= ~(MOVE_UP);
         else
            file_mgr_rec->menuStates |= MOVE_UP;
         *ptr = '/';
      }
*/

      XtManageChild(*findBtn);

      /* The problem is when users have 2 views
         and selected one file on one view and popup the
         'Selected' menu on the other view.
         The 'Selected' menu still show the other view action items.
      */
      if( file_mgr_data->selected_file_count == 0 )
        ActivateNoSelect( file_mgr_rec );
      else if( file_mgr_data->selected_file_count == 1 )
        ActivateSingleSelect( file_mgr_rec,
          file_mgr_data->selection_list[0]->file_data->logical_type );
      else
        ActivateMultipleSelect( file_mgr_rec );

      if( file_mgr_data->toolbox )
      {
        if( geteuid() == root_user || access(file_mgr_data->current_directory,
                                        W_OK|X_OK) == 0)
        {
          file_mgr_rec->menuStates |= CREATE_DIR
                                      | CREATE_FILE;
          _DtGlobalUpdateMenuItemState(*create_dataBtn, CREATE_FILE, True,
                                       &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*create_directoryBtn, CREATE_DIR, True,
                                       &currentMenuStates);
        }
        else
        {
          file_mgr_rec->menuStates &= ~(CREATE_DIR
                                        | CREATE_FILE
                                        | MOVE
                                        | LINK
                                        | RENAME
                                        | TRASH
                                        | CLIP_CUT);
          _DtGlobalUpdateMenuItemState(*create_dataBtn, CREATE_FILE, False,
                                       &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*create_directoryBtn, CREATE_DIR, False,
                                       &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*moveBtn, MOVE, False,
                                       &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*linkBtn, LINK, False,
                                       &currentMenuStates);
          _DtGlobalUpdateMenuItemState(*renameBtn, RENAME, False,
                                       &currentMenuStates);
        }
      }
   }

   if (!file_mgr_data)
       return;

   if(showFilesystem )
   {
      if (file_mgr_data->show_hid_enabled)
         XmToggleButtonGadgetSetState(*showHiddenMenu, True, False);
      else
         XmToggleButtonGadgetSetState(*showHiddenMenu, False, False);
   }

   if( file_mgr_data->toolbox )
   {
     if( ! XtIsManaged( *applicationManagerHelp ) )
       XtManageChild( *applicationManagerHelp );
     if( XtIsManaged( *fileManagerHelp ) )
       XtUnmanageChild( *fileManagerHelp );
   }
   else
   {
     if( ! XtIsManaged( *fileManagerHelp ) )
       XtManageChild( *fileManagerHelp );
     if( XtIsManaged( *applicationManagerHelp ) )
       XtUnmanageChild( *applicationManagerHelp );
   }

   _DtGlobalSetMenuSensitivity(w, client_data, call_data);
}




/************************************************************************
 *
 *  RestoreMenuSensitivity
 *	Called after each menupane is unposted; it will restore the
 *      sensitivity state of each menubutton to 'TRUE'; this is so that
 *      accelerators will work correctly.
 *
 ************************************************************************/ 

static void
RestoreMenuSensitivity(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   Arg args[1];
   Widget mbar;
   FileMgrRec * file_mgr_rec;
   XmMenuShellWidget mshell = (XmMenuShellWidget) w;
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;


   _XmGetActiveTopLevelMenu(mshell->composite.children[0], &mbar);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   /* Enable the appropriate menu widgets based on the view type */
   dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec);
   file_mgr_data = (FileMgrData *) dialog_data->data;

   _DtGlobalRestoreMenuSensitivity(w, client_data, call_data);

   if(restrictMode) 
   {
      char *ptr;

      ptr = strrchr(users_home_dir, '/');
      *ptr = '\0';
      if(strcmp(file_mgr_data->current_directory, users_home_dir) == 0)
      {
         _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, False,
                                      &currentMenuStates);
      }
      else
      {
         _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, True,
                                      &currentMenuStates);
      }
      *ptr = '/';
   }
   else
     if ((currentMenuStates & MOVE_UP) == 0)
         _DtGlobalUpdateMenuItemState(*upBarBtn, MOVE_UP, True,&currentMenuStates);

   if ((currentMenuStates & CLEAN_UP) == 0)
      _DtGlobalUpdateMenuItemState(*cleanUpBtn, CLEAN_UP, True,&currentMenuStates);

}



/************************************************************************
 *
 *  TerminalCWD
 *	Bring up a terminal with the current working directory the directory
 *      of the dtfile view.
 *
 ************************************************************************/ 

static void
TerminalCWD (
        Widget w,
        XtPointer client_data,
        XtPointer call_data)
{
   FileMgrRec * file_mgr_rec;
   Arg args[1];
   Widget mbar = XmGetPostedFromWidget(XtParent(w));

   XmUpdateDisplay (w);
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);

   DtfileOpenTerminalForRec (file_mgr_rec);
}

/* File > Open Terminal for a window (also the toolbar's Terminal). */
void
DtfileOpenTerminalForRec(
        FileMgrRec *file_mgr_rec )
{
   DialogData * dialog_data;
   FileMgrData * file_mgr_data;
   char * pwd_host = nullptr;
   char * pwd_dir = nullptr;

   if (restrictMode)
      return;

   /* Ignore accelerators received after we're unposted */
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   pwd_host = XtNewString(file_mgr_data->host);
   pwd_dir = XtNewString(file_mgr_data->current_directory);

   DtActionInvoke(file_mgr_rec->shell, "Terminal", nullptr, 0, nullptr,
                  nullptr, pwd_dir, True, nullptr, nullptr);

   XtFree(pwd_host);
   XtFree(pwd_dir);

}

#if DTFILE_SYNC_FEATURE_ENABLED
typedef struct
{
   Widget shell;
   XtInputId input;
   int fd;
   size_t received;
   unsigned char bytes[sizeof(int) + 1];
} SynchronizeLaunch;

static void SynchronizeShellDestroyed(Widget w, XtPointer client_data,
                                     XtPointer call_data);

static void
SynchronizeLaunchError(Widget shell, int launch_error)
{
   const char *message = GETMESSAGE(20, 208, "Cannot start folder synchronization.");
   char *detail = XtMalloc(strlen(message) + strlen(strerror(launch_error)) + 2);

   sprintf(detail, "%s\n%s", message, strerror(launch_error));
   _DtMessage(shell, GETMESSAGE(20, 206, "Folder Synchronization"),
              detail, nullptr, HelpRequestCB);
   XtFree(detail);
}

static void
SynchronizeLaunchFree(SynchronizeLaunch *launch, Boolean shell_destroyed)
{
   XtRemoveInput(launch->input);
   close(launch->fd);
   if (!shell_destroyed)
      XtRemoveCallback(launch->shell, XtNdestroyCallback,
                       SynchronizeShellDestroyed, (XtPointer)launch);
   synchronizeLaunchPending = False;
   XtFree((char *)launch);
}

static void
SynchronizeShellDestroyed(Widget w, XtPointer client_data, XtPointer call_data)
{
   (void)w;
   (void)call_data;
   /* Cancel the observer; the existing SIGCHLD policy still owns reaping. */
   SynchronizeLaunchFree((SynchronizeLaunch *)client_data, True);
}

static void
SynchronizeLaunchInput(XtPointer client_data, int *fd, XtInputId *input)
{
   SynchronizeLaunch *launch = (SynchronizeLaunch *)client_data;
   Widget shell = launch->shell;
   int launch_error = 0;
   ssize_t count;

   (void)input;
   /* One bounded nonblocking read per dispatch, including after EINTR. */
   count = read(*fd, launch->bytes + launch->received,
                sizeof(launch->bytes) - launch->received);
   if (count < 0)
   {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
         return;
      launch_error = errno;
   }
   else if (count > 0)
   {
      launch->received += (size_t)count;
      if (launch->received <= sizeof(int))
         return; /* Wait for EOF to validate an exact errno-sized receipt. */
      launch_error = EIO;
   }
   else if (launch->received != 0)
   {
      if (launch->received != sizeof(int))
         launch_error = EIO;
      else
      {
         memcpy(&launch_error, launch->bytes, sizeof(launch_error));
         if (launch_error <= 0)
            launch_error = EIO;
      }
   }
   /* Empty EOF means exec closed the writer successfully. */
   SynchronizeLaunchFree(launch, False);
   if (launch_error != 0)
      SynchronizeLaunchError(shell, launch_error);
}

/* The helper receives a local path as one argument, never a shell command. */
static void
SynchronizeFolders(Widget w, XtPointer client_data, XtPointer call_data)
{
   FileMgrRec *file_mgr_rec = nullptr;
   DialogData *dialog_data;
   FileMgrData *file_mgr_data;
   Widget mbar = XmGetPostedFromWidget(XtParent(w));
   Tt_status status;
   char *source;
   int error_pipe[2];
   int read_flags;
   int launch_error = 0;
   pid_t pid;
   SynchronizeLaunch *launch;

   (void)client_data;
   (void)call_data;
   if (mbar == nullptr || restrictMode || synchronizeLaunchPending)
      return;
   XtVaGetValues(mbar, XmNuserData, &file_mgr_rec, nullptr);
   if (file_mgr_rec == nullptr ||
       (dialog_data = _DtGetInstanceData((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *)dialog_data->data;
   if (file_mgr_data->restricted_directory != nullptr || file_mgr_data->toolbox)
      return;

   synchronizeLaunchPending = True;
   source = ResolveLocalPathName(file_mgr_data->host,
                                file_mgr_data->current_directory, nullptr,
                                home_host_name, &status);
   if (status != TT_OK || source == nullptr)
   {
      synchronizeLaunchPending = False;
      XtFree(source);
      _DtMessage(file_mgr_rec->shell,
                 GETMESSAGE(20, 206, "Folder Synchronization"),
                 GETMESSAGE(20, 207, "Cannot access the current folder on this host."),
                 nullptr, HelpRequestCB);
      return;
   }

   if (pipe(error_pipe) == -1)
      launch_error = errno;
   else
   {
      read_flags = fcntl(error_pipe[0], F_GETFL);
      if (read_flags == -1 ||
          fcntl(error_pipe[0], F_SETFL, read_flags | O_NONBLOCK) == -1 ||
          fcntl(error_pipe[0], F_SETFD, FD_CLOEXEC) == -1 ||
          fcntl(error_pipe[1], F_SETFD, FD_CLOEXEC) == -1)
         launch_error = errno;
      else if ((pid = fork()) == -1)
         launch_error = errno;
      else if (pid == 0)
      {
         size_t sent = 0;
         ssize_t count;

         close(error_pipe[0]);
         execl(CDE_INSTALLATION_TOP "/bin/dtfile_sync", "dtfile_sync",
               source, (char *)nullptr);
         launch_error = errno;
         /* Only async-signal-safe operations are used after fork. */
         while (sent < sizeof(launch_error))
         {
            count = write(error_pipe[1], (char *)&launch_error + sent,
                          sizeof(launch_error) - sent);
            if (count > 0)
               sent += (size_t)count;
            else if (count == -1 && errno == EINTR)
               continue;
            else
               break;
         }
         _exit(127);
      }
      close(error_pipe[1]);
      if (launch_error == 0)
      {
         launch = (SynchronizeLaunch *)XtCalloc(1, sizeof(*launch));
         launch->shell = file_mgr_rec->shell;
         launch->fd = error_pipe[0];
         launch->input = XtAppAddInput(XtWidgetToApplicationContext(launch->shell),
                                      launch->fd, (XtPointer)XtInputReadMask,
                                      SynchronizeLaunchInput, (XtPointer)launch);
         XtAddCallback(launch->shell, XtNdestroyCallback,
                       SynchronizeShellDestroyed, (XtPointer)launch);
         XtSetSensitive(*synchronizeFoldersBtn, False);
      }
      else
         close(error_pipe[0]);
   }
   XtFree(source);
   if (launch_error != 0)
   {
      synchronizeLaunchPending = False;
      SynchronizeLaunchError(file_mgr_rec->shell, launch_error);
   }
   /* Never wait here: Main.c's existing SIGCHLD handling owns the child. */
}
#endif

typedef struct
{
   FileMgrRec *file_mgr_rec;
   FileMgrData *file_mgr_data;
   int count;
   char **paths;
} ShelfAddData;

static void
ShelfLog(const char *fmt, ...)
{
   va_list ap;

   if (getenv("DTFILE_SHELF_DEBUG") == nullptr)
      return;

   fprintf(stderr, "dtfile-shelf: ");
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
   fflush(stderr);
}

static void
ShelfAddDataFree(ShelfAddData *data)
{
   int i;

   if (data == nullptr)
      return;

   if (data->paths)
   {
      for (i = 0; i < data->count; i++)
         XtFree(data->paths[i]);
      XtFree((char *)data->paths);
   }
   XtFree((char *)data);
}

static void
ShelfAddApply(ShelfAddData *data)
{
   int i;

   if (data == nullptr)
      return;

   ShelfInit();
   for (i = 0; i < data->count; i++)
   {
      int slot = ShelfNextEmptySlot();
      ShelfLog("ShelfAddApply: slot %d path=%s\n", slot,
               data->paths[i] ? data->paths[i] : "(null)");
      ShelfSetSlot(slot, data->paths[i]);
   }

   ShelfRequestRebuild(data->file_mgr_rec ? data->file_mgr_rec->shell : nullptr);
}

static char *
ShelfBuildFullPath(FileViewData *file_view_data)
{
   DirectorySet *directory_set;
   const char *dir_name;
   const char *file_name;
   size_t len;
   char *path;

   if (file_view_data == nullptr || file_view_data->file_data == nullptr)
      return nullptr;

   directory_set = (DirectorySet *) file_view_data->directory_set;
   if (directory_set == nullptr || directory_set->name == nullptr)
      return nullptr;

   dir_name = directory_set->name;
   file_name = file_view_data->file_data->file_name;
   if (file_name == nullptr)
      return nullptr;

   if (strcmp(file_name, ".") == 0)
      return XtNewString(dir_name);

   len = strlen(dir_name);
   path = (char *)XtMalloc(len + strlen(file_name) + 2);
   strcpy(path, dir_name);
   if (len == 0 || path[len - 1] != '/')
      strcat(path, "/");
   strcat(path, file_name);

   return path;
}

static void
ShelfAddConfirmCancel(
        Widget w,
        XtPointer client_data,
        XtPointer call_data)
{
   (void) w;
   (void) call_data;
   ShelfAddDataFree((ShelfAddData *) client_data);
}

static void
ShelfAddConfirmOk(
        Widget w,
        XtPointer client_data,
        XtPointer call_data)
{
   (void) w;
   (void) call_data;
   ShelfAddApply((ShelfAddData *) client_data);
   ShelfAddDataFree((ShelfAddData *) client_data);
}

static void
AddToShelfWithConfirm(
        FileMgrRec *file_mgr_rec,
        FileMgrData *file_mgr_data,
        char **paths,
        int count)
{
   ShelfAddData *data;
   int i;
   int valid_count = 0;

   if (paths != nullptr && count > 0)
   {
      for (i = 0; i < count; i++)
      {
         if (paths[i] && *paths[i])
         {
            paths[valid_count++] = paths[i];
         }
         else if (paths[i])
         {
            XtFree(paths[i]);
         }
      }
   }
   count = valid_count;

   DPRINTF(("AddToShelfWithConfirm: count=%d\n", count));
   ShelfLog("AddToShelfWithConfirm: count=%d\n", count);

   if (count <= 0)
   {
      XtFree((char *)paths);
      return;
   }

   data = (ShelfAddData *)XtCalloc(1, sizeof(ShelfAddData));
   data->file_mgr_rec = file_mgr_rec;
   data->file_mgr_data = file_mgr_data;
   data->count = count;
   data->paths = paths;

   if (count == 1)
   {
      ShelfAddApply(data);
      ShelfAddDataFree(data);
      return;
   }

   {
      char *title;
      char *message;
      char buf[64];
      const char *tmpl;

      title = XtNewString(GETMESSAGE(40, 1, "Add to Shelf"));
      tmpl = GETMESSAGE(40, 2, "Add %d selected items to the Shelf?");
      snprintf(buf, sizeof(buf), "%d", count);
      message = (char *)XtMalloc(strlen(tmpl) + strlen(buf) + 1);
      sprintf(message, tmpl, count);

      _DtMessageDialog(file_mgr_rec->shell, title, message, nullptr, TRUE,
                       ShelfAddConfirmCancel, ShelfAddConfirmOk, nullptr,
                       HelpRequestCB, False, QUESTION_DIALOG);

      XtFree(title);
      XtFree(message);
   }
}

void
AddToShelfMenuCB(
        Widget w,
        XtPointer client_data,
        XtPointer call_data)
{
   FileMgrRec *file_mgr_rec;
   DialogData *dialog_data;
   FileMgrData *file_mgr_data;
   char **paths;
   int i;
   int count;
   Arg args[1];
   Widget mbar;

   (void) call_data;
   (void) client_data;

   mbar = XmGetPostedFromWidget(XtParent(w));
   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(mbar, args, 1);
   if (file_mgr_rec == nullptr)
      return;

   dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec);
   if (dialog_data == nullptr)
      return;

   file_mgr_data = (FileMgrData *) dialog_data->data;
   if (file_mgr_data == nullptr || file_mgr_data->selected_file_count <= 0)
      return;

   count = file_mgr_data->selected_file_count;
   paths = (char **)XtCalloc(count, sizeof(char *));

   for (i = 0; i < count; i++)
      paths[i] = ShelfBuildFullPath(file_mgr_data->selection_list[i]);

   AddToShelfWithConfirm(file_mgr_rec, file_mgr_data, paths, count);
}

void
AddToShelfPopupCB(
        Widget w,
        XtPointer client_data,
        XtPointer call_data)
{
   FileViewData *file_view_data;
   DirectorySet *directory_set;
   FileMgrData *file_mgr_data;
   FileMgrRec *file_mgr_rec;
   char **paths;
   int i;
   int count;

   (void) w;
   (void) call_data;

   file_view_data = (FileViewData *) client_data;
   if (file_view_data == nullptr)
      return;

   directory_set = (DirectorySet *) file_view_data->directory_set;
   if (directory_set == nullptr || directory_set->file_mgr_data == nullptr)
      return;

   file_mgr_data = (FileMgrData *) directory_set->file_mgr_data;
   file_mgr_rec = (FileMgrRec *) file_mgr_data->file_mgr_rec;
   if (file_mgr_rec == nullptr)
      return;

   if (file_mgr_data->selected_file_count > 1)
   {
      count = file_mgr_data->selected_file_count;
      paths = (char **)XtCalloc(count, sizeof(char *));
      for (i = 0; i < count; i++)
         paths[i] = ShelfBuildFullPath(file_mgr_data->selection_list[i]);
   }
   else
   {
      count = 1;
      paths = (char **)XtCalloc(count, sizeof(char *));
      paths[0] = ShelfBuildFullPath(file_view_data);
   }

   AddToShelfWithConfirm(file_mgr_rec, file_mgr_data, paths, count);
}
