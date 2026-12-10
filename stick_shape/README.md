# stick_shape

Portable, dependency-free joystick shaping math. Two files (`stick_shape.h`,
`stick_shape.cpp`), plain C++17, includes only `<cmath>`, `<cstdint>` and
`<algorithm>`. No globals, no allocation, no platform code. Namespace
`stickshape`.

## What it does

Turns a raw axis reading into a shaped, game-ready value:

1. `Normalize` / `NormalizeUnipolar`: raw integer to -1..1 (or 0..1) using a
   calibrated min / centre / max and an invert flag.
2. `ShapeStick` (2-axis stick) or `ShapeAxis` (single axis): dead zone and
   saturation.
3. `UpdateDigital`: turns an axis into two direction flags (neg / pos).
4. `UpdateTrigger`: turns a unipolar trigger into a button.
5. `ToInt8`: -127..127 (never -128) for legacy integer consumers.

## API

```cpp
struct Params { float deadzone = 0.10f, saturation = 1.00f,
                      threshold = 0.25f, hysteresis = 0.00f; bool radial = true; };
Params Sanitize(Params p, const Params& fallback = Params{});

struct AxisCal { int32_t min, centre, max; bool invert; };
float Normalize(int32_t raw, const AxisCal&);          // -1..1
float NormalizeUnipolar(int32_t raw, const AxisCal&);  // 0..1

struct Vec2 { float x, y; };
Vec2  ShapeStick(Vec2 raw, const Params&);
float ShapeAxis(float raw, const Params&);

struct DigitalState { uint8_t neg = 0, pos = 0; };
void  UpdateDigital(float raw, const Params&, DigitalState&);

struct ButtonState { uint8_t down = 0; };
void  UpdateTrigger(float raw01, float threshold, float hysteresis, ButtonState&);

int8_t ToInt8(float v);                                 // -127..127

// Calibration on already-normalised values (-1..1 / 0..1)
struct NormCal { float min = -1.0f, centre = 0.0f, max = 1.0f; };
bool  IsIdentity(const NormCal&);
float Calibrate(float v, const NormCal&);               // two half-slopes about centre, clamped; NaN -> 0
float CalibrateUnipolar(float v01, const NormCal&);     // (v - min) / (max - min), clamped

// One-axis calibration learner: rest samples, then sweep samples, then CalFinish.
struct CalLearner { int rest_n; double rest_sum; float rest_lo, rest_hi,
                    sweep_lo, sweep_hi; bool swept; };   // zero-initialised by CalBegin
void CalBegin(CalLearner&);
void CalFeedRest(CalLearner&, float v);                 // NaN ignored
void CalFeedSweep(CalLearner&, float v);                // NaN ignored
struct CalResult { NormCal cal; float rest_jitter, suggested_deadzone; bool ok, end_resting; };
CalResult CalFinish(const CalLearner&);

// Feel: response curve, anti-dead-zone, smoothing (default Feel changes nothing, exact ==)
struct Feel { float curve = 1.0f, anti_deadzone = 0.0f, smoothing_tau = 0.0f; };
bool  IsDefault(const Feel&);
Feel  SanitizeFeel(Feel f);                       // curve 0.5..3, adz 0..0.5, tau 0..0.5; NaN -> default
float ApplyCurve(float shaped, float exponent);   // sign(x) * |x|^e; e == 1 returns x; NaN -> 0
float ApplyAntiDeadzone(float shaped, float adz); // sign(x) * (adz + (1 - adz) * |x|); 0 stays 0
Vec2  ApplyFeelStick(Vec2 shaped, const Feel&);   // on the magnitude, direction kept, axes clamped to +-1
float ApplyFeelAxis(float shaped, const Feel&);   // per axis
float Smooth(float previous, float target, float dt_seconds, float tau); // one-pole lag

// 4-way gate: one direction from a 2-axis stick (Left = -x, Up = -y)
enum class Gate4 : uint8_t { None, Left, Right, Up, Down };
Gate4 UpdateGate4(float x, float y, const DigitalState& dx, const DigitalState& dy, Gate4 previous, float sticky_ratio = 0.70f);
```

`UpdateGate4`: one active axis gives its direction; both active give the axis with the larger
deflection, except inside the near-diagonal band (smaller/larger >= sticky_ratio) where `previous` is
kept if it is one of the two candidates. NaN reads as 0.

`Smooth` returns `previous + (target - previous) * (1 - exp(-dt / tau))`; tau <= 0
returns the target, dt <= 0 returns the previous value, a target of exactly 0 snaps
to 0 once the result is under 0.002; NaN previous gives the target, NaN target 0.

`Calibrate` with the identity `NormCal` returns `v` clamped to -1..1 (bit-identical
in range); a zero-width half maps to 0. `CalFinish`: centre = rest mean; min/max =
extremes over rest and sweep; a rest mean with |mean| >= 0.8 is end-resting (a
slider) and the centre becomes the midpoint of min and max. `ok` needs 0.25 of
travel on both sides of the centre (0.5 of total travel when end-resting) and at
least one rest sample. `suggested_deadzone` = peak rest deviation x 1.5 rounded up
to a whole percent, minimum 1%, 0 under 0.005 deviation, capped at 0.30.

## Units and defaults

All values are fractions 0..1 (programs store them as integer percents).

* Gamepads: dead zone 10%, saturation 100%, digital threshold 25%.
* Arcade sticks / encoders: dead zone 0%, saturation 100%, digital threshold 50%.
* Hysteresis 0%, trigger threshold 12%.

`Sanitize` replaces NaN fields with the fallback's value, clamps to 0..1, keeps
saturation above the dead zone and hysteresis at or below the threshold.

## Radial versus per axis

* `ShapeStick` is radial: the dead zone is applied to the true magnitude
  `m = hypot(x, y)` with `g = (m - dz) / (sat - dz)` and
  `out = clamp(v * g / m, -1, 1)` per axis. A round dead zone, and a
  square-gated corner (1, 1) still gives (1, 1). Use it for gamepad sticks.
* `ShapeAxis` is one-dimensional: each axis is gated on its own. Use it for
  arcade sticks, encoders, 1-axis sticks, triggers and sliders.

The digital threshold is applied to the RAW value, before the dead zone, so
it measures physical travel.

## Vendoring and sync rule

Programs vendor a byte-identical copy of `stick_shape.h` and `stick_shape.cpp`
and keep it in sync with this master copy in `shared\stick_shape`.
Never edit the vendored copy alone: change the master, run its test, then copy.
Check with `fc /b`. AAE vendors it as `aae/system/input/stick_shape.h/.cpp`.

## Test

`test\build.bat` builds and runs `test\test_stick_shape.exe`. The test source
is the AAE one with a single changed line: it includes `microtest.h`, a copy of
AAE's `aae/system/audio/tests/microtest.h` kept in `test\`, instead of the
AAE-relative path.
