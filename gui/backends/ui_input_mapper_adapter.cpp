// SPDX-License-Identifier: MIT
#include "ui_input_mapper_adapter.h"
#include "input_mapper.h"

namespace
{
    InputMapper* s_mapper = nullptr;
    int s_index[(int)UIActionKey::Count];
    int s_resolvedCount = -1;

    const char* const kNames[(int)UIActionKey::Count] = {
        "ui_left", "ui_right", "ui_up", "ui_down",
        "ui_next", "ui_prev", "ui_accept", "ui_back"
    };

    void Resolve()
    {
        for (int i = 0; i < (int)UIActionKey::Count; ++i)
            s_index[i] = s_mapper->FindAction(kNames[i]);
        s_resolvedCount = s_mapper->GetActionCount();
    }

    void ForwardSuppressed(bool suppressed)
    {
        if (s_mapper) s_mapper->SetSuppressed(suppressed);
    }
}

void UIInputMapperAdapter_Install(InputMapper* mapper)
{
    s_mapper = mapper;
    s_resolvedCount = -1;
    UIInput_SetNavSuppressHook(mapper ? &ForwardSuppressed : nullptr);
}

void UIInputMapperAdapter_Fill(UIInputState& input)
{
    input.actionNav = UIActionNav{};
    if (!s_mapper) return;
    // Re-resolve when actions were registered after the last lookup.
    if (s_resolvedCount != s_mapper->GetActionCount()) Resolve();
    for (int i = 0; i < (int)UIActionKey::Count; ++i)
    {
        if (s_index[i] < 0) continue;
        input.actionNav.pressed[i] = s_mapper->WasPressed(s_index[i]);
        input.actionNav.down[i]    = s_mapper->IsDown(s_index[i]);
    }
}
