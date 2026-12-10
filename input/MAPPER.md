# Input mapper

An action-mapping library for C++17 programs: keyboard, mouse and gamepads in,
named actions out, plus a renderer-free model of a rebinding screen. It replaces
`util\input_mapper.*` and `util\settings_input_menu.*` of the sprite engine.

License: MIT. Copyright Tim Cottrill.

## Files

| File | Purpose |
|---|---|
| `input_mapper.h/.cpp` | The core: actions, contexts, players, pad resolution, capture, conflicts, serialization. Standard library only. Usage guide at the top of the header. |
| `input_names.h/.cpp` | Key table, pad element names, binding text parse/format, display names. Standard library only. |
| `input_backend.h` | `InputSnapshot` (what a frame looks like) and the abstract `InputBackend`. |
| `input_backend_native.cpp` | The backend over `rawinput` + the joystick layer. The only file that includes `sys_input.h` and `joystick.h`; static_asserts the key table against `sys_input.h`. |
| `input_mapper_ini.h/.cpp` | `InputMapperLoadIni` / `InputMapperSaveIni` over `iniFile.h`. The only file that includes it. |
| `input_settings_menu.h/.cpp` | `InputSettingsMenu`: rows for a renderer to draw. Standard library only. |
| `tests\` | `mapper_tests.cpp`, `mapper_microtest.h`, `build_mapper_tests.bat`. |

The core needs no other library. A program links `input_mapper.cpp`,
`input_names.cpp` and, as wanted, the menu, the ini wrapper and the native
backend (which needs `rawinput.cpp` and `Joystick.cpp`).

## Usage

```cpp
static const InputActionSpec kActions[] = {
    { "move_left", "game", "Move Left", true,  "key:left,key:a,pad:leftx-,pad:dpadleft" },
    { "fire",      "game", "Fire",      true,  "key:space,mouse:left,pad:a" },
    { "ui_accept", "ui",   "Accept",    false, "key:enter,pad*:a" },
};
InputMapper input;
input.Initialize(2);                                   // players; before registering
std::unique_ptr<InputBackend> backend(CreateNativeInputBackend());
input.SetBackend(backend.get());                       // not owned
input.RegisterActions(kActions, 3);
InputMapperLoadIni(input);                             // merge a saved file, if any
const int kFire = input.FindAction("fire");            // cache handles once
input.SetContextEnabled("ui", false);                  // the menu context is off in play

// every frame
input.Update(dt);                                      // polls the backend
if (input.WasPressed(kFire, 0)) Shoot(0);
float x = input.GetAxis(left, right, 0);               // -1..1

// rebinding screen
InputSettingsMenu menu;
menu.Initialize(&input, 2, [](const InputMapper& m) { return InputMapperSaveIni(m); });
menu.Open();  input.SetContextEnabled("ui", true);     // then each frame: input.Update(dt); menu.Update(dt);
```

Per-frame queries by handle do no string work and no allocation. `Update` does
no string work either: names are resolved when actions are registered or loaded.
(It copies the snapshot, whose pad id/name strings keep their storage, so it
does not allocate after the first frame.)

## Rules in short

* **Handles.** An action is an int that stays valid for the mapper's lifetime;
  there is no `RemoveAction`. By-name overloads exist and use an `unordered_map`.
* **Players.** A per-player action has independent bindings and state for players
  `0..maxPlayers-1` (at most 4). Other players start with the pad bindings of the
  default text only; keyboard and mouse defaults go to player 0. A shared action
  has one binding set, read as player 0 whatever player is asked for.
* **Contexts.** A disabled context reads up (one `released` edge if it was down).
* **Held inputs are ignored.** When a binding stops being read (context off,
  suppression, capture, `ReleaseAll`, a pad that just connected), whatever is held
  stays ignored until it is let go. Implemented per binding: while gated the mapper
  keeps evaluating and remembers "held"; the flag clears when the value falls below
  the release threshold.
* **Thresholds.** `down` at `|value| >= 0.5`, up below `0.35` (`SetThresholds`).
  Analog values have the dead zone applied, except on a stick (or the triggers)
  the pad reports as already shaped (`InputPadState::stickShaped[stick]`,
  `triggersShaped`); a binding's own `@dz` always applies. The native backend sets
  each stick from `has_raw` and the triggers always (it reads `trigger_shaped`).
* **Key modifiers.** `Shift+Tab` and `Tab` can both be bound: the one with fewer
  modifiers is silent while a bigger binding on the same key, in an enabled
  context, is fully held. Left and right modifier keys both count. A binding whose
  key is itself a modifier key is exempt.
* **Pads.** Each update maps players to pad slots: an assigned id gets the
  connected pad with that id (none if absent, no fallback). An auto player is
  **sticky**: it keeps the pad id it resolved to last frame, whatever slot that pad
  moves to, while the pad is connected and not explicitly assigned to someone else
  (an explicit assignment steals it; the auto player re-picks, quiet until neutral).
  A player that has no pad takes back the pad it last had if that reconnects and
  nobody holds it; otherwise, and on first resolve, a player takes the lowest
  connected pad nobody has. `pad*:` reads the strongest of all pads.
* **Pad chords.** While an enabled-context chord `pad:M+B` is fully held on a pad,
  plain `PadButton` bindings for B and for M that read that same physical pad are
  silenced (own, explicit `padN:` and any-pad chords; other pads are unaffected).
  The silenced bindings follow the ignore-until-released rule, so letting go of M
  first does not fire B. Chords on a binding in a disabled context do nothing. A pad that connects (or changes identity) with something held is
  quiet until it is neutral; a device that merely moved to another slot is not
  new. A disconnect releases what it held.
* **Capture.** Waits for every key, button and standard-pad axis to be neutral;
  captures a non-modifier key with the modifiers held; a modifier alone when
  released; axes at `>= 0.6`; Escape (settable) cancels; 5 s timeout (`<= 0` means
  none). A per-player action takes only its own player's pad (stored as
  `kPadOwn`); a shared action takes any pad (stored as `kPadAny`). Standard
  gamepads capture standard elements, other devices raw `Joy*` elements (their
  axes relative to the value at the start, since a throttle rests at an end).
* **Conflicts.** `FindConflicts` lists actions in the same context using an equal
  binding (dead zone ignored): same player for pads, any player for keyboard and
  mouse. Nothing is resolved automatically.

## Binding text

One comma-separated list per action and player; the order is the slot order.
Tokens are case-insensitive on read and lower case on write.

```
key:space   key:ctrl+shift+s   key:#123      keyboard; ctrl+, shift+, alt+ in any order on read;
                                             unknown codes round-trip as #code
mouse:left | right | middle | x1 | x2        mouse buttons
mouse:wheel+   mouse:wheel-                  one-frame wheel pulse
pad:a   pad:leftx-   pad:lefty+   pad:lt     standard gamepad element of the player's own pad
pad:lt+   pad:rt+                            analog trigger (a bare lt/rt is the button)
pad:back+a                                   chord: Back held, then A
pad2:a                                       player 2's pad (1-based, 1..4)
pad*:a                                       any pad
joy:b12   joy:s1a0+   joy:h0.up              raw device: button, stick+axis (+/-/none), hat on a stick
joy2:b12   joy*:b12                          same pad prefixes
...@0.30                                     dead zone for this binding (0..0.99)
...~                                         invert
none                                         an empty slot
```

Pad buttons: `a b x y lb rb back start lstick rstick dpadup dpaddown dpadleft
dpadright lt rt`. Pad axes: `leftx lefty rightx righty` (sign optional), `lt+ rt+`.
Hat names: `left down right up`. A trailing `none` slot is dropped; an empty list
is written `none`. A malformed token is skipped and counted; a list in which every
token is malformed is left unchanged. Key names are in `kInputKeyTable`
(`input_names.h`); `escape`, `return`, `del`, `ins`, `pgup`, `pgdn`, `numpad5`, `spacebar` and similar aliases are read, and a bare `ctrl`, `shift` or `alt` means the left key (`key:ctrl+shift` is Ctrl plus the Left Shift key); writing is always the canonical name.

## Ini layout

```
[input]
version=1
press_threshold=0.50
release_threshold=0.35
player_1_device=auto
player_1_deadzone=0.20
player_2_device=XINPUT:1
player_2_deadzone=0.20
move_left=key:left,key:a,pad:leftx-,pad:dpadleft
move_left.p2=pad:leftx-,pad:dpadleft
fire=key:space,mouse:left,pad:a
fire.p2=pad:a
jump=none
ui_accept=key:enter,pad*:a
```

`<action>` is player 1 (or the only set), `<action>.pN` is player N for N >= 2.
Only the players in use (`Initialize`) are written.

Loading **merges**: only keys present in the file replace anything. A registered
action missing from the file keeps its defaults (a new program version's new
actions get bindings); a present key with an empty value or `none` means
deliberately unbound; keys for unknown actions are ignored and left in the file.

**Legacy import.** A section with `action_count` and no `version` is the old
layout (`action_N`, then `[input.<action>]` with `binding_count`, `binding_N` =
`Type,device,stick,axis,code,direction,deadzone,invert`). Registered actions named
in it are replaced (player 1 only), others are skipped. Keyboard and mouse map by
code; `JoyButton` below 16 becomes the standard button of that index (16 and up a
raw `joy:b`); `JoyAxis` stick 0/1 axis 0/1 becomes the left/right stick (others
raw); `JoyHat` on stick 0 becomes the d-pad buttons (other sticks raw hats).
Device 0 becomes "own pad" for per-player actions and "any pad" for the others;
devices 1..3 become `pad2:`..`pad4:`. A saved dead zone of 0.20 (the old default)
becomes "player default". A listed action without a `binding_count` is kept at
its defaults (damage, not an unbind). The next save writes the new layout.
`GetLoadReport().legacy` tells the host that an import happened. The save does
**not** delete the old `action_count`, `action_N`, `max_players` keys or the
`input.<action>` sections: they stay in the file (the loader ignores them once
`version` exists). The host may remove them after the first successful save if it
wants a tidy file; the library never deletes user data on its own.

## Settings menu

`InputSettingsMenu` builds `InputMenuRow`s (header, player selector, device,
dead zone, binding slots, commands) and never draws. It edits a copy of the live
mapper; Apply copies bindings, dead zones, devices and thresholds back
(`CopyConfigFrom`, not the runtime state) and calls the save callback. Navigation
reads the **live** mapper's `ui_*` actions (names configurable) with a 0.35 s
initial delay and 0.08 s repeat, and is frozen while the working mapper captures
(including the frame the capture ends). Non-per-player actions appear on every
player page, marked `shared`. "Reset this action" is a row after each action's
slots (disabled while at the defaults); "Reset all" restores bindings only.
Apply refuses (and says why) when `ui_accept` or `ui_down` would have no binding.
The caller enables the `ui` context while the menu is open.

## Example table

The old `game_input_bindings.h` defaults as one table (`ui_*` on any pad, context
`ui`; game actions per player, context `game`). The old hat bindings are the
d-pad buttons; the old `ui_prev` Shift+Tab workaround is now a real binding.
`ui_inspector` and `ui_inspector_freeze` are hidden in the menu.

```cpp
static const InputActionSpec kDefaultActions[] = {
    { "move_left",  "game", "Move Left",  true,  "key:left,key:a,pad:leftx-,pad:dpadleft"    },
    { "move_right", "game", "Move Right", true,  "key:right,key:d,pad:leftx+,pad:dpadright"  },
    { "move_up",    "game", "Move Up",    true,  "key:up,key:w,pad:lefty-,pad:dpadup"        },
    { "move_down",  "game", "Move Down",  true,  "key:down,key:s,pad:lefty+,pad:dpaddown"    },
    { "fire",       "game", "Fire",       true,  "key:space,mouse:left,pad:a"                },
    { "jump",       "game", "Jump",       true,  "key:z,pad:b"                               },
    { "pause",      "game", "Pause",      true,  "key:p,pad:start"                           },

    { "ui_up",      "ui",   "Menu Up",    false, "key:up,pad*:lefty-@0.30,pad*:dpadup"       },
    { "ui_down",    "ui",   "Menu Down",  false, "key:down,pad*:lefty+@0.30,pad*:dpaddown"   },
    { "ui_left",    "ui",   "Menu Left",  false, "key:left,pad*:leftx-@0.30,pad*:dpadleft"   },
    { "ui_right",   "ui",   "Menu Right", false, "key:right,pad*:leftx+@0.30,pad*:dpadright" },
    { "ui_accept",  "ui",   "Menu Accept", false, "key:enter,pad*:a"                         },
    { "ui_back",    "ui",   "Menu Back",  false, "key:esc,pad*:b"                            },
    { "ui_clear",   "ui",   "Clear Binding", false, "key:delete,pad*:x"                      },
    { "ui_next",    "ui",   "Menu Next (Tab)", false, "key:tab,pad*:rb"                      },
    { "ui_prev",    "ui",   "Menu Prev (Shift+Tab)", false, "key:shift+tab,pad*:lb"          },
    { "ui_inspector",        "ui", "Inspector",        false, "key:f8" },
    { "ui_inspector_freeze", "ui", "Inspector Freeze", false, "key:f7" },
};
```

`GameInputCache` is replaced by caching `FindAction` handles; `GetAxis(left,
right, player)` and `GetVector(...)` replace `GetMoveX/GetMoveY`.

## Defects of the old code that this fixes

Mapper:

1. `down` was `|value| > 0.0001`: stick noise flickered and every nudge was a
   "press". Now hysteresis (0.5 / 0.35).
2. The suppression flag (`SetSuppressed`) was never applied by the mapper. Now it
   silences every keyboard binding, with the ignore-until-released rule.
3. Wheel: `GetMouseWheel()` is a running sum and `prevMouseWheel_` started at 0, so
   a program that had already scrolled got the whole accumulated position as one
   scroll on its first frame. The native backend takes the first reading as the
   origin and reports per-frame deltas.
4. Keys were saved as raw virtual-key numbers inside positional 8-field lines, one
   section per action. Now one readable line per action, keys by name.
5. Loading was all-or-nothing: `action_count > 0` cleared every action and rebuilt
   only what the file had, so an action added by a newer program version had no
   bindings. Now a merge.
6. Pads were addressed by `deviceIndex` = enumeration order (and "connected" was
   `index < num_joysticks`), so a re-enumeration swapped players. Now players map
   to device ids; pads are matched by id.
7. No hotplug protection: an action became "pressed" when a pad appeared with a
   button held. Now the pad is quiet until neutral; a disconnect releases.
8. Capture had no timeout and no countdown, the Escape cancel was hard-coded (and
   only active when keyboard capture was allowed), modifiers could not be captured,
   the pad was recorded by enumeration index, and any digital 2-axis stick was
   taken as a hat. It relied on press edges instead of waiting for neutral.
9. `StartCapture` silently created an action for a misspelled name; `RemoveAction`
   invalidated cached indices; every by-name query was a linear string search.
10. The binding's default dead zone was 0.20 while the "use the player's value" rule
    fired only for `<= 0`, so the per-player dead zone almost never applied. Now
    `< 0` means "player default", and a shaped stick skips the mapper's dead zone.
11. Shift+Tab could not be bound (no modifiers); the consumer special-cased it.
12. Displayed key names came from `GetKeyNameTextA` in the core (Windows only,
    localized), so they differed by machine and the core was not portable.

Menu:

13. Capturing never marked the menu dirty and never rebuilt the rows, so the screen
    showed the old binding until the next key press.
14. "Reset to defaults" restored a snapshot of whatever the live mapper held at
    `Initialize` (the user's saved bindings if the file was loaded first), not the
    defaults. Now the mapper stores its registered defaults.
15. `ApplyAndClose` quietly skipped the save when the lockout check failed but closed
    the menu, discarding the edits. Now it stays open and says why.
16. `ClearSelectedBinding` removed the slot, shifting the later bindings up; and
    `GetWorkingMapperMutable()` marked the menu dirty just by being read.
17. Navigation read the working copy, which polled the joystick layer a second time
    and applied an unsaved ui rebinding immediately. Now it reads the live mapper and
    the copy is fed the same snapshot.
18. Navigation ran on the frame a capture ended, so the captured Enter or arrow key
    also activated or moved. Now navigation is frozen through that frame; the cancel
    key is the mapper's (settable), not a second hard-coded Escape in the menu.
(New behavior, not an old defect: `Open()` ignores navigation for its first update,
so the press that opened the menu does not also act inside it.)

## Choices made where the design was silent

See the report that came with the library; in short: trailing unbound slots are
trimmed; a list of only malformed tokens is ignored rather than clearing the
action; `StartCapture` stores the binding itself on success; auto players are
sticky (see Pads); `ReleaseAll` blocks every binding until it is seen released;
the legacy import writes only player 1.

## Tests

```
tests\build_mapper_tests.bat [c++17|c++20]
```

Builds the tests with MSVC (`/W4`), compiles the native backend and the ini
wrapper without running them, then builds and runs the tests again with g++ in
WSL when WSL has it. Nonzero exit when a check fails. The tests use hand-built
snapshots only: no window, no device, no ini file.
