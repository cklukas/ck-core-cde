# CDE Toolbar Icon Assets

Place RGBA PNG toolbar icons in `16x16/`, `24x24/`, `32x32/`, and `48x48/` beneath this directory (installed to `/usr/dt/appconfig/icons/C/toolbar/<size>/`). CDE desktop clients (`dtpad`, `dtfile`) also search `/usr/share/ck-core/icons/toolbar/<size>/` and `$CK_TOOLBAR_ICON_DIR/<size>/`.

## Runtime size rule

The shared toolbar (`DtToolbar` in libDtWidget, `<Dt/Toolbar.h>`) loads these files itself and never blends-scales them. For a target of N px it uses the largest available size that divides N and scales it by that whole factor with nearest-neighbour (72 px: 24 px x 3, 96 px: 48 px x 2); otherwise the largest smaller size centred unscaled (36 px: 32 px with 2 px padding); only below 16 px is the 16 px file reduced. The search order is `$CK_TOOLBAR_ICON_DIR`, `~/.dt/icons/toolbar`, `/usr/dt/appconfig/icons/$LANG/toolbar`, `/usr/dt/appconfig/icons/C/toolbar`, `/usr/local/share/ck-core/icons/toolbar`, `/usr/share/ck-core/icons/toolbar`; the first directory holding the icon wins. The SVG sources are not read at runtime.

## Sources

Each icon is drawn on two pixel grids so that every stem lands on whole pixels: `scalable/<icon-name>.svg` (24-unit grid, rendered to `24x24/` and `48x48/`) and `scalable/compact/<icon-name>.svg` (16-unit grid, rendered to `16x16/` and `32x32/`). The PNGs are rendered from these with hard pixel edges and every pixel snapped to the palette below.

## Palette

The icons use only the 16 static colors of the CDE icon palette, the same set the stock `.pm` desktop icons and `dticon` use: `iconColor1`-`iconColor8` (black, white, red, green, blue, yellow, cyan, magenta) and `iconGray1`-`iconGray8` (`#dedede`, `#bdbdbd`, `#adadad`, `#949494`, `#737373`, `#636363`, `#424242`, `#212121`). Every pixel is either fully transparent or fully opaque, without antialiasing, so the icons match the stock ones and survive reduced color depths unchanged. Shapes carry a black keyline around a light fill; marks that must read on dark palettes are never plain blue.

Larger color areas are not filled with one flat primary. As in the stock icons, they are dithered: a one-pixel checkerboard of two palette colors, for example yellow with white (folder, triangles), red with `iconGray2` (roof, stop sign), blue with cyan (arrows), blue with `iconGray5` (disk), green with `iconGray1` (plus) and cyan with white (sky, selections). The checkerboard is always one output pixel wide, at every size. In the SVG sources such a fill appears as the blend of its two colors; the generator resolves it to the checkerboard.

## Keylines

The keyline of a shape is the border of its own hard-edged silhouette: exactly one pixel wide at 16 and 24 px and two at 32 and 48 px, unbroken all the way round. Slanted edges run at 45 degrees or at 1:2 or 1:3 through pixel centres, so they step in a regular staircase. An arrow's shaft and head are one silhouette, so no line separates them.

## Depth

Depth is drawn the way the stock icons draw it, inside the same palette:

- A raised shape (arrows, the plus, the stop sign, cases and folders) has a light inner edge at the top left and a darker, usually dithered, inner edge at the bottom right. White paper only gets the darker edge.
- A sunken area (a screen, a picture, a selection) has the two edges reversed.
- A part lying on top of another (paper in the folder, the roof over the wall, the cross on the stop sign) casts a dithered gray shadow one pixel down and to the right onto what lies below. Shadows never fall outside the icon, so the transparent margin stays empty.

Edges and shadows are one pixel wide at 16 and 24 px and two at 32 and 48 px. Parts too thin to carry both edges stay plain. These effects are added by the generator and do not appear in the SVG sources.

`go-up` is the transpose of `go-previous` (mirrored across the top-left to bottom-right diagonal), which keeps the light top-left and dark bottom-right edges, the keylines and the checkerboard dithering intact.

## Rendering

`render-icons.py` turns the sources into the PNGs (`./render-icons.py NAME ...`, or no names for every icon; it needs `rsvg-convert` and Python 3 with Pillow). Each top-level element of a source is one part, painted in order. `rsvg-convert` supplies only each part's hard-edged silhouette; the script adds the keyline, the checkerboard, the edges and the shadows described above. Optional attributes on a part tell it what to do: `data-fill` (the part colour, when the element's own fill is not it), `data-key="0|1"` (keyline or none; the default is a keyline when the part is stroked black), `data-depth="raised|sunken|flat"` (default raised with a keyline, flat without) and `data-shadow="1"` (the part casts a shadow on the parts below it). Given the same hints, the script reproduces the first eight icons pixel for pixel, apart from a few pixels on the lens of `edit-find` at 32 and 48 px; those PNGs are kept as they were drawn.

Marks that must read on every palette, such as text lines, list rows and connector lines, are drawn as light bars with a keyline, not as bare black lines, so they stay visible on dark and high-contrast backgrounds. Small text (the line numbers, `ABC`, `A`/`Z`, `?`) sits on a white label or page.

## Icons

The names follow the freedesktop icon naming specification where it has a name for the command.

- Navigation: `go-previous`, `go-next`, `go-up`, `go-down`, `go-home`, `go-jump`, `go-today`, `view-more` (toolbar overflow).
- Files and documents: `document-new`, `document-open`, `document-open-recent`, `document-save`, `document-save-as`, `document-print`, `document-properties`, `folder-new`, `user-trash`, `archive-insert`, `archive-extract`, `network-server`, `text-x-generic-template`.
- Editing: `edit-cut`, `edit-copy`, `edit-paste`, `edit-rename`, `edit-undo`, `edit-select-all`, `edit-delete`, `edit-clear`, `edit-find`, `edit-find-next`, `edit-find-previous`, `edit-find-replace`, `system-search`, `search-history`, `insert-text`, `tools-check-spelling`, `list-add`.
- Text formatting: `format-justify-fill`, `format-text-wrap`, `format-text-highlight`, `view-line-numbers`.
- Views: `view-list-icons`, `view-list-details`, `view-hidden`, `view-refresh`, `view-filter`, `view-sidebar`, `view-expand`, `view-collapse`, `view-map`, `view-booklist`, `zoom-in`, `zoom-out`.
- Calendar: `appointment-new`, `task-new`, `view-calendar-day`, `view-calendar-week`, `view-calendar-month`, `view-calendar-year`, `view-calendar-agenda`, `view-calendar-list`, `view-calendar-tasks`, `preferences-system-time`.
- Mail: `mail-message-new`, `mail-send-receive`, `mail-send`, `mail-reply-sender`, `mail-reply-all`, `mail-forward`, `mail-archive`, `mail-mark-important`, `mail-mark-unread`, `mail-mark-junk`, `mail-move`, `mail-thread`, `mail-attachment`.
- Help and reading: `help-contents`, `help-index`, `library-add`, `library-remove`, `bookmark-new`, `bookmarks-organize`, `note-new`, `object-locked`, `object-unlocked`.
- Windows, tabs and system: `window-new`, `window-close`, `tab-new`, `tab-close`, `process-stop`, `utilities-terminal`, `preferences-terminal`, `preferences-system`, `media-playback-start`, `media-playback-pause`.
- Image editing (Icon Editor): `view-grid` (a grid with one filled cell), `object-rotate-left`, `object-rotate-right`, `object-flip-horizontal`, `object-flip-vertical` (mirrored triangles across a marching-ants axis; the vertical one is the transpose of the horizontal one), `transform-scale`, `image-resize` (a canvas with rulers and arrows to the right and down), `crosshairs`, `crosshairs-delete` (the hot spot: a one-pixel black crosshair in a white halo round a red dot, so it reads on every palette), `applets-screenshooter` (a screen with selection brackets), `image-x-xpixmap` and `image-x-xbitmap` (a page with a colour or a black-and-white 2x2 swatch).
- Printing: `printer-show-jobs`, `printer-hide-jobs` (a printer with the `+` and `-` of the Print Manager's expand controls).
