// SPDX-License-Identifier: MIT
#include "ui_retained_host.h"

namespace
{
    UIRetainedHost& Host_()
    {
        static UIRetainedHost host;
        return host;
    }
}

void UIRetainedHost_Set(const UIRetainedHost& host)
{
    Host_() = host;
}

const UIRetainedHost& UIRetainedHost_Get()
{
    return Host_();
}
