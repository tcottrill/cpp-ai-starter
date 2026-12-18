# sprite_anim

Aseprite-style sprite animation for 2D games: frames with their own durations, frame tags played forward, in reverse or ping-pong, event tags on frames, slices (hitboxes, pivots), and loading from an Aseprite JSON export. Plain C++17, also builds as C++20. It has no renderer in it: it keeps time and tells the program which sprite id to draw. It uses `vec2` from the `math` module, nlohmann json for loading and `sys_log` for log lines. Everything is in namespace `sprite_anim`. MIT.

## Files

| File | |
|---|---|
| `sprite_anim_defs.h` | Data: `AnimDirection`, `SpriteAnimFrame`, `AnimSlice`, `SpriteAnimData`. Header only |
| `sprite_anim_instance.h` | `SpriteAnimInstance`, the playback state for one animation, and `SpriteAnimDrawState`. Header only |
| `sprite_anim_manager.h`, `sprite_anim_manager.cpp` | `SpriteAnimManager`: a library of named animations for one entity, play with followup, the Aseprite JSON loader |
| `tests\` | The test program and the Windows and Linux scripts |

## Entry points

Data (`sprite_anim_defs.h`):

- `SpriteAnimFrame{spriteId, duration, eventTag, pivotOffset}`. `duration` is in seconds. `spriteId` is the program's own number for a sprite; -1 means none.
- `AnimSlice{name, frameIndex, x, y, w, h, pivot, hasPivot}`: one key of a named rectangle. `frameIndex` counts from the animation's first frame, and the key holds until the next key of the same name.
- `SpriteAnimData{name, frames, direction, looping, repeatCount, slices}` with `GetFrameCount`, `GetTotalDuration`, `UpdateTotalDuration`, `FindSlice(name, frame)`. Built once, then shared through `std::shared_ptr<const SpriteAnimData>`.

Playback (`SpriteAnimInstance`):

- `Bind(data)`, `Unbind`, `GetData`, `IsBound`, `GetAnimName`.
- `Play`, `Pause`, `Stop`, `Reset(startTime)`, `SeekFrame(index)`.
- `Update(dt, eventCallback)`.
- `SetTimeScale`, `SetLoopOverride(bool)` / `ClearLoopOverride`, `SetFlipX` / `SetFlipY`, `SetCompletionCallback`, `SetFireStartEvent(bool)`.
- `GetCurrentSpriteId`, `GetCurrentFrameIndex`, `GetCurrentFrameDuration`, `GetCurrentPivotOffset`, `GetTimer`, `GetProgress`, `IsPlaying`, `IsFinished`, `FindSlice(name)`.
- `GetDrawState(SpriteAnimDrawState&)`: fills `{spriteId, frameIndex, flipX, flipY, pivotOffset}`; false when there is nothing to draw.

Manager (`SpriteAnimManager`):

- `LoadFromAsepriteJson(path, lookup)`, `LoadFromAsepriteJsonString(text, lookup, sourceName)`: return the number of animations loaded, 0 on failure.
- `AddAnimationData`, `RemoveAnimationData`, `ClearLibrary`, `HasAnimation`, `GetAnimationNames`, `GetAnimationData`.
- `Play(name, restart, startTime)`, `PlayWithFollowup(name, followup)`, `Update(dt, eventCallback)`.
- `GetDrawState`, `GetActiveName`, `IsPlaying`, `IsFinished`, `GetCurrentSpriteId`, `GetCurrentFrameIndex`, `GetProgress`, `FindSlice(name)`, `GetInstance()`.

Each header starts with a comment that is the reference.

```cpp
#include "sprite_anim_manager.h"
using namespace sprite_anim;

SpriteAnimManager anim;

// The lookup turns a frame name ("hero 3") into the renderer's sprite id.
int loaded = anim.LoadFromAsepriteJson("data/hero.json",
    [&](const std::string& frameName) { return sheet.IdByName(frameName); });

anim.Play("idle");
anim.PlayWithFollowup("attack", "idle");     // attack once, then idle

// Every frame:
anim.Update(dt, [&](const std::string& event) { PlaySound(event); });

SpriteAnimDrawState s;
if (anim.GetDrawState(s))
    sheet.Draw(x, y, s.spriteId, s.flipX, s.flipY);

if (const AnimSlice* box = anim.FindSlice("hitbox"))
    CheckHit(box->x, box->y, box->w, box->h);
```

`sheet`, `PlaySound` and `CheckHit` stand for the program's own code.

Without the manager, one instance plays data the program builds itself:

```cpp
auto data = std::make_shared<SpriteAnimData>();
data->name = "blink";
data->frames.resize(2);
data->frames[0].spriteId = 4;  data->frames[0].duration = 0.5f;
data->frames[1].spriteId = 5;  data->frames[1].duration = 0.1f;
data->UpdateTotalDuration();

SpriteAnimInstance blink;
blink.Bind(data);          // starts playing
blink.Update(dt);
int id = blink.GetCurrentSpriteId();
```

## Integration

- Copy the four source files. Compile `sprite_anim_manager.cpp`. The data and the instance are header only and can be used without the manager; they need only `math`.
- Include paths: this folder; the `math` module (the files include `MathUtils.h` by its bare name); a folder that holds nlohmann's `json.hpp` (`gui\third_party` in this repository, or the program's own copy; 3.9 or later, for `ordered_json`); the `sys_log` module.
- Link `sys_log.cpp`, or define `SPRITE_ANIM_NO_LOG` for `sprite_anim_manager.cpp`: the log lines then compile to nothing and `sys_log` is not needed.
- `sprite_anim_manager.cpp` needs C++ exceptions enabled (nlohmann json reports errors that way). None leaves the module.
- No link library.

## Tests

`tests\build_and_run.bat [c++17|c++20]` (MSVC, `/W4 /WX`): builds `test_sprite_anim` twice and runs both. The first build links the real `sys_log.cpp` and checks that the manager's lines reach the log file. The second compiles `sprite_anim_manager.cpp` with `SPRITE_ANIM_NO_LOG`, with no `sys_log` on the include path or in the link. Output goes to `tests\build\`.

Linux: `sh tests/build_and_run_linux.sh [c++17|c++20]` (g++, `-Wall -Wextra -Werror`; the `CXX` variable names another compiler) does the same in a temporary folder.

Both scripts expect the `math`, `gui` and `sys_log` folders beside this one. There are no data files: every JSON document is a string in the test. Each run ends with `N passed, 0 failed`.

## Rules and traps

- The module draws nothing. `spriteId` is only stored and handed back; position, colour, scale and rotation are the program's.
- `SpriteAnimData` is shared and must not change once an instance is bound to it. To change an animation, build new data and bind or add that.
- Call `UpdateTotalDuration()` on data built by hand. `AddAnimationData` and the loader do it.
- Frame order: forward `0 .. N-1`; reverse `N-1 .. 0`, starting on the last frame; ping-pong `0 .. N-1 .. 0`, and when looping the end frames are not shown twice.
- A finished play-once animation rests on the last frame it showed: frame `N-1` for forward, frame 0 for reverse and for ping-pong. `IsFinished()` is true and `IsPlaying()` is false. The completion callback fires once, at that moment; a looping animation never fires it.
- Repeat counts. With `looping` false an animation plays `repeatCount` one-way runs through its frames and then finishes; the completion callback fires once, at the end. This is how Aseprite counts a tag's `repeat` (checked against its `doc/playback.cpp` and `playback_tests.cpp`): for a ping-pong over frames 0..2, a count of 1 plays 0, 1, 2 and stops there; 2 plays 0, 1, 2, 1, 0; 3 plays 0, 1, 2, 1, 0, 1, 2. A count of 0, the default, means once: the frames once, and for ping-pong there and back. `SetLoopOverride(false)` and `PlayWithFollowup` mean once whatever the count.
- A ping-pong with an odd count rests on its last frame, not frame 0, and its `GetProgress()` goes from about a half straight to 1 when it finishes.
- The event callback fires once for each frame entered that has an event tag, in order, also when one `Update` steps over several frames. The frame an animation starts on is not entered, so its tag fires only when a loop comes back to it.
- Start events are opt-in. After `SetFireStartEvent(true)` the first `Update` after a start (`Bind` of new data, `Reset`, the manager's `Play` with restart) also fires the starting frame's tag, before any time is added. It is off by default because game code written for the older rule would get the tag twice. `SeekFrame` and `Stop` are not starts. For the manager, set it on `GetInstance()`.
- The event callback is an argument of `Update`, not stored. The completion callback is stored on the instance; `Bind` and the manager's `Play` keep it.
- `SeekFrame` pauses. Call `Play()` to go on from there. `Stop()` goes to frame 0, also for a reverse animation; `Reset()` goes to the animation's real first frame.
- A time scale of 0 freezes the animation and it still reports `IsPlaying()`. A negative scale does not play backward.
- `GetProgress()` is 0..1 along one pass in play order (there and back for ping-pong) and is 1 for a finished animation. For a looping ping-pong it does not return to 0 after the first pass, because frame 0 then belongs to the end of the pass.
- A frame with a duration of 0 or less takes no time and is stepped over.
- After a stall. When one `Update` of a looping animation covers `SpriteAnimInstance::kMaxLoops` (4) whole passes or more, the whole passes are skipped: the animation lands on the frame it would have reached, and only the events of what is left, less than one pass, fire. Shorter steps replay every loop and fire every event. A program that must not lose an event to a stall clamps `dt` itself. Play-once animations and repeat counts are never shortened.
- The manager's `Play` clears any followup and any loop override. `Play(name, false)` on the animation that is already playing does nothing; on a paused or finished one it does not restart it either, so use `restart = true` or `GetInstance().Play()`.
- `PlayWithFollowup` plays the first animation once whatever its own loop setting, and carries the left-over time into the followup. The followup starts inside the same `Update` but its frames advance from the next one.
- Loader: one animation per entry of `meta.frameTags`. With no `frameTags` member, or an empty list (which is what Aseprite writes for a sheet without tags), one looping animation named `default` holds every frame.
- Loader: both forms of `frames` work (array and hash). Frame tags refer to frames by position, so the hash form depends on the order of the members in the file.
- Loader: the lookup gets the frame's file name without folder and extension. A name it answers with -1 is kept as -1 and that frame is not drawn; the count is logged. With no lookup the sprite id is the frame's position in the sheet.
- Loader: a tag's `repeat` count (a string such as `"3"`, or a number) becomes `repeatCount` with `looping` false. No `repeat`, `"0"` or 0 loops for ever. Text that is not a count means once (`repeatCount` 0); counts are capped at 1,000,000. A tag with `from` greater than `to` is read as that range in reverse. `from` and `to` are clamped to the sheet.
- Slices. A key holds from its frame until the next key of the same slice, as in Aseprite. `FindSlice` returns the key in effect on the frame asked for, and null before the slice's first key. The loader carries the key in effect at a tag's first frame into that tag as frame 0, so a hitbox keyed once on sheet frame 0 is there in every animation.
- `pivotOffset` and `eventTag` are not in Aseprite's export; set them on data the program builds, or copy loaded data and add them.
- Loader: a load that fails (missing file, text that is not JSON, a member of the wrong type, no frames) is logged, returns 0 and leaves the library as it was. Two tags with the same name both count but the later one wins.
- `LoadFromAsepriteJson` takes a `std::filesystem::path`. Build it from wide or `char8_t` text for a file name outside the system code page; a plain `std::string` or string literal converts too and is read in the system code page on Windows.
- `GetAnimationNames()` is sorted. The reference it returns changes with every add, remove and load.
- `sprite_anim::Vec2` is an alias of `aae::math::vec2`. It is inside the namespace, so it does not collide with a program's own `Vec2`; after `using namespace sprite_anim;` beside `math\rect2d.h` both aliases name the same type, which is allowed.
- One owner thread per instance and per manager. Shared `SpriteAnimData` may be read from several threads.
- A program that vendors these files keeps them byte-identical to this master. Change the master first and run the tests.

## Differences from the engine code it came from

A program moving from the older `sprite_anim_*` files in an engine tree meets these changes.

- **Namespace.** Every name is in `sprite_anim`, and `Vec2` is no longer a global alias. Add `using namespace sprite_anim;` or qualify the names.
- **Untagged sheets load.** An empty `frameTags` list now makes the `default` animation and returns 1; it used to return 0. Code that compares the return value with its own tag count must allow for that.
- **Slices hold.** A slice key used to exist only on the exact frame it named; now it holds until the next key, and is carried into tags that start after it.
- **Repeat counts are kept, counted as Aseprite counts them.** `"repeat": "3"` plays three runs; it used to play one. A ping-pong tag with `"repeat": "1"` now plays forward only and rests on its last frame; it used to go there and back.
- **Stalls skip whole loops.** One `Update` covering four or more passes of a looping animation no longer replays each one, so the events of the skipped passes do not fire.
- **`LoadFromAsepriteJson` takes a path**, not a `std::string`; existing calls still compile.
- **`Stop()`** also clears the ping-pong direction and the pass count.
- **No renderer.** `Draw(Sprite&, ...)` is gone; call `GetDrawState` and draw the sprite id it gives. The loader takes a `SpriteIdLookup` in place of a `Sprite`, and no longer puts the sheet's folder in front of the JSON path.
- **`Play` and `PlayWithFollowup` return `bool`.** With an unknown name `PlayWithFollowup` used to set the followup and a no-loop override on whatever was playing; now it changes nothing.
- **Frame order in the hash form of `frames`.** The loader keeps the order in the file. Before, the keys were sorted, so "hero 10" came before "hero 2" and tags picked the wrong frames.
- **Loader errors.** A document of the wrong shape (a `duration` that is a string, a frame that is not an object) used to throw out of the loader. Now it logs, returns 0 and leaves the library as it was.
- **Two-frame looping ping-pong** plays 0, 1, 0, 1. It used to show frame 0 twice in each cycle.
- **`GetProgress`** rises from 0 to 1 in play order for every direction and is 1 when finished. It used to fall for reverse and for the way back in ping-pong.
- **`Update` cannot hang** on frames with no duration or on an infinite `dt`, and a callback may rebind the instance or replace itself.
- **`GetAnimationNames()`** is sorted and is kept current by `RemoveAnimationData` and `ClearLibrary`.
