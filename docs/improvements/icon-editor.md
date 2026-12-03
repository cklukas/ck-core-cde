---
title: Icon Editor
description: The Icon Editor's toolbar, Select All and keyboard zoom.
---

# Icon Editor

The Icon Editor (`dticon`) draws CDE icons and cursors as XPM pixmaps or XBM
bitmaps. CK Core CDE gives it the shared command toolbar, an
**Edit > Select All** command and keyboard zoom.

## Toolbar

The Icon Editor has a toolbar directly under the menu bar, above the
instruction line, the drawing-tool palette and the editing area. It is built
on the shared [toolbar component](toolbars.md), so it looks and behaves like
the toolbars of the other CDE applications: icons with tooltips,
**Show Labels** and **Customize Toolbar...** on the right-click menu, and
DPI-aware icons (48 px at 192 DPI). The Icon Editor has no View menu, so its
**Options** menu takes that role: **Options > Show Toolbar** hides and shows
the toolbar, and **Options > Customize Toolbar...** opens the shared Customize
dialog. The settings are kept in `~/.dt/toolbars/dticon.conf`, section
`[editor]`; CDE session restore does not store toolbar settings.

The drawing-tool palette on the left (Pencil, Line, Rectangle, ..., Select)
stays where it is: the toolbar carries the document and editing commands, the
palette the drawing tools.

The default toolbar is **New**, **Open**, **Save** | **Undo** | **Cut**,
**Copy**, **Paste** | the **Grid** toggle | **Zoom Out**, the magnification
(for example `8x`), **Zoom In**, and, at the right edge, **Grab Screen**. The
magnification button has no icon; it shows the current factor and opens the
2x to 20x list. When the window opens, it is made wide enough for the whole
toolbar (at most 90% of the screen width) unless `-geometry` or a restored
session sets its size; a narrower window moves the last buttons into the
toolbar's **More Toolbar Items** menu. Customize offers these items:

| Group | Item (id) | Same as |
| --- | --- | --- |
| File | New (`newIcon`), Open (`openIcon`), Save (`saveIcon`), Save As (`saveIconAs`) | File menu (`Ctrl+N`, `Ctrl+O`, `Ctrl+S`, `Ctrl+A`) |
| Edit | Undo (`undo`), Cut (`cut`), Copy (`copy`), Paste (`paste`), Select All (`selectAll`), Clear (`clearIcon`) | Edit > Undo, Cut Area, Copy Area, Paste Area, Select All, Clear Icon |
| Area | Rotate Left (`rotateLeft`), Rotate Right (`rotateRight`), Flip Horizontal (`flipHorizontal`), Flip Vertical (`flipVertical`), Scale (`scaleArea`) | Edit > Rotate Area, Flip Area, Scale Area |
| Icon | Resize Icon (`resizeIcon`), Add Hot Spot (`addHotSpot`), Delete Hot Spot (`deleteHotSpot`), Grab Screen (`grabScreen`) | Edit > Resize Icon..., Add/Delete Hot Spot, Grab Screen Image |
| View | Grid (`visibleGrid`), Zoom Out (`zoomOut`), Magnification (`magnification`), Zoom In (`zoomIn`) | Options > Visible Grid, Magnification |
| Output Format | XPM (`formatXpm`), XBM (`formatXbm`) | Options > Output Format |

The menus stay authoritative. Every toolbar button runs its menu item's
command and is available exactly when that menu item is: Undo after a change,
Cut and Copy while an area is selected, Paste after a cut or copy, Rotate,
Flip and Scale with a selection, Delete Hot Spot when the icon has a hot
spot. **Grid**, the magnification and the XPM/XBM pair set the Options menu's
toggles, so menu and toolbar always show the same state, whichever of the two
changed it. Zoom In and Zoom Out repeat while held and are dimmed at 20x and
2x. Toolbar buttons never take the keyboard focus from the editing area.

Resources (`Dticon.toolbar.editor.showToolbar`, `showLabels`, `iconSize`,
`defaultItems`) set site defaults; the settings file wins over them. The
catalogue lives in `programs/dticon/toolbar.c`;
`programs/dticon/tests/check-toolbar-catalogue.py` checks its ids, default
layout, menu wiring, icons and message-catalogue strings (set 20 of
`dticon.msg`). Icons for the Area, Icon, Grid and output-format items that are
not yet in `programs/icons/toolbar` are reported by the check; until they are
there, those buttons show their labels.

## Select All

**Edit > Select All** switches the palette to the Select tool and selects the
whole icon, exactly as if the Select tool had been dragged over it: the
selection flashes, and Cut, Copy, Rotate, Flip and Scale become available. It
has no accelerator, because `Ctrl+A` is **File > Save As** in the Icon Editor.

## Keyboard zoom

**Options > Magnification** starts with **Zoom In** (`Ctrl++`, also `Ctrl+=`)
and **Zoom Out** (`Ctrl+-`), which step through the 2x to 20x list below them.
The accelerators are taken from the keyboard map when the window is created,
so `Ctrl++` works whether `+` is a key of its own or `Shift+=`; the keypad `+`
and `-` are added when the keyboard map has them. The resources
`Dticon*magnificationMenu.zoomIn.accelerator` and
`Dticon*magnificationMenu.zoomOut.accelerator` replace them.
