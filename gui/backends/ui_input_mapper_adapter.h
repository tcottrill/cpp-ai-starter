// SPDX-License-Identifier: MIT
#pragma once
// The one place the GUI knows the input module's InputMapper. The GUI reads the named
// navigation actions only from UIInputState::actionNav; this adapter fills them.
// ASCII-only comments.

#include "ui_input.h"

class InputMapper;

// Install the mapper used by Fill and route UIInput_SetNavSuppressed to
// InputMapper::SetSuppressed. Null uninstalls both.
void UIInputMapperAdapter_Install(InputMapper* mapper);

// Copy ui_left, ui_right, ui_up, ui_down, ui_next, ui_prev, ui_accept and
// ui_back (pressed and held) into input.actionNav. Call right after
// input.BeginFrame. With no mapper installed the fields are cleared.
void UIInputMapperAdapter_Fill(UIInputState& input);
