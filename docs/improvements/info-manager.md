---
title: Information Manager
description: The Information Manager's shared toolbars in the Book List and reading windows, and the Book List outline drawn without the dtinfo symbol font.
---

# Information Manager

The Information Manager (`dtinfo`) shows the CDE and Motif documentation
libraries: the **Book List** window lists the libraries, bookcases and books
as an outline, and each **reading window** shows one section. CK Core CDE
gives both windows the desktop's shared [toolbar](toolbars.md) and makes the
Book List outline readable on displays without the dtinfo symbol font.

## Toolbars

Both windows have the shared `DtToolbar` directly under the menu bar, with
DPI-aware icons (48 px at 192 DPI), tooltips, separators, the right-click
menu (**Show Labels**, **Remove "..." from Toolbar**, **Customize
Toolbar...**, **Hide Toolbar**) and the shared Customize Toolbar dialog. They
replace the old fixed rows of pixmap buttons, which were cramped, unspaced
and did not scale.

- **Options > Show Toolbar** shows or hides the toolbar of the window's kind;
  **Options > Customize Toolbar...** opens the Customize dialog. The old
  **Show ToolBar** toggle was not saved; the new setting is.
- The settings live in `~/.dt/toolbars/dtinfo.conf`, section `[booklist]`
  for the Book List and `[reader]` for all reading windows, which share one
  layout.
- Moving the pointer over a button still shows its description in the
  window's status line, and **Help > On Item** on a button opens the same
  help card as before.
- Pressing and holding **Back**, **Forward**, **Previous Section** or **Next
  Section** still previews the target section's title in the status line.
- Every toolbar command is also in a menu, so the keyboard reaches all of
  them through the menu bar.
- A button is dimmed exactly when its menu item is.

### Book List toolbar

Default layout: **Display**, **Print** | **Add Library**, **Remove
Library** | **Search**, **Search History** | **Bookmarks**, **History**.

| Item (id) | Icon | Command |
| --- | --- | --- |
| Display (`view`) | `document-open` | Display the selected section in a reading window; dimmed unless one section with text is selected |
| Print (`print`) | `document-print` | Print the selected sections without the print dialog (**File > Print...** opens it) |
| Copy (`copy`) | `edit-copy` | Copy the selected entry, as **Edit > Copy** |
| Add Library (`add`) | `library-add` | Open an additional information library |
| Remove Library (`remove`) | `library-remove` | Close the selected library; dimmed unless a removable library is selected |
| Search (`query`) | `edit-find` | Open the Query Editor |
| Search History (`search_history`) | `search-history` | Show earlier searches and their results |
| History (`section_history`) | `document-open-recent` | Show the sections you have read |
| Bookmarks (`marks_list`) | `bookmarks-organize` | Show your bookmarks and notes |
| Preferences (`preferences`) | `preferences-system` | Open the Preferences dialog |

### Reading window toolbar

Default layout: **Back**, **Forward** | **Previous Section**, **Next
Section** | **Search**, **Previous Match**, **Next Match** | **Bookmark**,
**Bookmarks** | **Print**, flexible space, **Book List**, **Retain**.

| Item (id) | Icon | Command |
| --- | --- | --- |
| Back (`history_prev`) | `go-previous` | Previous section in this window's history |
| Forward (`history_next`) | `go-next` | Next section in this window's history |
| Previous Section (`section_prev`) | `go-up` | Previous section of the document |
| Next Section (`section_next`) | `go-down` | Next section of the document |
| History (`section_history`) | `document-open-recent` | Show the sections you have read |
| Search (`query`) | `edit-find` | Open the Query Editor |
| Previous Match (`search_prev`) | `edit-find-previous` | Previous search match in this section |
| Next Match (`search_next`) | `edit-find-next` | Next search match in this section |
| Clear Search (`clear_search`) | `edit-clear` | Remove the search highlighting |
| Search History (`search_history`) | `search-history` | Show earlier searches |
| Bookmark (`create_bmrk`) | `bookmark-new` | Bookmark the selected text; dimmed without a selection |
| Note (`create_anno`) | `note-new` | Attach a note to the selected text |
| Bookmarks (`marks_list`) | `bookmarks-organize` | Show your bookmarks and notes |
| Print (`print`) | `document-print` | Print the current section without the print dialog |
| Book List (`booklist`) | `view-booklist` | Show the Book List |
| Map (`graphical_map`) | `view-map` | Show a graphical map of the document |
| New Window (`clone`) | `window-new` | Open this section in another reading window |
| Retain (`lock`) | `object-unlocked` / `object-locked` | Keep this window for the current document, so new documents open in another window; starts from the **Retain** preference |
| Preferences (`preferences`) | `preferences-system` | Open the Preferences dialog |

The ids are the names of the old toolbar buttons. Help cards are matched as
`Dtinfo*toolbar.<id>.helpcard`. The old `tool_bar` resources with their
`Dt*.m.pm` pixmaps and fixed sizes were removed; resources naming
`tool_bar` no longer match anything. The defaults can be changed with the
`Dtinfo.toolbar.booklist.*` and `Dtinfo.toolbar.reader.*` resources
described on the [toolbar page](toolbars.md).

The default window sizes leave room for the default toolbars at 192 DPI: the
Book List opens 240 pixels wider than its minimum, and a reading window
opens 960 x 720 (the **Browse Geometry** preference). In a narrower window
the buttons at the end move into the **More Toolbar Items** (`>>`) menu.

## Book List outline without the symbol font

The Book List draws its tree with characters of the core X font
`-dt-dtinfo-*`: the expand and collapse arrows, the "current section"
tracker, the library, bookcase and book icons, and special spacing
characters. Where that font is missing, as always in the Wayland session,
the list used to draw those character codes in its text font, so entries
started with garbage such as `ÖVÌn` and `ÖÖ>Ìo`.

When the dtinfo font cannot be loaded, the Information Manager now uses its
no-font presentation (the same as the `-nofonts` option) and draws the
outline with ordinary characters of the list's own font:

- `-` before an expanded entry and `+` before a collapsed one; with an Xft
  list font in a UTF-8 locale, the triangles `▾` and `▸`.
- `*` (or `•`) marks the section shown in the last reading window, `o` (or
  `◦`) its enclosing entry.
- Two spaces of indentation per level.

Clicking the `+` or `-` still expands or collapses the entry; the click area
is measured from the drawn prefix. The same setting removes the symbol-font
bookmark and note marks from the **Marks** menu labels, which were drawn as
stray letters for the same reason.

## Limitations

- The Book List shows no library, bookcase or book icons without the dtinfo
  font.
- `DtToolbarCreateMainWindowArea` creates its command area without
  `XmNscrolledWindowChildType`; the Information Manager creates the
  `toolbarArea` form itself as a command window so that the main window does
  not adopt it as its work area.
