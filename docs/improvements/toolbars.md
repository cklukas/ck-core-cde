---
title: Toolbars
description: The shared DtToolbar component that gives CDE applications one toolbar look, behavior, Customize dialog and settings file.
---

# Toolbars

CK Core CDE has one toolbar component, `DtToolbar` in `libDtWidget`
(`<Dt/Toolbar.h>`). Every application that adopts it gets the same toolbar:
the same spacing and icon sizes on every display, the same right-click menu,
the same **View > Show Toolbar** toggle, the same Customize Toolbar dialog and
the same per-user settings file. The application supplies only its commands
and their state.

Applications using it: [File Manager](file-manager.md#toolbar),
[Icon Editor](icon-editor.md#toolbar).

## What users see

- The toolbar is the row directly under the menu bar, separated from the work
  area by an etched rule. **View > Show Toolbar** (or the application's
  equivalent menu) hides and shows it. The window keeps its size; the work
  area grows or shrinks and no gap is left where the toolbar was. A terminal
  instead grows or shrinks its window, so it keeps its rows.
- Buttons show icons with tooltips. Buttons are flat until the pointer is over
  them; a pressed button is sunken. An on/off button (a toggle such as
  **Wrap Lines**) or the chosen button of a group (such as the calendar's
  **Day**, **Week**, **Month**) stays sunken and filled with the palette's
  select colour while it is on.
- A few important commands (for example a mailer's **New Message**) show
  their label beside the icon. **Show Labels** puts a label under every icon.
  Each labelled button is then a cell at least two icons wide with the label
  inset on both sides; cells widen in steps for longer labels, so neighbours
  with similar labels get the same width, and a gap separates them, so
  labels never run together.
- Separators group related buttons. A flexible space takes the free width and
  pushes the following buttons to the right; two spaces centre a group.
- When the window is too narrow, buttons move from the right end into a
  **More Toolbar Items** (`>>`) menu. A radio group moves as a whole.
- Right-click on the toolbar offers **Show Labels**, **Remove "..." from
  Toolbar** (on a button), **Customize Toolbar...** and **Hide Toolbar**.
- A missing icon never leaves an empty button: the button shows its label.

## Customize Toolbar dialog

The dialog is the same in every application, titled for example
**File Manager - Customize Toolbar**:

- **Available Items** lists every command under the application's headings,
  plus **Separator** and **Flexible Space** under **Layout**. Commands already
  on the toolbar are dimmed but can still be selected to read their
  description, which is shown under the list.
- **Toolbar Items** is the current toolbar in order.
- **Add >** inserts after the selected toolbar item (or at the end),
  **< Remove** removes it, **Move Up** and **Move Down** reorder it.
- **Show Labels Under Icons** is the same setting as the right-click menu's
  **Show Labels**.
- **Restore Defaults** brings back the application's default buttons.

Every change applies immediately to all windows of the application, but it
is saved only by **OK**. **Cancel**, `Escape` or closing the window restores
the settings from when the dialog opened. While the dialog is open, other
settings saved meanwhile (**Show Toolbar**, or **Show Labels** from the
right-click or View menu) are written at once, and the file keeps the button
layout from when the dialog opened, so a crash or a Cancel never leaves
unconfirmed buttons in it. **Remove from Toolbar** in the right-click menu is
part of the open session. The dialog belongs to the application, not to the
window it was opened from: closing that window leaves the dialog open.

Keyboard: `Tab` moves between the lists and buttons, the arrow keys move in a
list, `Return` or a double-click in **Available Items** adds, `Delete`,
`BackSpace` or a double-click in **Toolbar Items** removes, `Alt+Up` and
`Alt+Down` reorder, `F1` opens help where the application provides it.

## Icon size and DPI

The nominal icon size is 24 points (1 pt = 1/96 in): 24 px at 96 DPI, 36 px at
144 DPI and 48 px at 192 DPI. The scale comes from `CK_TOOLBAR_ICON_SCALE`
(0.75 to 4) when set, else from the window's Motif scale
(`XmGetWidgetScale`), else from the display DPI. Spacing, margins and the row
height scale with it: an icon button is 60 x 60 px and the row 72 px at
192 DPI.

The icons are pixel art with one-pixel dithering (see
`programs/icons/toolbar/README.md`). To keep them crisp the library never
blends-scales them:

| Target | File used |
| --- | --- |
| A multiple of an available size (16, 24, 32, 48 px) | the largest such size, scaled by a whole factor (72 px: 24 px x 3; 96 px: 48 px x 2) |
| Otherwise | the largest smaller size, centred unscaled (36 px: 32 px with 2 px padding) |
| Below 16 px | the 16 px file, reduced by sampling |

Icons are composited onto the button's own palette colours, so light, dark and
high-contrast palettes need no separate icons. A disabled button shows its
icon dimmed toward the background, and its label (or its text, when the icon
is missing) in the palette's dimmed-text colour.

In a high-contrast palette (foreground and background at least 7:1 apart on a
dark background) every state stays distinct: the button under the pointer
and every set button get a foreground-coloured outline, set and pressed
buttons are filled with clearly different blends of foreground and
background, disabled labels use a mid blend instead of the bottom shadow
colour, and with `keyboardFocus` the focus ring is drawn in the foreground
colour. The focus ring takes its width out of the button margin, so icons
keep their size.

Icons are searched as `<root>/<N>x<N>/<name>.png`, first hit wins:

1. `$CK_TOOLBAR_ICON_DIR`
2. `$HOME/.dt/icons/toolbar` (personal overrides)
3. `/usr/dt/appconfig/icons/$LANG/toolbar`
4. `/usr/dt/appconfig/icons/C/toolbar`
5. `/usr/local/share/ck-core/icons/toolbar`
6. `/usr/share/ck-core/icons/toolbar`

In a right-to-left layout `<name>-rtl` is tried first, and `go-previous` and
`go-next` swap. Set `CK_TOOLBAR_DEBUG` to report missing icons on standard
error.

## Settings file

Toolbar settings are user preferences, kept in one human-readable file per
application, `~/.dt/toolbars/<app>.conf` (directory mode 0700, file mode 0600):

```ini
# CK Core CDE toolbar settings for dtfile. Lines with unknown keys are ignored.
# Delete this file to restore the defaults.
version = 1

[browser]
visible = true
labels = false
items = navBack, navForward, navUp, navHome, separator, newFolder, space, search
```

- One `[section]` per toolbar of the application. `visible` and `labels` take
  `true`/`false` (also `yes`/`no`, `on`/`off`, `1`/`0`).
- `items` is the button order; `separator` and `space` may appear any number
  of times. Without an `items` line the application's current default applies,
  so improved defaults reach users who never customized. `items =` with no
  value means an empty toolbar.
- Unknown keys, sections, comments and ids are kept when the file is
  rewritten, so an older build never destroys a newer build's layout. A file
  with a newer `version` is read but never written.
- Writes are atomic (temporary file, `fsync`, rename) and rewrite only the
  changed section. A change applies to every window at once; the file is
  written once changes have settled (0.4 s after the last one), so a burst of
  changes or an import at start-up costs one write and never delays the
  first window. Pending changes are also written when the application exits
  (`exit()`) or destroys the catalogue.
- Each process re-reads the file when one of its windows gets the focus and
  the file has changed, so two windows of different processes converge.
  While a change of its own is still waiting to be written, a process keeps
  it (it is the newer one).
- CDE session restore does not store toolbar settings; a restored window gets
  its toolbar from this file.

Settings file values take precedence over these X resources, which take
precedence over the application's compiled defaults:

| Resource | Meaning |
| --- | --- |
| `<App>.toolbar.<name>.defaultItems` | default button order (comma separated ids) |
| `<App>.toolbar.<name>.showToolbar` | default visibility |
| `<App>.toolbar.<name>.showLabels` | default label mode |
| `<App>.toolbar.<name>.iconSize` | nominal icon size in points, 16 to 48 |
| `<App>.toolbar.<name>.flat` | `False` gives permanently raised buttons |
| `<App>.toolbar.<name>.keyboardFocus` | `True` makes the toolbar a tab group reachable with the keyboard |

## Item conventions

- Every toolbar command also exists as a menu item or has a shortcut, and the
  tooltip names the shortcut, for example `Search this folder (Ctrl+F)`.
- Labels are short and in Title Case (**New Folder**); tooltips are a
  sentence.
- Icon names follow the freedesktop icon naming (`go-previous`,
  `edit-copy`, `document-print`); new icons follow the toolbar icon README.
- Ids are stable and never localized; they are what the settings file stores.
- Toolbar buttons never take keyboard focus by default, so they never steal it
  from the file view, the editor or the terminal.

## Adopting the toolbar in an application

```c
#include <Dt/Toolbar.h>

static const DtToolbarItem items[] = {
    { "navBack", "Back", "Go back to the previous folder (Alt+Left)",
      "go-previous", "Navigation", DtTOOLBAR_PUSH, NULL, 0, back_cb },
    { "viewIcons", "Icons", "Show the items as icons", "view-list-icons",
      "View", DtTOOLBAR_RADIO, "view", 0, view_cb },
    /* ... */
};
static const char *const layout[] = {
    "navBack", "navForward", "separator", "viewIcons", "viewList",
    "space", "search", NULL
};

cat = DtToolbarCatalogCreate(toplevel, "dtfile", "browser", "File Manager",
                             items, XtNumber(items), layout, 0);
DtToolbarCreateMenuEntries(cat, view_pulldown,
                           DtTOOLBAR_MENU_SHOW_TOOLBAR | DtTOOLBAR_MENU_CUSTOMIZE);

area = DtToolbarCreateMainWindowArea(main_window);     /* command window */
tb = DtToolbarCreate(cat, area, "toolbar", window_rec, NULL, 0);
DtToolbarAddFollower(tb, old_command_area, 0);          /* if there was one */
DtToolbarSetUpdateProc(tb, sync_toolbar);               /* pull model */
```

- `DtToolbarCreateMainWindowArea` creates the `toolbarArea` form with
  `XmNscrolledWindowChildType` `XmCOMMAND_WINDOW`, so `XmMainWindow` never
  takes it for its work window, whatever the order in which the window's
  children are created. The toolbar keeps the area at its preferred height
  when it is shown, hidden or changes height (labels mode), also when the
  window keeps its size, and also for a toolbar created before the shell is
  realized in an area that already holds a follower.
- The menu toggle can take the application's wording:
  `DtToolbarCreateShowToggle(cat, pane, "toolbarToggle", "Toolbar", "o")`
  (the Terminal's **Options > Toolbar**, where T is taken). `NULL` keeps
  **Show Toolbar** and mnemonic T.
- `DtToolbarSetWindowPolicy(tb, DtTOOLBAR_RESIZE_WINDOW)` lets the window grow
  and shrink by the toolbar's height instead of keeping its size (the
  Terminal keeps its rows). The default, `DtTOOLBAR_KEEP_WINDOW_SIZE`, turns
  `allowShellResize` off while the toolbar changes.
- Toggle and radio items are `XmPushButton`s whose set state the library
  draws; read the state with `DtToolbarGetState`, not from the widget.
- `DtToolbarCatalogFlush` writes pending settings at once; applications
  rarely need it.

- Declare the catalogue once per process for each kind of toolbar and create
  one instance per window. `instance_data` comes back in every callback.
- Keep state in the toolbar either by pushing it
  (`DtToolbarSetSensitive`, `DtToolbarSetState`) or by recomputing it in the
  update procedure after `DtToolbarRequestUpdate`; calls are coalesced.
  `DtToolbarSetState` never calls the item's procedure.
- A window whose toolbar sits inside an `XmForm` (for example under its own
  menu bar) passes `XmNtopWidget` to `DtToolbarCreate` and registers the
  widgets below it as followers.
- `DtToolbarCatalogSetItemAvailable` hides a command in this process
  (restricted mode, a missing feature) without dropping it from the user's
  layout.
- `DtToolbarCatalogSetItemHook` attaches help callbacks, previews or drop sites each
  time a button is created; do not cache button widgets.
- Pass the application's long-lived shell (the one from `XtAppInitialize` or
  `XtVaAppCreateShell`) to `DtToolbarCatalogCreate`: the shared Customize
  dialog is its child, so it must live as long as the catalogue.
- `DtToolbarApplyIcon` gives a single button outside a toolbar (a tab bar's
  **+**) the same DPI-aware icon and text fallback.

## Limitations

- Drag and drop inside the Customize dialog is not available; use the buttons
  or the keyboard.
- The library does not use `XmToggleButton` on the toolbar row: at the pinned
  CK Core Motif revision an `XmPIXMAP_AND_STRING` toggle centres only its
  pixmap when it redraws, so icon and label came out lower than in a push
  button. Toggle and radio items are push buttons drawn by the library.
- Most icons named by the application catalogues are still being drawn; until
  then those buttons show their label.

## Validation

`make check` in `lib/DtWidget` runs three checks:

- `check-toolbar-model` covers ids, normalisation, the settings file (good,
  corrupt, binary, oversized and future-version files, preservation on
  rewrite, atomic write) and the layout pass.
- `check-toolbar-icons` covers the size rule, the search order, right-to-left
  variants, PNG decoding and pixel-exact scaling of a one-pixel checkerboard.
- `check-toolbar-layout` runs a toolbar window under Xvfb at scale 2 and
  checks the metrics, label modes (labelled toggles level with push buttons,
  cell widths and gaps), toggle and radio drawing and clicks, overflow, hide
  and show with a constant window size, the main window toolbar area (no
  gap, labels mode, created before realize), `DtTOOLBAR_RESIZE_WINDOW`, the
  high-contrast states, coalesced writes and the write at `exit()`,
  persistence, the context menu and the Customize dialog.
