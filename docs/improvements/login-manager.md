---
title: Login manager
description: How dtlogin handles XDMCP requests, authorization data, signals and privileges.
---

# Login manager

`dtlogin` runs as `root`. It starts X servers, shows the login screen and starts
the user's session, and it can answer XDMCP requests from the network. It
validates what it receives, creates its files with care and gives up
privileges only when that really worked.

## XDMCP

- A `Request` that offers only loopback addresses, or addresses that are
  malformed, is declined. The selection of the connection type no longer returns
  an index past its arrays.
- Addresses shorter than the family requires are not read beyond their length.
- A `Request` names the address of the display, and the manager connects to
  that address after `Manage`. The manager now selects only the offered address
  that the request comes from (a request from the host itself may name any
  address of the host), so a display cannot make the manager open the login
  screen on another host; a request that does not offer its own address is
  declined.
- The reverse lookup of a client's address, which the `Xaccess` patterns and the
  display name need, is made by a child process with a two second limit and kept
  for a minute (also when it found nothing). The manager used to wait for the
  resolver in its main loop.
- `XDM-AUTHORIZATION-1` is only accepted after its handshake; a request for it
  without one is declined. Authorization data is zeroed when a request is
  repeated, so it is neither used uninitialized nor leaked.
- The `Willing` status text is read from a pipe, not from a temporary file named
  by `tmpnam`, and a command that prints nothing leaves the status empty instead
  of a stale command line.
- A chooser connection that sends nothing is closed after a timeout instead of
  blocking the display manager.

## Configuration files

- The `Xaccess` file: a word longer than the 255 characters the reader has room
  for is cut off and reported, where it used to be written over the neighbouring
  data. A display that does not resolve costs its own entry only; before, the
  rest of the file was not read. The wildcard matcher of display patterns takes
  time in proportion to the lengths of the pattern and the name (a pattern of
  `*a*a*a…` used to take exponential time), and a pattern that ends in a
  backslash no longer reads beyond its end. An allocation failure stops the
  reader instead of dereferencing a null pointer, and an entry that offers a
  chooser is no longer read after it was freed.
- The address of the local host is looked up once and kept. It used to be looked
  up and leaked on every use, and a host name that does not resolve ended the
  login manager with a null pointer dereference; now it matches no address.
- The `Xservers` file: `local_uid` at the end of a line, a display that is
  listed again with a class after it was listed without, a very long host
  name for the `*` display and a failed allocation are handled instead of
  dereferencing a null pointer or writing past a buffer.
- The search for a configuration file looks for a regular file that can be
  read instead of opening it, so a pipe in the search path cannot block the
  manager, and an allocation failure ends the search.
- The language in a resource file name is expanded without reading past the end
  of a name that ends in `%`, and a failed allocation is passed on. The
  directories of the alternate desktops are read with a list that is checked
  while it grows, the number of alternate desktops the resource files can add
  is limited to 100, and the resource value that says whether a file adds one
  is no longer modified in the database while it is read.
- The servers file is read line by line: a line that does not fit the buffer is
  ignored as a whole instead of being parsed in pieces, a line that starts with
  a NUL byte is skipped instead of reading before the buffer, and a configured
  name that leads to no file or command is reported instead of dereferenced.
  The resource database the login screen loads for a display replaces the one
  loaded before and releases it, and a missing configuration file name no
  longer reaches the X library as a null pointer.
- A configuration resource whose value has not changed is recognised as
  such when the configuration is read again: the size that the X resource
  database reports counts the terminating NUL and was compared with the length
  of the string, so every string resource was freed and copied on every
  rescan.
- A failed allocation of the program name ends the login manager with its
  message instead of crashing, and a failed allocation of the argument list
  keeps the resources that are loaded.

## Displays

- A `Manage` request replaces the session of a display of the same name only
  when it comes from the same host. A display of the configuration file, or one
  that another host manages, is not ended by a request that names it; the
  request is answered with a failure.
- A `Manage` request that runs out of memory takes its display out of the
  display list before it is freed; the list kept a pointer to freed memory.
  Display records that failed to be created no longer keep the shared page
  they mapped, and a removed display releases the authorization names, search
  paths and name lengths it held.

## Chooser

The chooser lets a display that sent an indirect query pick the host that
manages it. The chooser program runs on the manager's host and reports the
choice back to the manager.

- The manager listens for the report on a Unix domain socket in the
  authorization directory (`dtlogin-chooser-<pid>`, mode `0600`) and passes its
  path to the chooser in `-xdmaddress`. It used to listen on a TCP port that was
  open on every interface, so any process and any host could answer for a
  chooser. The socket is not inherited by the sessions the manager starts and
  is removed when the manager stops.
- A report is accepted only for a client whose display was started with a
  chooser. Reports for other clients are dropped, and the host a client chose
  is kept for the 15 seconds in which its display sends the next query. Before,
  a report was dropped in every case, so the chosen host was never used.
- The list of clients that sent an indirect query is limited to 256 entries and
  an entry that is not followed up is dropped after ten minutes, so datagrams
  with forged source addresses cannot make the manager grow without limit.
- A chooser report that names a client address of any length no longer
  overflows the buffer of the debug log.

## Authorization data

- Authorization cookies come from `/dev/urandom` and nothing else. If the random
  source cannot be read, no cookie is generated.
- Authorization and backup files are created with `mkstemp` and `O_EXCL`, in
  sized buffers, and the lock files are removed only by the process that holds
  them. A missing `HOME` no longer unlocks a lock that was never taken.

## Sessions and signals

- The signal handlers for shutdown, rescan and child exit set flags; the main
  loop acts on them. A shutdown request waits for the X server that is starting
  (up to five seconds) before it is carried out.
- The resource loader runs the configured `xrdb` command without a shell. The
  display name comes from the network for XDMCP displays, so it is passed as an
  argument. The configured command is split into words as before; shell
  syntax in it is no longer interpreted.
- If the X server or session process cannot change its user, group or
  supplementary groups, that process stops instead of running with the display
  manager's privileges.
- The length of a message sent to the greeter is checked before it is copied.
- The greeter reads a request of the manager completely: the length in its
  header must fit the buffer, the whole message is read however the pipe
  delivers it, strings are made to end inside it, and the offsets of the strings
  of a message or a challenge must lie inside the message. A request that
  does not meet this is ignored. The greeter used a length from the sender to
  read into a 512 byte buffer and took the first, possibly partial, read for the
  whole message.

### The process of a display

The manager sends `SIGHUP` to the process of every display when it rescans its
configuration and `SIGTERM` when a display is stopped, and the X server sends
`SIGUSR1` to it when it is ready. These handlers called the debug log, ended
the display and jumped out of whatever the process was doing (a read from the
greeter, `wait`, the PAM conversation, `malloc`).

- The handlers of `SIGTERM`, `SIGHUP`, `SIGALRM` and `SIGUSR1` in this process
  only leave a note. The waits look at the notes with the signals blocked and
  sleep with the previous mask (`pselect`, `sigsuspend`), so a signal that
  arrives just before a wait is not lost, and a signal ends the wait it arrives
  in.
- The wait for the greeter's answer, for the end of the greeter, for the end of
  the user's session (with the periodic ping of the X server), for a process
  group that is being stopped and for the X server's `SIGUSR1` are such waits.
  A request to stop or restart the display ends the greeter and the process
  from the code that was waiting; it no longer runs from the handler.
- The startup and setup scripts of a display are stopped, with their process
  group, when the display is asked to stop; they used to be waited for to their
  end. The reset script, which cleans up after a session, is always run to its
  end.
- The calls that wait for the X server no longer use a timer signal and a
  jump. Opening the display and the reset of the server (which kills the
  clients of a display) run in a thread with a time limit (`openTimeout`, 30
  seconds); when the server does not answer the display is given up and the
  thread is left behind. The ping of an XDMCP display looks at the connection
  without waiting (closed or hung up, not writable) instead of waiting for an
  answer under a timer. The scan of the locale directory checks a deadline
  between entries (`langListTimeout`) and the sort array of the language list
  can no longer be overrun by a directory with more than 500 locales. The
  processes of the manager keep their own `SIGALRM` handler and timer while these
  calls run.
- A wait for a child that has no such child ended in an endless loop of failed
  `wait` calls; it now ends. A process group that was asked to stop is waited
  for even when the request to stop is already pending.

## Authentication through PAM

On a system with PAM, `dtlogin` checks passwords with the helper of `libDtSvc`
(`DtUtil2/SvcPam.c`, which also starts the session and sets the credentials).

- The account is checked as well as the password. `pam_acct_mgmt` runs after a
  successful `pam_authenticate`, so an expired or locked account and a refusal
  by `pam_nologin` stop the login; the `account` entries of the `dtlogin`
  service were never consulted before. A password that has to be changed is
  reported as such and the greeter changes it (see below); it does not log the
  user in.
- Every authentication starts from a new handle. A handle kept the user of an
  earlier attempt, so after a failed attempt for one user the next attempt, for
  another one, checked the password against the first; the helper also read an
  uninitialized status when it was given a handle without a service name. A
  refused login ends its handle.
- The conversation reads the messages as the array of pointers that PAM passes
  (it stepped through them as an array of structs), answers the hidden prompt
  with the password, and fails a visible question (a user name) or a prompt
  when it has no password, instead of answering with nothing. The password is on
  loan to the conversation for the one call; the pointer stayed in a static
  afterwards. What a failed conversation allocated is freed.

## Tests

`programs/dtlogin/tests` holds regression tests for the XDMCP handlers,
authorization data and the signal and process handling. They cut the production
functions out of the sources, wrap them with stubs and failure injection and run
under AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
make -C programs/dtlogin check
```

`tests/check-config.py` runs the production readers of the `Xaccess` and
`Xservers` files, the search path, the language expansion and the alternate
desktop loader with lines and allocation failures they must handle.

`tests/check-displays.py` runs the display list and the `Manage` handler with
failing allocations and rival peers (an XDMCP display of the same host, of
another host and of the configuration file).

`tests/check-password.py` runs the greeter dialogue of an expired password: the
questions the manager sends for a stack that asks for the current password, the
new password and its repetition, a message of a module, a user who gives up, a
greeter that ends, damaged answers and questions longer than a message can hold.
`lib/DtSvc/tests/check-svc-pam.py` has the scenarios of the helper (the questions
reach the caller's conversation, the conversation of the login is set again, the
handle is ended, the setup fails).

`tests/check-session-signals.py` runs the waits of the display process
(`AskGreeter`, `AbortClient`, the wait for a child and the pause for the X server)
with real signals, pipes and child processes: a handler that does anything but
leave a note, a request that arrives before a wait, a child that ignores
`SIGTERM`, a server that is ready early, late or never.

`tests/check-xdmcp.py` also runs the selection of the address a request names and the
bounded lookup (a resolver that does not answer, and the cache).

`tests/check-x-timeouts.py` runs the bounded call, opening the display and the reset
with an X library that does not answer, the ping's look at the connection and the
locale scan against a fast clock.

`tests/check-greeter-request.py` reads requests through the greeter's reader from
pipes: whole, delivered a byte at a time, too long, shorter than the header,
cut short and with an unterminated string.

`tests/check-chooser.py` runs the chooser socket, the choices and the client list
with a real Unix socket: the file and its mode, the argument that names it, a
report with and without a chooser, a 255 byte client address, the limit on the
list and the expiry.

`lib/DtSvc/tests/check-svc-pam.py` compiles the PAM helper against a stand-in for
the PAM library: a right and a wrong password, an account that may not log in, a
password that has to be changed, a second attempt for another user, the session
calls on the handle of the login, setup failures, a conversation with several
prompts, with a visible question and without a password, and failing
allocations.

Run against the code from before these changes, the same test files fail 26 of
their 28 scenarios; the other two check results that did not change.

## Expired passwords

When the account check finds that the password has expired, the greeter shows
its expired-password message. OK sets the new password in the login screen;
Cancel returns to the login screen.

- The questions of the PAM stack are put to the user in the greeter. `libDtSvc`
  runs `pam_chauthtok` (`PAM_CHANGE_EXPIRED_AUTHTOK`) on the handle of the
  authentication with a conversation of `dtlogin`: a hidden prompt (the
  current password, the new password and its repetition, as the stack asks
  for them) becomes a challenge of the login screen, a visible prompt a
  challenge with an echoing field, and a message of a module (`Changing password
  for ...`, the reason a new password was refused) a message box. A module
  that refuses the new password and asks again is answered again; the user
  can give up with Start Over. What is typed is not kept in the buffers of the
  conversation after it has been passed on.
- When the password has been changed the login screen says so and asks for
  the user name again, so the user logs in with the new password; when it was
  not, the screen says that too. The PAM handle of the change is ended either
  way and the login that follows is a new transaction.
- Before, choosing OK ended the greeter with a status that the greeter itself
  replaced by the one of a normal login whenever no session had been chosen
  in the menu: the user with the expired password was logged in without being
  asked for a new one. The terminal that `dtlogin` was supposed to start for
  `passwd` also depended on an `xterm` at a fixed path. The terminal and the
  exit status are gone, and a user whose password has expired is not logged in
  until it has been changed.
- The shipped PAM stack (`config/dtlogin.src`) has a password section that
  uses `pam_unix` (it denied every change with `pam_deny` before). A site that
  changes passwords with another module, or with a quality check, lists it
  there. A build that does not use the PAM helper of `libDtSvc` reports that
  the password was not changed.
- Two messages were added to the catalog (`Your password has been changed.`
  and `Your password was not changed.`, set 2, numbers 17 and 18).

## Greeter exit and the PAM stack

- The greeter no longer crashes with `SIGSEGV` when it exits after a login. It
  closed its message catalog whether or not one had been opened, and closing a
  null or failed handle ends the process in the C library; `dtlogin` logged
  "signal = 11" after every successful login. The catalog is closed only when
  it was opened and is not used afterwards.
- The shipped PAM stack (`config/dtlogin.src`) lists `pam_lastlog` as an
  optional session module with the `-` prefix, so a system that does not ship
  the module no longer logs an error for every login.

`tests/check-greeter-catalog.py` runs the catalog functions of the greeter with
stand-ins that abort on an invalid handle, in each state the greeter can be in
at exit; the code from before the change fails all four scenarios.

## High-DPI PNG login logo and color-depth fallbacks

- `dtgreet` and `dtchooser` now default `Dtlogin*logo*bitmapFile` to `Dtlogo3`
  while keeping the classic `Dtlogo.pm` installed alongside it for sites that
  explicitly configure `Dtlogin*logo*bitmapFile: Dtlogo`.
- `cde/programs/icons/` installs `Dtlogo3.png` (956×956 24-bit TrueColor PNG,
  4× the classic 239×239 login logo) together with 239×239 reduced-color
  variants for constrained displays: `Dtlogo3.pm` (128-color XPM for 8-bit
  `PseudoColor` / `StaticColor`), `Dtlogo3.16.pm` (16-color XPM for 4-bit or
  tight colormaps), `Dtlogo3.gray.pm` (16-level grayscale XPM for `GrayScale`
  / `StaticGray`), and `Dtlogo3.bm` (1-bit monochrome XBM).
- `dtlogin`'s default `pmSearchPath` (`DEF_PM_PATH`) includes `%B%M.png` ahead
  of `.pm`, and `vglogo.c` (`SetLogoImage()`) classifies the active X11 visual
  class, depth, and colormap cell count so 16/24/32-bit `TrueColor` /
  `DirectColor` displays decode `Dtlogo3.png` through CK Core Motif's PNG
  loader and smoothly area-downsample it to the display's exact DPI target
  (239×239 at 96 DPI, 478×478 at 192 DPI, 717×717 at 288 DPI, 956×956 at
  384 DPI), while lower-color or monochrome visuals automatically step down
  through the XPM/XBM variants without colormap exhaustion.
- `dtgreet` and `dtchooser` now use scalable Xft render tables (`FONT_IS_XFT`,
  `sans-serif` / `monospace`) by default across `Xresources.src`, `Dtlogin.src`,
  and `vgutil.c`'s built-in fallback database—matching `dtsession`'s
  `sys.resources`—so CK Core Motif automatically scales login and chooser fonts
  with `Xft.dpi` and live display-scale changes instead of forcing legacy
  core-X11 bitmap XLFD overrides. Explicit custom user overrides in
  `Dtlogin*labelFont`, `Dtlogin*textFont`, `Dtlogin*greeting.fontList`, or
  `*renderTable` remain supported; on `< 16`-bit / `PseudoColor` visuals,
  `vgutil.c` automatically falls back to core-X11 Helvetica/Courier bitmap
  fonts so text stays legible without XRender colormap artifacts.
- All greeter and chooser layout metrics (`FromMM()`, `ScalePx()`, logical
  resolution tiers, frame/button/text shadows and highlights, margins, offsets,
  and button spacing/centering in `LayoutCB()`) scale proportionally with
  `XmGetWidgetScale()`, and `logo1` is locked to the DPI-scaled square logo
  frame (bounded by the active screen size). As a result, the login dialog
  preserves its classic ~2.86:1 aspect ratio across 1× (96 DPI), 1.5×
  (144 DPI), 2× (192 DPI), and 3× (288 DPI) displays and is never resized or
  warped by high-resolution or non-square custom logo images.
- `tests/check-logo.py` verifies the installed asset formats, legacy `Dtlogo.pm`
  preservation, visual-tier classification, fallback ordering, legacy
  `pmSearchPath` probing, HiDPI target sizing, screen-bounded logo clamping,
  and 16/32-bit TrueColor area-box downsampling under ASan/UBSan.
- `tests/check-greeter-hidpi.py` checks the `Xresources.src` and `Dtlogin.src`
  Xft render-table templates and launches live `dtgreet` instances across 96,
  192, and 288 DPI, a 1200×400 custom banner, and 8-bit `PseudoColor` to verify
  proportional scaling, aspect-ratio invariance, and legible 8-bit text.

## Locale auto-discovery and UTF-8 defaults

- `MakeLangList()` supplements the CDE NLS catalog scan with installed UTF-8
  system locales discovered via `locale -a` (normalized to `.UTF-8`), raises
  `LANGLISTSIZE` from 2048 to 8192, and bounds `MakeLangMenu()` to its 500-slot
  language table.
- When `Dtlogin*language` is unset, `SetDefaultLanguage()` now runs on all
  platforms (not only AIX), probing `LANG` (when not `C`/`POSIX`),
  `/etc/locale.conf`, `/etc/default/locale`, and `/etc/environment`,
  normalizing `.utf8` to `.UTF-8`, and falling back to `en_US.UTF-8` (then
  `C.UTF-8`, then `C` in `setLang()`, and `en_US.UTF-8` in `Xsession`) instead
  of 7-bit `C`.
- `tests/check-locale-discovery.py` exercises `MakeLangList()`,
  `ScanSystemLocales()`, `SetDefaultLanguage()`, and `setLang()` under
  ASan/UBSan.

## Wayland seat and FreeBSD `seatd` portability

- On local Wayland seats (`Dtlogin*displayType: Wayland`), `wayland_seat.c`
  supervises an unprivileged `_dtgreeter` `dtwm-wayland --greeter` compositor,
  populates the Session menu from both `/usr/share/{wayland-sessions,xsessions}`
  and `/usr/local/share/{wayland-sessions,xsessions}`, maps FreeBSD `vt(4)`
  `/dev/ttyv0`..`/dev/ttyvf` consoles alongside Linux `/dev/tty*` / `vt*` to
  `XDG_VTNR`, and auto-detects `seatd` (`/var/run/seatd.sock` or
  `/run/seatd.sock` -> `LIBSEAT_BACKEND=seatd`) when `systemd-logind` is not
  active. See [Packaging and Seat Portability](../packaging.md) for Debian/Ubuntu,
  Fedora/RHEL/openSUSE, and FreeBSD `rc.d` + OpenPAM deployment recipes.

## Limits

- The tests exercise the functions directly. A complete login through the
  greeter with PAM is not part of the check suite; it was run by hand against
  real PAM (correct and wrong passwords, a second user after a failed attempt,
  expired and locked accounts, an expired password, empty passwords and a
  `pam_nologin` refusal). The change of an expired password was run by hand
  against real `pam_unix` as well: the greeter answered the questions, the
  password was changed, the old one was refused afterwards and the new one was
  accepted.
