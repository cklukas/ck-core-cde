---
title: File Manager improvements
description: Optional folder comparison, saved preferences, shelf, image previews and storage information in CDE File Manager.
---

# File Manager improvements

An optional native [folder comparison window](folder-comparison.md) opens from
**File → Synchronize Folders...** when CDE is built with `--with-ck-core-fs`
and installed ck-core-fs-lib 0.5 or newer. It provides paged comparison, metadata
assessment, byte/date filters, scoped matching-rule review and saved named
preferences. Apply remains compile-time disabled: operation choices preview a
plan, and mirror/two-way execution is not delivered.

The ordinary **Copy to...** and **Move to...** commands still perform file
operations through the existing helper. They are separate from the new window's
read-only Copy/Update plan modes. The [design and delivery status](file-operations-design.md)
documents the remaining execution and reconciliation requirements.

Folder-operation feedback distinguishes completed, partial, failed and cancelled
work. Cancellation or an explicit overwrite skip blocks deletion of a move's source.
Cancellation reports that it is settling, then leaves the final result visible;
only successful completion can close the progress window automatically.

File-copy transfers complete each input block even when the operating system
accepts only part of a write. Interrupted reads and writes are retried; a zero-byte
write is reported as an I/O error. The first transfer error is retained while
both descriptors are closed, and delayed close failures are reported before
the copy is accepted. The transfer regression injects these conditions into
the production copy routines and checks copied bytes and source preservation.
The regular-file fallback used directly by File Manager follows the same
completion rule: a failed destination close blocks source removal during a
cross-filesystem move, including when no error-dialog callback is installed.
Dropped or pasted buffers are written completely before success is sent to the
parent window. Invalid lengths, missing nonempty data, zero-progress writes and
delayed close failures report an error; an empty buffer creates an empty file.
New targets are created exclusively. An unexpected existing file or symbolic
link is rejected rather than overwritten; approved buffer replacement removes
the old target through the existing conflict workflow before creation.
For multi-file operations, a later successful item does not erase an earlier
transfer or preflight failure in the result returned to the parent window.
Dismissing a subsequent conflict dialog likewise retains an earlier failure.
A desktop drop whose source cannot be resolved reports that error and skips
that item instead of passing a missing source into the transfer routine.
Failed transfers attempt to remove their newly created incomplete destination;
cleanup failure can leave it in place. These legacy operations do not provide
crash recovery or transactional replacement.

An ignored copy error is tracked separately from successful completion.
Cross-filesystem moves retain their source if any file or recursive child was
not copied completely, even when the user chooses to ignore the error.

Recursive copy and delete operations allocate complete child paths instead of
appending names to fixed buffers. Cross-filesystem moves likewise check the
complete source parent. Directory iteration retries interruption and reports
other read and close errors. Symbolic-link copies grow their read buffer when
it fills, preserving the complete link target. The filesystem regression covers
deep fixture paths longer than 1024 bytes, directory errors and link growth.

Directory refresh also validates the complete worker message and bounds file
names, relative symbolic-link expansion, data types and action labels before
encoding them for the browser. An oversized or incomplete entry is rejected as
one failed refresh response, so it cannot install partial metadata or overwrite
a fixed buffer. If account lookup is temporarily unavailable, icon-position
storage uses the numeric user ID instead of dereferencing a missing account.
Refresh-time child paths and cached modified-subdirectory paths use the same
bounded join. Attribute view also bounds owner, group and symbolic-link display
text and shows a placeholder if an unusual timestamp cannot be converted,
rather than allowing account data or formatting failures to corrupt the row.
A disconnected background worker is removed from the refresh pool and both
pipe descriptors are closed before it can be replaced. A failed worker launch
releases the new pipes and leaves the request queued for a later refresh.
Copy, move and link dialogs compose their selected-object captions as Motif
strings, so a translated caption or long object name is not copied through a
fixed text buffer. Their destination and preview paths are joined with explicit
capacity checks; an oversized resolved path is rejected before an operation is
started instead of being truncated or copied past the target buffer.
The final host, parent directory and leaf split is also transactional. It uses
the source directory—not uninitialized destination storage—to decide how to
join a relative name, preserves the root parent for `/name`, and reports an
invalid or oversized target before file creation or transfer setup begins.
Workspace icons affected by a completed move follow the same bounded path
rules. Overlong or malformed refresh paths are ignored without changing the
completed file operation, parent-directory matching observes component
boundaries, and refreshed desktop metadata replaces its owned optional strings
without duplicate allocation or null-string copies.
Conflict review cancellation is a terminal non-success outcome: work completed
before cancellation remains in place, but the operation is not reported as
successfully complete. When several conflict rows fail while the worker drains
the batch, the first failure remains the operation result; later transfer,
rollback, cleanup or protocol failures cannot hide its original cause.
Background operation control messages are also written completely, with
interrupted and partial writes handled and a closed reader reported without a
fatal `SIGPIPE`. If the parent channel is lost before a modification notice,
the worker stops before changing that item; if final status cannot be
published, the worker exits unsuccessfully instead of claiming completion.

CK Core CDE develops File Manager as a visual workspace rather than only a
directory browser.

## Shelf and path interaction

The shelf keeps frequently used files and directories close to the current
view. Shelf items support opening, running, rearranging and file operations.
IconicPath entries expose the same popup interaction expected from other path
components.

The initial shelf frame uses a deterministic small-icon placeholder until the
dialog's saved view data is available. Applying the real view then rebuilds the
shelf at its selected icon size; startup never reads an uninitialized view.

### Places on the shelf

Next to Home and your own shelf items, the shelf offers the mounted file
systems you would browse to: the root file system, removable media under
`/media` and `/run/media/$USER`, mounts in your home folder, and shared or
network folders mounted elsewhere (for example `/mnt/data` or a VM share
under `/Volumes`). Operating-system mounts are not places and are no longer
offered: `/boot`, `/boot/efi`, `/efi`, `/snap/...`, `/var`, `/tmp`, `/usr`,
`/opt`, a separate `/home` partition, anything under `/run` other than
`/run/media`, paths containing a hidden (`.`) component, and a cloud-init
"cidata" seed volume. The fstab hints `x-gvfs-hide` and `x-gvfs-show` override
the rule for a single mount. Shelf slots an earlier version added for such
system mounts are removed when File Manager next reads the mount table.

Place names that do not fit their slot keep their beginning and end around an
ellipsis (`cde-way...9ad77`), and the slots are wide enough for about 14
characters of the label font. Pointing at a place shows its full path as a
tooltip.

### Toolbar

Browser windows have a toolbar directly under the menu bar, built on the
shared [toolbar component](toolbars.md). The Trash window has none. By
default it holds, as icons with tooltips:

**Back**, **Forward**, **Up**, **Home** | **New Folder** | **Cut**, **Copy**,
**Paste**, **Rename**, **Move to Trash** | **Icons** / **List** (one of the two
is pressed) and, at the right edge, **Search** and **Terminal**.

**View > Show Toolbar** hides and shows it in every File Manager window; the
window keeps its size. **View > Customize Toolbar...**, or a right-click on the
toolbar, opens the shared Customize Toolbar dialog; the right-click menu also
has **Show Labels**, which puts the label under every icon. These choices are
stored in `~/.dt/toolbars/dtfile.conf` (section `[browser]`), not in the
session or in **Save As Default Options**.

| Item | Does | Available when |
| --- | --- | --- |
| Back, Forward (`navBack`, `navForward`) | step through the tab's history (`Alt+Left`, `Alt+Right`) | there is a step |
| Up (`navUp`) | the folder that contains this one (`Alt+Up`) | not at `/` or at the restricted folder |
| Home (`navHome`) | your home folder (`Alt+Home`) | not already there; not in restricted mode |
| Location (`goLocation`) | the editable path field (`Ctrl+L`) | not in Application Manager or restricted views |
| New Tab (`newTab`) | this folder in a new tab (`Ctrl+T`) | fewer than 16 tabs |
| New Folder, New File (`newFolder`, `newFile`) | the New Folder / New File dialog | the folder is writable and that dialog is not open |
| Cut, Copy (`cut`, `copy`) | put the selection on the clipboard (`Ctrl+X`, `Ctrl+C`) | something is selected; Cut also needs a writable folder |
| Paste (`paste`) | paste into this folder (`Ctrl+V`) | the folder is writable |
| Rename (`rename`) | rename in place (`F2`) | one object is selected in a writable folder |
| Move to Trash (`moveToTrash`) | **Selected > Put in Trash**; `Ctrl+Z` undoes it | a selection in a writable folder and a usable Trash |
| Properties (`properties`) | **Selected > Change Permissions...** | one object is selected |
| Undo (`undo`) | undo the last copy, move, rename or trash (`Ctrl+Z`); the tooltip names it | the undo list is not empty |
| Select All (`selectAll`) | select every object (`Ctrl+/`) | the folder shows objects |
| Compress, Extract Here (`compress`, `extractHere`) | the **Selected** menu's archive commands | a selection; one archive for Extract Here |
| Icons, List (`viewIcons`, `viewList`) | switch between the last icon view and the attribute list, as **Set View Options** does | always |
| Show Hidden (`showHidden`) | show or hide hidden objects (`Ctrl+H`); pressed while they are shown | always |
| Refresh (`refresh`) | **View > Update** | always |
| Search (`search`) | the search bar of the window (`Ctrl+F`) | always |
| Terminal (`openTerminal`) | **File > Open Terminal** in this folder (`Shift+F4`) | not in restricted mode |
| Connect to Server (`connectServer`) | **File > Connect to Server...** | not in restricted mode |

Items that are only in the Customize dialog by default: Location, New Tab, New
File, Properties, Undo, Select All, Compress, Extract Here, Show Hidden,
Refresh and Connect to Server. Every item is also a menu command or a
shortcut. In restricted mode Home, Terminal and Connect to Server are not
offered.

The toolbar replaced the small Back/Forward/Up buttons that sat to the left of
the iconic path and the `<` / `>` buttons of the tab bar; the tab bar keeps its
**+** (new tab) button. Some shortcuts changed with it: **File > Open
Terminal** moved from `Ctrl+T` (which opens a tab) to `Shift+F4`, **View >
Show Hidden Objects** shows `Ctrl+H`, **File > Find...** no longer claims
`Ctrl+F` (the search bar has it), and **Selected > Cut** and **Copy** stay
available for several selected objects, as `Ctrl+X` and `Ctrl+C` always were.

The `Dtfile.toolbar.browser.*` resources (`defaultItems`, `showToolbar`,
`showLabels`, `iconSize`) set the defaults; the app-defaults file lists the
item ids.

### Navigation: Go menu, toolbar and the location field

The **Go** menu holds the navigation commands: **Back** (`Alt+Left`),
**Forward** (`Alt+Right`), **Up** (`Alt+Up`; `BackSpace` in the file area also
goes up), **Home** (`Alt+Home`) and **Location...** (`Ctrl+L`). The former
**File → Go Home**, **Go Up** and **Go To...** entries moved there; their widget
names (`goHome`, `goUp`, `changeTo`) are unchanged, so resources such as
`Dtfile*goMenu.goUp.acceleratorText` apply. Each window (and each tab) keeps
its own 64-entry history; going to a new folder after stepping back discards
the forward entries, as in a web browser. The toolbar's Back, Forward, Up and
Home buttons are greyed out when the step is not possible.

The folder path is shown once, as the iconic path. The text path line below
it is no longer shown by default: **Go → Location...** or `Ctrl+L` opens it as
an editable field with the current path, and it disappears again after `Enter`
changes folder or `Escape` cancels. The window keeps its size while the field
is shown. **View → Set View Options... → Current Folder** still shows the line
permanently; that setting is saved as `show_location_line`, so sessions saved
while the line was shown by default do not bring it back. Application Manager
and restricted views keep the classic **Go To** dialog.

The `..(go up)` entry is no longer shown as an object in the folder; set
`Dtfile*showGoUp: True` to restore it. Views without the iconic path, such as
Application Manager, keep the entry.

### Status line and read-only folders

The status line counts the objects a folder contains: `.` and `..` are never
items or hidden objects, and data types marked invisible are not counted. It
reads `5 Items`, `1 Item`, or `12 Items, 3 Hidden`, and adds
`(read-only folder)` when you can open the current folder but not change it.
Read-only folders such as those under `/usr/dt` use the ordinary folder icon;
the crossed-out icon that read as "broken" is no longer used. Folders you
cannot open (no read or search permission) keep the padlock icon; a folder that
is readable but not searchable now also counts as locked.

### Label fonts

Icon labels, shelf labels, desktop object labels and the filter dialog use the
desktop's proportional interface font: `Dtfile*iconLabelFont` if set,
otherwise the session's `*systemFont`, otherwise the label font list the
toolkit resolves for File Manager. The **By Attributes** list view keeps the
monospaced `*userFont`, because its permission, owner, size and date columns
are aligned with spaces.

## Richer views

- supported image files can render their own content as icons;
- extra-large presentation and additional Icon Editor zoom levels are
  available;
- icon and shelf layouts account for labels and center their content; and
- a Storage Size dialog reports detailed use for a selected object, counting
  apparent byte size across every regular filename while deduplicating physical
  disk blocks (`st_blocks * 512`) per unique `(st_dev, st_ino)` inode and
  reporting unique hardlinked inodes alongside their additional directory names
  (`Hardlinked files: N (M additional names)`).

Path input resolution (`_DtPathFromInput`) expands `$VAR` and `${VAR}`
environment references directly in process without invoking `/bin/sh`, and
parent-directory (`_DtPName`), path-join (`_DtBuildPath`) and symbolic-link
resolution (`_DtFollowLink`, `_DtResolveAppManPath`) enforce `MAXPATHLEN`
bounds and handle relative links without directory separators.

![File Manager Set View Options dialog showing Shelf, extra-large icons, image rendering and centered labels](../images/features/file-manager-options.png)

*File Manager exposes the new view controls together in Set View Options.*

File actions also accept filenames containing quotes and backslashes.

## XDG MIME associations, `dtopen`, and *Open With...* (`WP-12`)

- **Interactive *Open With...* dialog (`OpenWith.c`):** Selecting one or more
  files and choosing **Selected → Open With...** or right-clicking a file and
  choosing **Open With...** detects the target file's MIME type (magic-header
  inspection plus extension/XDG lookup), ranks compatible XDG `.desktop`
  handlers ahead of general applications, previews or edits the expanded command
  line, and optionally persists the user's choice to
  `~/.config/mimeapps.list` (`[Default Applications]` and
  `[Added Associations]`).
- **Modernized `dtopen` and datatypes:** `dtopen` (`dtopen_image`, `dtopen_pdf`,
  `dtopen_ps`, `dtopen_video`, `dtopen_audio`, `dtopen_office`, `dtopen_any`)
  consults `dtappintegrate-xdg --open-mime` (`~/.config/mimeapps.list`) first,
  then modern Linux viewers (`papers`, `evince`, `okular`, `loupe`, `eog`,
  `mpv`, `vlc`, `libreoffice`, `ck-browser`), and finally `xdg-open`. Built-in
  CDE datatypes (`datatypes.dt`) include `WEBP`, `SVG`, `VIDEO_MODERN` (`.mp4`,
  `.mkv`, `.webm`), `AUDIO_MODERN` (`.mp3`, `.flac`, `.ogg`, `.opus`, `.m4a`),
  and `OFFICE_DOC` (`.odt`, `.ods`, `.odp`, `.docx`, `.xlsx`, `.pptx`).

## Removable media (`UDisks2`), network shares (`GVFS`), built-in archives, shared thumbnails, live XDG Trash, and `FileManager1` (`WP-16`)

`dtfile` shares a unified removable-device, network-mount, archive, thumbnail,
trash, and session D-Bus layer across both `CDE (Wayland)` and `CDE (X11 /
XLibre)`:

- **Removable USB/SD & encrypted LUKS volumes (`Devices.c`):** Subscribes to
  `org.freedesktop.UDisks2` (`ObjectManager` + live `InterfacesAdded`,
  `InterfacesRemoved`, and `PropertiesChanged` signals), dynamically surfacing
  hotplugged USB/SD/MMC drives and encrypted `crypto_LUKS` volumes in `dtfile`'s
  Shelf, **File → Connected Mounts & Devices...**, **File → Go To...**
  (*Connected Mounts & Shares* tab), and **View → Mounts & Devices...**.
  Activating a locked LUKS volume opens a Motif passphrase dialog
  (`Encrypted.Unlock` followed by `Filesystem.Mount`, zeroing passphrase buffers
  immediately after marshalling), and right-clicking or using *Connected Mounts &
  Devices...* supports **Unmount** and safe **Eject / Power Off Drive**
  (`Filesystem.Unmount`, `Encrypted.Lock`, `Drive.Eject`, and `Drive.PowerOff`).
- **Network shares (`smb://`, `sftp://`, `davs://`, `webdavs://`, `nfs://`), SSH config remotes, user-space `sshfs` fallback & MTP/PTP mobile devices (`GVFS`):**
  **File → Connect to Server...** mounts `smb://`, `sftp://`, `davs://`,
  `webdavs://` (normalized automatically to `davs://`), and `nfs://` shares via
  `gio mount` (`fork`/`execvp`, never `/bin/sh`), and falls back automatically to
  user-space `sshfs` under `~/.dt/mounts` (`0700`, with one-click `fusermount3 -u`
  disconnect) when `gvfsd` / `gio` is unavailable or `DTFILE_PREFER_SSHFS=1` is set.
  Selecting **SSH / SFTP (`sftp://`)** parses `~/.ssh/config` (including `Include`
  directives and `/etc/ssh/ssh_config`, skipping wildcard patterns) and presents
  a **Configured SSH Remotes (`~/.ssh/config`)** list so known aliases populate
  the host, username, and `sftp://` URI (preserving OpenSSH `HostName`, `Port`,
  `IdentityFile`, and `ProxyJump` settings). During connection attempts, a
  dedicated **Connecting to Remote Server** progress dialog displays a 3D CDE
  progress bar, elapsed timer, and **Cancel** button (`SIGTERM`), and failed
  connections post a modal **Connect to Server Error** dialog with the attempted
  URI and `gio mount` diagnostics. `/run/user/$UID/gvfs` is watched via
  `inotify` so remote shares and hotplugged MTP/PTP phones appear automatically
  with one-click **Disconnect / Unmount** (`gio mount -u`).
- **Tabbed *Go To...* navigation (`ChangeDir.c`, `XmTabStack`):** **File → Go
  To...** provides a two-tab Motif `XmTabStack` (**Folder History** and
  **Connected Mounts & Shares**), allowing users to browse visited folders or
  immediately inspect, mount/unlock, disconnect, or open any connected GVFS
  share, MTP phone, removable/LUKS volume, or local filesystem.
- **Built-in archive actions & Zip-Slip defense (`Archive.c`):** **Selected**
  and right-click object popup menus provide **Extract Here**, **Extract To...**,
  and **Compress...** supporting `.zip`, `.tar.gz`/`.tgz`, `.tar.xz`/`.txz`,
  `.tar.zst`/`.tzst`, `.tar.bz2`, `.tar`, and `.7z` via `libarchive` (preserving
  UTF-8 filenames via thread-scoped `C.UTF-8` `uselocale()`). Extraction
  validates every archive entry in a preflight pass—rejecting absolute paths,
  `..` traversal, NUL/control bytes, device/FIFO special nodes, and symlink or
  hardlink target escapes—and materializes entries into a sibling staging
  directory strictly via descriptor-relative `openat`/`mkdirat`/`symlinkat`/
  `linkat` with `O_NOFOLLOW`.
- **Shared FreeDesktop thumbnails (`Thumbnails.c`):** When `renderImageIcons` is
  enabled (`Dtfile*renderImageIcons: True`), `dtfile` resolves cached PNG
  previews from `$XDG_CACHE_HOME/thumbnails/{large,normal}/<md5(URI)>.png`
  (checking both GLib `g_filename_to_uri` and strict RFC-3986 `file://` URI
  encodings and validating `Thumb::MTime` / mtime freshness) for PDFs, videos,
  SVGs, WebP, and office documents, alongside direct `.png` previews loaded via
  `libXm.so.9`.
- **Live bidirectional XDG Trash & per-mount `.Trash-$UID` (`XdgTrashSync.c`):**
  Watches `$XDG_DATA_HOME/Trash/{files,info}`, `~/.dt/Trash`, and active
  `<mount>/.Trash-$UID/{files,info}` directories via `inotify`, synchronizing
  items trashed or restored by external GTK/Qt/CLI applications live and
  non-destructively in both directions while trashing files on external USB/SD
  mounts in `O(1)` on the same filesystem (`<mount>/.Trash-$UID`).
- **`org.freedesktop.FileManager1` D-Bus service (`FileManagerService.c`):**
  Registers `org.freedesktop.FileManager1` on `/org/freedesktop/FileManager1`
  (with `/usr/share/dbus-1/services/org.freedesktop.FileManager1.service`
  auto-activation), implementing `ShowFolders`, `ShowItems` (raising/activating
  the target `dtfile` window and highlighting the requested files),
  `ShowItemProperties` (opening CDE's Permissions/Properties dialog), and
  `Hostname`.

## Browser ergonomics: tabs, live search, file clipboard, and session undo (`WP-17`)

`dtfile` supports everyday keyboard- and pointer-driven browser ergonomics across
both `CDE (Wayland)` and `CDE (X11 / XLibre)` while preserving classic single-tab
appearance when only one tab is open:

- **Multi-tab browsing & navigation shortcuts (`BrowserErgonomics.c`):** Press
  `Ctrl+T` (**File → New Tab**), middle-click (`Button2` click without drag) a
  folder icon, or choose **Open in New Tab** from a folder's right-click menu to
  open up to 16 tabs per window. The tab strip appears automatically whenever two
  or more tabs are open, providing active-tab highlighting, per-tab `x` close
  buttons, and a `+` new-tab button (Back and Forward are on the toolbar). Cycle tabs
  with `Ctrl+Tab` / `Ctrl+Page_Down` and `Ctrl+Shift+Tab` / `Ctrl+Page_Up`, close
  the active tab with `Ctrl+W` (**File → Close Tab**), step through each tab's
  64-entry navigation history with `Alt+Left` / `Button8` and `Alt+Right` /
  `Button9`, ascend to the parent folder with `Alt+Up`, start inline fast-rename
  with `F2`, and toggle dot-files with `Ctrl+H`.
- **Asynchronous in-window search (`Ctrl+F`) & classic *File → Find...* (`Find.c`) backed by `ck-core-fs-lib`:**
  Press `Ctrl+F` (**File → Search in Window...**) to open the collapsible two-row
  search bar without leaving the active window, or open **File → Find...** for the
  classic multi-window Find dialog. When built with `--with-ck-core-fs`, both search
  surfaces run on `ck-core-fs-lib`'s cancellable `ckfes_*` worker (`ck_fs_search.h`)
  without invoking `/bin/sh`, `find`, or `grep`, filtering
  by filename substring or glob (`*`, `?`), regular-file text content
  (skipping NUL-containing binary files), optional subfolder recursion and case
  matching, minimum/maximum byte sizes (`K`/`M`/`G` suffixes supported), and
  `YYYY-MM-DD` modified-date bounds. Matches stream live into the results list
  with **Open**, **Open in New Tab**, **Reveal in Folder** (navigating to the
  matched entry's parent folder and scrolling/selecting the icon), **Stop**, and
  `Escape` dismissal.
- **Cross-toolkit file clipboard (`Ctrl+C` / `Ctrl+X` / `Ctrl+V`):** **Selected →
  Cut / Copy / Paste** and `Ctrl+X` / `Ctrl+C` / `Ctrl+V` (outside text fields)
  publish and consume `x-special/gnome-copied-files`, `text/uri-list` (RFC-3986
  `file://` URIs), and `UTF8_STRING` paths on `CLIPBOARD`, interoperating between
  `dtfile` windows and native Wayland (`wl_data_device` /
  `zwlr_data_control_v1`) or X11 GTK/Qt peers. Pasting copied items into their
  source directory creates non-destructive `<stem> (copy)<ext>` duplicates.
- **Bounded per-session undo journal (`Ctrl+Z`):** **Selected → Undo** (`Ctrl+Z`)
  maintains a 64-entry per-session undo stack reversing **Rename**, **Move**,
  **Copy** (moving newly created copies into XDG Trash rather than unlinking
  permanently), and **Put in Trash** (restoring items and removing companion
  `.trashinfo` records).
- **Wayland/Xdnd folder and Shelf drag-and-drop safety (`File.c`, `FileMgr.c`,
  `DndDrag.c`):** Dragging folder or file icons onto Shelf slots (either to pin
  a shortcut into an empty Shelf slot or move/copy into a pinned directory) or
  reordering Shelf slots on Wayland and X11 resolves `XtDisplayOfObject` cleanly
  on `DtIconGadget` drag initiators, uses 64-bit-safe `Window` outputs in
  `XGetGeometry`, answers eager compositor `XdndSelection` `TARGETS` probes with
  exact 64-bit `Atom` element counts without prematurely consuming one-shot
  `DtCR_DND_CONVERT_DATA` state, and queries `XtGetSelectionRequest` against the
  owning shell and active selection atom.

The [desktop gallery](../desktop.md#file-manager) shows File Manager browsing
the staged CDE installation.
