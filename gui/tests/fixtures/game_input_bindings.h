// SPDX-License-Identifier: MIT
#pragma once

#ifndef GAME_INPUT_BINDINGS_H
#define GAME_INPUT_BINDINGS_H

// -----------------------------------------------------------------------------
// game_input_bindings.h
//
// The program's input actions as one InputActionSpec table (name, context,
// label, per-player, default binding text), plus cached action handles for
// per-frame gameplay.
//
// Provides:
//   kDefaultInputActions        - the table. Adding an action means adding one
//                                 line here; labels, defaults and context all
//                                 live in it.
//   RegisterDefaultInputActions - registers the whole table with a mapper.
//                                 Call after InputMapper::Initialize() and
//                                 before InputMapperLoadIni() so saved user
//                                 bindings are merged over these defaults.
//   SetupDefaultUIBindings /
//   SetupDefaultGameBindings    - thin wrappers that register only the "ui" or
//                                 only the "game" rows.
//   GameInputCache              - cached action handles for zero-cost per-frame
//                                 queries. Call CacheIndices() once after the
//                                 actions are registered.
//   SetupDefaultActionLabels    - hidden actions and display order for the
//                                 Input tab of the settings menu.
//
// Contexts: "ui" actions (menu navigation) are shared, not per player, and
// read any pad ("pad*:"). "game" actions are per player and read the
// player's own pad ("pad:"). Shift+Tab is a real binding on ui_prev; the
// mapper keeps plain Tab (ui_next) silent while Shift+Tab is held.
//
// Usage:
//   InputMapper input;
//   input.Initialize(1);
//   input.SetBackend(backend);
//   RegisterDefaultInputActions(input);
//   InputMapperLoadIni(input);          // user overrides, if any
//
//   GameInputCache cache;
//   cache.CacheIndices(input);
//
//   // Per frame:
//   input.Update(dt);
//   float mx = cache.GetMoveX(input);
//   float my = cache.GetMoveY(input);
//   if (cache.WasFirePressed(input)) { ... }
// -----------------------------------------------------------------------------

#include "input_mapper.h"
#include "input_settings_menu.h"

#include <cstring>

inline const InputActionSpec kDefaultInputActions[] = {
    // name          context  label                    perPlayer  defaults
    { "move_left",  "game", "Move Left",              true,  "key:left,key:a,pad:leftx-,pad:dpadleft"    },
    { "move_right", "game", "Move Right",             true,  "key:right,key:d,pad:leftx+,pad:dpadright"  },
    { "move_up",    "game", "Move Up",                true,  "key:up,key:w,pad:lefty-,pad:dpadup"        },
    { "move_down",  "game", "Move Down",              true,  "key:down,key:s,pad:lefty+,pad:dpaddown"    },
    { "fire",       "game", "Fire",                   true,  "key:space,mouse:left,pad:a"                },
    { "jump",       "game", "Jump",                   true,  "key:z,pad:b"                               },
    { "pause",      "game", "Pause",                  true,  "key:p,pad:start"                           },

    { "ui_up",      "ui",   "Menu Up",                false, "key:up,pad*:lefty-@0.30,pad*:dpadup"       },
    { "ui_down",    "ui",   "Menu Down",              false, "key:down,pad*:lefty+@0.30,pad*:dpaddown"   },
    { "ui_left",    "ui",   "Menu Left",              false, "key:left,pad*:leftx-@0.30,pad*:dpadleft"   },
    { "ui_right",   "ui",   "Menu Right",             false, "key:right,pad*:leftx+@0.30,pad*:dpadright" },
    { "ui_accept",  "ui",   "Menu Accept",            false, "key:enter,pad*:a"                          },
    { "ui_back",    "ui",   "Menu Back",              false, "key:esc,pad*:b"                            },
    { "ui_clear",   "ui",   "Clear Binding",          false, "key:delete,pad*:x"                         },
    { "ui_next",    "ui",   "Menu Next (Tab)",        false, "key:tab,pad*:rb"                           },
    { "ui_prev",    "ui",   "Menu Prev (Shift+Tab)",  false, "key:shift+tab,pad*:lb"                     },
    { "ui_inspector",        "ui", "Inspector",        false, "key:f8" },
    { "ui_inspector_freeze", "ui", "Inspector Freeze", false, "key:f7" },
};
inline constexpr int kDefaultInputActionCount =
    (int)(sizeof(kDefaultInputActions) / sizeof(kDefaultInputActions[0]));

// -----------------------------------------------------------------------------
// GameInputCache
// Cached action handles for per-frame gameplay queries (no string lookups).
// All queries read player 0.
// -----------------------------------------------------------------------------
struct GameInputCache
{
    int moveLeft   = -1;
    int moveRight  = -1;
    int moveUp     = -1;
    int moveDown   = -1;
    int fire       = -1;
    int jump       = -1;
    int pause      = -1;

    // Call once after all actions are registered.
    void CacheIndices(const InputMapper& mapper)
    {
        moveLeft  = mapper.FindAction("move_left");
        moveRight = mapper.FindAction("move_right");
        moveUp    = mapper.FindAction("move_up");
        moveDown  = mapper.FindAction("move_down");
        fire      = mapper.FindAction("fire");
        jump      = mapper.FindAction("jump");
        pause     = mapper.FindAction("pause");
    }

    // Returns -1.0 to +1.0 horizontal movement (left negative, right positive).
    // Analog sticks return proportional values; keyboard returns -1/0/+1.
    float GetMoveX(const InputMapper& mapper) const
    {
        return mapper.GetAxis(moveLeft, moveRight, 0);
    }

    // Returns -1.0 to +1.0 vertical movement (up negative, down positive).
    float GetMoveY(const InputMapper& mapper) const
    {
        return mapper.GetAxis(moveUp, moveDown, 0);
    }

    bool IsMoveLeftDown(const InputMapper& mapper)  const { return mapper.IsDown(moveLeft, 0); }
    bool IsMoveRightDown(const InputMapper& mapper) const { return mapper.IsDown(moveRight, 0); }
    bool IsMoveUpDown(const InputMapper& mapper)    const { return mapper.IsDown(moveUp, 0); }
    bool IsMoveDownDown(const InputMapper& mapper)  const { return mapper.IsDown(moveDown, 0); }

    bool WasFirePressed(const InputMapper& mapper)  const { return mapper.WasPressed(fire, 0); }
    bool WasJumpPressed(const InputMapper& mapper)  const { return mapper.WasPressed(jump, 0); }
    bool WasPausePressed(const InputMapper& mapper) const { return mapper.WasPressed(pause, 0); }

    bool IsFireDown(const InputMapper& mapper) const { return mapper.IsDown(fire, 0); }
    bool IsJumpDown(const InputMapper& mapper) const { return mapper.IsDown(jump, 0); }
};

// -----------------------------------------------------------------------------
// Registration
// -----------------------------------------------------------------------------
inline void RegisterDefaultInputActions(InputMapper& mapper)
{
    mapper.RegisterActions(kDefaultInputActions, kDefaultInputActionCount);
}

inline void RegisterDefaultInputActionsForContext(InputMapper& mapper, const char* context)
{
    for (int i = 0; i < kDefaultInputActionCount; ++i)
        if (std::strcmp(kDefaultInputActions[i].context, context) == 0)
            mapper.RegisterActions(&kDefaultInputActions[i], 1);
}

// Menu navigation actions (used by InputSettingsMenu and the UI focus code).
inline void SetupDefaultUIBindings(InputMapper& mapper)
{
    RegisterDefaultInputActionsForContext(mapper, "ui");
}

// Gameplay actions.
inline void SetupDefaultGameBindings(InputMapper& mapper)
{
    RegisterDefaultInputActionsForContext(mapper, "game");
}

// -----------------------------------------------------------------------------
// SetupDefaultActionLabels
//
// Hidden actions and display order for the Input tab of the settings menu.
// Labels now come from the table above (the menu reads them from the mapper).
// Call after menu.Initialize() and after the actions are registered.
// -----------------------------------------------------------------------------
inline void SetupDefaultActionLabels(InputSettingsMenu& menu)
{
    menu.SetActionHidden("ui_inspector");
    menu.SetActionHidden("ui_inspector_freeze");

    // Display order: gameplay actions first, then UI navigation.
    menu.SetActionOrder({
        "move_up", "move_down", "move_left", "move_right",
        "fire", "jump", "pause",
        "ui_up", "ui_down", "ui_left", "ui_right",
        "ui_accept", "ui_back", "ui_clear",
        "ui_next", "ui_prev"
    });
}

#endif // GAME_INPUT_BINDINGS_H
