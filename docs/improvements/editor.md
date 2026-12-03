---
title: Editor drop handling
description: Choose whether dropped files insert paths or content in CDE Editor.
---

# Editor drop handling

CDE Editor offers three meanings for a file drop:

- **Automatic** uses desktop type information to select suitable behavior;
- **Insert Paths** inserts the dropped filenames; and
- **Insert Content** reads the files into the document.

![CDE Text Editor Dropped Files submenu with Automatic, Insert Paths and Insert Content](../images/features/editor-drop-modes.png)

*The three dropped-file modes in CDE Text Editor.*

The Options → Dropped Files submenu exposes the choice. The selected mode is
saved in `~/.dt/dtpadrc`, applied to the editor widget and propagated when an
editor is opened through ToolTalk.

This makes the same drop gesture useful for writing a list of paths as well as
combining text files.

## Save As starting directory

The Save As dialog starts in the directory of the file being edited, or in the
directory of the last file operation, or in the current directory of the
process. The text that becomes that directory is bounded: a directory that
leaves no room for the dialog's mask is not used, and the current directory is
used instead. The directory of a file name typed in the dialog is taken up to
its last slash, so a long typed path cannot overflow the buffer that holds it.
The logic is in `programs/dtpad/dirselect.c`, which has no Motif dependency and
is tested on its own by `programs/dtpad/tests/check-dirselect.py`.

## Tabbed documents, recent files, line numbers, and crash-recovery autosave

`dtpad` also provides optional modern editing conveniences across both Wayland
and X11 sessions while keeping a single-document window completely chrome-free
until a second tab is opened:

- **Tabbed documents:** **File → New Tab** (`Ctrl+T`), **File → Open in New
  Tab...**, **File → Close Tab** (`Ctrl+W`), `Ctrl+Tab` / `Ctrl+Shift+Tab`
  tab cycling, and a collapsible top tab bar (`+` button and per-tab dirty `*`
  markers) that appears automatically when two or more documents are open.
- **Recent files (`~/.dt/dtpad.recent`):** **File → Open Recent** tracks the ten
  most recently opened or saved files in MRU order with atomic `0600` updates.
- **Line-number gutter:** **Options → Show Line Numbers** (`Dtpad*showLineNumbers`
  persisted in `~/.dt/dtpadrc`) toggles a `48 px` right-aligned line-number
  margin drawn with the editor widget's `XmNrenderTable` and aligned directly to
  each wrapped or unwrapped line's `XmTextPosToXY` glyph baseline across UTF-8
  documents.
- **Multi-language syntax highlighting:** **Options → Syntax Highlighting**
  (`Dtpad*syntaxHighlighting` persisted in `~/.dt/dtpadrc`, enabled by default)
  automatically detects file extensions and `#!` shebangs for C/C++, Shell/Bash,
  JSON, JavaScript/TypeScript, Python, YAML/TOML/INI, XML/HTML/SVG, CSS,
  Markdown, Makefile/CMake, Rust/Go, SQL, and Diff/Patch (`programs/dtpad/padSyntax.c`).
  Token spans are colored non-destructively via CK Core Motif's
  `XmTextSetColorSpans` API with automatic background-luminance adaptation so
  keywords, strings, comments, numbers, preprocessor directives, and types stay
  high-contrast on both dark and light CDE palettes.
- **Crash-recovery autosave (`~/.dt/dtpad-autosave/`):** Unsaved edits are
  periodically checkpointed to `0600` swap files keyed by canonical path and
  owner PID. Normal **Save** and clean **Close** remove the swap file; if the
  editor or session terminates abruptly (`SIGKILL` / power loss), reopening the
  file restores the unsaved buffer and marks it modified so the user can review
  and save or discard it. Both `programs/dtpad/padFeatures.c` and
  `programs/dtpad/padSyntax.c` run under AddressSanitizer and
  UndefinedBehaviorSanitizer via `programs/dtpad/tests/check-pad-features.py`.

## Toolbar

The Text Editor has a toolbar directly under the menu bar, built on the shared
[toolbar component](toolbars.md), so it looks and behaves like the toolbars of
the other CDE applications: icons with tooltips, **Show Labels** and
**Customize Toolbar...** on the right-click menu, and DPI-aware icons (48 px
at 192 DPI). **Options > Show Toolbar** hides and shows it, and
**Options > Customize Toolbar...** opens the shared Customize dialog. The
settings are kept in `~/.dt/toolbars/dtpad.conf`, section `[editor]`;
`~/.dt/dtpadrc` keeps only the editor preferences, and CDE session restore
does not store toolbar settings.

The default toolbar is **New**, **Open**, **Save** | **Print** | **Undo**,
**Cut**, **Copy**, **Paste** | **Find and Replace**, **Check Spelling**, and,
at the right edge, the **Wrap Lines** toggle. Customize offers these items:

| Group | Item (id) | Same as |
| --- | --- | --- |
| File | New (`newDocument`), Open (`openDocument`), Save (`saveDocument`), Save As (`saveAs`), Print (`print`) | File menu |
| Edit | Undo (`undo`), Cut (`cut`), Copy (`copy`), Paste (`paste`), Find and Replace (`findChange`), Check Spelling (`checkSpelling`) | Edit menu |
| Tabs | New Tab (`newTab`), Close Tab (`closeTab`) | File > New Tab (`Ctrl+T`), Close Tab (`Ctrl+W`) |
| Options | Wrap Lines (`wrapToFit`), Line Numbers (`lineNumbers`), Highlighting (`syntaxHighlighting`) | Options > Wrap To Fit, Show Line Numbers, Syntax Highlighting |
| Format | Format Paragraph (`formatParagraph`) | Format > Paragraph |

Every toolbar button runs the same code as its menu item and is available
exactly when that menu item is: in a `-viewOnly` window or for a read-only
ToolTalk edit request, New, Open, Save, Undo, Cut, Paste, Check Spelling,
Wrap Lines and Format Paragraph are dimmed; Cut and Copy follow the text
selection; Close Tab needs a second tab. The three toggles show the same
state as their Options menu items, whichever of the two changed it. Toolbar
buttons never take the keyboard focus from the text; every command keeps its
menu item and shortcut.

The **+** button of the tab bar uses the same icon loader at a compact 16 pt
(32 px at 192 DPI), with `+` as its text when the icon is missing.

Resources (`Dtpad.toolbar.editor.showToolbar`, `showLabels`, `iconSize`,
`defaultItems`) set site defaults; the settings file wins over them. The
catalogue lives in `programs/dtpad/padToolbar.c`;
`programs/dtpad/tests/check-toolbar-catalogue.py` checks its ids, default
layout, icons and message-catalogue strings.

## Scroll bars only when needed

The Text Editor's editing widget (`DtEditor`) shows its horizontal scroll bar
only while a line is wider than the edit area. (Mailer's message windows create
the same widget without horizontal scrolling and are unaffected.) An empty or narrow document gets the full height for text, and with
**Options → Wrap To Fit** on there is no horizontal scroll bar at all, because
wrapped text cannot scroll sideways. The bar appears as soon as typing, loading
a file, narrowing the window, choosing a larger font or turning wrapping off
produces a line that does not fit, and disappears again once every line fits.
The window keeps its size when the bar appears or disappears; the edit area
grows or shrinks by the bar's height. The vertical scroll bar stays visible, as
in classic CDE, so wrapped text never alternates between two layouts.

Motif's scrolled text window cannot use the "as needed" scroll bar policy
itself, so `lib/DtWidget/Editor.c` applies it: after each change, resize, font
or wrap change it compares the scroll range the text widget publishes with the
visible width. `lib/DtWidget/tests/check-editor-hscrollbar.py` checks the
empty, short, long, wrapped and unwrapped cases, an editor created without
horizontal scrolling, and destruction with a check still pending.
