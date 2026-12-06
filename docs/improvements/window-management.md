---
title: Window management
description: Task switching, snap feedback and familiar window movement in dtwm.
---

# Window management

CK Core CDE extends dtwm without replacing its workspace, icon or session
model.

## Task switching

The keyboard task switcher presents the available windows, keeps the current
selection visible and supports pointer hover and pinning. It is enabled by the
`Dtwm*showTaskSwitcher` resource.

![dtwm task switcher showing Terminal, File Manager, Style Manager and Front Panel](../images/features/window-management.png)

*The keyboard task switcher running in dtwm on uConsole.*

## Movement and focus

- snap feedback previews half-screen and quadrant placement while moving;
- `Super+Left` / `Super+Right` / `Super+Up` / `Super+Down` (`f.tile_window
  left|right|up|down`) tiles the active window to halves and quadrants of the
  usable workarea (honoring the Front Panel strut), maximizes on repeated
  `Super+Up`, restores the saved pre-tile geometry on `Super+Down`, and links
  shared inner borders between adjacent tiled or edge-snapped windows so
  dragging the split divider resizes both neighbors together in lockstep while
  clamping against each window's minimum size on both X11 `dtwm` and
  `dtwm-wayland`;
- tapping bare `Super`, pressing `Super+Tab` / `Super+W` (`f.toggle_overview`),
  or performing a three-finger touchpad swipe-up on `dtwm-wayland` opens a live
  spatial workspace and window overview displaying clickable CDE workspace pills
  and scaled real-time window thumbnails (`Super+Space` and `Alt+F2` remain
  bound to `ck-launch`, or set `DTWM_SUPER_ACTION=launcher` for bare-`Super`
  launcher activation);
- holding Shift aligns movement and resize to the desktop grid;
- double-clicking a title bar maximizes or restores the window;
- clicking the desktop clears the active-window focus;
- clicking a Front Panel or subpanel item whose application is already open
  moves or switches to the window as needed, restores it if minimized, raises
  it to the foreground, and grants active keyboard focus on both X11 `dtwm` and
  Wayland (`dtwm-wayland`); see
  [Front Panel launchers reuse open windows](launching.md#front-panel-launchers-reuse-open-windows)
  for which launchers do this and which open a new window by design; and
- **Style Manager → Window** configures **Minimize / Restore Animation**
  (`Dtwm*minimizeAnimation`), **Maximize / Restore Animation**
  (`Dtwm*maximizeAnimation`), and **Animation Speed** (`Dtwm*animationSpeed`:
  `Very Quick`, `Standard` [default], and `Slow`) dynamically for the active
  backend — offering `None`, `Wireframe` (minimize default), and `Titlebar` on
  X11 `dtwm` (maximize default `None`), and `None`, `Bevel Morph` / `Bevel Glide`
  (default, with late symmetric near-icon crossfade), `Titlebar Shuttle`, and
  `Wireframe` on [Wayland (`dtwm-wayland`)](wayland.md).

## Title and menu fonts

On Wayland, `dtwm-wayland` draws window titles, the window and workspace
menus, the window list and icon labels in the desktop UI font, the same
sans-serif family and size class that CK Core Motif applications use for their
menus and labels. The font follows the Style Manager **Font** choice
(`*systemFont`) live. A more specific `Dtwm*fontList`, `Dtwm*client*fontList`
or `Dtwm*client*title*fontList` resource takes precedence. Core XLFD names
are mapped the way CK Core Motif maps them, with sizes `xs` 10, `s` 12, `m` 14,
`l` 16, `xl` 18 and `xxl` 22 pixels at 96 DPI, scaled with the output DPI.
Fontconfig names such as `DejaVu Sans-11:bold` are also accepted. Title bars
and menu rows have a fixed height, so their text is capped at the `l` size.
Icon labels use one size step smaller. The classic profile draws titles in the
regular weight, and the modern profiles use bold.

## Front Panel clock

The analog Front Panel clock draws its hands in a colour chosen for contrast
against the clock face. The configured hand colour (traditionally the top
shadow) is kept when it reaches a 3:1 contrast ratio against the face. If it
does not, the palette foreground, bottom shadow or top shadow is used, and
black or white is the last resort. The hour hand is short and wide. The minute
hand is long, narrower, and drawn on top. Both scale with the clock at HiDPI.
This applies to X11 `dtwm` and to `dtwm-panel` on Wayland.

Open-window desktop icons and the optional **Icon Box** (`Dtwm*useIconBox:
True`) keep running applications in invariant mental-map order across minimize,
restore, maximize, and focus changes on both X11 and Wayland. Desktop icons can
be dragged freely to any unoccupied placement-grid cell with a visual grid and
4-pixel rounded slot highlight (`f.pack_icons` / **Clean Up Icons** packs
manually placed icons back in sequence), while closing a window compacts
auto-placed icons cleanly and Icon Box resize or maximize/restore reflows rows
and columns without scrambling icon order.

## Hardware keys, 3D bevel OSD and touchpad gestures

Both `dtwm` on X11 and `dtwm-wayland` on Wayland bind standard laptop and
workstation hardware keys without stealing keyboard focus from the active
application:

- `XF86AudioRaiseVolume`, `XF86AudioLowerVolume`, `XF86AudioMute`, and
  `XF86AudioMicMute` adjust output volume and microphone mute via
  `dtwm-media-ctl` (PipeWire `wpctl`, PulseAudio `pactl`, or ALSA `libasound`)
  and display a non-focus-stealing `336×84` 3D-beveled CDE OSD gauge;
- `XF86MonBrightnessUp`, `XF86MonBrightnessDown`, `XF86KbdBrightnessUp`, and
  `XF86KbdBrightnessDown` adjust `/sys/class/backlight` and keyboard LEDs (with
  `org.freedesktop.login1.Session.SetBrightness` fallback, a 5% minimum
  display brightness floor, and `~/.dt/backlight.conf` persistence restored on
  session startup);
- `XF86AudioPlay`, `XF86AudioPause`, `XF86AudioNext`, `XF86AudioPrev`, and
  `XF86AudioStop` dispatch MPRIS (`org.mpris.MediaPlayer2.Player`) transport
  commands; and
- `Print` launches `ck-grab`, while `Super+L` invokes `dtaction LockDisplay`.

Three-finger horizontal touchpad swipes (`wlr_pointer_gestures_v1` on Wayland
and XInput 2.4 `XI_GestureSwipe*` / `_DT_WM_SWIPE` on X11) switch to the next or
previous CDE workspace, while `dtstyle`'s **Mouse** dialog provides a
**Touchpad** section controlling tap-to-click, natural scrolling, two-finger
right-click, disable-while-typing, and disable-with-external-mouse across both
`libinput` (Wayland) and `XInput2` (X11).

## Live X11 DPI scaling

On stock X.Org servers with RandR 1.2 or newer, `dtwm` publishes
`_MOTIF_RANDR_OUTPUT_DPI = 1` (`XA_CARDINAL`, format 32) on the root window
during startup before the Front Panel and session clients realize their shells,
and forwards RandR root events to `XtDispatchEvent()`. When **Style Manager →
Monitor** (`dtstyle`) applies a DPI change on X11, it updates each output's
RandR `DPI` property, computes `XRRSetScreenSize()` physical dimensions from the
primary (or first enabled) output's selected DPI, and updates `Xft.dpi` in the
root `RESOURCE_MANAGER` property while preserving all other X resources so both
running Motif shells and newly launched Xft clients reflect the new scale
immediately.

On live DPI changes, `dtwm` restarts seamlessly (debounced) to rebuild window
title bars, frame borders and bevels, Front Panel controls, and minimized
desktop icons (scaling both the Xft title/icon-label render tables and
`iconImageMaximum`/pixmap bounds up to 256×256) in both Classic and Modern
appearance profiles. `DtIconGadget` / `DtControlGadget` inherit the session's
Xft label render table by default and rescale both unbounded and bounded icon
pixmaps live, while `dtfile` recalculates its iconic path bar, shelf, and
directory icon grid spacing on scale changes.
