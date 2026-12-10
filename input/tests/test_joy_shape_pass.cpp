// Unit tests for the shared joystick shaping pass (joy_shape_pass).
#include "microtest.h"
#include "../joy_shape_pass.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace stickshape;

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static void setup_stick(JOYSTICK_INFO& j, int s, int axes, int flags, int has_raw)
{
    j.num_sticks = (j.num_sticks > s + 1) ? j.num_sticks : s + 1;
    j.stick[s].flags = flags;
    j.stick[s].num_axis = axes;
    j.stick[s].has_raw = has_raw;
}

static void reset(JOYSTICK_INFO* joys)
{
    std::memset(joys, 0, sizeof(JOYSTICK_INFO) * MAX_JOYSTICKS);
    for (int i = 0; i < MAX_JOYSTICKS; ++i) joy_shape_clear(joys[i], i);
}

static JOYSTICK_INFO g_j[MAX_JOYSTICKS];

static void test_defaults()
{
    JoyShapeSettings d = joy_shape_default_settings();
    JoyShapeSettings g = joystick_get_shape_settings();   // before any set
    CHECK(near(d.pad.deadzone, 0.10f) && near(d.pad.saturation, 1.0f));
    CHECK(near(d.pad.threshold, 0.25f) && near(d.pad.hysteresis, 0.0f));
    CHECK(d.pad.radial);
    CHECK(near(d.arcade.deadzone, 0.0f) && near(d.arcade.threshold, 0.5f));
    CHECK(!d.arcade.radial);
    CHECK(near(d.trigger_threshold, 0.12f));
    CHECK(near(g.pad.deadzone, d.pad.deadzone) && near(g.arcade.threshold, d.arcade.threshold));
    CHECK(near(g.trigger_threshold, d.trigger_threshold) && g.arcade.radial == d.arcade.radial);
}

static void test_gamepad()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.stick[0].axis[0].raw = 0.05f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f));
    CHECK_EQ(j.stick[0].axis[0].pos, 0);
    CHECK_EQ(j.stick[0].axis[0].d1, 0);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    j.stick[0].axis[0].raw = 0.3f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    CHECK(j.stick[0].axis[0].shaped > 0.0f);
    CHECK_EQ(j.stick[0].axis[0].pos, (int)ToInt8(j.stick[0].axis[0].shaped));
    // negative direction
    j.stick[0].axis[0].raw = -0.9f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d1, 1);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    CHECK(j.stick[0].axis[0].pos < 0);
}

static void test_arcade()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[1];
    j.is_gamepad = 0;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.stick[0].axis[0].raw = 0.3f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    CHECK(near(j.stick[0].axis[0].shaped, 0.3f));
    j.stick[0].axis[0].raw = 0.6f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    j.stick[0].axis[0].raw = 0.3f;
    j.stick[0].axis[1].raw = 0.3f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.3f) && near(j.stick[0].axis[1].shaped, 0.3f));
}

static void test_axis_counts()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[2];
    setup_stick(j, 0, 1, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    setup_stick(j, 1, 3, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.stick[0].axis[0].raw = 0.8f;
    for (int a = 0; a < 3; ++a) j.stick[1].axis[a].raw = (a == 1) ? -0.8f : 0.7f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.8f));
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    for (int a = 0; a < 3; ++a) {
        float want = (a == 1) ? -0.8f : 0.7f;
        CHECK(near(j.stick[1].axis[a].shaped, want));
        CHECK_EQ(j.stick[1].axis[a].d2, a == 1 ? 0 : 1);
        CHECK_EQ(j.stick[1].axis[a].d1, a == 1 ? 1 : 0);
    }
}

static void test_dpad()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.dpad_x = 1;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f));
    CHECK_EQ(j.stick[0].axis[0].pos, 127);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    j.dpad_x = -1;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].pos, -127);
    CHECK_EQ(j.stick[0].axis[0].d1, 1);
    j.dpad_x = 0;
    j.dpad_y = 1;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[1].pos, 127);
    CHECK_EQ(j.stick[0].axis[1].d2, 1);
    CHECK_EQ(j.stick[0].axis[0].pos, 0);
}

static void test_no_raw_and_unsigned()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[3];
    setup_stick(j, 0, 2, JOYFLAG_DIGITAL, 0);          // hat
    j.stick[0].axis[0].pos = 5; j.stick[0].axis[0].d1 = 1; j.stick[0].axis[0].d2 = 1;
    j.stick[0].axis[0].raw = 0.9f;
    setup_stick(j, 1, 1, JOYFLAG_ANALOGUE | JOYFLAG_UNSIGNED, 1);
    j.stick[1].axis[0].pos = 200; j.stick[1].axis[0].d2 = 1;
    j.stick[1].axis[0].raw = 0.8f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].pos, 5);
    CHECK_EQ(j.stick[0].axis[0].d1, 1);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f));
    CHECK_EQ(j.stick[1].axis[0].pos, 200);
    CHECK_EQ(j.stick[1].axis[0].d2, 1);
    CHECK(near(j.stick[1].axis[0].shaped, 0.8f));
}

static void test_triggers()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    j.num_triggers = 2;
    j.trigger[0] = 0.11f;
    j.trigger[1] = 0.13f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.button[14].b, 0);
    CHECK_EQ(j.button[15].b, 1);
    // backend-set button stays set (OR)
    reset(g_j);
    JOYSTICK_INFO& k = g_j[0];
    k.is_gamepad = 1;
    k.num_triggers = 2;
    k.trigger[0] = 0.0f; k.trigger[1] = 0.0f;
    k.button[14].b = 1;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(k.button[14].b, 1);
    // no triggers: buttons untouched
    reset(g_j);
    JOYSTICK_INFO& m = g_j[0];
    m.num_triggers = 0;
    m.trigger[0] = 1.0f; m.trigger[1] = 1.0f;
    m.button[14].b = 0; m.button[15].b = 1;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(m.button[14].b, 0);
    CHECK_EQ(m.button[15].b, 1);
}

static void test_latch_and_unplug()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    s.arcade.hysteresis = 0.05f;
    JOYSTICK_INFO& j = g_j[4];
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.stick[0].axis[0].raw = 0.6f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    j.stick[0].axis[0].raw = 0.47f;                    // inside the hysteresis band
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);                // latch persisted across calls
    // other joystick slot is independent
    JOYSTICK_INFO& o = g_j[5];
    setup_stick(o, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    o.stick[0].axis[0].raw = 0.47f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(o.stick[0].axis[0].d2, 0);

    // unplug
    j.stick[0].axis[0].raw = 0.6f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    joy_shape_clear(j, 4);
    CHECK_EQ(j.stick[0].axis[0].pos, 0);
    CHECK_EQ(j.stick[0].axis[0].d1, 0);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    CHECK_EQ(j.stick[0].has_raw, 0);
    CHECK_EQ(j.num_triggers, 0);
    CHECK(near(j.stick[0].axis[0].raw, 0.0f) && near(j.stick[0].axis[0].shaped, 0.0f));
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].pos, 0);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    // re-described with a raw value inside the band: latch must be gone
    j.stick[0].has_raw = 1;
    j.stick[0].axis[0].raw = 0.47f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
}

static void test_settings_roundtrip()
{
    JoyShapeSettings s = joy_shape_default_settings();
    s.pad.deadzone = 0.3f;
    s.trigger_threshold = 0.4f;
    joystick_set_shape_settings(s);
    JoyShapeSettings g = joystick_get_shape_settings();
    CHECK(near(g.pad.deadzone, 0.3f) && near(g.trigger_threshold, 0.4f));
    joystick_set_shape_settings(joy_shape_default_settings());
}

static void test_zero_settings_sanitised()
{
    JoyShapeSettings z;
    std::memset(&z, 0, sizeof(z));
    joystick_set_shape_settings(z);
    const JoyShapeSettings g = joystick_get_shape_settings();
    CHECK(g.pad.saturation > g.pad.deadzone && g.arcade.saturation > g.arcade.deadzone);
    CHECK(g.trigger_threshold > 0.0f && g.trigger_threshold <= 1.0f);

    reset(g_j);
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, 0, 1);
    j.stick[0].axis[0].raw = 0.15f;                      // a small deflection
    joy_shape_apply(g_j, MAX_JOYSTICKS, g);
    CHECK(j.stick[0].axis[0].shaped < 0.5f);             // not read as full
    joystick_set_shape_settings(joy_shape_default_settings());
}

// ---------------------------------------------------------------------------
// reference_apply: DELIBERATE DUPLICATION. This is a verbatim copy of the phase 1
// joy_shape_apply (and its write_axis helper), taken before the per-device slots
// were added, with its own latch arrays. It is the frozen phase 1 behaviour that
// the real pass is compared against with == (bit for bit). Do not "fix" or
// refactor it, and do not make it call into joy_shape_pass.cpp.
// ---------------------------------------------------------------------------
static stickshape::DigitalState ref_latch[MAX_JOYSTICKS][MAX_JOYSTICK_STICKS][MAX_JOYSTICK_AXIS];
static stickshape::ButtonState  ref_trig[MAX_JOYSTICKS][2];

static void ref_write_axis(JOYSTICK_AXIS_INFO& ax, float shaped, const DigitalState& d)
{
    ax.shaped = shaped;
    ax.pos = (int)ToInt8(shaped);
    ax.d1 = d.neg ? 1 : 0;
    ax.d2 = d.pos ? 1 : 0;
}

static void reference_apply(JOYSTICK_INFO* joys, int count, const JoyShapeSettings& s)
{
    if (!joys) return;
    if (count > MAX_JOYSTICKS) count = MAX_JOYSTICKS;
    for (int i = 0; i < count; ++i) {
        JOYSTICK_INFO& j = joys[i];
        const Params& p = j.is_gamepad ? s.pad : s.arcade;
        int ns = j.num_sticks;
        if (ns > MAX_JOYSTICK_STICKS) ns = MAX_JOYSTICK_STICKS;
        for (int st = 0; st < ns; ++st) {
            JOYSTICK_STICK_INFO& stick = j.stick[st];
            if (!stick.has_raw) continue;
            int na = stick.num_axis;
            if (na > MAX_JOYSTICK_AXIS) na = MAX_JOYSTICK_AXIS;
            if (stick.flags & JOYFLAG_UNSIGNED) {
                for (int a = 0; a < na; ++a)
                    stick.axis[a].shaped = ShapeAxis(stick.axis[a].raw, p);   // legacy pos/d1/d2 stay
                continue;
            }
            float out[MAX_JOYSTICK_AXIS] = {0, 0, 0};
            if (j.is_gamepad && na == 2) {
                Vec2 v = ShapeStick({stick.axis[0].raw, stick.axis[1].raw}, p);
                out[0] = v.x; out[1] = v.y;
            } else {
                for (int a = 0; a < na; ++a) out[a] = ShapeAxis(stick.axis[a].raw, p);
            }
            for (int a = 0; a < na; ++a) {
                DigitalState& d = ref_latch[i][st][a];
                UpdateDigital(stick.axis[a].raw, p, d);
                ref_write_axis(stick.axis[a], out[a], d);
            }
        }
        // D-pad overlay on stick 0 (never touches shaped).
        if (j.num_sticks > 0 && j.stick[0].num_axis >= 2) {
            const int dp[2] = { j.dpad_x, j.dpad_y };
            for (int a = 0; a < 2; ++a) {
                if (dp[a] == 0) continue;
                JOYSTICK_AXIS_INFO& ax = j.stick[0].axis[a];
                ax.pos = dp[a] > 0 ? 127 : -127;
                ax.d1 = dp[a] < 0 ? 1 : 0;
                ax.d2 = dp[a] > 0 ? 1 : 0;
            }
        }
        if (j.num_triggers == 2) {
            for (int t = 0; t < 2; ++t) {
                ButtonState& b = ref_trig[i][t];
                UpdateTrigger(j.trigger[t], s.trigger_threshold, p.hysteresis, b);
                if (b.down) j.button[14 + t].b = 1;
            }
        }
    }
}

static void ref_reset_latches()
{
    std::memset(ref_latch, 0, sizeof(ref_latch));
    std::memset(ref_trig, 0, sizeof(ref_trig));
}

// --- phase 1 regression -----------------------------------------------------
static JOYSTICK_INFO g_ref[MAX_JOYSTICKS];

static void describe_devices(JOYSTICK_INFO* joys)
{
    reset(joys);
    JOYSTICK_INFO& pad = joys[0];                       // gamepad: 2 sticks x 2 axes, 2 triggers
    pad.is_gamepad = 1;
    setup_stick(pad, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    setup_stick(pad, 1, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    pad.num_triggers = 2;
    JOYSTICK_INFO& arc = joys[1];                       // arcade: 1 stick x 2 axes + a 3-axis stick
    arc.is_gamepad = 0;
    setup_stick(arc, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    setup_stick(arc, 1, 3, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
}

static void feed(JOYSTICK_INFO* joys, int ix, int iy)
{
    const float x = -1.0f + 0.01f * (float)ix;
    const float y = -1.0f + 0.01f * (float)iy;
    JOYSTICK_INFO& pad = joys[0];
    pad.stick[0].axis[0].raw = x;  pad.stick[0].axis[1].raw = y;
    pad.stick[1].axis[0].raw = y;  pad.stick[1].axis[1].raw = -x;
    pad.trigger[0] = (x + 1.0f) * 0.5f;  pad.trigger[1] = (y + 1.0f) * 0.5f;
    const int k = (ix * 7 + iy * 3) % 11;               // D-pad on a subsample
    pad.dpad_x = (k == 0) ? 1 : (k == 1) ? -1 : 0;
    pad.dpad_y = (k == 2) ? 1 : (k == 3) ? -1 : 0;
    pad.button[14].b = 0;  pad.button[15].b = 0;
    JOYSTICK_INFO& arc = joys[1];
    arc.stick[0].axis[0].raw = x;  arc.stick[0].axis[1].raw = y;
    arc.stick[1].axis[0].raw = x;  arc.stick[1].axis[1].raw = y;  arc.stick[1].axis[2].raw = x * y;
    arc.dpad_x = (k == 4) ? 1 : (k == 5) ? -1 : 0;
    arc.dpad_y = (k == 6) ? 1 : (k == 7) ? -1 : 0;
}

static bool same_devices(const JOYSTICK_INFO* a, const JOYSTICK_INFO* b)
{
    for (int d = 0; d < 2; ++d) {
        for (int st = 0; st < a[d].num_sticks; ++st)
            for (int ax = 0; ax < a[d].stick[st].num_axis; ++ax) {
                const JOYSTICK_AXIS_INFO& p = a[d].stick[st].axis[ax];
                const JOYSTICK_AXIS_INFO& q = b[d].stick[st].axis[ax];
                if (!(p.shaped == q.shaped) || p.pos != q.pos || p.d1 != q.d1 || p.d2 != q.d2) return false;
            }
        if (a[d].button[14].b != b[d].button[14].b || a[d].button[15].b != b[d].button[15].b) return false;
    }
    return true;
}

static void resolve_slots_from(const JoyShapeSettings& s)
{
    JoyDeviceShape pad;
    pad.cls = JoyClass::Gamepad;  pad.params = s.pad;     pad.trigger_threshold = s.trigger_threshold;
    JoyDeviceShape arc;
    arc.cls = JoyClass::Arcade;   arc.params = s.arcade;  arc.trigger_threshold = s.trigger_threshold;
    joystick_set_device_shape(0, pad);
    joystick_set_device_shape(1, arc);
}

static void test_phase1_regression()
{
    JoyShapeSettings custom = joy_shape_default_settings();
    custom.pad.deadzone = 0.15f; custom.pad.saturation = 0.85f;
    custom.pad.threshold = 0.30f; custom.pad.hysteresis = 0.05f;
    const JoyShapeSettings configs[2] = { joy_shape_default_settings(), custom };

    int mismatches = 0;
    for (int c = 0; c < 2; ++c) {
        for (int resolved = 0; resolved < 2; ++resolved) {
            describe_devices(g_ref);
            ref_reset_latches();
            describe_devices(g_j);                       // reset() clears latches and slots
            if (resolved) resolve_slots_from(configs[c]);
            for (int ix = 0; ix <= 200; ++ix)
                for (int iy = 0; iy <= 200; ++iy) {
                    feed(g_j, ix, iy);
                    feed(g_ref, ix, iy);
                    joy_shape_apply(g_j, 2, configs[c]);
                    reference_apply(g_ref, 2, configs[c]);
                    if (!same_devices(g_j, g_ref)) ++mismatches;
                }
            joy_shape_clear(g_j[0], 0); joy_shape_clear(g_j[1], 1);
        }
    }
    CHECK_EQ(mismatches, 0);
}

static void test_slot_overrides_class()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 0;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    JoyDeviceShape d;
    d.cls = JoyClass::Arcade;
    d.params = Params{ 0.2f, 1.0f, 0.5f, 0.0f, false };
    joystick_set_device_shape(0, d);
    j.stick[0].axis[0].raw = 0.19f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f));
    j.stick[0].axis[0].raw = 0.6f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, (0.6f - 0.2f) / 0.8f));
    // radial slot on a 2-axis stick uses the round dead zone even for an arcade-flagged device
    d.params = Params{ 0.3f, 1.0f, 0.5f, 0.0f, true };
    joystick_set_device_shape(0, d);
    j.stick[0].axis[0].raw = 0.2f; j.stick[0].axis[1].raw = 0.2f;      // length .28 < .3
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f) && near(j.stick[0].axis[1].shaped, 0.0f));
    joy_shape_clear(j, 0);
}

static void test_slot_follows_index()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    for (int i = 2; i <= 3; ++i) setup_stick(g_j[i], 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    JoyDeviceShape d;
    d.params = Params{ 0.5f, 1.0f, 0.9f, 0.0f, false };
    joystick_set_device_shape(3, d);
    g_j[2].stick[0].axis[0].raw = 0.4f;
    g_j[3].stick[0].axis[0].raw = 0.4f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(g_j[2].stick[0].axis[0].shaped, 0.4f));   // class path (arcade, no dead zone)
    CHECK(near(g_j[3].stick[0].axis[0].shaped, 0.0f));   // slot path (dead zone .5)
    JoyDeviceShape out;
    CHECK(!joystick_get_device_shape(2, &out));
    CHECK(joystick_get_device_shape(3, &out));
    joystick_clear_device_shape(3);
    CHECK(!joystick_get_device_shape(3, &out));
    CHECK(!joystick_get_device_shape(-1, &out) && !joystick_get_device_shape(MAX_JOYSTICKS, &out));
    joy_shape_clear(g_j[3], 3);
}

// A slot's own hysteresis and trigger threshold, independent of the class settings passed to apply.
static void test_slot_hysteresis_and_trigger()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();   // class hysteresis 0, trigger 0.12
    JOYSTICK_INFO& j = g_j[0];
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.num_triggers = 2;
    JoyDeviceShape d;
    d.cls = JoyClass::Arcade;
    d.params = Params{ 0.0f, 1.0f, 0.5f, 0.05f, false };
    d.trigger_threshold = 0.5f;
    joystick_set_device_shape(0, d);

    j.stick[0].axis[0].raw = 0.5f;                       // press at the threshold
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    j.stick[0].axis[0].raw = 0.47f;                      // threshold - 0.03: inside the band, held
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    j.stick[0].axis[0].raw = 0.44f;                      // below threshold - 0.05: released
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].axis[0].d2, 0);

    j.trigger[0] = 0.4f; j.trigger[1] = 0.4f;            // above the class 0.12, below the slot 0.5
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.button[14].b, 0); CHECK_EQ(j.button[15].b, 0);
    j.trigger[0] = 0.5f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.button[14].b, 1); CHECK_EQ(j.button[15].b, 0);
    joystick_clear_device_shape(0);
    joy_shape_clear(j, 0);
}

static void test_require_resolve_neutral()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    j.stick[0].axis[0].raw = 1.0f; j.stick[0].axis[1].raw = -1.0f;
    j.dpad_x = 1;
    j.num_triggers = 2;
    j.trigger[0] = 1.0f; j.trigger[1] = 0.0f;
    j.button[3].b = 1;                                   // a backend-written button must stay
    joystick_shape_require_resolve(true);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 0.0f) && near(j.stick[0].axis[1].shaped, 0.0f));
    CHECK_EQ(j.stick[0].axis[0].pos, 0); CHECK_EQ(j.stick[0].axis[1].pos, 0);
    CHECK_EQ(j.stick[0].axis[0].d1, 0);  CHECK_EQ(j.stick[0].axis[0].d2, 0);
    CHECK_EQ(j.stick[0].axis[1].d1, 0);  CHECK_EQ(j.stick[0].axis[1].d2, 0);
    CHECK_EQ(j.button[14].b, 0); CHECK_EQ(j.button[15].b, 0);
    CHECK_EQ(j.button[3].b, 1);

    // resolving the slot gives full values on the next apply
    JoyDeviceShape d;
    d.cls = JoyClass::Gamepad;
    d.params = s.pad;
    joystick_set_device_shape(0, d);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(near(j.stick[0].axis[0].shaped, 1.0f) && near(j.stick[0].axis[1].shaped, -1.0f));
    CHECK_EQ(j.stick[0].axis[0].d2, 1);
    CHECK_EQ(j.stick[0].axis[1].d1, 1);
    CHECK_EQ(j.stick[0].axis[0].pos, 127);               // D-pad overlay is back
    CHECK_EQ(j.button[14].b, 1);

    // latches must not carry a stale press across a neutral poll
    joystick_clear_device_shape(0);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);              // neutral: latches reset
    joystick_shape_require_resolve(false);
    j.dpad_x = 0;
    j.trigger[0] = 0.0f;
    j.button[14].b = 0;
    j.stick[0].axis[0].raw = 0.3f; j.stick[0].axis[1].raw = 0.0f;
    JoyShapeSettings h = s;
    h.pad.hysteresis = 0.05f;                            // 0.3 is inside the band (thr .25, hyst .05 -> .20 release)
    joy_shape_apply(g_j, MAX_JOYSTICKS, h);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);                  // pressed by the value itself
    j.stick[0].axis[0].raw = 0.22f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, h);
    CHECK_EQ(j.stick[0].axis[0].d2, 1);                  // latch holds in the band
    joystick_shape_require_resolve(true);
    joy_shape_apply(g_j, MAX_JOYSTICKS, h);              // neutral poll
    joystick_shape_require_resolve(false);
    joy_shape_apply(g_j, MAX_JOYSTICKS, h);              // raw .22 again, latch was reset: not pressed
    CHECK_EQ(j.stick[0].axis[0].d2, 0);
    joystick_shape_require_resolve(false);
    joy_shape_clear(j, 0);
}

// The glue's same-frame re-shape: a second apply on the same untouched JOYSTICK_INFO, after the slot
// is resolved, gives exactly what a device resolved from the start gives (device 2 is the reference).
static void test_reshape_same_frame()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    const int idx[2] = { 0, 2 };
    for (int k = 0; k < 2; ++k) {
        JOYSTICK_INFO& j = g_j[idx[k]];
        j.is_gamepad = 1;
        setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
        j.stick[0].axis[0].raw = 1.0f; j.stick[0].axis[1].raw = -1.0f;
        j.dpad_x = 1;
        j.num_triggers = 2;
        j.trigger[0] = 1.0f; j.trigger[1] = 0.0f;
    }
    JoyDeviceShape d;
    d.cls = JoyClass::Gamepad;
    d.params = s.pad;
    d.trigger_threshold = s.trigger_threshold;
    joystick_shape_require_resolve(true);
    joystick_set_device_shape(2, d);                     // the reference is resolved from the start

    joy_shape_apply(g_j, MAX_JOYSTICKS, s);              // the poll: device 0 neutral
    CHECK(near(g_j[0].stick[0].axis[0].shaped, 0.0f) && g_j[0].button[14].b == 0);
    CHECK(g_j[2].stick[0].axis[0].shaped == 1.0f);

    joystick_set_device_shape(0, d);                     // the glue resolves it ...
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);              // ... and shapes again, same raw data
    const JOYSTICK_INFO& a = g_j[0];
    const JOYSTICK_INFO& b = g_j[2];
    for (int ax = 0; ax < 2; ++ax) {
        CHECK(a.stick[0].axis[ax].shaped == b.stick[0].axis[ax].shaped);
        CHECK(a.stick[0].axis[ax].pos == b.stick[0].axis[ax].pos);
        CHECK(a.stick[0].axis[ax].d1 == b.stick[0].axis[ax].d1);
        CHECK(a.stick[0].axis[ax].d2 == b.stick[0].axis[ax].d2);
    }
    CHECK(a.button[14].b == b.button[14].b && a.button[15].b == b.button[15].b);
    CHECK(a.button[14].b == 1 && a.stick[0].axis[0].pos == 127);

    joystick_shape_require_resolve(false);
    joy_shape_clear(g_j[0], 0);
    joy_shape_clear(g_j[2], 2);
}

static void test_clear_drops_slot()
{
    reset(g_j);
    JoyDeviceShape d;
    joystick_set_device_shape(2, d);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(2, &out));
    joy_shape_clear(g_j[2], 2);
    CHECK(!joystick_get_device_shape(2, &out));
}

static void test_device_shape_sanitised()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    JoyDeviceShape z;
    std::memset(&z, 0, sizeof(z));                       // saturation 0, trigger 0
    joystick_set_device_shape(0, z);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out));
    CHECK(out.params.saturation > out.params.deadzone);
    CHECK(out.trigger_threshold > 0.0f && out.trigger_threshold <= 1.0f);
    j.stick[0].axis[0].raw = 0.01f;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK(j.stick[0].axis[0].shaped < 0.5f);             // not read as full deflection

    JoyDeviceShape n;
    n.params.deadzone = std::nanf("");
    n.params.saturation = std::nanf("");
    n.trigger_threshold = std::nanf("");
    joystick_set_device_shape(0, n);
    CHECK(joystick_get_device_shape(0, &out));
    CHECK(out.params.saturation > 0.0f && out.params.saturation <= 1.0f);
    CHECK(out.params.deadzone == out.params.deadzone);   // not NaN
    CHECK(out.trigger_threshold > 0.0f && out.trigger_threshold <= 1.0f);

    // class fallback: Gamepad falls back to the pad defaults, Analog to arcade
    JoyDeviceShape g;
    g.cls = JoyClass::Gamepad;
    g.params.deadzone = std::nanf("");
    g.params.saturation = 0.0f;
    joystick_set_device_shape(1, g);
    CHECK(joystick_get_device_shape(1, &out));
    CHECK(near(out.params.deadzone, joy_shape_default_settings().pad.deadzone));
    CHECK(near(out.params.saturation, 1.0f));
    JoyDeviceShape a;
    a.cls = JoyClass::AnalogStick;
    a.params.deadzone = std::nanf("");
    a.params.saturation = 0.0f;
    joystick_set_device_shape(2, a);
    CHECK(joystick_get_device_shape(2, &out));
    CHECK(near(out.params.deadzone, 0.0f) && near(out.params.threshold, 0.5f) && !out.params.radial);
    for (int i = 0; i < 3; ++i) joy_shape_clear(g_j[i], i);
}

static void test_analog_setting()
{
    const JoyShapeSettings d = joy_shape_default_settings();
    CHECK(near(d.analog.deadzone, 0.0f) && near(d.analog.saturation, 1.0f));
    CHECK(near(d.analog.threshold, 0.5f) && !d.analog.radial);
    JoyShapeSettings z;
    std::memset(&z, 0, sizeof(z));
    joystick_set_shape_settings(z);
    const JoyShapeSettings g = joystick_get_shape_settings();
    CHECK(g.analog.saturation > g.analog.deadzone);
    CHECK(near(g.analog.threshold, 0.5f) || g.analog.threshold >= 0.0f);
    JoyShapeSettings s = d;
    s.analog.deadzone = 0.07f;
    joystick_set_shape_settings(s);
    CHECK(near(joystick_get_shape_settings().analog.deadzone, 0.07f));
    joystick_set_shape_settings(joy_shape_default_settings());
}

static void bench_one(const char* name, bool real)
{
    static JOYSTICK_INFO b[MAX_JOYSTICKS];
    std::memset(b, 0, sizeof(b));
    for (int i = 0; i < MAX_JOYSTICKS; ++i) {
        joy_shape_clear(b[i], i);
        b[i].is_gamepad = (i & 1);
        for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st) setup_stick(b[i], st, 3, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
        b[i].num_triggers = 2;
        if (real) {
            JoyDeviceShape d;
            d.cls = (i & 1) ? JoyClass::Gamepad : JoyClass::Arcade;
            d.params = (i & 1) ? joy_shape_default_settings().pad : joy_shape_arcade_params();
            joystick_set_device_shape(i, d);
        }
    }
    const JoyShapeSettings s = joy_shape_default_settings();
    const int N = 200000;
    float sink = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int n = 0; n < N; ++n) {
        const float v = (float)(n % 200) * 0.01f - 1.0f;
        for (int i = 0; i < MAX_JOYSTICKS; ++i)
            for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st)
                for (int a = 0; a < 3; ++a) b[i].stick[st].axis[a].raw = v + 0.001f * (float)(a + st);
        if (real) joy_shape_apply(b, MAX_JOYSTICKS, s); else reference_apply(b, MAX_JOYSTICKS, s);
        sink += b[3].stick[4].axis[1].shaped;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / N;
    std::printf("BENCH %s: %.3f us per apply (8 devices x 9 sticks x 3 axes; includes raw refill) [sink %g]\n", name, us, (double)sink);
    if (real) for (int i = 0; i < MAX_JOYSTICKS; ++i) joystick_clear_device_shape(i);
}

// ---- calibration, invert, swap ---------------------------------------------------------------
static void cal_device(int idx, bool gamepad)
{
    JOYSTICK_INFO& j = g_j[idx];
    j.is_gamepad = gamepad ? 1 : 0;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
}

static JoyDeviceShape arcade_slot()
{
    JoyDeviceShape d;
    d.cls = JoyClass::Arcade;
    d.params = joy_shape_arcade_params();
    return d;
}

static void test_calibration_off_centre()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = arcade_slot();
    d.cal[0][0] = NormCal{ -0.9f, 0.15f, 0.95f };
    joystick_set_device_shape(0, d);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && out.has_cal);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];

    ax.raw = 0.15f;  joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 0.0f)); CHECK(ax.d1 == 0 && ax.d2 == 0);
    ax.raw = 0.95f;  joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 1.0f)); CHECK(ax.d2 == 1);
    ax.raw = -0.9f;  joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, -1.0f)); CHECK(ax.d1 == 1);
    CHECK(ax.raw == -0.9f);                                   // raw is never written
    joy_shape_clear(g_j[0], 0);
}

static void test_invert()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = arcade_slot();
    d.invert[0][0] = true;
    joystick_set_device_shape(0, d);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];
    ax.raw = 0.6f;  joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, -0.6f)); CHECK(ax.d1 == 1 && ax.d2 == 0);
    CHECK(ax.raw == 0.6f);
    CHECK(near(g_j[0].stick[0].axis[1].shaped, 0.0f));        // Y not inverted
    joy_shape_clear(g_j[0], 0);
}

static void test_swap()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = arcade_slot();
    d.swap_xy[0] = true;
    joystick_set_device_shape(0, d);
    JOYSTICK_STICK_INFO& st = g_j[0].stick[0];
    st.axis[0].raw = 0.7f; st.axis[1].raw = -0.2f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(st.axis[0].shaped, -0.2f)); CHECK(near(st.axis[1].shaped, 0.7f));
    CHECK(st.axis[0].d1 == 0 && st.axis[0].d2 == 0);          // |-0.2| under the 0.5 threshold
    CHECK(st.axis[1].d2 == 1 && st.axis[1].d1 == 0);
    CHECK(st.axis[0].raw == 0.7f && st.axis[1].raw == -0.2f);
    joy_shape_clear(g_j[0], 0);
}

static void test_cal_invert_swap_together()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = arcade_slot();
    d.cal[0][0] = NormCal{ -0.8f, 0.1f, 0.9f };
    d.cal[0][1] = NormCal{ -0.7f, -0.05f, 0.85f };
    d.invert[0][0] = true;
    d.swap_xy[0] = true;
    joystick_set_device_shape(0, d);
    JOYSTICK_STICK_INFO& st = g_j[0].stick[0];
    // physical X at its max, Y at its min: calibrated (1, -1), X inverted (-1, -1), swapped (-1, -1)
    st.axis[0].raw = 0.9f; st.axis[1].raw = -0.7f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(st.axis[0].shaped, -1.0f)); CHECK(near(st.axis[1].shaped, -1.0f));
    // physical X at its min, Y at its max: (-1, 1) -> invert X (1, 1) -> swap (1, 1)
    st.axis[0].raw = -0.8f; st.axis[1].raw = 0.85f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(st.axis[0].shaped, 1.0f)); CHECK(near(st.axis[1].shaped, 1.0f));
    // asymmetric: X max, Y at rest: (1, 0) -> (-1, 0) -> swapped (0, -1)
    st.axis[0].raw = 0.9f; st.axis[1].raw = -0.05f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(st.axis[0].shaped, 0.0f)); CHECK(near(st.axis[1].shaped, -1.0f));
    CHECK(st.axis[1].d1 == 1 && st.axis[0].d1 == 0 && st.axis[0].d2 == 0);
    joy_shape_clear(g_j[0], 0);
}

static void test_trigger_calibration()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, true);
    JOYSTICK_INFO& j = g_j[0];
    j.num_triggers = 2;
    JoyDeviceShape d;
    d.cls = JoyClass::Gamepad;
    d.params = s.pad;
    d.trigger_threshold = s.trigger_threshold;
    d.trigger_cal[0] = NormCal{ 0.1f, 0.0f, 0.8f };
    joystick_set_device_shape(0, d);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && out.has_cal);   // a trigger alone sets has_cal

    j.trigger[0] = 0.1f; j.trigger[1] = 0.5f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(j.trigger_shaped[0], 0.0f)); CHECK(j.button[14].b == 0);
    CHECK(j.trigger_shaped[1] == 0.5f);                        // trigger 1 uncalibrated
    CHECK(j.trigger[0] == 0.1f && j.trigger[1] == 0.5f);

    j.trigger[0] = 0.8f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(j.trigger_shaped[0], 1.0f)); CHECK(j.button[14].b == 1);

    // the button threshold follows the shaped value: raw 0.2 -> shaped 1/7 = 0.143 > 0.12
    j.button[14].b = 0;
    j.trigger[0] = 0.2f;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(j.trigger_shaped[0], 0.1f / 0.7f)); CHECK(j.button[14].b == 1);
    // raw 0.17 -> shaped 0.1 < 0.12: released although raw is above the threshold
    j.button[14].b = 0;
    j.trigger[0] = 0.17f;
    joy_shape_apply(g_j, 1, s);
    CHECK(j.button[14].b == 0);
    CHECK(j.trigger[0] == 0.17f);
    joy_shape_clear(g_j[0], 0);
}

static void test_trigger_shaped_uncalibrated()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, true);   // resolved slot, no cal
    cal_device(1, true);   // unresolved
    cal_device(2, true);   // unresolved
    JoyDeviceShape d;
    d.cls = JoyClass::Gamepad; d.params = s.pad; d.trigger_threshold = s.trigger_threshold;
    joystick_set_device_shape(0, d);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && !out.has_cal);
    for (int i = 0; i < 3; ++i) { g_j[i].num_triggers = 2; g_j[i].trigger[0] = 0.37f; g_j[i].trigger[1] = 0.91f; }
    joy_shape_apply(g_j, 3, s);
    for (int i = 0; i < 3; ++i) {
        CHECK(g_j[i].trigger_shaped[0] == g_j[i].trigger[0]);
        CHECK(g_j[i].trigger_shaped[1] == g_j[i].trigger[1]);
    }
    joystick_shape_require_resolve(true);
    joy_shape_apply(g_j, 3, s);                                  // devices 1 and 2 are now neutral
    CHECK(g_j[0].trigger_shaped[0] == 0.37f);
    CHECK(g_j[1].trigger_shaped[0] == 0.0f && g_j[1].trigger_shaped[1] == 0.0f);
    CHECK(g_j[2].trigger_shaped[1] == 0.0f);
    joystick_shape_require_resolve(false);
    joy_shape_clear(g_j[0], 0);
    CHECK(g_j[0].trigger_shaped[0] == 0.0f);
    for (int i = 1; i < 3; ++i) joy_shape_clear(g_j[i], i);
}

static void test_apply_idempotent()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, true);
    cal_device(1, false);
    JOYSTICK_INFO& j = g_j[0];
    j.num_triggers = 2;
    JoyDeviceShape d;
    d.cls = JoyClass::Gamepad; d.params = s.pad; d.trigger_threshold = s.trigger_threshold;
    d.cal[0][0] = NormCal{ -0.9f, 0.1f, 0.8f };
    d.cal[0][1] = NormCal{ -0.7f, 0.0f, 0.95f };
    d.invert[0][1] = true;
    d.swap_xy[0] = true;
    d.trigger_cal[1] = NormCal{ 0.05f, 0.0f, 0.9f };
    joystick_set_device_shape(0, d);
    JoyDeviceShape e = arcade_slot();
    e.cal[0][0] = NormCal{ -0.9f, 0.1f, 0.8f };
    e.swap_xy[0] = true;
    joystick_set_device_shape(1, e);
    g_j[1].num_triggers = 2;
    int mismatches = 0;
    for (int n = 0; n < 400; ++n) {
        for (int k = 0; k < 2; ++k) {
            g_j[k].stick[0].axis[0].raw = (float)(n % 41) * 0.05f - 1.0f;
            g_j[k].stick[0].axis[1].raw = (float)((n * 7) % 41) * 0.05f - 1.0f;
            g_j[k].trigger[0] = (float)(n % 20) * 0.05f;
            g_j[k].trigger[1] = (float)((n * 3) % 20) * 0.05f;
        }
        joy_shape_apply(g_j, 2, s);
        JOYSTICK_INFO once[2] = { g_j[0], g_j[1] };
        joy_shape_apply(g_j, 2, s);                              // the same polled data again
        if (!same_devices(once, g_j)) ++mismatches;
        for (int k = 0; k < 2; ++k)
            if (once[k].trigger_shaped[0] != g_j[k].trigger_shaped[0] ||
                once[k].trigger_shaped[1] != g_j[k].trigger_shaped[1] ||
                once[k].stick[0].axis[0].raw != g_j[k].stick[0].axis[0].raw) ++mismatches;
    }
    CHECK_EQ(mismatches, 0);
    joy_shape_clear(g_j[0], 0); joy_shape_clear(g_j[1], 1);
}

static void test_unsigned_uses_transform()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    setup_stick(g_j[0], 1, 2, JOYFLAG_ANALOGUE | JOYFLAG_UNSIGNED, 1);
    JoyDeviceShape d = arcade_slot();
    d.invert[1][0] = true;
    d.swap_xy[1] = true;
    joystick_set_device_shape(0, d);
    JOYSTICK_STICK_INFO& st = g_j[0].stick[1];
    st.axis[0].raw = 0.5f; st.axis[1].raw = 0.25f;
    st.axis[0].pos = 11; st.axis[0].d1 = 1;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(st.axis[0].shaped, 0.25f));                       // swap: Y -> X
    CHECK(near(st.axis[1].shaped, -0.5f));                       // inverted X -> Y
    CHECK(st.axis[0].pos == 11 && st.axis[0].d1 == 1);           // legacy fields stay
    joy_shape_clear(g_j[0], 0);
}

// ---- feel: curve, anti-dead-zone, smoothing ---------------------------------------------------
static double g_fake_now = 0.0;
static int    g_fake_calls = 0;
static double fake_clock() { ++g_fake_calls; return g_fake_now; }

static JoyDeviceShape feel_slot(const Feel& f, bool radial = false)
{
    JoyDeviceShape d = arcade_slot();
    d.params.radial = radial;
    d.feel = f;
    return d;
}

static void test_default_feel_equals_step2()
{
    // Resolved slots with a default feel (and a clock that must never be read) match the reference, ==.
    joy_shape_set_clock_for_test(fake_clock);
    g_fake_calls = 0;
    const JoyShapeSettings s = joy_shape_default_settings();
    describe_devices(g_ref);
    ref_reset_latches();
    describe_devices(g_j);
    resolve_slots_from(s);
    JoyDeviceShape pad; pad.cls = JoyClass::Gamepad; pad.params = s.pad; pad.trigger_threshold = s.trigger_threshold;
    pad.feel = Feel{ 1.0f, 0.0f, 0.0f };
    joystick_set_device_shape(0, pad);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && !out.has_feel);
    int mismatches = 0;
    for (int ix = 0; ix <= 200; ix += 3)
        for (int iy = 0; iy <= 200; iy += 3) {
            feed(g_j, ix, iy); feed(g_ref, ix, iy);
            joy_shape_apply(g_j, 2, s);
            reference_apply(g_ref, 2, s);
            if (!same_devices(g_j, g_ref)) ++mismatches;
        }
    CHECK_EQ(mismatches, 0);
    CHECK_EQ(g_fake_calls, 0);
    joy_shape_clear(g_j[0], 0); joy_shape_clear(g_j[1], 1);
    joy_shape_set_clock_for_test(nullptr);
}

static void test_curve_axis()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    cal_device(1, false);
    joystick_set_device_shape(0, feel_slot(Feel{ 2.0f, 0.0f, 0.0f }));
    joystick_set_device_shape(1, arcade_slot());
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && out.has_feel);
    g_j[0].stick[0].axis[0].raw = 0.5f;
    g_j[1].stick[0].axis[0].raw = 0.5f;
    joy_shape_apply(g_j, 2, s);
    CHECK(near(g_j[0].stick[0].axis[0].shaped, 0.25f));
    CHECK(near(g_j[1].stick[0].axis[0].shaped, 0.5f));
    CHECK_EQ(g_j[0].stick[0].axis[0].pos, (int)ToInt8(g_j[0].stick[0].axis[0].shaped));
    CHECK(g_j[0].stick[0].axis[0].d1 == g_j[1].stick[0].axis[0].d1);   // digital flags: no curve
    CHECK(g_j[0].stick[0].axis[0].d2 == g_j[1].stick[0].axis[0].d2);
    g_j[0].stick[0].axis[0].raw = 0.6f; g_j[1].stick[0].axis[0].raw = 0.6f;
    joy_shape_apply(g_j, 2, s);
    CHECK_EQ(g_j[0].stick[0].axis[0].d2, 1);                           // 0.6 >= 0.5 although shaped is 0.36
    CHECK_EQ(g_j[0].stick[0].axis[0].d2, g_j[1].stick[0].axis[0].d2);
    CHECK(near(g_j[0].stick[0].axis[0].shaped, 0.36f));
    joy_shape_clear(g_j[0], 0); joy_shape_clear(g_j[1], 1);
}

static void test_curve_circle_keeps_direction()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, true);
    JoyDeviceShape d; d.cls = JoyClass::Gamepad; d.params = s.pad; d.trigger_threshold = s.trigger_threshold;
    d.params.deadzone = 0.0f;
    d.feel = Feel{ 2.0f, 0.0f, 0.0f };
    joystick_set_device_shape(0, d);
    JOYSTICK_STICK_INFO& st = g_j[0].stick[0];
    st.axis[0].raw = 0.6f; st.axis[1].raw = -0.3f;
    joy_shape_apply(g_j, 1, s);
    const float x = st.axis[0].shaped, y = st.axis[1].shaped;
    CHECK(x > 0.0f && y < 0.0f);
    CHECK(near(y / x, -0.5f));                                         // direction kept
    const float mag = std::sqrt(0.6f * 0.6f + 0.3f * 0.3f);
    CHECK(near(std::sqrt(x * x + y * y), mag * mag));                  // magnitude curved: m^2
    joy_shape_clear(g_j[0], 0);
}

static void test_anti_deadzone()
{
    reset(g_j);
    JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = feel_slot(Feel{ 1.0f, 0.2f, 0.0f });
    d.params.deadzone = 0.1f;
    joystick_set_device_shape(0, d);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];
    ax.raw = 0.1001f;  joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped > 0.19f && ax.shaped < 0.21f);                     // just past the dead zone -> ~0.2
    ax.raw = 0.05f;    joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped == 0.0f);
    ax.raw = -0.1001f; joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped < -0.19f && ax.shaped > -0.21f);
    ax.raw = 1.0f;     joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 1.0f));
    joy_shape_clear(g_j[0], 0);
}

static void test_unsigned_feel()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    setup_stick(g_j[0], 1, 1, JOYFLAG_ANALOGUE | JOYFLAG_UNSIGNED, 1);
    joystick_set_device_shape(0, feel_slot(Feel{ 2.0f, 0.0f, 0.02f }));
    joy_shape_set_clock_for_test(fake_clock);
    g_fake_now = 0.0;
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[1].axis[0];
    ax.raw = 0.0f; joy_shape_apply(g_j, 1, s);
    g_fake_now = 0.001;
    ax.raw = 0.5f; ax.pos = 33;
    joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 0.25f));                                     // curve yes, no smoothing lag
    CHECK_EQ(ax.pos, 33);                                              // legacy fields stay
    joy_shape_set_clock_for_test(nullptr);
    joy_shape_clear(g_j[0], 0);
}

static void test_smoothing_step()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    joystick_set_device_shape(0, feel_slot(Feel{ 1.0f, 0.0f, 0.02f }));
    joy_shape_set_clock_for_test(fake_clock);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];
    g_fake_now = 10.0; g_fake_calls = 0;
    ax.raw = 0.0f; joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped == 0.0f);
    CHECK_EQ(g_fake_calls, 1);                                         // once per apply

    g_fake_now = 10.020;
    ax.raw = 1.0f; joy_shape_apply(g_j, 1, s);
    CHECK(std::fabs(ax.shaped - 0.632f) < 0.01f);
    CHECK_EQ(ax.d2, 1);                                                // digital follows raw immediately
    const float once = ax.shaped;
    joy_shape_apply(g_j, 1, s);                                        // same time, same data
    CHECK(ax.shaped == once);
    CHECK_EQ(ax.pos, (int)ToInt8(once));                               // pos from the smoothed value

    g_fake_now = 10.100;
    joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped > 0.99f);

    // release to 0: reaches exactly 0, pos 0
    for (int n = 1; n <= 40; ++n) { g_fake_now = 10.100 + 0.02 * n; ax.raw = 0.0f; joy_shape_apply(g_j, 1, s); }
    CHECK(ax.shaped == 0.0f);
    CHECK_EQ(ax.pos, 0);
    CHECK_EQ(ax.d2, 0);
    joy_shape_set_clock_for_test(nullptr);
    joy_shape_clear(g_j[0], 0);
}

static void test_smoothing_lag_and_flags()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    joystick_set_device_shape(0, feel_slot(Feel{ 1.0f, 0.0f, 0.04f }));
    joy_shape_set_clock_for_test(fake_clock);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];
    g_fake_now = 1.0; ax.raw = 0.0f; joy_shape_apply(g_j, 1, s);
    g_fake_now = 1.004; ax.raw = 1.0f; joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped > 0.0f && ax.shaped < 0.2f);                       // lags
    CHECK_EQ(ax.d2, 1);                                                // flag already set
    CHECK(ax.raw == 1.0f);                                             // raw untouched
    joy_shape_set_clock_for_test(nullptr);
    joy_shape_clear(g_j[0], 0);
}

static void test_smoothing_unplug_and_replug()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    const JoyDeviceShape d = feel_slot(Feel{ 1.0f, 0.0f, 0.04f });
    joystick_set_device_shape(0, d);
    joy_shape_set_clock_for_test(fake_clock);
    JOYSTICK_AXIS_INFO& ax = g_j[0].stick[0].axis[0];
    g_fake_now = 5.0; ax.raw = 0.0f; joy_shape_apply(g_j, 1, s);
    g_fake_now = 5.2; ax.raw = 1.0f; joy_shape_apply(g_j, 1, s);
    CHECK(ax.shaped > 0.9f);
    joy_shape_clear(g_j[0], 0);                                        // unplug
    cal_device(0, false);
    joystick_set_device_shape(0, d);                                   // a new device in the slot
    g_fake_now = 5.2001; ax.raw = -0.5f; joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, -0.5f));                                     // its own value, not the old smoothed one

    // neutral poll also drops the state
    g_fake_now = 5.3; ax.raw = 0.8f; joy_shape_apply(g_j, 1, s);
    joystick_shape_require_resolve(true);
    joystick_clear_device_shape(0);
    joy_shape_apply(g_j, 1, s);                                        // neutral
    joystick_shape_require_resolve(false);
    joystick_set_device_shape(0, d);
    g_fake_now = 5.3001; ax.raw = 0.3f; joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 0.3f));

    // changing another setting keeps the state; changing tau restarts it
    g_fake_now = 5.4; ax.raw = 1.0f; joy_shape_apply(g_j, 1, s);
    const float before = ax.shaped;
    CHECK(before > 0.3f && before < 1.0f);
    JoyDeviceShape e = d; e.feel.curve = 1.5f; e.feel.curve = 1.0f; e.params.deadzone = 0.0f;
    joystick_set_device_shape(0, e);                                   // same tau: state kept
    joy_shape_apply(g_j, 1, s);                                        // dt 0: unchanged
    CHECK(ax.shaped == before);
    e.feel.smoothing_tau = 0.02f;
    joystick_set_device_shape(0, e);                                   // tau changed: restart
    joy_shape_apply(g_j, 1, s);
    CHECK(near(ax.shaped, 1.0f));
    joy_shape_set_clock_for_test(nullptr);
    joy_shape_clear(g_j[0], 0);
}

static void test_smoothing_off_never_reads_clock()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    cal_device(1, false);
    joystick_set_device_shape(0, feel_slot(Feel{ 2.0f, 0.1f, 0.0f }));   // feel, but smoothing off
    joystick_set_device_shape(1, arcade_slot());
    joy_shape_set_clock_for_test(fake_clock);
    g_fake_calls = 0;
    for (int n = 0; n < 10; ++n) {
        g_j[0].stick[0].axis[0].raw = 0.1f * (float)n;
        g_j[1].stick[0].axis[0].raw = 0.1f * (float)n;
        joy_shape_apply(g_j, 3, s);
    }
    CHECK_EQ(g_fake_calls, 0);
    // two smoothing devices in one call: still one clock read
    joystick_set_device_shape(0, feel_slot(Feel{ 1.0f, 0.0f, 0.02f }));
    joystick_set_device_shape(1, feel_slot(Feel{ 1.0f, 0.0f, 0.02f }));
    joy_shape_apply(g_j, 3, s);
    CHECK_EQ(g_fake_calls, 1);
    joy_shape_set_clock_for_test(nullptr);
    joy_shape_clear(g_j[0], 0); joy_shape_clear(g_j[1], 1);
}

static void test_feel_sanitised_in_slot()
{
    reset(g_j);
    JoyDeviceShape d = arcade_slot();
    d.feel = Feel{ 9.0f, 0.9f, 5.0f };
    joystick_set_device_shape(0, d);
    JoyDeviceShape out;
    CHECK(joystick_get_device_shape(0, &out) && out.has_feel);
    CHECK(near(out.feel.curve, 3.0f) && near(out.feel.anti_deadzone, 0.5f) && near(out.feel.smoothing_tau, 0.5f));
    joy_shape_clear(g_j[0], 0);
}

// sticks x axes per device: (c) is the synthetic 9 x 3 case, (d) the realistic 2 x 2.
static void bench_feel(const char* label, int sticks, int axes)
{
    static JOYSTICK_INFO b[MAX_JOYSTICKS];
    std::memset(b, 0, sizeof(b));
    for (int i = 0; i < MAX_JOYSTICKS; ++i) {
        joy_shape_clear(b[i], i);
        b[i].is_gamepad = (i & 1);
        for (int st = 0; st < sticks; ++st) setup_stick(b[i], st, axes, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
        b[i].num_triggers = 2;
        JoyDeviceShape d;
        d.cls = (i & 1) ? JoyClass::Gamepad : JoyClass::Arcade;
        d.params = (i & 1) ? joy_shape_default_settings().pad : joy_shape_arcade_params();
        for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st) {
            for (int a = 0; a < 3; ++a) { d.cal[st][a] = NormCal{ -0.9f, 0.1f, 0.95f }; d.invert[st][a] = (a == 1); }
            d.swap_xy[st] = true;
        }
        d.trigger_cal[0] = NormCal{ 0.1f, 0.0f, 0.8f };
        d.trigger_cal[1] = NormCal{ 0.1f, 0.0f, 0.8f };
        d.feel = Feel{ 1.5f, 0.15f, 0.02f };
        joystick_set_device_shape(i, d);
    }
    const JoyShapeSettings s = joy_shape_default_settings();
    const int N = 200000;
    float sink = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int n = 0; n < N; ++n) {
        const float v = (float)(n % 200) * 0.01f - 1.0f;
        for (int i = 0; i < MAX_JOYSTICKS; ++i)
            for (int st = 0; st < sticks; ++st)
                for (int a = 0; a < axes; ++a) b[i].stick[st].axis[a].raw = v + 0.001f * (float)(a + st);
        joy_shape_apply(b, MAX_JOYSTICKS, s);
        sink += b[3].stick[sticks - 1].axis[1].shaped;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / N;
    std::printf("BENCH joy_shape_apply (%s; cal + invert + swap + curve 1.5 + anti-dead-zone + smoothing, real clock): %.3f us per apply (8 devices x %d sticks x %d axes, 2 triggers; includes raw refill) [sink %g]\n", label, us, sticks, axes, (double)sink);
    for (int i = 0; i < MAX_JOYSTICKS; ++i) joystick_clear_device_shape(i);
}

static void bench_cal()
{
    static JOYSTICK_INFO b[MAX_JOYSTICKS];
    std::memset(b, 0, sizeof(b));
    for (int i = 0; i < MAX_JOYSTICKS; ++i) {
        joy_shape_clear(b[i], i);
        b[i].is_gamepad = (i & 1);
        for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st) setup_stick(b[i], st, 3, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
        b[i].num_triggers = 2;
        JoyDeviceShape d;
        d.cls = (i & 1) ? JoyClass::Gamepad : JoyClass::Arcade;
        d.params = (i & 1) ? joy_shape_default_settings().pad : joy_shape_arcade_params();
        for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st) {
            for (int a = 0; a < 3; ++a) { d.cal[st][a] = NormCal{ -0.9f, 0.1f, 0.95f }; d.invert[st][a] = (a == 1); }
            d.swap_xy[st] = true;
        }
        d.trigger_cal[0] = NormCal{ 0.1f, 0.0f, 0.8f };
        d.trigger_cal[1] = NormCal{ 0.1f, 0.0f, 0.8f };
        joystick_set_device_shape(i, d);
    }
    const JoyShapeSettings s = joy_shape_default_settings();
    const int N = 200000;
    float sink = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int n = 0; n < N; ++n) {
        const float v = (float)(n % 200) * 0.01f - 1.0f;
        for (int i = 0; i < MAX_JOYSTICKS; ++i)
            for (int st = 0; st < MAX_JOYSTICK_STICKS; ++st)
                for (int a = 0; a < 3; ++a) b[i].stick[st].axis[a].raw = v + 0.001f * (float)(a + st);
        joy_shape_apply(b, MAX_JOYSTICKS, s);
        sink += b[3].stick[4].axis[1].shaped;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / N;
    std::printf("BENCH joy_shape_apply (all calibrated, inverted, swapped): %.3f us per apply (8 devices x 9 sticks x 3 axes; includes raw refill) [sink %g]\n", us, (double)sink);
    for (int i = 0; i < MAX_JOYSTICKS; ++i) joystick_clear_device_shape(i);
}

static void test_benchmark()
{
    bench_one("reference (phase 1)", false);
    bench_one("joy_shape_apply (slots resolved)", true);
    bench_cal();
    bench_feel("c: synthetic worst case", MAX_JOYSTICK_STICKS, 3);
    bench_feel("d: realistic worst case", 2, 2);
}

static void set_pad_xy(JOYSTICK_INFO& j, float x, float y)
{
    j.stick[0].axis[0].raw = x;
    j.stick[0].axis[1].raw = y;
}

static void test_gate4_gamepad_stick()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    set_pad_xy(j, -0.9f, -0.3f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 1);
    CHECK(j.stick[0].axis[0].d1 == 1 && j.stick[0].axis[1].d1 == 1);   // 8-way view unchanged
    set_pad_xy(j, -0.8f, -0.75f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 1);
    set_pad_xy(j, -0.4f, -0.9f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 3);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);                            // same data again
    CHECK_EQ(j.stick[0].gate4, 3);
    set_pad_xy(j, 0.0f, 0.0f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 0);
    joy_shape_clear(j, 0);
}

static void test_gate4_not_applicable()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 3, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);        // 3 axes
    setup_stick(j, 1, 2, JOYFLAG_ANALOGUE | JOYFLAG_UNSIGNED, 1);      // unsigned
    setup_stick(j, 2, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 0);        // no raw
    for (int st = 0; st < 3; ++st)
        for (int a = 0; a < 2; ++a) j.stick[st].axis[a].raw = -0.9f;
    j.stick[2].axis[0].d1 = 0;
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 0);
    CHECK_EQ(j.stick[1].gate4, 0);
    CHECK_EQ(j.stick[2].gate4, 0);
    joy_shape_clear(j, 0);
}

static void test_gate4_neutral_and_clear()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    JOYSTICK_INFO& j = g_j[0];
    j.is_gamepad = 1;
    setup_stick(j, 0, 2, JOYFLAG_ANALOGUE | JOYFLAG_SIGNED, 1);
    set_pad_xy(j, -0.9f, -0.85f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 1);
    joystick_shape_require_resolve(true);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);                            // unresolved: neutral
    CHECK_EQ(j.stick[0].gate4, 0);
    joystick_shape_require_resolve(false);
    // no stale state: with previous reset, the near-diagonal (-0.8 / -0.85) goes to the larger axis (Up)
    set_pad_xy(j, -0.8f, -0.85f);
    joy_shape_apply(g_j, MAX_JOYSTICKS, s);
    CHECK_EQ(j.stick[0].gate4, 3);
    joy_shape_clear(j, 0);
    CHECK_EQ(j.stick[0].gate4, 0);
}

static void test_gate4_invert()
{
    reset(g_j);
    const JoyShapeSettings s = joy_shape_default_settings();
    cal_device(0, false);
    JoyDeviceShape d = arcade_slot();
    d.invert[0][0] = true;
    joystick_set_device_shape(0, d);
    set_pad_xy(g_j[0], 0.9f, 0.0f);
    joy_shape_apply(g_j, 1, s);
    CHECK_EQ(g_j[0].stick[0].gate4, 1);                                // inverted +x reads Left
    joy_shape_clear(g_j[0], 0);
}

static void run_all()
{
    test_defaults();        // must run first: nothing has set the settings yet
    test_gate4_gamepad_stick();
    test_gate4_not_applicable();
    test_gate4_neutral_and_clear();
    test_gate4_invert();
    test_gamepad();
    test_arcade();
    test_axis_counts();
    test_dpad();
    test_no_raw_and_unsigned();
    test_triggers();
    test_latch_and_unplug();
    test_settings_roundtrip();
    test_zero_settings_sanitised();
    test_phase1_regression();
    test_slot_overrides_class();
    test_slot_follows_index();
    test_slot_hysteresis_and_trigger();
    test_require_resolve_neutral();
    test_reshape_same_frame();
    test_clear_drops_slot();
    test_device_shape_sanitised();
    test_analog_setting();
    test_calibration_off_centre();
    test_invert();
    test_swap();
    test_cal_invert_swap_together();
    test_trigger_calibration();
    test_trigger_shaped_uncalibrated();
    test_apply_idempotent();
    test_unsigned_uses_transform();
    test_default_feel_equals_step2();
    test_curve_axis();
    test_curve_circle_keeps_direction();
    test_anti_deadzone();
    test_unsigned_feel();
    test_smoothing_step();
    test_smoothing_lag_and_flags();
    test_smoothing_unplug_and_replug();
    test_smoothing_off_never_reads_clock();
    test_feel_sanitised_in_slot();
    test_benchmark();
}

TEST_MAIN()
