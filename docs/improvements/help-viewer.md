---
title: Help Viewer improvements
description: Readable help topics on HiDPI Wayland desktops and current desktop help content.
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
