// Unit tests for stick_shape (dead zone, saturation, threshold, hysteresis, calibration).
#include "microtest.h"
#include "../stick_shape.h"
#include <cmath>
#include <limits>

using namespace stickshape;

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static void test_axis()
{
    Params p;
    p.deadzone = 0.10f;
    CHECK(near(ShapeAxis(0.0f, p), 0.0f));
    CHECK(ShapeAxis(0.0999f, p) == 0.0f);
    CHECK(ShapeAxis(0.1001f, p) > 0.0f && ShapeAxis(0.1001f, p) < 0.001f);
    CHECK(near(ShapeAxis(1.0f, p), 1.0f));
    CHECK(near(ShapeAxis(1.5f, p), 1.0f));

    Params q;
    q.deadzone = 0.10f;
    q.saturation = 0.80f;
    CHECK(near(ShapeAxis(0.8f, q), 1.0f));
    CHECK(near(ShapeAxis(0.9f, q), 1.0f));

    bool odd = true;
    for (int i = 0; i <= 200; ++i) {
        float v = (float)i / 100.0f - 1.0f;
        if (!near(ShapeAxis(-v, p), -ShapeAxis(v, p))) odd = false;
    }
    CHECK(odd);

    bool mono = true;
    float prev = ShapeAxis(-1.0f, p);
    for (int i = 1; i <= 2000; ++i) {
        float v = -1.0f + (float)i / 1000.0f;
        float o = ShapeAxis(v, p);
        if (o < prev - 1e-6f) mono = false;
        prev = o;
    }
    CHECK(mono);
}

static void test_radial()
{
    Params p;
    p.deadzone = 0.10f; p.saturation = 1.0f;
    Vec2 o = ShapeStick({0.05f, 0.05f}, p);
    CHECK(near(o.x, 0) && near(o.y, 0));
    o = ShapeStick({0.6f, 0.3f}, p);
    CHECK(o.x > 0 && near(o.y / o.x, 0.5f));
    o = ShapeStick({0.70710678f, 0.70710678f}, p);
    CHECK(near(o.x, 0.7071f) && near(o.y, 0.7071f));
    o = ShapeStick({1.0f, 1.0f}, p);
    CHECK(near(o.x, 1) && near(o.y, 1));
    o = ShapeStick({1.0f, 0.3f}, p);
    CHECK(o.x == 1.0f);
    o = ShapeStick({1.0f, 0.0f}, p);
    CHECK(near(o.x, 1) && near(o.y, 0));

    Params q;
    q.deadzone = 0.15f; q.saturation = 0.85f;
    o = ShapeStick({0.70710678f, 0.70710678f}, q);
    CHECK(o.x >= 0.8f && o.y >= 0.8f);
    o = ShapeStick({1.0f, 1.0f}, q);
    CHECK(near(o.x, 1) && near(o.y, 1));
}

static void test_per_axis()
{
    Params p;
    p.deadzone = 0.15f; p.saturation = 0.85f; p.radial = false;
    const float vs[] = {0.2f, 0.5f, 0.84f, 0.9f};
    for (float v : vs) {
        float e = (v - 0.15f) / (0.85f - 0.15f);
        if (e > 1) e = 1;
        Vec2 o = ShapeStick({v, -v}, p);
        CHECK(near(o.x, e));
        CHECK(near(o.y, -e));
    }
}

static void test_digital()
{
    Params p;
    p.deadzone = 0.5f; p.threshold = 0.3f;
    DigitalState s;
    UpdateDigital(0.3f, p, s);
    CHECK(s.pos == 1 && s.neg == 0);
    CHECK(ShapeAxis(0.3f, p) == 0.0f);
    DigitalState n;
    UpdateDigital(-0.3f, p, n);
    CHECK(n.neg == 1 && n.pos == 0);

    Params h;
    h.threshold = 0.30f; h.hysteresis = 0.05f;
    DigitalState d;
    UpdateDigital(0.30f, h, d); CHECK(d.pos == 1);
    UpdateDigital(0.27f, h, d); CHECK(d.pos == 1);
    UpdateDigital(0.249f, h, d); CHECK(d.pos == 0);

    Params z;
    z.threshold = 0.30f; z.hysteresis = 0.0f;
    DigitalState a, b;
    int toggles = 0; uint8_t last = 0;
    const float noise[] = {0.32f, 0.28f, 0.32f, 0.28f, 0.32f, 0.28f};
    for (float v : noise) { UpdateDigital(v, z, a); if (a.pos != last) { ++toggles; last = a.pos; } }
    CHECK(toggles >= 4);
    toggles = 0; last = 0;
    for (float v : noise) { UpdateDigital(v, h, b); if (b.pos != last) { ++toggles; last = b.pos; } }
    CHECK(toggles == 1 && b.pos == 1);
}

static void test_normalize()
{
    AxisCal c{0, 511, 1023, false};
    CHECK(near(Normalize(1023, c), 1.0f));
    CHECK(near(Normalize(0, c), -1.0f));
    CHECK(near(Normalize(511, c), 0.0f));
    CHECK(std::fabs(Normalize(767, c) - 0.5f) < 0.01f);
    CHECK(near(Normalize(5000, c), 1.0f));
    AxisCal ci{0, 511, 1023, true};
    CHECK(near(Normalize(1023, ci), -1.0f));
    CHECK(near(Normalize(0, ci), 1.0f));
    AxisCal z{5, 5, 5, false};
    CHECK(near(Normalize(5, z), 0.0f));
    CHECK(near(Normalize(100, z), 0.0f));
    AxisCal s{-32768, 0, 32767, false};
    CHECK(near(Normalize(-32768, s), -1.0f));
    CHECK(near(Normalize(32767, s), 1.0f));

    AxisCal u{0, 0, 255, false};
    CHECK(near(NormalizeUnipolar(0, u), 0.0f));
    CHECK(near(NormalizeUnipolar(255, u), 1.0f));
    CHECK(std::fabs(NormalizeUnipolar(128, u) - 0.502f) < 0.001f);
    AxisCal ui{0, 0, 255, true};
    CHECK(near(NormalizeUnipolar(0, ui), 1.0f));
}

static void test_sanitize()
{
    Params p;
    p.deadzone = 0.9f; p.saturation = 0.5f;
    Params r = Sanitize(p);
    CHECK(r.saturation > r.deadzone);

    Params n;
    n.deadzone = -0.2f; n.saturation = -1.0f; n.threshold = -3.0f; n.hysteresis = -1.0f;
    r = Sanitize(n);
    CHECK(r.deadzone == 0.0f && r.threshold == 0.0f && r.hysteresis == 0.0f);
    CHECK(r.saturation > r.deadzone);

    Params nan;
    nan.deadzone = std::numeric_limits<float>::quiet_NaN();
    Params fb;
    fb.deadzone = 0.0f;
    r = Sanitize(nan, fb);
    CHECK(r.deadzone == 0.0f);

    Params hy;
    hy.threshold = 0.2f; hy.hysteresis = 0.5f;
    r = Sanitize(hy);
    CHECK(near(r.hysteresis, 0.2f));
}

static void test_int8_trigger()
{
    CHECK(ToInt8(1.0f) == 127);
    CHECK(ToInt8(-1.0f) == -127);
    CHECK(ToInt8(-5.0f) == -127);
    CHECK(ToInt8(0.0f) == 0);
    bool never = true;
    for (int i = 0; i <= 2000; ++i) {
        float v = -1.5f + (float)i * 0.0015f;
        if (ToInt8(v) == -128) never = false;
    }
    CHECK(never);

    ButtonState b;
    UpdateTrigger(0.11f, 0.12f, 0.0f, b); CHECK(b.down == 0);
    UpdateTrigger(0.12f, 0.12f, 0.0f, b); CHECK(b.down == 1);
    UpdateTrigger(0.11f, 0.12f, 0.0f, b); CHECK(b.down == 0);
}

static CalResult learn(float rest_centre, float rest_dev, float sweep_lo, float sweep_hi)
{
    CalLearner l;
    CalBegin(l);
    for (int i = 0; i < 90; ++i) {
        float d = (i % 3 == 0) ? -rest_dev : (i % 3 == 1 ? rest_dev : 0.0f);
        CalFeedRest(l, rest_centre + d);
    }
    for (int i = 0; i <= 100; ++i)
        CalFeedSweep(l, sweep_lo + (sweep_hi - sweep_lo) * (float)i / 100.0f);
    return CalFinish(l);
}

static void test_calibrate()
{
    NormCal id;
    CHECK(IsIdentity(id));
    bool same = true;
    for (int i = 0; i <= 2000; ++i) {
        float v = -1.0f + (float)i * 0.001f;
        if (Calibrate(v, id) != v) same = false;
    }
    CHECK(same);
    CHECK(Calibrate(1.5f, id) == 1.0f);
    CHECK(Calibrate(-1.5f, id) == -1.0f);

    NormCal c{-0.9f, 0.1f, 0.8f};
    CHECK(!IsIdentity(c));
    CHECK(near(Calibrate(0.1f, c), 0.0f));
    CHECK(near(Calibrate(0.8f, c), 1.0f));
    CHECK(near(Calibrate(-0.9f, c), -1.0f));
    CHECK(near(Calibrate(0.45f, c), 0.5f));
    CHECK(near(Calibrate(-0.4f, c), -0.5f));
    CHECK(near(Calibrate(1.0f, c), 1.0f));
    CHECK(near(Calibrate(-1.0f, c), -1.0f));
    CHECK(Calibrate(std::numeric_limits<float>::quiet_NaN(), c) == 0.0f);
    CHECK(Calibrate(std::numeric_limits<float>::quiet_NaN(), id) == 0.0f);

    NormCal zlo{0.1f, 0.1f, 0.8f};      // nothing below the centre
    CHECK(Calibrate(-0.5f, zlo) == 0.0f);
    CHECK(near(Calibrate(0.8f, zlo), 1.0f));
    NormCal zhi{-0.9f, 0.1f, 0.1f};     // nothing above the centre
    CHECK(Calibrate(0.5f, zhi) == 0.0f);
    CHECK(near(Calibrate(-0.9f, zhi), -1.0f));

    NormCal u{0.1f, 0.5f, 0.9f};
    CHECK(near(CalibrateUnipolar(0.1f, u), 0.0f));
    CHECK(near(CalibrateUnipolar(0.9f, u), 1.0f));
    CHECK(near(CalibrateUnipolar(0.5f, u), 0.5f));
    CHECK(near(CalibrateUnipolar(0.0f, u), 0.0f));
    CHECK(near(CalibrateUnipolar(1.0f, u), 1.0f));
    CHECK(CalibrateUnipolar(std::numeric_limits<float>::quiet_NaN(), u) == 0.0f);
    NormCal bad{0.5f, 0.5f, 0.5f};
    CHECK(near(CalibrateUnipolar(0.7f, bad), 0.7f));
    CHECK(CalibrateUnipolar(1.5f, bad) == 1.0f);
}

static void test_learner()
{
    CalResult r = learn(0.15f, 0.01f, -0.92f, 0.95f);
    CHECK(r.ok);
    CHECK(!r.end_resting);
    CHECK(std::fabs(r.cal.centre - 0.15f) < 0.005f);
    CHECK(near(r.cal.min, -0.92f));
    CHECK(near(r.cal.max, 0.95f));
    CHECK(std::fabs(r.rest_jitter - 0.01f) < 0.002f);
    CHECK(near(r.suggested_deadzone, 0.02f));

    r = learn(0.0f, 0.0f, -1.0f, 1.0f);       // noiseless
    CHECK(r.ok);
    CHECK(r.suggested_deadzone == 0.0f);

    r = learn(0.0f, 0.001f, -1.0f, 1.0f);     // under 0.005
    CHECK(r.suggested_deadzone == 0.0f);

    r = learn(0.0f, 0.02f, -1.0f, 1.0f);      // 0.03 exactly: must not round to 0.04
    CHECK(near(r.suggested_deadzone, 0.03f));

    r = learn(0.0f, 0.0f, 0.0f, 0.0f);        // unmoved
    CHECK(!r.ok);
    r = learn(0.0f, 0.0f, -0.1f, 0.1f);       // within +-0.1
    CHECK(!r.ok);
    r = learn(0.0f, 0.0f, 0.0f, 0.9f);        // one side only
    CHECK(!r.ok);

    r = learn(-0.97f, 0.0f, -0.97f, 0.96f);   // slider resting at one end
    CHECK(r.ok);
    CHECK(r.end_resting);
    CHECK(std::fabs(r.cal.centre - (-0.005f)) < 0.001f);
    CHECK(near(r.cal.min, -0.97f));
    CHECK(near(r.cal.max, 0.96f));
    r = learn(-0.97f, 0.0f, -0.97f, -0.7f);   // end-resting but barely moved
    CHECK(!r.ok);

    r = learn(0.0f, 0.5f, -1.0f, 1.0f);       // very noisy rest
    CHECK(near(r.suggested_deadzone, 0.30f));

    CalLearner l;                              // no rest samples
    CalBegin(l);
    CalFeedSweep(l, -1.0f); CalFeedSweep(l, 1.0f);
    CHECK(!CalFinish(l).ok);

    CalBegin(l);                               // NaN ignored
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CalFeedRest(l, nan);
    CHECK(l.rest_n == 0);
    CalFeedRest(l, 0.0f); CalFeedRest(l, nan);
    CalFeedSweep(l, nan); CalFeedSweep(l, -0.8f); CalFeedSweep(l, 0.8f); CalFeedSweep(l, nan);
    CHECK(l.rest_n == 1);
    r = CalFinish(l);
    CHECK(r.ok);
    CHECK(near(r.cal.min, -0.8f) && near(r.cal.max, 0.8f));
}

static void test_curve()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float exps[] = {0.5f, 1.0f, 1.5f, 3.0f};
    for (float e : exps) {
        CHECK(ApplyCurve(0.0f, e) == 0.0f);
        CHECK(near(ApplyCurve(1.0f, e), 1.0f));
        CHECK(near(ApplyCurve(-1.0f, e), -1.0f));
    }
    bool exact = true;
    for (int i = -1000; i <= 1000; ++i) {
        float x = (float)i / 1000.0f;
        if (ApplyCurve(x, 1.0f) != x) exact = false;
    }
    CHECK(exact);

    bool odd = true;
    for (float e : exps)
        for (int i = 0; i <= 100; ++i) {
            float x = (float)i / 100.0f;
            if (ApplyCurve(-x, e) != -ApplyCurve(x, e)) odd = false;
        }
    CHECK(odd);

    const float mono_e[] = {0.5f, 3.0f};
    for (float e : mono_e) {
        bool mono = true;
        float prev = ApplyCurve(0.0f, e);
        for (int i = 1; i <= 1000; ++i) {
            float y = ApplyCurve((float)i / 1000.0f, e);
            if (y < prev) mono = false;
            prev = y;
        }
        CHECK(mono);
    }
    CHECK(near(ApplyCurve(0.5f, 1.5f), 0.35355f));
    CHECK(near(ApplyCurve(0.5f, 0.7f), 0.61557f));
    CHECK(ApplyCurve(nan, 2.0f) == 0.0f);
    CHECK(ApplyCurve(nan, 1.0f) == 0.0f);
}

static void test_anti_deadzone()
{
    CHECK(ApplyAntiDeadzone(0.0f, 0.2f) == 0.0f);
    CHECK(std::fabs(ApplyAntiDeadzone(0.001f, 0.2f) - 0.2008f) < 1e-4f);
    CHECK(near(ApplyAntiDeadzone(1.0f, 0.2f), 1.0f));
    CHECK(near(ApplyAntiDeadzone(-1.0f, 0.2f), -1.0f));
    bool exact = true;
    for (int i = -1000; i <= 1000; ++i) {
        float x = (float)i / 1000.0f;
        if (ApplyAntiDeadzone(x, 0.0f) != x) exact = false;
    }
    CHECK(exact);
    bool sym = true;
    for (int i = 0; i <= 100; ++i) {
        float x = (float)i / 100.0f;
        if (ApplyAntiDeadzone(-x, 0.3f) != -ApplyAntiDeadzone(x, 0.3f)) sym = false;
    }
    CHECK(sym);
}

static void test_feel()
{
    Feel d;
    CHECK(IsDefault(d));
    Feel c; c.curve = 2.0f;
    CHECK(!IsDefault(c));

    bool same = true;
    for (int i = -20; i <= 20; ++i)
        for (int j = -20; j <= 20; ++j) {
            Vec2 in{(float)i / 10.0f, (float)j / 10.0f};
            Vec2 o = ApplyFeelStick(in, d);
            if (o.x != in.x || o.y != in.y) same = false;
        }
    CHECK(same);
    bool same_axis = true;
    for (int i = -1000; i <= 1000; ++i) {
        float x = (float)i / 1000.0f;
        if (ApplyFeelAxis(x, d) != x) same_axis = false;
    }
    CHECK(same_axis);

    Vec2 o = ApplyFeelStick(Vec2{0.6f, 0.3f}, c);
    float m = std::sqrt(0.6f * 0.6f + 0.3f * 0.3f);
    CHECK(std::fabs(o.y / o.x - 0.5f) < 1e-4f);
    CHECK(std::fabs(std::sqrt(o.x * o.x + o.y * o.y) - m * m) < 1e-4f);

    o = ApplyFeelStick(Vec2{1.0f, 1.0f}, c);
    CHECK(o.x == 1.0f && o.y == 1.0f);
    Feel e; e.curve = 0.5f; e.anti_deadzone = 0.3f;
    o = ApplyFeelStick(Vec2{1.0f, 1.0f}, e);
    CHECK(o.x == 1.0f && o.y == 1.0f);
    o = ApplyFeelStick(Vec2{0.0f, 0.0f}, c);
    CHECK(o.x == 0.0f && o.y == 0.0f);

    CHECK(near(ApplyFeelAxis(0.5f, c), 0.25f));
    Feel a; a.anti_deadzone = 0.2f;
    CHECK(near(ApplyFeelAxis(0.5f, a), 0.6f));
    CHECK(near(ApplyFeelAxis(-0.5f, a), -0.6f));
}

static void test_smooth()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(Smooth(0.2f, 0.9f, 0.016f, 0.0f) == 0.9f);
    CHECK(Smooth(0.2f, 0.9f, 0.0f, 0.02f) == 0.2f);
    CHECK(Smooth(0.2f, 0.9f, -1.0f, 0.02f) == 0.2f);
    CHECK(std::fabs(Smooth(0.0f, 1.0f, 0.02f, 0.02f) - 0.632f) < 1e-3f);

    bool over = true;
    float v = 0.0f;
    for (int i = 0; i < 1000; ++i) {
        v = Smooth(v, 1.0f, 0.001f, 0.02f);
        if (v > 1.0f) over = false;
    }
    CHECK(over);
    over = true; v = 0.0f;
    for (int i = 0; i < 100; ++i) {                // huge dt: still no overshoot
        v = Smooth(v, 1.0f, 10.0f, 0.001f);
        if (v > 1.0f) over = false;
    }
    CHECK(over);

    v = 0.5f;
    for (int i = 0; i < 1000; ++i) v = Smooth(v, 0.0f, 0.001f, 0.02f);
    CHECK(v == 0.0f);

    CHECK(Smooth(nan, 0.7f, 0.01f, 0.02f) == 0.7f);
    CHECK(Smooth(0.0f, nan, 0.01f, 0.02f) == 0.0f);
    CHECK(Smooth(0.3f, 0.8f, 0.01f, nan) == 0.8f);
    CHECK(Smooth(0.3f, 0.8f, 0.01f, -0.5f) == 0.8f);
    CHECK(Smooth(0.3f, 0.8f, nan, 0.02f) == 0.3f);
}

static void test_sanitize_feel()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Feel f; f.curve = 9.0f; f.anti_deadzone = 0.9f; f.smoothing_tau = 3.0f;
    Feel s = SanitizeFeel(f);
    CHECK(s.curve == 3.0f && s.anti_deadzone == 0.5f && s.smoothing_tau == 0.5f);
    f.curve = 0.1f; f.anti_deadzone = -1.0f; f.smoothing_tau = -1.0f;
    s = SanitizeFeel(f);
    CHECK(s.curve == 0.5f && s.anti_deadzone == 0.0f && s.smoothing_tau == 0.0f);
    f.curve = nan; f.anti_deadzone = nan; f.smoothing_tau = nan;
    s = SanitizeFeel(f);
    CHECK(s.curve == 1.0f && s.anti_deadzone == 0.0f && s.smoothing_tau == 0.0f);
    CHECK(IsDefault(SanitizeFeel(Feel{})));
}

static DigitalState latch_for(float v)
{
    Params p; p.threshold = 0.25f; p.hysteresis = 0.0f;
    DigitalState d; UpdateDigital(v, p, d); return d;
}

static Gate4 gate(float x, float y, Gate4 prev)
{
    return UpdateGate4(x, y, latch_for(x), latch_for(y), prev);
}

static void test_gate4()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(gate(0.1f, -0.1f, Gate4::None) == Gate4::None);
    CHECK(gate(-0.5f, 0.0f, Gate4::None) == Gate4::Left);
    CHECK(gate(0.5f, 0.0f, Gate4::None) == Gate4::Right);
    CHECK(gate(0.0f, -0.5f, Gate4::None) == Gate4::Up);
    CHECK(gate(0.0f, 0.5f, Gate4::None) == Gate4::Down);

    CHECK(gate(-0.9f, -0.3f, Gate4::None) == Gate4::Left);
    CHECK(gate(-0.9f, -0.3f, Gate4::Up) == Gate4::Left);
    CHECK(gate(-0.8f, -0.7f, Gate4::Left) == Gate4::Left);
    CHECK(gate(-0.8f, -0.7f, Gate4::Up) == Gate4::Up);
    CHECK(gate(-0.8f, -0.7f, Gate4::None) == Gate4::Left);
    CHECK(gate(-0.8f, -0.7f, Gate4::Right) == Gate4::Left);

    // Jr. Pac-Man: Left held, thumb drifts up, then swings to Up, then back.
    Gate4 g = gate(-0.9f, 0.0f, Gate4::None);           CHECK(g == Gate4::Left);
    g = gate(-0.9f, -0.35f, g);                         CHECK(g == Gate4::Left);
    g = gate(-0.8f, -0.75f, g);                         CHECK(g == Gate4::Left);
    g = gate(-0.5f, -0.9f, g);                          CHECK(g == Gate4::Up);
    g = gate(-0.9f, -0.3f, g);                          CHECK(g == Gate4::Left);

    CHECK(gate(-0.6f, -0.6f, Gate4::None) == Gate4::Left);
    CHECK(gate(-0.6f, -0.6f, Gate4::Up) == Gate4::Up);

    CHECK(gate(0.0f, 0.0f, Gate4::Left) == Gate4::None);
    CHECK(gate(0.1f, 0.1f, Gate4::Down) == Gate4::None);

    CHECK(UpdateGate4(nan, -0.8f, latch_for(0.8f), latch_for(-0.8f), Gate4::None) == Gate4::Up);

    bool idem = true;
    const Gate4 all[5] = { Gate4::None, Gate4::Left, Gate4::Right, Gate4::Up, Gate4::Down };
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 40; ++j) {
            const float x = -1.0f + 0.05f * (float)i, y = -1.0f + 0.05f * (float)j;
            const DigitalState dx = latch_for(x), dy = latch_for(y);
            for (Gate4 pv : all) {
                const Gate4 a = UpdateGate4(x, y, dx, dy, pv);
                if (UpdateGate4(x, y, dx, dy, a) != a) idem = false;
            }
        }
    CHECK(idem);
}

static void run_all()
{
    test_gate4();
    test_curve();
    test_anti_deadzone();
    test_feel();
    test_smooth();
    test_sanitize_feel();
    test_calibrate();
    test_learner();
    test_axis();
    test_radial();
    test_per_axis();
    test_digital();
    test_normalize();
    test_sanitize();
    test_int8_trigger();
}

TEST_MAIN()
