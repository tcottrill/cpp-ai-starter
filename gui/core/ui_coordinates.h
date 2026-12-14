// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

// Portable client-to-canvas mapping. Both stored samples are already logical;
// a mapping change resets the delta rather than turning a resize into a drag.
namespace UICoordinates {
constexpr int DecodeWheelDelta(uint16_t packet) {
    return packet < 0x8000u ? static_cast<int>(packet) : static_cast<int>(packet) - 0x10000;
}
class WheelTracker {
public:
    void Reset() { initialized_ = false; }
    int Update(int cumulative, bool focused) {
        const int delta = initialized_ && focused && focused_ ? cumulative - previous_ : 0;
        previous_ = cumulative; focused_ = focused; initialized_ = true;
        return delta;
    }
private:
    int previous_ = 0;
    bool initialized_ = false, focused_ = false;
};
struct Point { int x = 0, y = 0; };
struct Motion { Point current, previous; int dx = 0, dy = 0; bool mappingChanged = false; };
class Tracker {
public:
    void Reset() { initialized_ = false; }
    Motion Update(int rawX, int rawY, int clientW, int clientH,
                  int logicalW, int logicalH, bool yUp = false) {
        Point current{rawX, rawY};
        if (clientW > 0 && clientH > 0 && logicalW > 0 && logicalH > 0) {
            current.x = static_cast<int>(static_cast<double>(rawX) * logicalW / clientW);
            current.y = static_cast<int>(static_cast<double>(rawY) * logicalH / clientH);
        }
        const bool changed = !initialized_ || clientW != clientW_ || clientH != clientH_ ||
            logicalW != logicalW_ || logicalH != logicalH_ || yUp != yUp_;
        const Point previous = changed ? current : last_;
        last_ = current; initialized_ = true;
        clientW_ = clientW; clientH_ = clientH;
        logicalW_ = logicalW; logicalH_ = logicalH; yUp_ = yUp;
        return {current, previous, current.x - previous.x, current.y - previous.y, changed};
    }
private:
    bool initialized_ = false, yUp_ = false;
    int clientW_ = 0, clientH_ = 0, logicalW_ = 0, logicalH_ = 0;
    Point last_;
};
}
