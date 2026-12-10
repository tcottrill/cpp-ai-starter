# Linux window lessons

Field lessons from the Linux window code in AAE, UltraHLE and the mp4 player,
by symptom. Each entry says what was seen, why, what the code does about it,
and where. The comments in the code carry the same lessons in more detail; do
not simplify a fix because it looks redundant. Each one answers a failure seen
on a real machine.

"X11" means the X11 backend, which is also what runs under XWayland and under
gamescope (SteamOS Game Mode). `linux\wayland_window.cpp` is the native
Wayland backend over `native_window`.

## Read the log first

The first lines of every run name the backend and the session:

- `Display backend: <name> (<reason>)`
- one environment line: `XDG_SESSION_TYPE`, `XDG_CURRENT_DESKTOP`,
  `WAYLAND_DISPLAY`, and on X11 whether the X server is XWayland.

Read them before anything else. Both the backend and the environment decide
which cursor path runs, and a wrong guess about either costs days.

## The environment was assumed wrong for four builds

- Symptom: four builds of the X11 cursor fix did nothing, because they were
  aimed at the wrong target.
- Cause: gamescope was assumed because the report came from a Steam Machine.
  The session was Plasma on Wayland in Desktop Mode, which is a different
  cursor path. Panel geometry was the only clue, and inferring the environment
  from the size of a taskbar is not a diagnostic.
- What the code does: logs the backend with the reason, then the session type,
  the desktop, `WAYLAND_DISPLAY`, and XWayland yes or no on X11, before it
  creates anything. The Wayland backend also logs the compositor's
  capabilities (pointer constraints, cursor shape, fractional scale) up front.
- Where: `linux\linux_backend.cpp` (the backend line and the environment line);
  `X11Window::ReportEnvironment` in `linux\x11_window.cpp`;
  `linux\wayland_window.cpp` for the capability line.

## The cursor stays visible until the mouse moves (XWayland enter serial)

- Symptom: the program asks for a hidden cursor at start, and an arrow stays
  on screen until the user physically moves the mouse.
- Cause: under XWayland the pointer image belongs to the compositor, and
  `wl_pointer.set_cursor` is only legal with the serial from a
  `wl_pointer.enter`. `XDefineCursor`, the window cursor attribute, the grab
  cursor and `XFixesHideCursor` are all silently dropped until the pointer has
  entered the window. Nothing in the window generated that enter: pointer
  motion reached it only through the grab it was still trying to take. Two
  earlier fixes failed. One applied the cursor with `XDefineCursor` after the
  window was created, which the server acts on only when it next evaluates the
  pointer over the window. The other ran its retries while the window was
  still unmapped, so the whole budget was spent before anything was on screen.
- What the code does:
  - A window that starts hidden is created with the blank cursor as its own
    cursor attribute, so it never has another cursor to show.
  - It selects `EnterWindowMask` and re-sends the cursor unconditionally on
    every `EnterNotify`. Going through the state-guarded setter would stop
    early, because the state has said "hidden" since before the map.
  - After the map it runs ten priming frames, counted only in frames where the
    window is viewable: ask for input focus if the compositor withheld it,
    warp the pointer to the window center, nudge it one pixel out and back
    through XTEST (the warp is close to a no-op under XWayland; XTEST travels
    the same road as real device input, so the compositor sends the enter),
    re-assert the hide and the grab each frame, and nudge again with two
    frames left if no enter has arrived.
  - The warp and nudge run only when the window starts hidden or confined. A
    visible, free pointer is left where it is.
- Where: `X11Cursor::CreationCursor`, `OnEnter`, `OnViewableFrame` and `Wiggle`
  in `linux\x11_cursor.cpp`; the event mask and the `EnterNotify` case in
  `X11Window::Create` and `X11Window::PumpEvents` in `linux\x11_window.cpp`.
  On Wayland the library applies the visibility flag at the pointer enter, so
  none of this is needed there (`linux\wayland_window.cpp`).

## An arrow is drawn over a window with a blank cursor (gamescope overlay, XFixes)

- Symptom: the window has the blank cursor and the grab is held, and an arrow
  is still on screen under gamescope.
- Cause: the window's cursor attribute is only a request, and gamescope draws
  its own pointer overlay and is free to ignore it.
- What the code does: hiding applies three levers together: the window's
  cursor, the root window's cursor, and the display-level `XFixesHideCursor`.
  They go on right at attach time, before the map, instead of waiting for a
  frame that will not run until the program has finished initializing. A
  cursor image set with `SetCursorImage` replaces only the normal cursor;
  hidden always means the blank cursor.
- Where: `X11Cursor::Attach`, `ApplyLevers`, `ApplyXfixes` and
  `ApplyRootCursor` in `linux\x11_cursor.cpp`.

## The first grab of every session fails (`GrabNotViewable`)

- Symptom: confinement asked for right after `Create` was silently dropped on
  every start. Measured, not assumed.
- Cause: `XMapWindow` is asynchronous with respect to the window manager, and
  the `XSync` in `Create` waits only for our own requests, not for the window
  manager's reparent and map. `XGrabPointer` on a window that is not viewable
  fails with `GrabNotViewable`. The same retry covers `AlreadyGrabbed`, when
  another client holds a grab (an open menu, a window manager mid-drag).
- What the code does: a grab that was asked for and not taken is retried on
  every pump while the window is viewable, and logs once per pending run, not
  once per frame. Visibility never depends on the grab: it is applied first and
  separately, so a failed grab cannot leave an arrow on screen.
- Where: `X11Cursor::Update` and `OnViewableFrame` in `linux\x11_cursor.cpp`;
  the tail of `X11Window::PumpEvents` in `linux\x11_window.cpp`.

## The cursor is hidden forever after repeated toggles (XFixes reference count)

- Symptom: after a program toggled the cursor many times, or after the priming
  frames, the pointer stayed hidden even when the program showed it.
- Cause: `XFixesHideCursor` and `XFixesShowCursor` are reference counted per
  client. N hides need N shows. Priming re-applies the levers every frame, so a
  hide per frame counted up ten times and back once.
- What the code does: the XFixes lever and the root-cursor lever act on
  transitions only, through the `m_fixesHidden` and `m_rootCursorSet` flags.
  The blank cursor is created once: a new one per call leaks a server resource
  on every toggle, and programs toggle per frame.
- Where: `X11Cursor::ApplyXfixes`, `ApplyRootCursor` and `MakeBlankCursor` in
  `linux\x11_cursor.cpp`.

## The desktop is left with no pointer (root cursor, restore)

- Symptom: after the program exits or crashes, the desktop has no pointer.
- Cause: unlike the window, the root window outlives the process. A blank
  cursor left on it is everyone's problem.
- What the code does: `Destroy` ungrabs, balances the XFixes hide, undefines
  the root cursor and frees the cursors, before the window goes and before the
  display closes. For a crash, `Linux_EmergencyRestore` opens a fresh
  connection and undefines the root cursor. It is best effort: it is not
  async-signal-safe, and a hard crash is the one case that can still leave the
  root cursor set. The server drops the grab and the XFixes hide when the
  process dies; only the root cursor outlives it. Any app that sets its own
  cursor on the root clears it.
- Where: `X11Cursor::Shutdown` in `linux\x11_cursor.cpp`;
  `Linux_EmergencyRestore` in `linux\linux_system_settings.cpp`.

## A grab held while unfocused traps the whole desktop

- Symptom: the pointer cannot leave the screen area of the game after
  alt-tab, or stays hidden over other windows.
- Cause: a pointer grab confines the pointer for the whole desktop, which is
  much harder to escape than a window.
- What the code does: on focus loss the grab is dropped and a hidden cursor is
  shown, so the desktop never loses its pointer over the window. Focus gained
  re-requests confinement and hides again. A focus event produced by the
  window's own grab (`NotifyGrab` on the way in, `NotifyUngrab` on the way out)
  is not a focus change and is ignored; otherwise taking the grab would
  unfocus the window and drop the grab it just took.
- As built: `X11Cursor` assumes the window is focused when it is attached, so
  the hide levers go on before the map. Only `FocusIn` and `FocusOut` events
  correct that. This is on the hand checklist below.
- Where: `X11Cursor::SetFocused` and `Update` in `linux\x11_cursor.cpp`; the
  `FocusIn` / `FocusOut` case in `X11Window::PumpEvents` in
  `linux\x11_window.cpp`. On Wayland: `linux\wayland_window.cpp`.

## Blurry, stretched fullscreen in Game Mode (gamescope ignores EWMH)

- Symptom: under gamescope a 640x480 window went fullscreen stretched to 1080p
  and every pixel was blurred.
- Cause: gamescope has no EWMH window manager. It ignores
  `_NET_WM_STATE_FULLSCREEN` and scales whatever size the window has to the
  output.
- What the code does: under gamescope, entering fullscreen first resizes the
  window to the X screen, which under gamescope is the game resolution, and
  remembers the windowed size to restore on the way out. A fullscreen start
  creates the window at the X screen size. It is done only there: on a desktop
  the X screen spans every monitor, and the window flashed across all of them
  before the window manager fixed it. Elsewhere fullscreen is
  `_NET_WM_STATE_FULLSCREEN` on the window's monitor, never override-redirect,
  which breaks alt-tab, ignores multi-monitor layout and misbehaves under
  compositors including gamescope.
- Where: `X11Window::ApplyFullscreen` and `X11Window::Create` in
  `linux\x11_window.cpp` (from UltraHLE's `linux_window.cpp`).

## The window is under the taskbar (work area, frame allowance, bounds)

- Symptom: a window centered on the whole screen had its lower edge under the
  panel. On Wayland the first default size also put the bottom under the
  panel.
- Cause: X11 centering must use the work area (`_NET_WORKAREA`), not the
  display. The frame's title bar sits above the client, and
  `_NET_FRAME_EXTENTS` only arrives after the map, so the first placement has
  to guess. On Wayland a client cannot ask where the panels are before it has
  a window.
- What the code does on X11:
  - Centers in the chosen monitor's part of the work area, with a 48-pixel
    title-bar allowance (32 was short of Mutter's roughly 37).
  - Sets `PPosition|PSize` hints, or most window managers ignore the position.
  - Moves the window once when `_NET_FRAME_EXTENTS` arrives, so the frame and
    not the client is what is centered. Not when it would fight someone: only
    a windowed start, only while the window is still where and what it was
    made, and only if the move is not zero.
- What the code does on Wayland: the initial configure may carry
  `xdg_toplevel.configure_bounds`, the usable area for this window with panels
  and decorations excluded. A default size larger than the bounds, or an
  automatic size, is refit to the bounds. Without bounds the size keeps a
  margin-based default.
- Not exercised on the development machine: a panel on one monitor only
  (`_NET_WORKAREA` is one rectangle for the whole X screen).
- Where: `X11Window::Create`, `CorrectFrameExtents` in
  `linux\x11_window.cpp`; `X11_ReadWorkArea`, `X11_ApplyNormalHints` in
  `linux\x11_monitors.cpp`; `linux\wayland_window.cpp` for the bounds refit.

## Black window with a working GL context (visual chosen after the window)

- Symptom: the GL context is created without error, buffers swap, and nothing
  is displayed.
- Cause: GLX requires the drawable's visual to be compatible with the context's
  framebuffer config. A window created with `CopyFromParent` and given an
  FBConfig afterwards is not.
- What the code does: the GLX framebuffer config is chosen first and the window
  is created with its visual and a colormap for that visual (without the
  colormap `XCreateWindow` fails with `BadMatch` whenever the visual differs
  from the root's). So `LinuxWindow_RequestGl` must be called before `Create`.
  The context itself comes from `glXCreateContextAttribsARB`, resolved through
  `glXGetProcAddressARB`. `glXCreateContext` compiles and runs but yields a
  legacy compatibility context, and a `#version 330 core` shader then fails at
  draw time, far from the cause. A refused version is an X error, which Xlib's
  default handler turns into process exit, so the call runs under a temporary
  error handler and falls back to 3.3.
- Where: `X11Present::ChooseVisual`, `CreateContext` in `linux\x11_present.cpp`;
  the visual and colormap in `X11Window::Create` in `linux\x11_window.cpp`.

## Garbled window title

- Symptom: a title with non-ASCII characters shows as "TÃ«st âœ“" in tools and
  window managers that read the legacy `WM_NAME`.
- Cause: `XStoreName` declares its bytes Latin-1 (type `STRING`). Handing it
  UTF-8 mislabels them.
- What the code does: the UTF-8 title goes to `_NET_WM_NAME`, which modern
  window managers show. `WM_NAME` is set from a conversion with
  `Xutf8TextListToTextProperty`: Latin-1 titles become `STRING`, anything wider
  `COMPOUND_TEXT`. Where the conversion is not available (no locale support),
  `WM_NAME` gets the title with one `?` for each non-ASCII character.
- Where: `X11Window::StoreTitle` in `linux\x11_window.cpp`.

## The Wayland swapchain keeps its old size (no `OUT_OF_DATE`)

- Symptom: after a resize on Wayland the Vulkan image stays at the old extent.
- Cause: a resize does not need to make a Wayland Vulkan swapchain report
  `VK_ERROR_OUT_OF_DATE_KHR`. Wayland WSI reports a surface extent of
  `0xFFFFFFFF`, because the surface has no size of its own, so only the
  program's own size can drive the swapchain.
- What the code does: a configure that changes the pixel size calls
  `OnResize`. The program rebuilds its swapchain there, taking the extent from
  `IPresentSurface::GetDrawableSize`, which returns the framebuffer size. The
  window core already applies the buffer scale to the surface, so the
  swapchain only has to be the right size. Configure also fires for scale and
  output changes that leave the pixel size alone, so only a real size change is
  reported.
- Where: `linux\wayland_window.cpp`. The README tells programs to treat
  `OnResize` as the signal on Wayland.

## The fullscreen flag flips back (in-flight configure, pending flag, timeout)

- Symptom: a program asks for fullscreen on Wayland and the published state
  flips back to windowed at once.
- Cause: the request is answered by a later configure event. Configure events
  that were already in flight when the request went out still say "windowed".
  Separately, a request can be refused or answered with the old state, and the
  published flag would then stay wrong forever, because configure events are
  what reconcile it.
- What the code does: the request is published at once, as on Win32 and X11. A
  pending flag then holds off reconciling until a configure agrees with the
  request. After two seconds without an answer it stops waiting, believes the
  window's own state and logs that the compositor did not honor the request. A
  fullscreen change made from the compositor (a window menu, a shell
  shortcut) is reported as it arrives.
- Where: `linux\wayland_window.cpp`.

## Confine on Wayland is a one-shot constraint

- Symptom: the pointer is confined at first and free after a focus change, a
  shell key press, or the pointer leaving, and stays free.
- Cause: the library's pointer constraints are one-shot. Once the compositor
  revokes one, it is gone, and a new request has to be made by us. A request
  can also only be made for a pointer that is inside the surface.
- What the code does: confinement is requested on transitions only, not every
  frame (a per-frame retry like the X11 grab retry would churn Wayland objects
  for nothing). It is requested again on focus gain, on pointer enter, on a
  click, and after an input reset. A request made while the pointer was
  outside is logged once as deferred and retried at the pointer enter. A
  compositor without the pointer-constraints protocol gets one warning, and
  the cursor is hidden but not confined. A click never turns confinement on:
  it only re-requests what is enabled and was lost.
- Where: `linux\wayland_window.cpp`.

## Shortcuts fire when alt-tabbing back (synchronized keys)

- Symptom: coming back to the window by alt-tab triggers a shortcut, for
  example the key combination that was used to switch.
- Cause: on Wayland the keys that are held when keyboard focus enters the
  window are reported to it. This lesson comes from the mp4 player and is
  written here from the design spec; the cause is not re-derived from code in
  this module.
- What the code does: keys reported with the `synchronized` flag at focus
  enter update the held-key state and fire nothing. `InputReset` and focus loss
  clear the held state. On focus loss every key and button reported down is
  reported up first, so nothing stays stuck.
- Where: `linux\wayland_window.cpp` (Wayland); the same release-on-focus-loss
  rule is `X11Window::ReleaseHeldInput` in `linux\x11_input.cpp` (X11).

## Shortcuts are dead on non-Latin layouts (evdev-code fallback)

- Symptom: letter shortcuts do nothing when the keyboard layout is not Latin.
- Cause: the key arrives as a keysym of the active layout, which has no Latin
  letter to match. This lesson comes from the mp4 player and is written here
  from the design spec.
- What the code does: one table turns an XKB keysym into a `WKEY_*` value. When
  the keysym is not in the table, the physical key's evdev code is used
  instead, so the letter comes from the position of the key. Both backends use
  the same table.
- Where: `LinuxKeyToWKey` in `linux\linux_keys.cpp` (unit test:
  `tests\linux_keys_test.cpp`).

## Hand checklist

These cannot be automated on the development machine. Run them when the Linux
code changes. Each says what to do and which log lines prove it. Log lines
start with `LinuxWindow:` on X11 unless noted. Read the first two lines of
each run (`Display backend:` and the environment line) and confirm they match
the session you think you are on.

### SteamOS Game Mode (gamescope)

1. Launch from Steam. The backend line says X11 and the reason names
   gamescope. The environment line shows XWayland yes.
2. Start with the cursor hidden and do not touch the mouse. The pointer must
   not be on screen from the first frame. Look for
   `primed capture - pointer warped to`,
   `pointer entered - re-asserting cursor`, then
   `priming done - cursorVisible=... clipActive=... enterSeen=...`.
3. Fullscreen on and off. The image must be sharp, not stretched. Look for
   `LinuxWindow: fullscreen on (X screen WxH, gamescope)`, where WxH is the
   game resolution.

### SteamOS Desktop Mode (Plasma on Wayland)

1. Run with no arguments. The backend line says Wayland and names
   `WAYLAND_DISPLAY`. The window must not extend under the panel.
2. Run again with `-x11`. The backend line says X11, the environment line says
   XWayland. Repeat the cursor check above.
3. Resize the window while a Vulkan program runs. The image must follow. This
   proves `OnResize` rebuilds the swapchain.
4. Fullscreen on and off with the keyboard and from the window menu. The flag
   must not flip back. A refused request logs `was not honored`.

### Native Wayland input (any Wayland desktop)

The development machine's compositor (Weston under WSLg) cannot inject input
and has no `configure_bounds`, idle inhibit or cursor-shape protocol, so none
of the Wayland input path has been run by a test. Log lines here start with
`WaylandWindow:`.

1. Type, including a shifted letter and a dead key or compose sequence. Each
   key must give `OnKeyDown`, its text and `OnKeyUp`; Escape and Tab give no
   text.
2. Hold a key, alt-tab away and back. The program must see the key released
   when focus leaves and no key press on the way back.
3. Click each mouse button and turn the wheel both ways. One notch is a wheel
   step of 1.0; away from the user is positive.
4. Enable confinement, then move the pointer to the window edge, press the
   shell key, and click back in. Look for `pointer capture active (pointer
   confined)`, `revoked by the compositor`, and active again after the click.
5. Move the mouse with the window focused. `OnPointerRelative` must report
   motion. The capabilities line must say `relativePointer=1`.
6. On a desktop with a panel, start with a size larger than the screen. Look
   for `compositor bounds` and `window refit to bounds`.
7. Set a cursor image, hide the cursor, show it again. The image must return.

### Ubuntu GNOME

1. Run with no arguments (Wayland) and with `-x11`. In both the window must
   open fully inside the work area, not under the top bar.
2. Alt-tab away and back with the cursor confined. No shortcut may fire on the
   way back, and the desktop must not be left without a pointer.
3. Start the game while another window keeps keyboard focus. The desktop
   pointer must not stay hidden. On X11 look for `LinuxWindow: FocusIn` and
   `FocusOut`, and `unfocused at priming - requested input focus`.
4. Switch to a non-Latin layout. Letter shortcuts must still work.

### Two monitors with different scaling

1. Start on the second monitor (`-monitor 2`, or `-monitorid` with the id from
   the log). Look for `LinuxWindow: monitor N: "<name>:<serial>"`: the id
   carries the EDID serial when the output has one. This was not exercised on
   the development machine.
2. Fullscreen on the second monitor. It must cover that monitor only.
   This was not exercised on the development machine.
3. A panel on only one monitor: the window must stay inside that monitor's part
   of the work area. `_NET_WORKAREA` is one rectangle for the whole X screen,
   so this is a check of the intersection. Not exercised on the development
   machine.
4. Move the window between the monitors. `WindowState::dpiScale` and the size
   in physical pixels must stay right, and `OnDpiChanged` must fire on
   Wayland.

### Anywhere with a desktop

1. Frame-extents centering: a windowed start must end centered. Look for
   `frame extents ...: moving the frame from`. Not exercised on the
   development machine.
2. Keep-awake: while the window is focused the screen saver must not start.
   Look for `screensaver suspended`. Not exercised on the development
   machine.
3. Cursor hidden from the first frame without touching the mouse. This could
   not be proven under WSLg, where the pointer rests outside the window and
   cannot be warped in. Use the log lines named in the Game Mode item.
4. Kill the program with `kill -9` while the cursor is hidden. The desktop
   pointer may stay blank until another application sets a cursor on the root
   window. That is the known limit of `Linux_EmergencyRestore`.

## Field results, 2026-12-08 (SteamOS, `tests/fieldtest`)

One machine: SteamOS, Radeon Pro W5700 (radeonsi, Mesa 26.2), one 4K display
at scale 2, keyboard and mouse, the field test run as a flatpak
(`org.freedesktop.Platform` 26.08). The logs are the evidence; the answers
were given by the owner.

| Run | Backend | Result |
|---|---|---|
| Game Mode (gamescope) | X11, chosen by Auto | 23 pass, 1 fail (close, see below), 3 skipped by hand, 2 skipped by design |
| Desktop Mode, Plasma | native Wayland, chosen by Auto | 28 pass, 1 skip (no second monitor) |
| Desktop Mode, Plasma, `-x11` | X11 on XWayland | 28 pass, 1 skip (no second monitor) |

Confirmed there:

- Cursor hidden from the first frame. Game Mode: the pointer entered by the
  priming alone (`pointer entered`, `priming done ... enterSeen=1`) and no
  pointer was seen. Plasma XWayland: no pointer was seen while the real
  pointer was still outside the window (`enterSeen=0`), so the display-level
  levers did the hiding.
- Hide, show, cursor image, 20 hide/show cycles: all three runs.
- Native Wayland input: keys, repeat, text with shift, all five buttons,
  wheel, relative motion at 125 events per second, confine granted, revoked on
  alt-tab and granted again; the Alt release arrived before the focus loss and
  no key press arrived on the way back.
- X11: confine grab in Game Mode and on Plasma; on Plasma dropped at FocusOut
  and retaken at FocusIn without a click; raw motion gives deltas (442 events
  per second in Game Mode).
- Fullscreen: gamescope resizes to the 1920x1080 X screen and back; Plasma goes
  to 3840x2160 and back on both backends; Alt+Enter never leaks Return.
- Placement on Plasma X11: work area read (3840x2060) and the frame-extents
  move ran (`frame extents 0,0,56,0: moving the frame`). `Xft.dpi` gave scale
  2.00. Wayland: `compositor bounds 1920x1002 logical` received.
- GL 4.6 and a Vulkan surface on both backends. Close refused then allowed on
  both desktop runs. The crash handler ran, and the pointer survived it.

Found there:

- **No keep-awake on XWayland.** Neither gamescope's nor Plasma's XWayland has
  the MIT-SCREEN-SAVER extension, so `XScreenSaverSuspend` never runs on the
  machines the X11 backend is most used on. The log says so
  (`XScreenSaver is not available`). The Wayland backend logs nothing when it
  inhibits idle, so that could not be confirmed from the log either.
- **A window sized in physical pixels is small on a scaled desktop.** 1280x720
  on a 4K output at scale 2 is 640x360 logical. That is the contract; a
  program that wants a comfortable default multiplies by `dpiScale` itself.
- **Game Mode has no way to ask a window to close.** No title bar, no Alt+F4.
  A program needs its own quit key or menu there.
- **Leaving fullscreen under gamescope** reports the windowed rect at 0,0, not
  where the window was. gamescope places the window itself, so nothing shows.

Not run there: a second monitor, Game Mode with `-wayland`, GNOME, dead keys
and compose, the focus-loss steps in Game Mode (skipped by hand), and whether
a hidden Wayland window stalls the frame loop.
