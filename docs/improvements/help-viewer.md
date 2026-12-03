---
title: Help Viewer improvements
description: Readable help topics on HiDPI Wayland desktops, a customizable help toolbar, and current desktop help content.
---

# Help Viewer improvements

Help Viewer (`dthelpview`) and the help windows of every desktop application
share the `DtHelp` renderer. CK Core CDE makes that renderer a reading
surface that matches the rest of the desktop, and brings the desktop
introduction up to date.

## Reading surface

- **Proportional body text.** In UTF-8 locales, topic text uses the desktop's
  proportional interface font (`-dt-interface system`) with real bold
  headings. The monospaced user font (`-dt-interface user`) is kept for text
  the help volume marks as monospace: computer input, output and literals.
  Emphasis asks for a scalable sans italic first and falls back to the upright
  interface font where the font server offers no italic face. Help volumes in
  other code sets keep their existing font tables, and a Style Manager help
  font (`DtHelpDialog.overrideFontList`) still takes precedence.
- **Text colors.** The topic area and the topic tree take the session
  palette's text color set, the same pairing that Text Editor, Terminal and
  text fields use, instead of the primary or dialog background. The colors
  follow live palette changes. An explicit `background` or `foreground`
  resource for the `DisplayArea` or `TocArea` widget (for example
  `Dthelpview*DisplayArea.background: white`) still wins.
- **HiDPI graphics.** Help graphics are authored for 100 dpi. From a 1.5x
  display scale they are drawn at the nearest whole multiple, so a 192 dpi
  display shows them at twice their size, with whole-pixel replication that
  keeps the original artwork sharp. The scale comes from the toolkit
  (`XmGetWidgetScale`), so it also applies on Wayland, where the X screen's
  physical size does not describe the output. Below 1.5x graphics stay 1:1.

## Toolbar

Every full help window (Help Viewer and the help window that any desktop
application opens) has a toolbar directly under its menu bar. It replaces
the column of Backtrack, History..., Index... and Top Level buttons that used
to sit to the right of the topic tree; the topic tree now takes the full
width of the window. Quick-help dialogs keep their buttons at the bottom and
have no toolbar.

The toolbar is the desktop's shared [toolbar](toolbars.md): icons with
tooltips, sized for the display (48 px at 192 dpi), a right-click menu with
*Show Labels*, *Customize Toolbar...* and *Hide Toolbar*, and the shared
Customize Toolbar dialog (title *Help Viewer - Customize Toolbar*). The new
**View** menu, between Navigate and Help, has *Show Toolbar*, *Show Labels*
and *Customize Toolbar...*.

| Item | Does | Also in |
|------|------|---------|
| Back | Go back to the previous topic | Navigate > Backtrack, display-area popup menu |
| Home Topic | Go to the first topic of this help volume | Navigate > Home Topic, popup menu |
| All Volumes | Show the list of all help volumes (Help Viewer only) | Navigate > All Volumes |
| History | Show the topics and volumes you have visited | Navigate > History... |
| Index | Search the index of this and other help volumes | Search > Index... |
| Print | Print this topic or volume | File > Print... |
| Copy | Copy the selected text | Edit > Copy |
| New Window | Open this topic in another help window (Help Viewer only) | File > New Window... |

The default toolbar is Back, Home Topic, All Volumes, a separator, History
and Index, then Print at the right edge. Copy and New Window can be added in
Customize Toolbar. All Volumes and New Window are offered only in help
windows created with `DtNshowTopLevelButton` or `DtNshowNewWindowButton`
(Help Viewer sets both); in other applications' help windows they do not
appear. *Backtrack* is now labelled *Back* on the toolbar and *Top Level*
is now *All Volumes*; the Navigate menu keeps *Backtrack*.

Back, Home Topic, All Volumes and History are dimmed exactly when the
matching menu item is: Back needs a previous topic, Home Topic is dimmed on
the volume's first topic, All Volumes on the volume list itself, History
while nothing has been visited. One function updates the menus, the popup
menu and the toolbar together.

Toolbar labels and the overflow button use the desktop UI font, the Style
Manager's `*systemFont` (or the proportional `-dt-interface system` font
when that resource is not set), like menus and dialogs elsewhere on the
desktop. They do not use the help dialog's reading fonts, which are
fixed-width when no Style Manager resources are loaded.

All help windows of all applications share one settings file,
`~/.dt/toolbars/dthelp.conf`, section `[viewer]`; a change made in one
application's help window reaches the others the next time they get the
focus. Resources use the hosting application's name, for example
`Dthelpview.toolbar.viewer.showLabels: True`.

## Help content

- *Introducing the Desktop* and *Basic Desktop Skills* use *click*,
  *right-click*, *middle-click* and scroll-wheel wording instead of
  "mouse button 1/2/3", explain left-handed and touchpad use, and list the
  current Workspace menu (right-click the backdrop; arrow keys and Return
  choose an item).
- *The Desktop at a Glance* describes the Wayland session, Front Panel
  subpanels and context menus, workspace switching with `Ctrl+Alt+1..8`, and
  Mailer accounts.
- The Mailer volume has a new task, *To Add a Mail Account*, covering the
  Gmail, iCloud, Fastmail, JMAP, Microsoft 365, custom IMAP/SMTP and local
  presets, password and OAuth2 sign-in, and keyring storage.

## Validation

`lib/DtHelp/tests/check-help-reading-surface.py` checks the integer scale
policy, text-color seeding (including precedence over the dialog palette and
explicit user resources), the UTF-8 font table, and that graphics are loaded
with media-resolution sizing.

`lib/DtHelp/tests/check-help-toolbar.py` checks the toolbar catalogue
(unique ids, default layout, an icon in every size), that its strings match
message set 12 of `DtHelp.msg`, that the old button column is gone and every
item has a menu path, and the rules that dim Back, Home Topic, All Volumes,
History and New Window.
