#include <native_window/egl.h>
#include <iostream>
int main() {
    nw::Error error;
    if (nw::EglBinding::create(nullptr, {}, error) || error.code != nw::ErrorCode::Invalid) return 1;
    if (nw::validGlRequirements({3, -1, true}) || nw::validGlRequirements({2, 1, true}) || nw::validGlRequirements({0, 0, false})) return 2;
    if (!nw::validGlRequirements({2, 1, false}) || !nw::validGlRequirements({3, 3, false}) ||
        !nw::validGlRequirements({3, 3, true}) || !nw::validGlRequirements({4, 6, true})) return 3;
    // Depth, stencil and sample requests (fields default to 0 = don't care).
    if (!nw::validGlRequirements({4, 5, true, 24, 8, 0}) || !nw::validGlRequirements({3, 3, true, 0, 0, 4})) return 4;
    for (int depth : {0, 16, 24, 32})
        if (!nw::validGlRequirements({3, 3, true, depth, 0, 0})) return 5;
    for (int depth : {-1, 8, 15, 48})
        if (nw::validGlRequirements({3, 3, true, depth, 0, 0})) return 6;
    for (int stencil : {-1, 1, 4, 16})
        if (nw::validGlRequirements({3, 3, true, 0, stencil, 0})) return 7;
    for (int samples : {0, 2, 4, 8, 16})
        if (!nw::validGlRequirements({3, 3, true, 0, 0, samples})) return 8;
    for (int samples : {-1, 1, 3, 6, 32})
        if (nw::validGlRequirements({3, 3, true, 0, 0, samples})) return 9;
    // Swap interval is refused (Invalid) before any EGL call when out of range.
    if (nw::validSwapInterval(-1) || nw::validSwapInterval(2) || !nw::validSwapInterval(0) || !nw::validSwapInterval(1)) return 10;
    std::cout << "EGL validation and null-window failure passed\n";
}
