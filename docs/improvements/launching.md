---
title: Launching applications
description: Direct graphical launch and a configurable Run dialog.
---

# Launching applications

Action child-process discovery uses an iterative visited queue and independent
PID parsing. Nested children cannot invalidate a parent's parser or exhaust the
C stack, and long child lists do not split PID tokens across fixed buffers.
Executable names are accepted only after their terminating NUL is read;
interrupted and short reads are handled without accepting truncated names.
List growth and joined-command allocation sizes are checked before allocation.
The regression uses a private procfs fixture with nested siblings, cycles,
long child lists, invalid IDs and interrupted reads.

CK Core CDE separates two useful launch workflows:

- **Run** starts a graphical program directly; and
- **Run...** opens the command dialog, where **Run in Terminal** can be enabled
  for an interactive command or disabled for a graphical application.

This keeps terminal-backed commands available without forcing every graphical
program through an unnecessary terminal window.

![Run dialog with a Run in Terminal checkbox](../images/features/launching-run-dialog.png)

*The executable Run... action makes its Terminal choice explicit.*

## Front Panel launchers reuse open windows

A click on a Front Panel or subpanel launcher whose application already has a
window restores that window if it is minimized, raises it and gives it focus,
instead of doing nothing or starting a second copy. This works the same in the
X11 `dtwm` Front Panel and the Wayland `dtwm-panel`, with or without Xwayland.

The Front Panel decides this for every launcher control:

- An explicit `PUSH_RECALL True` (with `CLIENT_NAME`) recalls the named client;
  an explicit `PUSH_RECALL False` always runs the push action, which is how a
  launcher asks for a new instance on every click.
- Without a `PUSH_RECALL` setting, an icon control recalls the program its push
  action starts when that action, followed through `MAP` actions, is a
  `COMMAND` action whose `EXEC_STRING` is a program without arguments (for
  example `Dtstyle`, `Dticon`, `CkMixer`). This also covers controls installed
  from the Application Manager or added in `~/.dt/types`.
- ToolTalk actions and commands with arguments are left to the application,
  which shows its existing window itself: Mail (`dtmail`) for an open mailbox,
  Home and Applications (`dtfile`) for a view already open on that folder,
  Trash, the System Status tabs (`ck-status`) and Monitors (`dtstyle`).

| Launcher | Second click while its window is open |
| --- | --- |
| Mail, Calendar, Home, Text Editor, Printer, Style Manager, Applications, Information Manager, Trash, Notifications | Restores and raises the open window |
| Text Editor subpanel: Icon Editor | Restores and raises the open window |
| Printer subpanel: Print Manager | Restores and raises the open window |
| Style subpanel: Desktop Style, System Status, Power, Network, Bluetooth, Audio Mixer, Sound & MIDI | Restores and raises the open window (System Status switches to the clicked tab) |
| Text Editor subpanel: Terminal | Opens a new terminal window (by design) |
| Applications subpanel: Software & Updates | Opens a new update terminal or package tool (by design) |
| Quick Launch, Reload XDG Apps, Lock, Exit, On Item Help | Toggle, command or mode without an application window |

Known limitations on Wayland:

- Help Manager, Desktop Introduction and Front Panel Help open another help
  window. Help viewer windows report their dialog shell name
  (`helpWidget_popup`) as Wayland app ID instead of `dthelpview`, so the
  Front Panel cannot find them; on X11, Help Manager restores its window.
- Monitors (`dtstyle -display_dialog`) starts a second Style Manager, because
  each native Wayland client has its own X server and the Style Manager
  single-instance lock does not span processes.

To make a launcher open a new window on every click, add `PUSH_RECALL False`
to its control definition; to recall a client the Front Panel cannot infer,
add `PUSH_RECALL True` and `CLIENT_NAME` with the client's `WM_CLASS` name
(the Wayland app ID).

## XDG application indexing and `Super` Quick Launch (`WP-12`)

- **Automatic XDG `.desktop` discovery (`dtappintegrate --xdg`):** Both
  `CDE (Wayland)` (`Xsession.wayland` and `dtsession --wayland`) and classic
  `CDE (X11 / XLibre)` (`Xsession`) run `dtappintegrate --xdg` at session start
  and start a background `inotify` watcher (`dtappintegrate --xdg --watch`).
  Installed APT, Flatpak, Snap, `/usr/local/share/applications`, and
  `~/.local/share/applications` `.desktop` entries are indexed automatically
  into `~/.dt/types/ck-xdg-apps.dt`, `~/.dt/icons/`, and categorized Application
  Manager folders (`XDG_Internet`, `XDG_Graphics`, `XDG_AudioVideo`,
  `XDG_Office`, `XDG_Development`, `XDG_Games`, `XDG_System`, `XDG_Utilities`)
  without shadowing CDE's built-in `Desktop_Apps` group.
- **`Super` / `Super+Space` / `Alt+F2` Quick Launch (`ck-launch`):** Both
  `dtwm-wayland` and classic X11 `dtwm` (via passive `Super_L`/`Super_R` tap
  detection, `sys.dtwmrc` bindings, and `_NET_CLIENT_LIST` /
  `_NET_ACTIVE_WINDOW` root properties) toggle `ck-launch --toggle` for instant
  keyboard-driven fuzzy search across XDG applications, CDE actions, open
  windows (`zwlr_foreign_toplevel_manager_v1` on Wayland; `_NET_CLIENT_LIST` /
  `_NET_ACTIVE_WINDOW` on X11), `dtstyle` settings, and inline mathematical
  expressions.
- **Two-layer Front Panel registration & native `dtopen` helpers:** The default
  `/usr/dt/appconfig/types/C/dtwm.fp` shipped by `ck-core-cde` is strictly
  self-contained: every main-panel slot (Clock, Calendar, Home, Text Editor with
  Terminal/Calculator/Icon Editor, Mail, Switch with Lock/Busy/Exit, Printer,
  Desktop Style with *Monitors & Display*, Applications with *Reload XDG Apps*,
  Information/Help Manager, and Trash) invokes only binaries and actions shipped
  by `ck-core-cde`. When `ck-core-apps` is installed, its Layer 2 drop-in
  overlay (`/etc/dt/appconfig/types/C/ck-core-apps.fp` and `ck-core-apps.dt`)
  uses CDE's native `DELETE True` and additive `SUBPANEL`/`CONTROL` merging to
  replace *Printer* and *Information/Help* with *Web Browser* and *Audio Player*,
  enable the *Notifications* Switch lamp, and populate companion, multimedia,
  system, and application subpanels without modifying `/usr/dt`.
  CDE's `dtopen` helper chains (`dtopen_image`, `dtopen_pdf`, `dtopen_midi`,
  `dtopen_video`) and curated `Media_Tools` / `Graphics` / `Office` / `Internet`
  Application Manager groups prioritize native CK Core Motif viewers and players
  (`ck-view`, `ck-pdf`, `ck-midi`, `ck-video`, `ck-browser`) ahead of external
  toolkits.
