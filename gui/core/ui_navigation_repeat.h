// SPDX-License-Identifier: MIT
#pragma once

#include "ui_navigation_events.h"
#include <algorithm>
#include <array>
#include <cmath>

// Platform-neutral held-key repeat. Append to the semantic edge queue before
// routing navigation. Each held key has its own clock; adding a second key
// does not restart the first key's delay. Activation/cancel keys never repeat.
class UINavigationRepeat
{
public:
    void Reset() { states_ = {}; }

    void Append(float dt, const std::vector<UINavigationKey>& held,
        std::vector<UINavigationKey>& pressed)
    {
        dt = std::isfinite(dt) ? (std::max)(0.f, dt) : 0.f;
        for (size_t i = 0; i < states_.size(); ++i)
        {
            const auto key = static_cast<UINavigationKey>(i);
            auto& state = states_[i];
            if (std::find(held.begin(), held.end(), key) == held.end())
            {
                state = {};
                continue;
            }
            if (!state.down)
            {
                state.down = true;
                if (std::find(pressed.begin(), pressed.end(), key) == pressed.end())
                    pressed.push_back(key);
            }
            if (key == UINavigationKey::Accept || key == UINavigationKey::Cancel || key == UINavigationKey::Back)
                continue;
            state.elapsed += dt;
            while (state.elapsed + .00001f >= state.next)
            {
                pressed.push_back(key);
                state.next += .08f;
            }
        }
    }

private:
    struct State { bool down = false; float elapsed = 0.f; float next = .4f; };
    std::array<State, static_cast<size_t>(UINavigationKey::Previous) + 1> states_{};
};
