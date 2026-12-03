/*
 * CDE - Common Desktop Environment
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
 * InfoToolbar.hh -- the Information Manager's toolbars.
 *
 * dtinfo has two shared DtToolbar catalogues, both stored in
 * ~/.dt/toolbars/dtinfo.conf:
 *
 *   booklist  the Book List window (LibraryAgent)
 *   reader    every reading window (NodeWindowAgent)
 *
 * The item ids keep the widget names of the old tool_bar buttons (view,
 * print, add, remove, query, marks_list, history_prev, ..., lock), so the
 * Help.res help cards still map (now as *toolbar.<id>.helpcard).
 *
 * This header holds what both windows share: the item descriptions
 * (labels, tooltips, icons, palette groups, from Agent.msg) and the
 * default layouts.  Each agent dispatches its own commands, keeps its
 * own sensitivity and attaches help and status-line quick help from the
 * catalogue's item hook.  It is included only by LibraryAgentMotif.C and
 * NodeWindowAgentMotif.C, which have Managers/CatMgr.hh in scope.
 */

#ifndef _InfoToolbar_hh
#define _InfoToolbar_hh

#include <string.h>
#include <Xm/Form.h>
#include <Xm/MainW.h>
#include <Dt/Toolbar.h>

#define INFO_TOOLBAR_APP       "dtinfo"
#define INFO_TOOLBAR_BOOKLIST  "booklist"
#define INFO_TOOLBAR_READER    "reader"

struct InfoToolbarSpec
{
  const char        *id;
  int                label_msg;   // Set_AgentLabel
  const char        *label;
  int                tip_msg;     // Set_AgentQHelp
  const char        *tip;
  const char        *icon;
  int                group_msg;   // Set_AgentLabel
  const char        *group;
  DtToolbarItemKind  kind;
};

// Palette groups (Set_AgentLabel 330-334)
#define INFO_TB_DOCUMENTS  330, "Documents"
#define INFO_TB_NAVIGATION 331, "Navigation"
#define INFO_TB_SEARCH     332, "Search"
#define INFO_TB_MARKS      333, "Marks"
#define INFO_TB_WINDOWS    334, "Windows"

// Book List catalogue, in palette order.
static const InfoToolbarSpec info_booklist_specs[] = {
  { "view", 300, "Display", 100,
    "Display the selected section in a reading window",
    "document-open", INFO_TB_DOCUMENTS, DtTOOLBAR_PUSH },
  { "print", 301, "Print", 101, "Print the selected sections",
    "document-print", INFO_TB_DOCUMENTS, DtTOOLBAR_PUSH },
  { "copy", 308, "Copy", 108, "Copy the selected entry",
    "edit-copy", INFO_TB_DOCUMENTS, DtTOOLBAR_PUSH },
  { "add", 302, "Add Library", 102, "Open an additional information library",
    "library-add", INFO_TB_DOCUMENTS, DtTOOLBAR_PUSH },
  { "remove", 303, "Remove Library", 103,
    "Close the selected information library",
    "library-remove", INFO_TB_DOCUMENTS, DtTOOLBAR_PUSH },
  { "query", 304, "Search", 104, "Search the libraries with the Query Editor",
    "edit-find", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "search_history", 305, "Search History", 105,
    "Show your earlier searches and their results",
    "search-history", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "section_history", 306, "History", 106, "Show the sections you have read",
    "document-open-recent", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "marks_list", 307, "Bookmarks", 107, "Show your bookmarks and notes",
    "bookmarks-organize", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "preferences", 309, "Preferences", 109,
    "Change Information Manager settings",
    "preferences-system", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
};

static const char *const info_booklist_layout[] = {
  "view", "print", DtTOOLBAR_SEPARATOR,
  "add", "remove", DtTOOLBAR_SEPARATOR,
  "query", "search_history", DtTOOLBAR_SEPARATOR,
  "marks_list", "section_history",
  NULL
};

// Reader catalogue, in palette order.
static const InfoToolbarSpec info_reader_specs[] = {
  { "history_prev", 310, "Back", 110, "Go to the previous section in history",
    "go-previous", INFO_TB_NAVIGATION, DtTOOLBAR_PUSH },
  { "history_next", 311, "Forward", 111, "Go to the next section in history",
    "go-next", INFO_TB_NAVIGATION, DtTOOLBAR_PUSH },
  { "section_prev", 312, "Previous Section", 112,
    "Go to the previous section in the document",
    "go-up", INFO_TB_NAVIGATION, DtTOOLBAR_PUSH },
  { "section_next", 313, "Next Section", 113,
    "Go to the next section in the document",
    "go-down", INFO_TB_NAVIGATION, DtTOOLBAR_PUSH },
  { "section_history", 306, "History", 106, "Show the sections you have read",
    "document-open-recent", INFO_TB_NAVIGATION, DtTOOLBAR_PUSH },
  { "query", 304, "Search", 104, "Search the libraries with the Query Editor",
    "edit-find", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "search_prev", 314, "Previous Match", 114,
    "Go to the previous search match",
    "edit-find-previous", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "search_next", 315, "Next Match", 115, "Go to the next search match",
    "edit-find-next", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "clear_search", 316, "Clear Search", 116,
    "Remove the search highlighting",
    "edit-clear", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "search_history", 305, "Search History", 105,
    "Show your earlier searches and their results",
    "search-history", INFO_TB_SEARCH, DtTOOLBAR_PUSH },
  { "create_bmrk", 317, "Bookmark", 117,
    "Add a bookmark for the selected text",
    "bookmark-new", INFO_TB_MARKS, DtTOOLBAR_PUSH },
  { "create_anno", 318, "Note", 118, "Attach a note to the selected text",
    "note-new", INFO_TB_MARKS, DtTOOLBAR_PUSH },
  { "marks_list", 307, "Bookmarks", 107, "Show your bookmarks and notes",
    "bookmarks-organize", INFO_TB_MARKS, DtTOOLBAR_PUSH },
  { "print", 301, "Print", 123, "Print the current section",
    "document-print", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "booklist", 319, "Book List", 119, "Show the Book List",
    "view-booklist", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "graphical_map", 320, "Map", 120,
    "Show a graphical map of this document",
    "view-map", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "clone", 322, "New Window", 122,
    "Open this section in another reading window",
    "window-new", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
  { "lock", 321, "Retain", 121,
    "Keep this window for the current document; "
    "new documents open in another window",
    "object-unlocked", INFO_TB_WINDOWS, DtTOOLBAR_TOGGLE },
  { "preferences", 309, "Preferences", 109,
    "Change Information Manager settings",
    "preferences-system", INFO_TB_WINDOWS, DtTOOLBAR_PUSH },
};

static const char *const info_reader_layout[] = {
  "history_prev", "history_next", DtTOOLBAR_SEPARATOR,
  "section_prev", "section_next", DtTOOLBAR_SEPARATOR,
  "query", "search_prev", "search_next", DtTOOLBAR_SEPARATOR,
  "create_bmrk", "marks_list", DtTOOLBAR_SEPARATOR,
  "print", DtTOOLBAR_FLEXIBLE_SPACE,
  "booklist", "lock",
  NULL
};

// Localized, process-lifetime copy of a spec table.  The strings stay
// valid for the status-line quick help, which keeps a pointer to them.
struct InfoToolbarTable
{
  DtToolbarItem *items;
  Cardinal       n_items;
};

static inline const char *
info_toolbar_strdup (const char *s)
{
  return strdup (s ? s : "");
}

static inline InfoToolbarTable
info_toolbar_table (const InfoToolbarSpec *specs, Cardinal n,
		    DtToolbarProc activate)
{
  InfoToolbarTable t;
  t.items = new DtToolbarItem[n];
  t.n_items = n;
  for (Cardinal i = 0; i < n; i++)
    {
      DtToolbarItem &it = t.items[i];
      memset (&it, 0, sizeof (it));
      it.id = specs[i].id;
      it.label = info_toolbar_strdup (
		    MCATGETS (Set_AgentLabel, specs[i].label_msg, specs[i].label));
      it.tooltip = info_toolbar_strdup (
		    MCATGETS (Set_AgentQHelp, specs[i].tip_msg, specs[i].tip));
      it.icon = specs[i].icon;
      it.group = info_toolbar_strdup (
		    MCATGETS (Set_AgentLabel, specs[i].group_msg, specs[i].group));
      it.kind = specs[i].kind;
      it.activate = activate;
      it.help_id = specs[i].id;
    }
  return t;
}

// The toolbar's command area in an XmMainWindow.  The form is created
// here with XmNscrolledWindowChildType XmCOMMAND_WINDOW, so the main window
// never takes it for its work area (a child created without a type is
// adopted as the work window, which left the Book List's list and status
// line unlaid out); DtToolbarCreateMainWindowArea then finds and returns
// it by its name "toolbarArea".
static inline Widget
info_toolbar_main_window_area (Widget main_window)
{
  if (XtNameToWidget (main_window, "toolbarArea") == NULL)
    {
      Arg args[4];
      Cardinal n = 0;
      XtSetArg (args[n], XmNscrolledWindowChildType, XmCOMMAND_WINDOW); n++;
      XtSetArg (args[n], XmNshadowThickness, 0); n++;
      XtSetArg (args[n], XmNmarginWidth, 0); n++;
      XtSetArg (args[n], XmNmarginHeight, 0); n++;
      XtCreateManagedWidget ("toolbarArea", xmFormWidgetClass, main_window,
			     args, n);
    }
  return DtToolbarCreateMainWindowArea (main_window);
}

// The localized tooltip of `id`, for the status-line quick help.
static inline const char *
info_toolbar_tooltip (const InfoToolbarTable &t, const char *id)
{
  for (Cardinal i = 0; i < t.n_items; i++)
    if (strcmp (t.items[i].id, id) == 0)
      return t.items[i].tooltip;
  return NULL;
}

#endif /* _InfoToolbar_hh */
