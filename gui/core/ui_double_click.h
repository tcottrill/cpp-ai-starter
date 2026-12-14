// SPDX-License-Identifier: MIT
#pragma once
// Client-pixel positions keep the four-pixel slop independent of UI scaling.
class UIDoubleClickDetector
{
    bool pending = false;
    int lastX = 0;
    int lastY = 0;
    double lastTime = 0.0;
public:
    void Reset()
    {
        pending = false;
    }
    bool Update(bool pressed, int x, int y, double now, double interval)
    {
        if (!pressed)
            return false;
        const double dx = static_cast<double>(x) - lastX;
        const double dy = static_cast<double>(y) - lastY;
        const double elapsed = now - lastTime;
        const bool twice = pending && elapsed >= 0.0 && elapsed <= interval &&
            dx * dx + dy * dy <= 16.0;
        pending = !twice;
        lastX = x;
        lastY = y;
        lastTime = now;
        return twice;
    }
};
