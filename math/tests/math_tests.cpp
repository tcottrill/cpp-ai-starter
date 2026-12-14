// SPDX-License-Identifier: MIT
// Tests for the math module: Rect2D::contains, SRGBHex and aae::math::ortho.
// Plain main; prints one line per failed check and a final summary line.
#include <cmath>
#include <cstdio>

#include "rect2d.h"
#include "color_srgb.h"
#include "MathUtils.h"

static int g_checks = 0;
static int g_failures = 0;

static void Check(bool ok, const char* what)
{
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

// Column-major mat4 times the point (x, y, 0, 1); returns x and y.
static void Transform(const aae::math::mat4& M, float x, float y, float& ox, float& oy)
{
    ox = M.m[0] * x + M.m[4] * y + M.m[12];
    oy = M.m[1] * x + M.m[5] * y + M.m[13];
}

int main()
{
    // Rect2D(10,20,30,40) covers x 10..40, y 20..60; edges count as inside.
    {
        Rect2D r(10.0f, 20.0f, 30.0f, 40.0f);
        Check(r.contains(Vec2(25.0f, 40.0f)), "rect: inside point");
        Check(r.contains(Vec2(10.0f, 20.0f)), "rect: top-left edge point");
        Check(r.contains(Vec2(40.0f, 60.0f)), "rect: bottom-right edge point");
        Check(!r.contains(Vec2(9.9f, 40.0f)), "rect: left of the rect");
        Check(!r.contains(Vec2(40.1f, 40.0f)), "rect: right of the rect");
        Check(!r.contains(Vec2(25.0f, 19.9f)), "rect: above the rect");
        Check(!r.contains(Vec2(25.0f, 60.1f)), "rect: below the rect");
    }

    // SRGBHex(0x808080): sRGB 128/255 is 0.21586 in linear light.
    {
        aae::math::vec4 c = SRGBHex(0x808080);
        Check(std::fabs(c.x - 0.21586f) < 1e-4f, "srgb: grey red channel");
        Check(std::fabs(c.y - 0.21586f) < 1e-4f, "srgb: grey green channel");
        Check(std::fabs(c.z - 0.21586f) < 1e-4f, "srgb: grey blue channel");
        Check(c.w == 1.0f, "srgb: default alpha is 1");
    }

    // ortho(0,1920,1080,0,-1,1): (0,0) -> (-1,1) and (1920,1080) -> (1,-1).
    {
        aae::math::mat4 M = aae::math::ortho(0.0f, 1920.0f, 1080.0f, 0.0f, -1.0f, 1.0f);
        float x = 0.0f, y = 0.0f;
        Transform(M, 0.0f, 0.0f, x, y);
        Check(std::fabs(x - (-1.0f)) < 1e-5f && std::fabs(y - 1.0f) < 1e-5f,
              "ortho: (0,0) maps to (-1,1)");
        Transform(M, 1920.0f, 1080.0f, x, y);
        Check(std::fabs(x - 1.0f) < 1e-5f && std::fabs(y - (-1.0f)) < 1e-5f,
              "ortho: (1920,1080) maps to (1,-1)");
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
