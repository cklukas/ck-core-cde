# Desktop Experience Assessment & Gap Analysis: Ubuntu GNOME (Latest) vs. CK Core CDE / Wayland

**Date:** November 2026, **status revised 2026-12-01**
**Compared Baselines:**
- **Reference Modern Linux Desktop:** **Ubuntu 26.04 LTS** (*Resolute Raccoon*, GNOME 50, Wayland-only session) & **Ubuntu 26.10** (*Stonking Stingray*, GNOME 51), including default Ubuntu extensions (*Ubuntu Dock*, *Tiling Assistant*, *Desktop Icons NG*) and core desktop apps (*Nautilus / Files*, *GNOME Settings*, *App Center*, *Papers*, *Loupe*).
- **CK Core CDE / Wayland Stack:** `ck-core-cde` + `ck-core-motif` (ABI 9) + `ck-core-fs-lib` + `ck-core-apps` on `master` / `main` (`WP-00` through `WP-24` delivered), running `dtwm-wayland` (`wlroots-0.19`) with rootless `Xwayland` or the classic X11 / XLibre `dtwm` session, `dtlogin`, `dtwm-panel`, modernized `dtfile` / `dtstyle`, and the 26-program `ck-core-apps` suite.

> **How to read this document.** Sections 1–3 originally described the gaps
> *before* `WP-12`–`WP-20`. They now describe the state after those work
> packages and the 2026-12-01 follow-ups, and they agree with the traceability
> table in section 4. "Delivered" means implemented and passing its automated
> acceptance gate. It does **not** mean verified on physical hardware; section
> 3.3 lists exactly what has been.

---

## 1. Executive Summary

### What Ubuntu GNOME (50 / 51) Optimizes For
Ubuntu's latest GNOME desktop is an opinionated, tightly integrated consumer and developer workstation shell. Out of the box, a new user gets:
1. **Zero-configuration hardware & laptop UX:** Multimedia/backlight keys with OSD popups, multi-touch trackpad gestures, PipeWire audio auto-switching (Bluetooth headsets, HDMI, USB microphones), Night Light, VRR/HDR, power profiles, and lid-close suspend.
2. **Search-first workflow:** Pressing `Super` opens an instant overview combining live workspace/window thumbnails with unified fuzzy search across installed apps, files, settings panels, calculator expressions, and system actions.
3. **Seamless desktop plumbing:** Automatic XDG `.desktop` app menus, *App Center* GUI package management, `GVFS` / `UDisks2` one-click USB/phone/SMB/SFTP mounting in *Files* (Nautilus), Polkit privilege prompts, automatic keyring unlock, XDG portals, and dark-mode sync across toolkits.

### Where CK Core CDE Stands Now
`WP-00`–`WP-11` built the Wayland compositor, session, login, portal, IME and
status-panel foundation. `WP-12`–`WP-20` closed the daily-driver gaps listed in
section 3, and `WP-21`–`WP-24` made Motif run natively on Wayland without
`Xwayland`. Every gap from the original catalog now has an implementation in
both `CDE (Wayland)` and `CDE (X11 / XLibre)`.

The 2026-12-01 follow-ups closed the last settings and integration items:
- a **Users** panel in `ck-admin` (accountsservice);
- **Qt** dark/light sync via `QT_QPA_PLATFORMTHEME`;
- the Motif screen-reader bridge turning on automatically when the system
  screen reader is enabled.

### What Is Still Different or Open
- **Not verified on hardware.** Almost all qualification ran headless in a Lima
  VM (section 3.3). Removable media, laptop keys and lid, touchpads, Bluetooth
  headsets, Wi-Fi onboarding, firmware updates and screen-reader speech still
  need a hands-on pass on real machines.
- **Deliberate design differences.** CDE uses the Front Panel and
  Application Manager rather than a dock and app grid. It uses server-side
  CDE frames rather than client-side headerbars. Software browsing is
  delegated to the distribution's store rather than to a CDE store.
- **Known remaining gaps:**
  - no drag-to-top tiling layout picker;
  - Qt 5 applications get native dialogs but no dark palette without `qt5ct`;
  - a screen reader enabled mid-session reaches Motif applications only
    after the next login or the Style Manager toggle.

---

## 2. High-Level Feature Comparison Matrix (current)

| Desktop Capability | Ubuntu 26.04 LTS / 26.10 (GNOME 50 / 51) | CK Core CDE (`master` + `ck-core-apps`) | Status |
| --- | --- | --- | --- |
| **Display Server & Framing** | Wayland-only Mutter (`Xwayland` on demand); client-side headerbars (CSD) | `dtwm-wayland` (`wlroots-0.19`) with optional rootless `Xwayland`, or X11 / XLibre `dtwm`; server-side 3D CDE bevel frames | **Parity** (different design) |
| **App Launching & Search** | *Ubuntu Dock* + `Super` *Activities* App Grid + instant global search | Front Panel + subpanels, XDG `.desktop` indexer feeding Application Manager, `Super` → `ck-launch` search (apps, windows, settings, math) | **Parity** (different design) |
| **Software Installation** | *Ubuntu App Center* + GUI *Software Updater* | `ck-pkg-install` on-demand installer, launch of the installed store (*App Center* / `gnome-software` / `synaptic`), pending-updates indicator in `ck-status` | **Near parity** (browsing delegated to the distribution store) |
| **Window Tiling & Overview** | Edge snap, *Tiling Assistant* layout picker, linked tile resize, `Super` live overview | Edge/corner snap, `Super+Arrow` tiling, linked split-tile resize, `Super` / `Super+Tab` live spatial overview, `Alt+Tab` | **Near parity** (no drag-to-top layout picker) |
| **File Manager Core** | *Nautilus*: tabs, live search, undo, file clipboard, archives | `dtfile`: tabs (`Ctrl+T`), async `Ctrl+F` search, `Ctrl+C/X/V`, `Ctrl+Z` undo, archives, reviewed folder synchronization (`--with-ck-core-fs`, enabled in Debian/RPM packages) | **Parity** |
| **Removable & Network Storage** | USB/LUKS, MTP phones, `smb://`, `sftp://` in the sidebar | `UDisks2` mount/unlock/eject, `GVFS` shares and MTP, *Connect to Server...* | **Parity** (not hardware-verified) |
| **File Associations (MIME)** | XDG MIME + `mimeapps.list` + *Open With...* | `dtopen` XDG MIME, *Open With...* in `dtfile`, `ck-admin` Default Applications | **Parity** |
| **Notifications & System Tray** | Notification drawer, DND, AppIndicator/SNI | `ck-status` notifications with action buttons, history, DND, `StatusNotifier` host, MPRIS media controls (live run 2026-12-02) | **Parity** |
| **Audio & Microphone** | PipeWire output/input picker, Bluetooth profiles, per-app volume | `ck-mixer` PipeWire/PulseAudio sinks, sources, mic level, per-app streams, Bluetooth profiles | **Parity** (not hardware-verified) |
| **Network & Bluetooth** | Inline Wi-Fi password, VPN, BlueZ pairing | `ck-status` inline Wi-Fi/VPN dialogs and `org.bluez.Agent1` pairing | **Near parity** (not hardware-verified) |
| **Display & Color** | Layout, fractional scale, VRR, HDR, Night Light, brightness | `dtstyle` Monitors, `100%`–`200%` scale, Night Light, VRR, HDR10 tone mapping, ICC profiles, backlight restore | **Parity** (HDR/V3D GPU path qualified on rpi4; displays not hardware-verified) |
| **Input & Laptop Touchpad** | Touchpad options, 3-finger swipes, media/Fn keys + OSD | `libinput` touchpad settings, 3-finger workspace swipes, `XF86*` / `Print` / `Super+L` with OSD | **Parity** (not hardware-verified) |
| **Power & Suspend** | Power profiles, idle suspend, lid policy | `ck-status` power profile, idle suspend and lid policies | **Parity** (not hardware-verified) |
| **Security & Desktop Daemons** | Polkit agent, keyring PAM unlock, portals | `ck-polkit-agent`, PAM keyring unlock, `xdg-desktop-portal-cde` | **Parity** |
| **Screenshots & Screencasts** | Region/window/screen capture, clipboard, screencast | `ck-grab` region/window/screen, clipboard PNG, MP4/WebM PipeWire recording | **Parity** |
| **Settings Panels** | Default apps, users, date/time, firmware, printers | `ck-admin` Default Applications, Date/Time & NTP, Firmware (fwupd), **Users** (2026-12-01); `dtprintinfo` driverless CUPS / IPP Everywhere | **Parity** |
| **Dark / Light Mode** | One switch for GTK4/libadwaita, Firefox, Qt, Electron | `cde-color-sync` → portal `color-scheme`, GSettings, GTK `settings.ini`, XSETTINGS; Qt via `QT_QPA_PLATFORMTHEME` (2026-12-01) | **Near parity** (Qt 5 palette needs `qt5ct`) |
| **Default Everyday Apps** | *Papers*, *Loupe*, *Text Editor*, *System Monitor*, *Calendar* | `ck-pdf`, `ck-view`, `dtpad` (tabs/autosave), actionable `ck-tasks`, `dtcm` `.ics`, `dtmail` OAuth2/JMAP/HTML | **Near parity** |
| **Accessibility (a11y)** | Orca (AT-SPI2), zoom, AccessX, reduced motion | AccessX, compositor / `ck-magnifier` zoom, Reduced Motion, Motif AT-SPI2 bridge (on by default, 2026-12-02) | **Near parity** (no recorded Orca speech run) |

---

## 3. Gap Status (replaces the original gap catalog)

### 3.1 Status by gap

"Verification" names the strongest evidence on record:
- **VM** means an automated headless acceptance run in the Lima VM
  `cde-ubuntu2604` (Ubuntu 26.04.1 arm64), recorded under `validation/`.
- **Dev VM** means a live run in the `ckdev` Lima VM (Debian 13 arm64) against
  the real system service, driven on `Xvfb` + X11 `dtwm` (2026-12-02).
- **Mock** means a unit test against a mocked D-Bus service.
- **Hardware** means a run on a physical machine.

| Gap | Original problem | Resolution | Status | Verification |
| --- | --- | --- | --- | --- |
| `GAP-LAUNCH-01` | Installed apps missing from launchers | XDG `.desktop` indexer (`dtappintegrate --xdg --watch`) feeding Application Manager | Delivered (`WP-12`) | VM |
| `GAP-LAUNCH-02` | No `Super` search | `ck-launch` on `Super` / `Alt+F2` | Delivered (`WP-12`) | VM |
| `GAP-LAUNCH-03` | No software center or update notifier | `ck-pkg-install`, store launch, `ck-status` updates indicator | Delivered (`WP-12`) | VM |
| `GAP-FILES-01` | USB, SD, LUKS media invisible | `dtfile` `UDisks2` mount, LUKS unlock, unmount, eject, power-off | Delivered (`WP-16`) | VM (no physical USB / LUKS / SD run) |
| `GAP-FILES-02` | No network shares | `GVFS` *Connect to Server...* (`smb`, `sftp`, `davs`, `nfs`), MTP/PTP | Delivered (`WP-16`) | VM (no physical phone run) |
| `GAP-FILES-03` | Legacy `dtopen` helpers | XDG MIME `dtopen`, *Open With...* | Delivered (`WP-12`) | VM |
| `GAP-FILES-04` | No tabs, search, file clipboard, undo | Tabs, `Ctrl+F`, `Ctrl+C/X/V`, `Ctrl+Z`, reviewed folder sync **Apply** | Delivered (`WP-17`) | VM |
| `GAP-FILES-05` | No archives, thumbnails, `FileManager1` | libarchive actions, thumbnails, live XDG Trash, `org.freedesktop.FileManager1` | Delivered (`WP-16`) | VM |
| `GAP-SHELL-01` | Media/Fn keys unbound, no OSD | `XF86*`, `Print`, `Super+L` bindings with OSD in both window managers | Delivered (`WP-13`) | VM (no physical laptop keyboard run) |
| `GAP-SHELL-02` | No touchpad settings or gestures | `libinput` touchpad options, 3-finger workspace swipes | Delivered (`WP-13`) | VM (no physical touchpad run) |
| `GAP-SHELL-03` | No keyboard tiling or overview | `Super+Arrow` tiling, linked split resize, live spatial overview | Delivered (`WP-18`); layout picker open | VM |
| `GAP-SHELL-04` | No region capture or recording | `ck-grab` region + clipboard, PipeWire MP4/WebM recording | Delivered (`WP-14`) | VM |
| `GAP-SYS-01` | ALSA-only mixer | `ck-mixer` PipeWire/PulseAudio routing, mic, Bluetooth profiles | Delivered (`WP-15`) | VM, Mock (no physical Bluetooth headset run) |
| `GAP-SYS-02` | No Polkit agent or keyring unlock | `ck-polkit-agent`, PAM keyring unlock | Delivered (`WP-14`) | VM, Mock |
| `GAP-SYS-03` | No Wi-Fi onboarding or Bluetooth pairing | `ck-status` inline Wi-Fi/VPN, `org.bluez.Agent1` | Delivered (`WP-15`) | VM, Mock (no physical radio run) |
| `GAP-SYS-04` | No Night Light, VRR/HDR, backlight, suspend policy | Night Light, VRR, HDR10, backlight restore, idle suspend, lid policy | Delivered (`WP-18`) | VM; HDR10 GPU shaders on rpi4 hardware |
| `GAP-SYS-05` | Toolkits ignore CDE dark mode | `cde-color-sync` portal/GSettings/GTK/XSETTINGS; Qt platform theme hook (2026-12-01) | Delivered (`WP-13`, 2026-12-01) | VM (GTK); sourced-hook test across `sh`/`ksh`/`dash`/`bash` (Qt); Dev VM (GTK 3 widget factory, fresh launch and live switch both ways; Qt 6.8 widgets with the hook-selected `gtk3` platform theme and Firefox ESR 153 chrome and `prefers-color-scheme`, live switch both ways and Firefox fresh launch in dark, 2026-12-02) |
| `GAP-SYS-06` | No printers, default apps, users, time, firmware panels | `dtprintinfo` driverless CUPS; `ck-admin` Default Applications, Date/Time & NTP, Firmware, Users (2026-12-01) | Delivered (`WP-18`, 2026-12-01) | VM, Mock; Users: Dev VM (real accountsservice as root, no Polkit prompt); printers: Dev VM (user-mode `cupsd` + `ippeveprinter`, no physical printer) |
| `GAP-APPS-01` | No PDF/image viewer; read-only task manager | `ck-pdf`, `ck-view`; `ck-tasks` `SIGTERM`/`SIGKILL`/renice and `systemd` Start/Stop/Restart | Delivered (`WP-19`) | VM, Mock; `ck-tasks`: Dev VM (real processes and `systemd`, as root for units) |
| `GAP-APPS-02` | Legacy PIM and editor | `dtpad` tabs/autosave, `dtcm` `.ics`, `dtmail` OAuth2/JMAP/HTML | Delivered (`WP-19` and later) | VM, Mock |
| `GAP-APPS-03` | No screen reader, magnifier, AccessX | AccessX, magnifier, Reduced Motion, AT-SPI2 bridge on by default, Style Manager opt-out, forced on with the screen reader (2026-12-02) | Delivered (`WP-20`, 2026-12-01) | VM (live `org.a11y.atspi` tree, no Orca speech); Dev VM (Style Manager toggle to login hook) |

### 3.2 Remaining work
- **Hardware pass** for every row marked "no physical ... run" (section 3.3).
- **Tiling layout picker** on drag to the top edge (GNOME 51 *Tiling Assistant*).
- **Qt 5 dark palette** without `qt5ct`.
- **Screen reader enabled mid-session after an opt-out**: with the Style
  Manager box unchecked, Motif applications already running do not join the
  accessibility tree until the next login or the Style Manager toggle.
- **`ck-status` em dashes** in the Overview text render as mojibake with
  Motif's default core font on a bare `Xvfb` display; not yet checked in a
  full CDE session with its font resources.

### 3.3 Verification on hardware
Recorded hardware evidence, all of it limited in scope:

| Machine | What ran | Evidence |
| --- | --- | --- |
| `rpi4` (Raspberry Pi 4, Broadcom V3D) | Bare-metal 3D GPU qualification of the `dtwm-wayland` GLES2 / HDR10 shader and DMA-BUF modifier path | `docs/baremetal-3d-gpu-qualification.json` (2026-11-27) |
| uConsole (Debian 13 arm64) | Clean X11 build, full `make check`, real desktop smoke session with Style Manager, File Manager, task switcher and open-window icons | Captures in `docs/desktop.md` and `docs/improvements/window-management.md` |

Everything else, including the whole `CDE (Wayland)` daily-driver set, ran
only in a Lima VM (`cde-ubuntu2604` or `ckdev`) or against mocked D-Bus
services. Before
these items are called hardware-verified, a run on a physical laptop and
desktop should cover:
- **Storage:** a USB stick, an SD card and a LUKS-encrypted stick (mount, unlock,
  eject), and an Android phone over MTP.
- **Laptop:** brightness, volume and mute keys with OSD, `Print`, `Super+L`; lid
  close with and without an external monitor; idle suspend; power profiles.
- **Touchpad:** tap-to-click, natural scrolling, two-finger click, three-finger
  workspace swipes.
- **Audio and radios:** switching to a Bluetooth headset (A2DP and HFP) and HDMI
  audio; microphone level; pairing a new Bluetooth device; joining a WPA2
  network with a password.
- **Displays:** Night Light, VRR and HDR on a capable monitor; mixed-DPI
  dual-monitor scaling.
- **Administration:** fwupd firmware listing on a machine with updatable
  devices; `ck-admin` **Users** changes as a non-root administrator through the
  `ck-polkit-agent` password prompt.
- **Accessibility:** Orca reading `dtstyle`, `dtfile` and `ck-tasks`.
- **Toolkits:** Qt 6 and Firefox switching with the CDE scheme on a real
  display (both passed in the `ckdev` VM on 2026-12-02).

---

## 4. Work-Package Mapping (`WP-12` – `WP-20`) & Dual Wayland + X11/XLibre Execution Policy

CK Core CDE's strength is that it is **fast, deterministic, C/Motif-native, low-memory, and visually cohesive**—closing these gaps should **not** imitate GNOME's UI paradigm, but rather wire modern Linux desktop plumbing into authentic CDE / Motif workflows.

### Standing Dual-Environment & Parallel Testing Rule
- **Shared Wayland + X11/XLibre Availability:** Every gap resolution in `WP-12`–`WP-20` is architected to work in **both `CDE (Wayland)` (`dtwm-wayland` + `dtsession --wayland`) and `CDE (X11 / XLibre)` (`dtwm` + `dtsession`)** wherever technically sensible. Motif UI, D-Bus/PipeWire/UDisks2/Polkit services, `dtfile`, `dtstyle`, and `ck-core-apps` code are shared across both sessions, with thin protocol backends only where Wayland (`wlroots` / Wayland protocols) and X11 (`Xlib` / `Xrandr` / `XInput2` / `XKB` / `Xss`) diverge.
- **Parallel Verification Gate:** Every WP (`WP-12`–`WP-20` in [`../wayland_work_plan.md`](../wayland_work_plan.md)) executes automated acceptance tests **in parallel** against **both** the headless `dtwm-wayland` + rootless `Xwayland` harness **and** the headless `Xvfb` + X11 `dtwm` / `dtsession` harness.

### Gap-to-Work-Package Traceability (`WP-12` – `WP-20`)

The last column records where the acceptance gate ran. None of these gates has
been repeated on physical hardware yet (section 3.3).

| WP | Status | Tier | Gaps Closed | Wayland Execution (`CDE (Wayland)`) | X11 Execution (`CDE (X11 / XLibre)`) | Acceptance run |
| --- | --- | --- | --- | --- | --- | --- |
| **`WP-12`** | **Delivered** | **P0** | `GAP-LAUNCH-01..03`, `GAP-FILES-03` | XDG `.desktop` indexer, `Super` → `ck-launch` (`zwlr_foreign_toplevel_manager_v1`), `dtopen` XDG MIME & *"Open With..."* | Identical `.desktop` indexer, `Super` → `ck-launch` (`_NET_CLIENT_LIST` / `sys.dtwmrc`), identical `dtopen` & *"Open With..."* | Lima VM |
| **`WP-13`** | **Delivered** | **P0** | `GAP-SHELL-01..02`, `GAP-SYS-05` | `dtwm-wayland` `XF86*`/`Print`/`Super+L` + OSD, `libinput` touchpad IPC & 3-finger swipes, `org.freedesktop.appearance` dark sync | X11 `dtwm` `XGrabKey` + OSD, `XInput2` (`libXi` `libinput *`) touchpad properties, portal + `XSETTINGS` dark sync | Lima VM |
| **`WP-14`** | **Delivered** | **P0/P1** | `GAP-SYS-02`, `GAP-SHELL-04` | `ck-polkit-agent` in `Xsession.wayland`, PAM keyring unlock, `ck-grab` `zwlr_layer_shell_v1` region + `wl_data_device` PNG copy | `ck-polkit-agent` in X11 `Xsession`, PAM keyring unlock, `ck-grab` `XGrabPointer` region + X11 `CLIPBOARD` PNG copy | Lima VM |
| **`WP-15`** | **Delivered** | **P1** | `GAP-SYS-01`, `GAP-SYS-03` | `ck-mixer` PipeWire/PulseAudio sinks/sources/mic/BT profiles; `ck-status` inline Wi-Fi/VPN & `org.bluez.Agent1` pairing | **100% shared** Motif + PipeWire/D-Bus clients running natively on X11 | Lima VM |
| **`WP-16`** | **Delivered** | **P1** | `GAP-FILES-01..02`, `GAP-FILES-05` | `dtfile` `UDisks2` USB/LUKS mount/eject, `GVFS` shares/MTP, archives, thumbnails, live XDG Trash & `FileManager1` | **100% shared** `dtfile` + D-Bus/FUSE integration running natively on X11 | Lima VM |
| **`WP-17`** | **Delivered** | **P1/P2** | `GAP-FILES-04` | `dtfile` tabs (`Ctrl+T`), async `Ctrl+F` search, `Ctrl+C/X/V` file clipboard (bridged to Wayland), `Ctrl+Z` undo & Folder Sync Apply | **100% shared** `dtfile` + `ck-core-fs-lib` + X11 `CLIPBOARD` (`x-special/gnome-copied-files`) | Lima VM |
| **`WP-18`** | **Delivered** | **P2** | `GAP-SYS-04`, `GAP-SYS-06`, `GAP-SHELL-03` | `wlr-gamma-control` Night Light, `wlr_output` VRR, `ext-idle-notify-v1` + `WLR_SWITCH_TYPE_LID` suspend, `Super+Arrow` tiling, CUPS/admin | `XRRSetCrtcGamma` Night Light, RandR VRR (where driver supports), `Xss`/`UPower` suspend, `dtwm` `Super+Arrow` tiling, shared CUPS/admin | Lima VM |
| **`WP-19`** | **Delivered** | **P1/P2** | `GAP-APPS-01..02` | Actionable `ck-tasks` (kill/renice/net/systemd), `ck-view` image viewer, `ck-pdf` viewer, `dtpad` tabs/autosave & `dtcm` `.ics` | **100% shared** Motif ABI 9 + CDE applications running natively on X11 | Lima VM |
| **`WP-20`** | **Delivered** | **P2** | `GAP-APPS-03` | `dtwm-wayland` `AccessX` filters, compositor zoom (`Super+Scroll`), Reduced Motion & `libXm.so.9` `org.a11y.atspi` bridge | XKB `XkbSetControls` `AccessX`, `ck-magnifier` XComposite zoom, Reduced Motion & **shared** `libXm.so.9` `org.a11y.atspi` bridge | Lima VM |

### Follow-ups after `WP-20` (2026-12-01)

| Item | Gap | Change | Verification |
| --- | --- | --- | --- |
| Users panel | `GAP-SYS-06` | `ck-admin` **Users** tab over `org.freedesktop.Accounts` with interactive Polkit, local libxcrypt password hashing and self-protection | `tests/ck_admin_test.c` against a mocked accountsservice; live in `ckdev` as root against the real accountsservice: add with password (yescrypt hash verified), Administrator and lock toggles, delete keeping and removing the home folder |
| Qt dark/light sync | `GAP-SYS-05` | `0070.dtdesktopenv` selects the Qt `gtk3` / `xdgdesktopportal` platform theme in both sessions | `check-desktop-env.py` (sourced hook across four shells); live in `ckdev` (2026-12-02): the hook picked `gtk3` from Debian's `qt6-gtk-platformtheme`, and a PyQt6 window followed `cde-color-sync` light → dark → light (palette `#faf9f8` ↔ `#323232`, `colorScheme` Dark/Light); Firefox ESR 153 followed the same switches in its chrome and `prefers-color-scheme` |
| Screen reader by default | `GAP-APPS-03` | `0070.dtdesktopenv` exports `XM_ACCESSIBILITY=1` by default and `0` only when Style Manager saved the box unchecked and no screen reader is on; `dtsession` applies the same default; the Style Manager box is checked by default (2026-12-02) | `check-desktop-env.py`; live in `ckdev`: checking the box and **Apply** wrote `atspi_bridge=1` and `*enableAccessibility: True`, and the installed hook then exported `XM_ACCESSIBILITY=1`; default-on live in `ckdev` (2026-12-02): with no saved settings the box opened checked and **Apply** saved `atspi_bridge=1`, the hook exported `1`; unchecking saved `atspi_bridge=0`, `*enableAccessibility: False`, and the hook exported `0` |
| GTK 3 dark scheme | `GAP-SYS-05` | `cde-color-sync` no longer publishes the missing `Adwaita-dark`; Adwaita uses `CDE-Adwaita-dark` / `CDE-Adwaita-light` wrapper themes unless `Adwaita-dark` is installed | `check-color-sync-theme.py` (13 cases); live in `ckdev`: `gtk3-widget-factory` started dark under the daemon and switched to light and back while running (before the fix it stayed light, then switched inverted). Firefox not run |
| Live action checks | `GAP-APPS-01`, `GAP-SYS-06`, notifications | No code change in CDE; three Apps defects found and fixed (ck-core-apps `07c4e60`): the black selected row in `ck-tasks` **Processes**, **Force Kill** defaulting to the destructive button, and `ck-status` dropping summary, body and actions for clients that marshal from introspection (`gdbus`) | Live in `ckdev` (2026-12-02): `ck-tasks` **Priority** set nice 10, **End Process** and **Force Kill** ended real processes, `Return` in **Force Kill** cancels, and **Start**/**Restart**/**Stop** drove a test `systemd` unit as root; `ck-status` showed a two-button toast and emitted `ActionInvoked(id, "open")` and `NotificationClosed(id, 2)`, and its **Prev**/**Play / Pause**/**Next** reached an MPRIS stub player; `dtprintinfo` listed an IPP Everywhere queue from a user-mode `cupsd` (no `lpstat` on `PATH`), showed a held job and cancelled it through libcups |
| `ck-tasks` Services details | `GAP-APPS-01` | No change in CDE; fixed in ck-core-apps `deeae5b`: **File path** names the unit file systemd loads (search path in precedence order, templates resolved), **Symlink path** the alias, mask or `*.wants` link, and **Order** numbers active services by activation time; the details pane no longer shrinks to its title or hides long values | `ck-tasks-test` (order across stop/start/restart; enabled, masked and template units in a fixture tree); live in `ckdev` (2026-12-03) against the real `systemd`: `lima-guestagent` (`/etc/systemd/system` unit file plus its `multi-user.target.wants` link), `ssh` (vendor unit plus its `multi-user.target.wants` link) and the `sshd` alias, with boot-order numbers in the list |
