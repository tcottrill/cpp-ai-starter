// mapper_tests.cpp -- tests for the input mapper, the binding text, the
// serialization and the settings menu model. Everything is driven by
// hand-built InputSnapshots: no window, no device, no ini file.
#include "mapper_microtest.h"

#include "input_mapper.h"
#include "input_names.h"
#include "input_settings_menu.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static int K(const char* name)
{
    int c = InputKeyCodeFromName(name);
    CHECK(c >= 0);
    return c;
}
static bool Near(float a, float b, float e = 0.01f) { return std::fabs(a - b) <= e; }
static bool Has(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static void ConnectPad(InputSnapshot& s, int slot, const char* id, bool gamepad = true, bool preShaped = true)
{
    InputPadState& p = s.pad[slot];
    p.connected = true;
    p.isGamepad = gamepad;
    for (bool& b : p.stickShaped) b = preShaped;
    p.triggersShaped = preShaped;
    p.id = id;
    p.name = std::string("Name of ") + id;
    if (gamepad)
    {
        p.numButtons = 16;
        p.numSticks = 2;
        p.numAxes[0] = 2;
        p.numAxes[1] = 2;
    }
}
static void DisconnectPad(InputSnapshot& s, int slot) { s.pad[slot] = InputPadState(); }

// The old game_input_bindings.h defaults as one table.
static const InputActionSpec kSpecs[] = {
    { "move_left",  "game", "Move Left",  true, "key:left,key:a,pad:leftx-,pad:dpadleft" },
    { "move_right", "game", "Move Right", true, "key:right,key:d,pad:leftx+,pad:dpadright" },
    { "move_up",    "game", "Move Up",    true, "key:up,key:w,pad:lefty-,pad:dpadup" },
    { "move_down",  "game", "Move Down",  true, "key:down,key:s,pad:lefty+,pad:dpaddown" },
    { "fire",       "game", "Fire",       true, "key:space,mouse:left,pad:a" },
    { "jump",       "game", "Jump",       true, "key:z,pad:b" },
    { "pause",      "game", "Pause",      true, "key:p,pad:start" },
    { "ui_up",      "ui",   "Menu Up",    false, "key:up,pad*:lefty-,pad*:dpadup" },
    { "ui_down",    "ui",   "Menu Down",  false, "key:down,pad*:lefty+,pad*:dpaddown" },
    { "ui_left",    "ui",   "Menu Left",  false, "key:left,pad*:leftx-,pad*:dpadleft" },
    { "ui_right",   "ui",   "Menu Right", false, "key:right,pad*:leftx+,pad*:dpadright" },
    { "ui_accept",  "ui",   "Menu Accept", false, "key:enter,pad*:a" },
    { "ui_back",    "ui",   "Menu Back",  false, "key:esc,pad*:b" },
    { "ui_clear",   "ui",   "Clear Binding", false, "key:delete,pad*:x" },
    { "ui_next",    "ui",   "Menu Next",  false, "key:tab,pad*:rb" },
    { "ui_prev",    "ui",   "Menu Prev",  false, "key:shift+tab,pad*:lb" },
};
static const int kSpecCount = (int)(sizeof(kSpecs) / sizeof(kSpecs[0]));

struct Rig
{
    InputMapper m;
    InputSnapshot s;
    explicit Rig(int players = 2)
    {
        m.Initialize(players);
        bool ok = m.RegisterActions(kSpecs, kSpecCount);
        CHECK(ok);
    }
    void F(float dt = 0.016f) { m.Update(s, dt); }
    int H(const char* n) const { return m.FindAction(n); }
    void Key(const char* n, bool d) { s.key[K(n)] = d; }
};

static InputBinding KeyB(const char* name, unsigned mods = 0)
{
    InputBinding b;
    b.source = InputSource::Key;
    b.code = K(name);
    b.mods = mods;
    return b;
}
static InputBinding PadBtn(int code, int pad = kPadOwn)
{
    InputBinding b;
    b.source = InputSource::PadButton;
    b.code = code;
    b.pad = pad;
    return b;
}
static InputBinding PadAx(int code, int dir, float dz = -1.0f, bool inv = false, int pad = kPadOwn)
{
    InputBinding b;
    b.source = InputSource::PadAxis;
    b.code = code;
    b.direction = dir;
    b.deadzone = dz;
    b.invert = inv;
    b.pad = pad;
    return b;
}
static bool SameB(const InputBinding& a, const InputBinding& b)
{
    InputBinding x = a, y = b;
    bool dzOk = std::fabs(x.deadzone - y.deadzone) < 1e-4f;
    x.deadzone = y.deadzone = 0;
    return dzOk && x == y;
}

typedef std::map<std::string, std::string> KV;
static KV ToMap(const InputMapper& m)
{
    std::vector<std::pair<std::string, std::string>> v;
    m.Serialize(v);
    KV r;
    for (auto& p : v) r[p.first] = p.second;
    return r;
}
static InputLookupFn Lookup(const KV& m)
{
    return [&m](const std::string& k, std::string& v) {
        auto it = m.find(k);
        if (it == m.end()) return false;
        v = it->second;
        return true;
    };
}

// ---------------------------------------------------------------------------
// Names and binding text
// ---------------------------------------------------------------------------
static void test_key_table()
{
    CHECK(kInputKeyTableCount > 100);
    for (int i = 0; i < kInputKeyTableCount; ++i)
    {
        const InputKeyEntry& e = kInputKeyTable[i];
        for (int j = i + 1; j < kInputKeyTableCount; ++j)
        {
            CHECK(std::string(e.name) != kInputKeyTable[j].name);
            CHECK(e.code != kInputKeyTable[j].code);
        }
        std::string n = e.name;
        bool lower = true;
        for (char c : n) if (c >= 'A' && c <= 'Z') lower = false;
        CHECK(lower);
        CHECK(e.code > 0 && e.code < 256);
        CHECK_EQ(InputKeyCodeFromName(e.name), e.code);
        CHECK(InputKeyEntryByCode(e.code) == &e);
        CHECK(std::string(e.display).size() > 0);
    }
    CHECK(InputKeyEntryByCode(0xE0) == nullptr);
    CHECK_EQ(InputKeyCodeFromName("ESCAPE"), 0x1b);
    CHECK_EQ(InputKeyCodeFromName("Return"), 0x0d);
    CHECK_EQ(InputKeyCodeFromName("del"), 0x2e);
    CHECK_EQ(InputKeyCodeFromName("#65"), 65);
    CHECK_EQ(InputKeyCodeFromName("#256"), -1);
    CHECK_EQ(InputKeyCodeFromName("nosuchkey"), -1);
    CHECK_EQ(InputKeyCodeFromName(""), -1);
    CHECK_EQ(InputKeyCodeConst("space"), 0x20);
    CHECK_EQ(InputKeyCodeConst("nope"), -1);
}

static void test_text_roundtrip_every_key()
{
    for (int i = 0; i < kInputKeyTableCount; ++i)
    {
        InputBinding b;
        b.source = InputSource::Key;
        b.code = kInputKeyTable[i].code;
        std::string t = InputBindingToText(b);
        CHECK(t == std::string("key:") + kInputKeyTable[i].name);
        InputBinding r;
        CHECK(InputBindingFromText(t, r));
        CHECK(r == b);
        std::string up = t;
        for (char& c : up) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        InputBinding r2;
        CHECK(InputBindingFromText(up, r2));
        CHECK(r2 == b);
    }
    // Modifiers, in all eight combinations.
    for (unsigned m = 0; m < 8; ++m)
    {
        InputBinding b = KeyB("s", m);
        std::string t = InputBindingToText(b);
        InputBinding r;
        CHECK(InputBindingFromText(t, r));
        CHECK(r == b);
    }
    CHECK(InputBindingToText(KeyB("s", kModCtrl | kModShift)) == "key:ctrl+shift+s");
    CHECK(InputBindingToText(KeyB("tab", kModAlt)) == "key:alt+tab");
    // Unknown codes survive as #code.
    InputBinding u;
    u.source = InputSource::Key;
    u.code = 0xE0;
    CHECK(InputBindingToText(u) == "key:#224");
    InputBinding r;
    CHECK(InputBindingFromText("key:#224", r));
    CHECK(r == u);
    CHECK(!InputBindingFromText("key:#256", r));
    CHECK(InputBindingFromText("KEY:Ctrl+Shift+S", r));
    CHECK(r == KeyB("s", kModCtrl | kModShift));
    CHECK(InputBindingFromText("key:shift+ctrl+s", r));        // any order on read
    CHECK(r == KeyB("s", kModCtrl | kModShift));
}

static void test_text_roundtrip_all_sources()
{
    std::vector<InputBinding> v;
    for (int i = 0; i < kInputMaxMouseButtons; ++i)
    {
        InputBinding b; b.source = InputSource::MouseButton; b.code = i; v.push_back(b);
    }
    for (int d = -1; d <= 1; d += 2)
    {
        InputBinding b; b.source = InputSource::MouseWheel; b.direction = d; v.push_back(b);
    }
    const int pads[] = { kPadOwn, kPadAny, 0, 1, 2, 3 };
    for (int pad : pads)
    {
        for (int c = 0; c < kPadBtnCount; ++c) v.push_back(PadBtn(c, pad));
        for (int c = 0; c < 4; ++c)
            for (int d = -1; d <= 1; ++d) v.push_back(PadAx(c, d, -1.0f, false, pad));
        v.push_back(PadAx(kPadAxisLeftTrigger, 1, -1.0f, false, pad));
        v.push_back(PadAx(kPadAxisRightTrigger, 1, -1.0f, false, pad));
        InputBinding jb; jb.source = InputSource::JoyButton; jb.code = 12; jb.pad = pad; v.push_back(jb);
        InputBinding ja; ja.source = InputSource::JoyAxis; ja.stick = 1; ja.axis = 0; ja.direction = 1; ja.pad = pad; v.push_back(ja);
        InputBinding ja2; ja2.source = InputSource::JoyAxis; ja2.stick = 8; ja2.axis = 2; ja2.direction = -1; ja2.pad = pad; v.push_back(ja2);
        InputBinding ja3; ja3.source = InputSource::JoyAxis; ja3.stick = 0; ja3.axis = 1; ja3.pad = pad; v.push_back(ja3);
        for (int h = 1; h <= 4; ++h)
        {
            InputBinding jh; jh.source = InputSource::JoyHat; jh.stick = 0; jh.code = h; jh.pad = pad; v.push_back(jh);
        }
    }
    InputBinding chord = PadBtn(kPadBtnA); chord.padModifier = kPadBtnBack; v.push_back(chord);
    InputBinding chord2 = PadBtn(kPadBtnDpadUp, 1); chord2.padModifier = kPadBtnLT; v.push_back(chord2);
    // dead zone and invert suffixes on a few kinds
    v.push_back(PadAx(kPadAxisLeftX, -1, 0.30f, true));
    v.push_back(PadAx(kPadAxisRightY, 0, 0.05f, false, 1));
    InputBinding jdz; jdz.source = InputSource::JoyAxis; jdz.axis = 2; jdz.deadzone = 0.45f; jdz.invert = true; v.push_back(jdz);
    InputBinding kdz = KeyB("a"); kdz.deadzone = 0.10f; v.push_back(kdz);

    for (const InputBinding& b : v)
    {
        std::string t = InputBindingToText(b);
        InputBinding r;
        CHECK(InputBindingFromText(t, r));
        CHECK(SameB(r, b));
        CHECK(InputBindingToText(r) == t);
        CHECK(InputBindingDisplayName(b).size() > 0);
        CHECK(t == std::string(t.begin(), t.end()));
        bool lower = true;
        for (char c : t) if (c >= 'A' && c <= 'Z') lower = false;
        CHECK(lower);
    }
    // Specific spellings from the grammar.
    CHECK(InputBindingToText(PadBtn(kPadBtnA)) == "pad:a");
    CHECK(InputBindingToText(PadBtn(kPadBtnA, 1)) == "pad2:a");
    CHECK(InputBindingToText(PadBtn(kPadBtnA, kPadAny)) == "pad*:a");
    CHECK(InputBindingToText(PadAx(kPadAxisLeftX, -1)) == "pad:leftx-");
    CHECK(InputBindingToText(PadAx(kPadAxisLeftY, 1)) == "pad:lefty+");
    CHECK(InputBindingToText(PadBtn(kPadBtnLT)) == "pad:lt");
    CHECK(InputBindingToText(chord) == "pad:back+a");
    CHECK(InputBindingToText(PadAx(kPadAxisLeftX, -1, 0.30f, true)) == "pad:leftx-@0.30~");
    CHECK(InputBindingToText(PadAx(kPadAxisRightTrigger, 1)) == "pad:rt+");
    InputBinding jb; jb.source = InputSource::JoyButton; jb.code = 12;
    CHECK(InputBindingToText(jb) == "joy:b12");
    jb.pad = 1;
    CHECK(InputBindingToText(jb) == "joy2:b12");
    jb.pad = kPadAny;
    CHECK(InputBindingToText(jb) == "joy*:b12");
    InputBinding ja; ja.source = InputSource::JoyAxis; ja.stick = 1; ja.axis = 0; ja.direction = 1;
    CHECK(InputBindingToText(ja) == "joy:s1a0+");
    InputBinding jh; jh.source = InputSource::JoyHat; jh.code = 4;
    CHECK(InputBindingToText(jh) == "joy:h0.up");
    InputBinding mw; mw.source = InputSource::MouseWheel; mw.direction = -1;
    CHECK(InputBindingToText(mw) == "mouse:wheel-");
    CHECK(InputBindingToText(InputBinding()) == "none");

    // suffix order on read
    InputBinding r;
    CHECK(InputBindingFromText("pad:leftx-~@0.30", r));
    CHECK(r.invert && Near(r.deadzone, 0.30f, 0.001f));
    CHECK(InputBindingFromText("pad:leftx-@0.30~", r));
    CHECK(r.invert && Near(r.deadzone, 0.30f, 0.001f));
    CHECK(InputBindingFromText("  PAD2:Back+A  ", r));
    CHECK(r.pad == 1 && r.code == kPadBtnA && r.padModifier == kPadBtnBack);
    CHECK(InputBindingFromText("none", r));
    CHECK(r.source == InputSource::None);
    CHECK(InputBindingFromText("NONE", r));
}

static void test_display_names()
{
    CHECK(InputBindingDisplayName(KeyB("s", kModCtrl | kModShift)) == "Ctrl+Shift+S");
    CHECK(InputBindingDisplayName(KeyB("space")) == "Space");
    CHECK(InputBindingDisplayName(PadBtn(kPadBtnA)) == "Pad A");
    CHECK(InputBindingDisplayName(PadAx(kPadAxisLeftX, -1)) == "Pad Left Stick Left");
    CHECK(InputBindingDisplayName(PadAx(kPadAxisLeftY, -1)) == "Pad Left Stick Up");
    CHECK(InputBindingDisplayName(PadAx(kPadAxisRightX, 1)) == "Pad Right Stick Right");
    CHECK(InputBindingDisplayName(PadBtn(kPadBtnA, 1)) == "P2 Pad A");
    CHECK(InputBindingDisplayName(PadBtn(kPadBtnA, kPadAny)) == "Any Pad A");
    InputBinding m; m.source = InputSource::MouseButton; m.code = 0;
    CHECK(InputBindingDisplayName(m) == "Mouse Left");
    InputBinding w; w.source = InputSource::MouseWheel; w.direction = 1;
    CHECK(InputBindingDisplayName(w) == "Mouse Wheel Up");
    InputBinding j; j.source = InputSource::JoyButton; j.code = 12;
    CHECK(InputBindingDisplayName(j) == "Joy Button 12");
    j.pad = 1;
    CHECK(InputBindingDisplayName(j) == "P2 Joy Button 12");
    InputBinding c = PadBtn(kPadBtnA); c.padModifier = kPadBtnBack;
    CHECK(InputBindingDisplayName(c) == "Pad Back + A");
    CHECK(InputBindingDisplayName(InputBinding()) == "Unbound");
    InputBinding u; u.source = InputSource::Key; u.code = 0xE0;
    CHECK(InputBindingDisplayName(u) == "Key #224");
}

static void test_malformed_tokens()
{
    const char* bad[] = {
        "", "key:", "key:nope", "key:ctrl+", "key:ctrl+shift+", "key:#", "key:#abc", "mouse:wheel", "mouse:", "mouse:side",
        "pad:", "pad:zz", "pad5:a", "pad0:a", "pad:lt-", "pad:a+a", "pad:back+", "pad:+a", "pad:leftx++",
        "pad:a@abc", "pad:a@1.5", "pad:a@", "pad:a@-0.3", "pad:a@0.3.3", "joy:", "joy:b32", "joy:b", "joy:bx",
        "joy:s9a0", "joy:s0a3", "joy:s0", "joy:sa0", "joy:h0.sideways", "joy:h0", "joy:h9.up", "foo:a", "nopcolon",
        ":a", "pad2", "pads:a", "joy5:b1", "key:a,key:b", "pad:rt-",
    };
    for (const char* t : bad)
    {
        InputBinding b;
        CHECK(!InputBindingFromText(t, b));
    }
    // a failed parse leaves the output alone
    InputBinding keep = KeyB("a");
    InputBinding probe = keep;
    CHECK(!InputBindingFromText("garbage", probe));
    CHECK(probe == keep);
}

static void test_list_text()
{
    std::vector<InputBinding> v;
    int bad = 0;
    CHECK_EQ(InputBindingListFromText("key:a, key:b ,pad:a", v, &bad), 3);
    CHECK_EQ((int)v.size(), 3);
    CHECK_EQ(bad, 0);
    CHECK(v[1] == KeyB("b"));

    bad = 0;
    InputBindingListFromText("key:a,bogus,pad:a,key:nope", v, &bad);
    CHECK_EQ((int)v.size(), 2);
    CHECK_EQ(bad, 2);

    InputBindingListFromText("key:a,none,pad:a", v, &bad);
    CHECK_EQ((int)v.size(), 3);
    CHECK(v[1].source == InputSource::None);
    CHECK(InputBindingListToText(v) == "key:a,none,pad:a");

    InputBindingListFromText("key:a,,pad:a", v, &bad);        // an empty token is an empty slot
    CHECK_EQ((int)v.size(), 3);
    CHECK(v[1].source == InputSource::None);

    InputBindingListFromText("key:a,none,none", v, &bad);      // trailing none trimmed
    CHECK_EQ((int)v.size(), 1);

    CHECK_EQ(InputBindingListFromText("none", v, &bad), 1);
    CHECK(v.empty());
    CHECK(InputBindingListToText(v) == "none");
    InputBindingListFromText("", v, &bad);
    CHECK(v.empty());
    InputBindingListFromText("   ", v, &bad);
    CHECK(v.empty());

    std::string many;
    for (int i = 0; i < 20; ++i) many += (i ? ",key:a" : "key:a");
    bad = 0;
    InputBindingListFromText(many, v, &bad);
    CHECK_EQ((int)v.size(), InputMapper::kMaxBindings);
    CHECK_EQ(bad, 4);

    // a list round trip
    std::vector<InputBinding> src = { KeyB("space"), PadBtn(kPadBtnA), PadAx(kPadAxisLeftX, -1, 0.25f) };
    std::vector<InputBinding> back;
    InputBindingListFromText(InputBindingListToText(src), back, nullptr);
    CHECK_EQ((int)back.size(), 3);
    for (size_t i = 0; i < 3; ++i) CHECK(SameB(src[i], back[i]));
}

// ---------------------------------------------------------------------------
// Registration, defaults and basic state
// ---------------------------------------------------------------------------
static void test_registration()
{
    Rig r(2);
    CHECK_EQ(r.m.GetActionCount(), kSpecCount);
    CHECK_EQ(r.m.GetMaxPlayers(), 2);
    for (int i = 0; i < kSpecCount; ++i)
    {
        CHECK_EQ(r.m.FindAction(kSpecs[i].name), i);
        CHECK(r.m.GetActionName(i) == kSpecs[i].name);
        CHECK(r.m.GetActionContext(i) == kSpecs[i].context);
        CHECK(r.m.GetActionLabel(i) == kSpecs[i].label);
        CHECK(r.m.IsActionPerPlayer(i) == kSpecs[i].perPlayer);
        CHECK(r.m.IsActionAtDefault(i, 0));
    }
    CHECK_EQ(r.m.FindAction("nonexistent"), -1);
    CHECK(r.m.HasAction("fire"));
    CHECK(!r.m.HasAction("firex"));
    // defaults
    int ml = r.H("move_left");
    CHECK_EQ((int)r.m.GetBindings(ml, 0).size(), 4);
    CHECK_EQ((int)r.m.GetBindings(ml, 1).size(), 2);              // pad bindings only
    CHECK(r.m.GetBindings(ml, 1)[0].source == InputSource::PadAxis);
    CHECK(r.m.GetBindings(ml, 1)[1].source == InputSource::PadButton);
    CHECK(r.m.GetBindings(ml, 1)[0].pad == kPadOwn);
    CHECK_EQ((int)r.m.GetBindings(r.H("fire"), 1).size(), 1);
    CHECK(r.m.GetBindings(r.H("fire"), 1)[0] == PadBtn(kPadBtnA));
    CHECK_EQ((int)r.m.GetBindings(r.H("ui_accept"), 0).size(), 2);
    CHECK_EQ((int)r.m.GetBindings(r.H("ui_accept"), 1).size(), 2);   // one set, read as player 0
    CHECK(r.m.GetBindings(r.H("ui_accept"), 0)[1].pad == kPadAny);
    CHECK(r.m.GetBindings(r.H("ui_up"), 0)[1].deadzone < 0.0f);          // no dead zone given: player default
    CHECK_EQ((int)r.m.GetDefaultBindings(ml, 0).size(), 4);
    // players beyond the maximum
    CHECK_EQ((int)r.m.GetBindings(ml, 2).size(), 0);
    CHECK_EQ((int)r.m.GetBindings(ml, -1).size(), 0);

    // handles and context handling
    CHECK(r.m.IsContextEnabled("game"));
    CHECK(r.m.IsContextEnabled("ui"));
    CHECK(!r.m.IsContextEnabled("nope"));

    // AddAction rules
    InputMapper m;
    CHECK_EQ(m.AddAction("a", "c", "A", false), 0);
    CHECK_EQ(m.AddAction("a", "c", "A", false), 0);                // same again: same handle
    CHECK_EQ(m.AddAction("a", "other", "A", false), -1);           // context mismatch
    CHECK_EQ(m.AddAction("a", "c", "A", true), -1);                // per-player mismatch
    CHECK_EQ(m.AddAction("bad name", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("a=b", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("a.b", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("version", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("player_1_device", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("press_threshold", "c", "x", false), -1);
    CHECK_EQ(m.AddAction("ok-name_2", "c", "", false), 1);
    CHECK(m.GetActionLabel(1) == "ok-name_2");                     // label defaults to the name
    CHECK_EQ(m.GetActionCount(), 2);
    CHECK(m.GetActionName(-1).empty());
    CHECK(m.GetActionName(99).empty());

    // RegisterActions reports a bad default but registers the rest
    InputMapper m2;
    const InputActionSpec specs[] = {
        { "good", "g", "Good", false, "key:a" },
        { "baddef", "g", "Bad", false, "key:a,bogus" },
        { "bad name", "g", "x", false, "key:b" },
        { nullptr, "g", "x", false, "" },
    };
    CHECK(!m2.RegisterActions(specs, 4));
    CHECK_EQ(m2.GetActionCount(), 2);
    CHECK_EQ((int)m2.GetBindings(1, 0).size(), 1);
    CHECK(m2.RegisterActions(nullptr, 0));
    CHECK(m2.RegisterActions(specs, 1));                            // registering again is harmless
    CHECK_EQ(m2.GetActionCount(), 2);
}

static void test_basic_keyboard_state()
{
    Rig r;
    const int fire = r.H("fire");
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire));
    CHECK(r.m.WasPressed(fire));
    CHECK(!r.m.WasReleased(fire));
    CHECK(Near(r.m.GetValue(fire), 1.0f));
    CHECK(r.m.IsDown("fire"));
    CHECK(r.m.WasPressed("fire"));
    CHECK(Near(r.m.GetValue("fire"), 1.0f));
    CHECK(!r.m.IsDown(fire, 1));                                    // keys belong to player 0 only
    r.F();
    CHECK(r.m.IsDown(fire));
    CHECK(!r.m.WasPressed(fire));
    r.Key("space", false);
    r.F();
    CHECK(!r.m.IsDown(fire));
    CHECK(r.m.WasReleased(fire));
    CHECK(r.m.WasReleased("fire"));
    CHECK(Near(r.m.GetValue(fire), 0.0f));
    r.F();
    CHECK(!r.m.WasReleased(fire));

    // a mouse button on the same action, two bindings at once
    r.s.mouseButton[0] = true;
    r.F();
    CHECK(r.m.WasPressed(fire));
    r.Key("space", true);
    r.F();
    CHECK(!r.m.WasPressed(fire));                                   // already down
    r.Key("space", false);
    r.F();
    CHECK(r.m.IsDown(fire));                                        // mouse still holds it
    r.s.mouseButton[0] = false;
    r.F();
    CHECK(r.m.WasReleased(fire));

    // a non-per-player action ignores the player argument
    r.Key("enter", true);
    r.F();
    CHECK(r.m.IsDown(r.H("ui_accept"), 0));
    CHECK(r.m.IsDown(r.H("ui_accept"), 1));
    CHECK(r.m.IsDown(r.H("ui_accept"), 3));
    CHECK(!r.m.IsDown(fire, 3));                                    // per-player: player 3 does not exist
    r.Key("enter", false);
    r.F();

    // bad arguments
    CHECK(!r.m.IsDown(-1));
    CHECK(!r.m.IsDown(9999));
    CHECK(!r.m.WasPressed(-5));
    CHECK(!r.m.WasReleased(9999));
    CHECK(r.m.GetValue(-1) == 0.0f);
    CHECK(!r.m.IsDown("nonexistent"));
    CHECK(!r.m.IsDown(fire, -1));
    CHECK(r.m.GetValue(fire, 77) == 0.0f);
}

static void test_axis_and_vector_helpers()
{
    Rig r;
    const int l = r.H("move_left"), rt = r.H("move_right"), u = r.H("move_up"), d = r.H("move_down");
    r.Key("left", true);
    r.F();
    CHECK(Near(r.m.GetAxis(l, rt, 0), -1.0f));
    r.Key("right", true);
    r.F();
    CHECK(Near(r.m.GetAxis(l, rt, 0), 0.0f));
    r.Key("left", false);
    r.F();
    CHECK(Near(r.m.GetAxis(l, rt, 0), 1.0f));
    r.Key("right", false);
    r.F();
    float x = 9, y = 9;
    r.Key("left", true);
    r.Key("up", true);
    r.F();
    r.m.GetVector(l, rt, u, d, 0, x, y);
    CHECK(Near(x, -0.7071f, 0.001f));
    CHECK(Near(y, -0.7071f, 0.001f));
    r.Key("up", false);
    r.F();
    r.m.GetVector(l, rt, u, d, 0, x, y);
    CHECK(Near(x, -1.0f) && Near(y, 0.0f));
    r.Key("left", false);
    r.Key("down", true);
    r.Key("right", true);
    r.F();
    r.m.GetVector(l, rt, u, d, 0, x, y);
    CHECK(Near(x, 0.7071f, 0.001f) && Near(y, 0.7071f, 0.001f));
    // analog values stay proportional inside the circle
    r.Key("down", false);
    r.Key("right", false);
    ConnectPad(r.s, 0, "XINPUT:0");
    r.F();
    r.s.pad[0].axis[0][0] = 0.6f;
    r.s.pad[0].axis[0][1] = 0.3f;
    r.F();
    r.m.GetVector(l, rt, u, d, 0, x, y);
    CHECK(Near(x, 0.6f) && Near(y, 0.3f));
    CHECK(Near(r.m.GetAxis(l, rt, 0), 0.6f));
    CHECK(r.m.GetAxis(-1, -1, 0) == 0.0f);                           // bad handles read as zero
}

// ---------------------------------------------------------------------------
// Hysteresis and analog values
// ---------------------------------------------------------------------------
static void test_hysteresis()
{
    Rig r;
    ConnectPad(r.s, 0, "XINPUT:0");
    r.F();
    const int right = r.H("move_right");
    CHECK(Near(r.m.GetPressThreshold(), 0.5f));
    CHECK(Near(r.m.GetReleaseThreshold(), 0.35f));
    r.s.pad[0].axis[0][0] = 0.1f;
    r.F();
    CHECK(!r.m.IsDown(right) && !r.m.WasPressed(right));            // a nudge is not a press
    r.s.pad[0].axis[0][0] = 0.4f;
    r.F();
    CHECK(!r.m.IsDown(right));
    r.s.pad[0].axis[0][0] = 0.6f;
    r.F();
    CHECK(r.m.IsDown(right) && r.m.WasPressed(right));
    CHECK(Near(r.m.GetValue(right), 0.6f));
    r.s.pad[0].axis[0][0] = 0.4f;
    r.F();
    CHECK(r.m.IsDown(right));                                       // still above the release threshold
    CHECK(!r.m.WasPressed(right) && !r.m.WasReleased(right));
    r.s.pad[0].axis[0][0] = 0.3f;
    r.F();
    CHECK(!r.m.IsDown(right) && r.m.WasReleased(right));
    r.s.pad[0].axis[0][0] = 0.45f;
    r.F();
    CHECK(!r.m.IsDown(right));                                      // must reach 0.5 again

    r.m.SetThresholds(0.8f, 0.6f);
    CHECK(Near(r.m.GetPressThreshold(), 0.8f) && Near(r.m.GetReleaseThreshold(), 0.6f));
    r.s.pad[0].axis[0][0] = 0.7f;
    r.F();
    CHECK(!r.m.IsDown(right));
    r.s.pad[0].axis[0][0] = 0.85f;
    r.F();
    CHECK(r.m.IsDown(right));
    r.s.pad[0].axis[0][0] = 0.65f;
    r.F();
    CHECK(r.m.IsDown(right));
    r.s.pad[0].axis[0][0] = 0.5f;
    r.F();
    CHECK(!r.m.IsDown(right));
    r.m.SetThresholds(0.5f, 0.9f);                                   // release cannot exceed press
    CHECK(Near(r.m.GetReleaseThreshold(), 0.5f));
    r.m.SetThresholds(5.0f, 0.1f);
    CHECK(Near(r.m.GetPressThreshold(), 1.0f));
    r.m.SetThresholds(0.5f, 0.35f);

    // not pre-shaped: the mapper applies the player's dead zone
    Rig q;
    ConnectPad(q.s, 0, "DI:{1}", true, false);
    q.F();
    const int qr = q.H("move_right");
    q.s.pad[0].axis[0][0] = 0.3f;
    q.F();
    CHECK(!q.m.IsDown(qr));
    CHECK(Near(q.m.GetValue(qr), 0.125f, 0.01f));                    // (0.3-0.2)/0.8
    q.s.pad[0].axis[0][0] = 0.9f;
    q.F();
    CHECK(q.m.IsDown(qr));
    CHECK(Near(q.m.GetValue(qr), 0.875f, 0.01f));
    q.m.SetPlayerDeadzone(0, 0.5f);
    CHECK(Near(q.m.GetPlayerDeadzone(0), 0.5f));
    q.s.pad[0].axis[0][0] = 0.6f;
    q.F();
    CHECK(!q.m.IsDown(qr));
    q.m.SetPlayerDeadzone(0, 5.0f);
    CHECK(q.m.GetPlayerDeadzone(0) <= 0.95f);
    q.m.SetPlayerDeadzone(9, 0.1f);                                  // ignored
    CHECK(Near(q.m.GetPlayerDeadzone(9), 0.2f));
}

static void test_analog_binding_options()
{
    Rig r(1);
    int steer = r.m.AddAction("steer", "game", "Steer", true);
    int inv = r.m.AddAction("inv", "game", "Inv", true);
    int full = r.m.AddAction("full", "game", "Full", true);
    r.m.AddBinding(steer, 0, PadAx(kPadAxisLeftX, 1, 0.5f));          // explicit dead zone on a pre-shaped pad
    r.m.AddBinding(inv, 0, PadAx(kPadAxisLeftX, 1, -1.0f, true));
    r.m.AddBinding(full, 0, PadAx(kPadAxisLeftX, 0));
    ConnectPad(r.s, 0, "XINPUT:0");
    r.F();
    r.s.pad[0].axis[0][0] = 0.9f;
    r.F();
    CHECK(Near(r.m.GetValue(steer), 0.8f));
    CHECK(r.m.IsDown(steer));
    r.s.pad[0].axis[0][0] = 0.6f;
    r.F();
    CHECK(Near(r.m.GetValue(steer), 0.2f));
    CHECK(!r.m.IsDown(steer));
    r.s.pad[0].axis[0][0] = -0.8f;
    r.F();
    CHECK(Near(r.m.GetValue(inv), 0.8f));                             // inverted
    CHECK(r.m.IsDown(inv));
    CHECK(Near(r.m.GetValue(full), -0.8f));                           // full signed axis
    CHECK(r.m.IsDown(full));                                          // down uses |value|
    CHECK(Near(r.m.GetValue(steer), 0.0f));
}

// ---------------------------------------------------------------------------
// Pad standard elements and raw elements
// ---------------------------------------------------------------------------
static void test_pad_standard_elements()
{
    Rig r;
    r.m.AddAction("brake", "game", "Brake", true);
    r.m.AddAction("gas", "game", "Gas", true);
    r.m.AddAction("special", "game", "Special", true);
    r.m.AddBinding("brake", 0, PadBtn(kPadBtnLT));
    r.m.AddBinding("gas", 0, PadAx(kPadAxisRightTrigger, 1));
    InputBinding chord = PadBtn(kPadBtnA);
    chord.padModifier = kPadBtnBack;
    r.m.AddBinding("special", 0, chord);
    ConnectPad(r.s, 0, "XINPUT:0");
    r.F();
    // d-pad from the d-pad fields and from the button bits
    r.s.pad[0].dpadX = -1;
    r.F();
    CHECK(r.m.IsDown("move_left"));
    r.s.pad[0].dpadX = 0;
    r.s.pad[0].dpadY = -1;
    r.F();
    CHECK(r.m.IsDown("move_up") && !r.m.IsDown("move_left"));
    r.s.pad[0].dpadY = 1;
    r.F();
    CHECK(r.m.IsDown("move_down"));
    r.s.pad[0].dpadY = 0;
    r.s.pad[0].dpadX = 1;
    r.F();
    CHECK(r.m.IsDown("move_right"));
    r.s.pad[0].dpadX = 0;
    r.F();
    r.s.pad[0].button[12] = true;                                      // d-pad left by bit
    r.F();
    CHECK(r.m.IsDown("move_left"));
    r.s.pad[0].button[12] = false;
    r.s.pad[0].button[10] = true;
    r.F();
    CHECK(r.m.IsDown("move_up"));
    r.s.pad[0].button[10] = false;
    r.s.pad[0].button[11] = true;
    r.s.pad[0].button[13] = true;
    r.F();
    CHECK(r.m.IsDown("move_down") && r.m.IsDown("move_right"));
    r.s.pad[0].button[11] = r.s.pad[0].button[13] = false;
    r.F();

    // triggers: button bit or analog press
    r.s.pad[0].trigger[0] = 0.3f;
    r.F();
    CHECK(!r.m.IsDown("brake"));
    r.s.pad[0].trigger[0] = 0.6f;
    r.F();
    CHECK(r.m.IsDown("brake"));
    r.s.pad[0].trigger[0] = 0.0f;
    r.F();
    CHECK(!r.m.IsDown("brake"));
    r.s.pad[0].button[14] = true;
    r.F();
    CHECK(r.m.IsDown("brake"));
    r.s.pad[0].button[14] = false;
    r.s.pad[0].trigger[1] = 0.8f;
    r.F();
    CHECK(Near(r.m.GetValue("gas"), 0.8f) && r.m.IsDown("gas"));
    r.s.pad[0].trigger[1] = 0.0f;
    r.F();

    // chord: both buttons, either order
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(!r.m.IsDown("special"));
    r.s.pad[0].button[kPadBtnA] = false;
    r.s.pad[0].button[kPadBtnBack] = true;
    r.F();
    CHECK(!r.m.IsDown("special"));
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown("special") && r.m.WasPressed("special"));
    r.s.pad[0].button[kPadBtnBack] = false;
    r.F();
    CHECK(!r.m.IsDown("special"));
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();

    // every standard button
    for (int c = 0; c < 10; ++c)
    {
        Rig q(1);
        q.m.AddAction("b", "game", "B", true);
        q.m.AddBinding("b", 0, PadBtn(c));
        ConnectPad(q.s, 0, "XINPUT:0");
        q.F();
        CHECK(!q.m.IsDown("b"));
        q.s.pad[0].button[c] = true;
        q.F();
        CHECK(q.m.IsDown("b"));
    }
    // standard elements are for gamepads only; a bad index reads nothing
    Rig p(1);
    p.m.AddAction("b", "game", "B", true);
    p.m.AddBinding("b", 0, PadBtn(kPadBtnA));
    ConnectPad(p.s, 0, "DI:{x}", false, false);
    p.s.pad[0].numButtons = 8;
    p.F();
    p.s.pad[0].button[0] = true;
    p.F();
    CHECK(!p.m.IsDown("b"));
    InputBinding bad = PadBtn(99);
    p.m.AddAction("c", "game", "C", true);
    p.m.AddBinding("c", 0, bad);
    p.F();
    CHECK(!p.m.IsDown("c"));
}

static void test_raw_joy_elements()
{
    Rig r(1);
    r.m.AddAction("turbo", "game", "Turbo", true);
    r.m.AddAction("throttle", "game", "Throttle", true);
    r.m.AddAction("hat_up", "game", "Hat Up", true);
    r.m.AddAction("hat_left", "game", "Hat Left", true);
    InputBinding b;
    b.source = InputSource::JoyButton; b.code = 5;
    r.m.AddBinding("turbo", 0, b);
    b = InputBinding(); b.source = InputSource::JoyAxis; b.stick = 0; b.axis = 2; b.direction = 1;
    r.m.AddBinding("throttle", 0, b);
    b = InputBinding(); b.source = InputSource::JoyHat; b.stick = 1; b.code = 4;
    r.m.AddBinding("hat_up", 0, b);
    b = InputBinding(); b.source = InputSource::JoyHat; b.stick = 1; b.code = 1;
    r.m.AddBinding("hat_left", 0, b);

    ConnectPad(r.s, 0, "DI:{stick}", false, false);
    InputPadState& p = r.s.pad[0];
    p.numButtons = 8;
    p.numSticks = 2;
    p.numAxes[0] = 3;
    p.numAxes[1] = 2;
    r.F();
    p.button[5] = true;
    r.F();
    CHECK(r.m.IsDown("turbo"));
    p.button[5] = false;
    p.axis[0][2] = 0.9f;                                               // not pre-shaped: dead zone applies
    r.F();
    CHECK(Near(r.m.GetValue("throttle"), 0.875f) && r.m.IsDown("throttle"));
    p.axis[0][2] = 0.0f;
    p.axis[1][1] = -1.0f;
    r.F();
    CHECK(r.m.IsDown("hat_up") && !r.m.IsDown("hat_left"));
    p.axis[1][1] = 0.0f;
    p.axis[1][0] = -1.0f;
    r.F();
    CHECK(r.m.IsDown("hat_left") && !r.m.IsDown("hat_up"));
    p.axis[1][0] = 0.0f;
    r.F();
    CHECK(!r.m.IsDown("hat_left"));

    // elements the device does not have
    b = InputBinding(); b.source = InputSource::JoyButton; b.code = 31;
    r.m.AddAction("far", "game", "Far", true);
    r.m.AddBinding("far", 0, b);
    b = InputBinding(); b.source = InputSource::JoyAxis; b.stick = 5; b.axis = 0;
    r.m.AddAction("far2", "game", "Far2", true);
    r.m.AddBinding("far2", 0, b);
    b = InputBinding(); b.source = InputSource::JoyAxis; b.stick = 0; b.axis = 7;
    r.m.AddAction("far3", "game", "Far3", true);
    r.m.AddBinding("far3", 0, b);
    r.F();
    CHECK(!r.m.IsDown("far") && !r.m.IsDown("far2") && !r.m.IsDown("far3"));
}

static void test_wheel_pulse()
{
    Rig r;
    r.m.AddAction("zoom_in", "game", "Zoom In", false);
    r.m.AddAction("zoom_out", "game", "Zoom Out", false);
    InputBinding up; up.source = InputSource::MouseWheel; up.direction = 1;
    InputBinding dn; dn.source = InputSource::MouseWheel; dn.direction = -1;
    r.m.AddBinding("zoom_in", 0, up);
    r.m.AddBinding("zoom_out", 0, dn);
    r.F();
    r.s.wheelDelta = 120;
    r.F();
    CHECK(r.m.IsDown("zoom_in") && r.m.WasPressed("zoom_in"));
    CHECK(!r.m.IsDown("zoom_out"));
    r.s.wheelDelta = 0;
    r.F();
    CHECK(!r.m.IsDown("zoom_in") && r.m.WasReleased("zoom_in"));
    r.s.wheelDelta = -120;
    r.F();
    CHECK(r.m.IsDown("zoom_out") && r.m.WasPressed("zoom_out"));
    CHECK(!r.m.IsDown("zoom_in"));
    r.F();                                                             // delta is still -120 in this hand-built snapshot
    r.s.wheelDelta = 0;
    r.F();
    CHECK(r.m.WasReleased("zoom_out"));
    r.s.wheelDelta = 120;                                              // two notches in two frames
    r.F();
    r.F();
    CHECK(r.m.IsDown("zoom_in"));
}

// ---------------------------------------------------------------------------
// Modifiers
// ---------------------------------------------------------------------------
static void test_key_modifier_suppression()
{
    Rig r(1);
    const int next = r.H("ui_next"), prev = r.H("ui_prev");
    r.Key("tab", true);
    r.F();
    CHECK(r.m.IsDown(next) && !r.m.IsDown(prev));
    r.Key("lshift", true);
    r.F();
    CHECK(r.m.IsDown(prev) && !r.m.IsDown(next));                      // Shift+Tab beats Tab
    CHECK(r.m.WasReleased(next));
    r.Key("lshift", false);
    r.F();
    CHECK(r.m.IsDown(next) && !r.m.IsDown(prev));
    r.Key("rshift", true);                                             // the right Shift counts too
    r.F();
    CHECK(r.m.IsDown(prev) && !r.m.IsDown(next));
    r.Key("rshift", false);
    r.Key("tab", false);
    r.F();
    // Shift down first, then Tab: Tab never fires
    r.Key("lshift", true);
    r.F();
    r.Key("tab", true);
    r.F();
    CHECK(r.m.IsDown(prev) && !r.m.IsDown(next) && !r.m.WasPressed(next));
    r.Key("lshift", false);
    r.Key("tab", false);
    r.F();
    // an extra modifier with no bigger binding does not block
    r.Key("lctrl", true);
    r.Key("tab", true);
    r.F();
    CHECK(r.m.IsDown(next) && !r.m.IsDown(prev));
    r.Key("lctrl", false);
    r.Key("tab", false);
    r.F();

    // chain: s, ctrl+s, ctrl+shift+s
    r.m.AddAction("s_only", "game", "S", false);
    r.m.AddAction("save", "game", "Save", false);
    r.m.AddAction("save_as", "game", "Save As", false);
    r.m.AddBinding("s_only", 0, KeyB("s"));
    r.m.AddBinding("save", 0, KeyB("s", kModCtrl));
    r.m.AddBinding("save_as", 0, KeyB("s", kModCtrl | kModShift));
    r.Key("s", true);
    r.F();
    CHECK(r.m.IsDown("s_only") && !r.m.IsDown("save") && !r.m.IsDown("save_as"));
    r.Key("lctrl", true);
    r.F();
    CHECK(!r.m.IsDown("s_only") && r.m.IsDown("save") && !r.m.IsDown("save_as"));
    r.Key("lshift", true);
    r.F();
    CHECK(!r.m.IsDown("s_only") && !r.m.IsDown("save") && r.m.IsDown("save_as"));
    r.Key("lctrl", false);                                              // Shift+S: no such binding, so S fires
    r.F();
    CHECK(r.m.IsDown("s_only") && !r.m.IsDown("save") && !r.m.IsDown("save_as"));
    r.Key("lshift", false);
    r.Key("s", false);
    r.F();
    // Alt
    r.m.AddAction("alt_enter", "game", "Alt Enter", false);
    r.m.AddBinding("alt_enter", 0, KeyB("enter", kModAlt));
    r.Key("enter", true);
    r.F();
    CHECK(!r.m.IsDown("alt_enter"));
    r.Key("ralt", true);
    r.F();
    CHECK(r.m.IsDown("alt_enter"));
    r.Key("ralt", false);
    r.Key("enter", false);
    r.F();

    // a binding whose key is a modifier ignores the rule
    r.m.AddAction("run", "game", "Run", false);
    r.m.AddBinding("run", 0, KeyB("lshift"));
    r.Key("lshift", true);
    r.Key("tab", true);
    r.F();
    CHECK(r.m.IsDown("run"));
    CHECK(r.m.IsDown(prev));
    r.Key("lshift", false);
    r.Key("tab", false);
    r.F();

    // a bigger binding in a DISABLED context does not suppress
    InputMapper q;
    q.Initialize(1);
    InputSnapshot qs;
    q.AddAction("plain_tab", "a", "Tab", false);
    q.AddAction("shift_tab", "b", "ShiftTab", false);
    q.AddBinding("plain_tab", 0, KeyB("tab"));
    q.AddBinding("shift_tab", 0, KeyB("tab", kModShift));
    q.SetContextEnabled("b", false);
    qs.key[K("lshift")] = true;
    qs.key[K("tab")] = true;
    q.Update(qs, 0.016f);
    CHECK(q.IsDown("plain_tab"));
    CHECK(!q.IsDown("shift_tab"));
    q.SetContextEnabled("b", true);
    qs.key[K("tab")] = false;
    q.Update(qs, 0.016f);
    qs.key[K("tab")] = true;
    q.Update(qs, 0.016f);
    CHECK(!q.IsDown("plain_tab") && q.IsDown("shift_tab"));
}

// ---------------------------------------------------------------------------
// Contexts, suppression, ReleaseAll
// ---------------------------------------------------------------------------
static void test_contexts()
{
    Rig r;
    const int fire = r.H("fire");
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire));
    r.m.SetContextEnabled("game", false);
    CHECK(!r.m.IsContextEnabled("game"));
    r.F();
    CHECK(!r.m.IsDown(fire) && r.m.WasReleased(fire));                // reports released once
    CHECK(Near(r.m.GetValue(fire), 0.0f));
    r.F();
    CHECK(!r.m.WasReleased(fire));
    r.m.SetContextEnabled("game", true);
    r.F();
    CHECK(!r.m.IsDown(fire));                                          // still held: ignored until released
    CHECK(!r.m.WasPressed(fire));
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.Key("space", false);
    r.F();
    CHECK(!r.m.IsDown(fire) && !r.m.WasReleased(fire));                // nothing was down, nothing released
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire) && r.m.WasPressed(fire));
    r.Key("space", false);
    r.F();

    // pressed while the context is off, enabled while held
    r.m.SetContextEnabled("game", false);
    r.Key("space", true);
    r.F();
    r.m.SetContextEnabled("game", true);
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.Key("space", false);
    r.F();

    // unknown context names are created on demand and apply to later actions
    r.m.SetContextEnabled("later", false);
    CHECK(!r.m.IsContextEnabled("later"));
    r.m.AddAction("late", "later", "Late", false);
    r.m.AddBinding("late", 0, KeyB("q"));
    r.Key("q", true);
    r.F();
    CHECK(!r.m.IsDown("late"));
    r.Key("q", false);
    r.F();
    r.m.SetContextEnabled("later", true);
    r.Key("q", true);
    r.F();
    CHECK(r.m.IsDown("late"));
    r.Key("q", false);
    r.F();

    // the Enter that closes a menu must not fire a game action
    Rig h(1);
    h.m.AddAction("confirm_game", "game", "Confirm", false);
    h.m.AddBinding("confirm_game", 0, KeyB("enter"));
    h.m.SetContextEnabled("game", false);
    h.Key("enter", true);
    h.F();
    CHECK(h.m.WasPressed("ui_accept"));
    h.m.SetContextEnabled("ui", false);                                // menu closes on the press
    h.m.SetContextEnabled("game", true);
    h.F();
    CHECK(!h.m.IsDown("confirm_game"));
    h.F();
    CHECK(!h.m.IsDown("confirm_game"));
    h.Key("enter", false);
    h.F();
    h.Key("enter", true);
    h.F();
    CHECK(h.m.WasPressed("confirm_game"));
}

static void test_suppression_and_release_all()
{
    Rig r;
    const int fire = r.H("fire");
    r.m.SetSuppressed(true);
    CHECK(r.m.IsSuppressed());
    r.Key("space", true);
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.s.mouseButton[0] = true;                                          // the mouse still works
    r.F();
    CHECK(r.m.IsDown(fire));
    r.s.mouseButton[0] = false;
    ConnectPad(r.s, 0, "XINPUT:0");
    r.F();
    r.s.pad[0].button[kPadBtnA] = true;                                 // and so does the pad
    r.F();
    CHECK(r.m.IsDown(fire));
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();
    CHECK(!r.m.IsDown(fire));
    // suppression ends with the key still held: ignored until released
    r.m.SetSuppressed(false);
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.Key("space", false);
    r.F();
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire) && r.m.WasPressed(fire));
    // suppression while a key is down releases it
    r.m.SetSuppressed(true);
    r.F();
    CHECK(!r.m.IsDown(fire) && r.m.WasReleased(fire));
    r.m.SetSuppressed(false);
    r.Key("space", false);
    r.F();

    // ReleaseAll
    r.Key("space", true);
    r.Key("enter", true);
    r.F();
    CHECK(r.m.IsDown(fire) && r.m.IsDown("ui_accept"));
    r.m.ReleaseAll();
    CHECK(!r.m.IsDown(fire) && !r.m.IsDown("ui_accept"));
    CHECK(r.m.WasReleased(fire));
    CHECK(Near(r.m.GetValue(fire), 0.0f));
    r.F();
    CHECK(!r.m.IsDown(fire) && !r.m.WasPressed(fire));                 // still held: ignored
    CHECK(!r.m.WasReleased(fire));
    r.Key("space", false);
    r.F();
    r.Key("space", true);
    r.F();
    CHECK(r.m.WasPressed(fire));
    CHECK(!r.m.IsDown("ui_accept"));                                   // enter was never let go
}

// ---------------------------------------------------------------------------
// Players, pads, hotplug
// ---------------------------------------------------------------------------
static void test_per_player_pads()
{
    Rig r(2);
    ConnectPad(r.s, 0, "XINPUT:0");
    ConnectPad(r.s, 1, "XINPUT:1");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 0);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    CHECK_EQ(r.m.GetPlayerPadSlot(2), -1);
    const int fire = r.H("fire");
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown(fire, 0) && !r.m.IsDown(fire, 1));
    r.s.pad[0].button[kPadBtnA] = false;
    r.s.pad[1].button[kPadBtnA] = true;
    r.F();
    CHECK(!r.m.IsDown(fire, 0) && r.m.IsDown(fire, 1));
    r.s.pad[1].button[kPadBtnA] = false;
    // independent bindings per player
    r.m.SetBinding(fire, 1, 0, PadBtn(kPadBtnX));
    r.s.pad[1].button[kPadBtnX] = true;
    r.s.pad[0].button[kPadBtnX] = true;
    r.F();
    CHECK(r.m.IsDown(fire, 1) && !r.m.IsDown(fire, 0));
    r.s.pad[1].button[kPadBtnX] = false;
    r.s.pad[0].button[kPadBtnX] = false;
    r.F();
    // player 1 has no keyboard defaults
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire, 0) && !r.m.IsDown(fire, 1));
    r.Key("space", false);
    r.F();
    // an explicit pad on a binding
    r.m.AddAction("cross", "game", "Cross", true);
    r.m.AddBinding("cross", 0, PadBtn(kPadBtnY, 1));                    // player 0 reads player 2's pad
    r.s.pad[1].button[kPadBtnY] = true;
    r.F();
    CHECK(r.m.IsDown("cross", 0));
    r.s.pad[1].button[kPadBtnY] = false;
    r.s.pad[0].button[kPadBtnY] = true;
    r.F();
    CHECK(!r.m.IsDown("cross", 0));
    r.s.pad[0].button[kPadBtnY] = false;
    r.F();
    // an explicit pad that does not exist
    r.m.AddAction("ghost", "game", "Ghost", true);
    r.m.AddBinding("ghost", 0, PadBtn(kPadBtnY, 3));
    r.s.pad[0].button[kPadBtnY] = true;
    r.s.pad[1].button[kPadBtnY] = true;
    r.F();
    CHECK(!r.m.IsDown("ghost", 0));
}

static void test_pad_assignment()
{
    Rig r(2);
    ConnectPad(r.s, 0, "A");
    ConnectPad(r.s, 1, "B");
    ConnectPad(r.s, 2, "C");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 0);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    // player 0 assigned to C: player 1 (auto) keeps its pad B
    r.m.SetPlayerDevice(0, "C");
    CHECK(r.m.GetPlayerDevice(0) == "C");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 2);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    // assigned but absent: no fallback to someone else's pad
    r.m.SetPlayerDevice(0, "GONE");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), -1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    const int fire = r.H("fire");
    r.s.pad[0].button[kPadBtnA] = true;                                 // A is nobody's pad now
    r.F();
    CHECK(!r.m.IsDown(fire, 0) && !r.m.IsDown(fire, 1));
    r.s.pad[0].button[kPadBtnA] = false;
    r.s.pad[1].button[kPadBtnA] = true;
    r.F();
    CHECK(!r.m.IsDown(fire, 0));
    CHECK(r.m.IsDown(fire, 1));
    r.s.pad[1].button[kPadBtnA] = false;
    r.F();
    // the device shows up: player 0 gets it
    ConnectPad(r.s, 5, "GONE");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 5);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    // both assigned
    r.m.SetPlayerDevice(0, "B");
    r.m.SetPlayerDevice(1, "A");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
    // clearing the assignment goes back to auto, and auto keeps the pads they had
    r.m.SetPlayerDevice(0, "");
    r.m.SetPlayerDevice(1, "");
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
    // auto fill order after a disconnect
    DisconnectPad(r.s, 0);
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 2);
    DisconnectPad(r.s, 1);
    DisconnectPad(r.s, 2);
    DisconnectPad(r.s, 5);
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), -1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), -1);
    // bad arguments
    r.m.SetPlayerDevice(7, "x");
    CHECK(r.m.GetPlayerDevice(7).empty());
    CHECK(r.m.GetPlayerDevice(-1).empty());
    CHECK_EQ(r.m.GetPlayerPadSlot(-1), -1);
    CHECK_EQ(r.m.GetPlayerPadSlot(2), -1);                              // only 2 players
}

static void test_reenumeration()
{
    Rig r(2);
    ConnectPad(r.s, 0, "A");
    ConnectPad(r.s, 1, "B");
    r.m.SetPlayerDevice(0, "A");
    r.m.SetPlayerDevice(1, "B");
    r.F();
    const int fire = r.H("fire");
    r.s.pad[0].button[kPadBtnA] = true;                                 // player 0 holds A on pad A
    r.F();
    CHECK(r.m.IsDown(fire, 0));
    // the driver re-enumerates: the same devices in swapped slots
    std::swap(r.s.pad[0], r.s.pad[1]);
    r.F();
    CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
    CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
    CHECK(r.m.IsDown(fire, 0));                                         // still held, no new edge
    CHECK(!r.m.WasPressed(fire, 0));
    CHECK(!r.m.WasReleased(fire, 0));
    CHECK(!r.m.IsDown(fire, 1));
    r.F();
    CHECK(r.m.IsDown(fire, 0) && !r.m.IsDown(fire, 1));
    r.s.pad[1].button[kPadBtnA] = false;
    r.F();
    CHECK(r.m.WasReleased(fire, 0));
    // player 1 now presses on its pad (slot 0)
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown(fire, 1) && r.m.WasPressed(fire, 1) && !r.m.IsDown(fire, 0));
}

static void test_any_pad()
{
    Rig r(2);
    ConnectPad(r.s, 0, "A");
    ConnectPad(r.s, 2, "C");
    r.F();
    const int acc = r.H("ui_accept");
    r.s.pad[2].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown(acc) && r.m.WasPressed(acc));
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown(acc) && !r.m.WasPressed(acc));
    r.s.pad[2].button[kPadBtnA] = false;
    r.F();
    CHECK(r.m.IsDown(acc));
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();
    CHECK(r.m.WasReleased(acc));
    // analog: the strongest pad wins
    const int down = r.H("ui_down");
    r.s.pad[0].axis[0][1] = 0.6f;
    r.s.pad[2].axis[0][1] = 0.9f;
    r.F();
    CHECK(r.m.IsDown(down));
    CHECK(Near(r.m.GetValue(down), 0.9f, 0.05f));
    r.s.pad[2].axis[0][1] = 0.0f;
    r.s.pad[0].axis[0][1] = 0.0f;
    r.F();
    // a non-gamepad device is never read through a standard element
    ConnectPad(r.s, 3, "RAW", false, false);
    r.s.pad[3].numButtons = 8;
    r.F();
    r.s.pad[3].button[0] = true;
    r.F();
    CHECK(!r.m.IsDown(acc));
    // joy*: any device for raw elements
    r.m.AddAction("rawfire", "game", "Raw", false);
    InputBinding b; b.source = InputSource::JoyButton; b.code = 0; b.pad = kPadAny;
    r.m.AddBinding("rawfire", 0, b);
    r.F();
    CHECK(r.m.IsDown("rawfire"));
}

static void test_hotplug_edges()
{
    Rig r(2);
    const int fire = r.H("fire");
    const int acc = r.H("ui_accept");
    // a pad that connects with a button held
    ConnectPad(r.s, 0, "A");
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(!r.m.IsDown(fire) && !r.m.WasPressed(fire));
    CHECK(!r.m.IsDown(acc) && !r.m.WasPressed(acc));
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown(fire) && r.m.WasPressed(fire));
    CHECK(r.m.IsDown(acc) && r.m.WasPressed(acc));
    // disconnect while held: released, never pressed
    DisconnectPad(r.s, 0);
    r.F();
    CHECK(!r.m.IsDown(fire) && r.m.WasReleased(fire) && !r.m.WasPressed(fire));
    CHECK(r.m.WasReleased(acc));
    // reconnect still holding: ignored
    ConnectPad(r.s, 0, "A");
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(!r.m.IsDown(fire) && !r.m.WasPressed(fire));
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();
    // an analog stick held on connect
    DisconnectPad(r.s, 0);
    r.F();
    ConnectPad(r.s, 0, "A");
    r.s.pad[0].axis[0][0] = 0.9f;
    r.F();
    CHECK(!r.m.IsDown(r.H("move_right")));
    r.s.pad[0].axis[0][0] = 0.0f;
    r.F();
    r.s.pad[0].axis[0][0] = 0.9f;
    r.F();
    CHECK(r.m.IsDown(r.H("move_right")));
    // a different controller takes the slot while a button is held
    r.s.pad[0].axis[0][0] = 0.0f;
    r.s.pad[0].button[kPadBtnB] = true;
    r.F();
    CHECK(r.m.IsDown(r.H("jump")));
    r.s.pad[0].id = "OTHER";
    r.F();
    CHECK(!r.m.IsDown(r.H("jump")));
    r.s.pad[0].button[kPadBtnB] = false;
    r.F();
    r.s.pad[0].button[kPadBtnB] = true;
    r.F();
    CHECK(r.m.IsDown(r.H("jump")));
    // switching a player to another physical pad is quiet too
    Rig q(1);
    ConnectPad(q.s, 0, "A");
    ConnectPad(q.s, 1, "B");
    q.F();
    q.s.pad[1].button[kPadBtnA] = true;                                  // B holds A
    q.F();
    CHECK(!q.m.IsDown(q.H("fire")));
    q.m.SetPlayerDevice(0, "B");
    q.F();
    CHECK(!q.m.IsDown(q.H("fire")) && !q.m.WasPressed(q.H("fire")));    // held when switched: ignored
    q.s.pad[1].button[kPadBtnA] = false;
    q.F();
    q.s.pad[1].button[kPadBtnA] = true;
    q.F();
    CHECK(q.m.IsDown(q.H("fire")));
}

// ---------------------------------------------------------------------------
// Capture
// ---------------------------------------------------------------------------
static void test_capture_keyboard()
{
    Rig r;
    const int fire = r.H("fire");
    CHECK(!r.m.IsCapturing());
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::None);
    // the Enter that started the capture is still down
    r.Key("enter", true);
    CHECK(r.m.StartCapture(fire, 0, 0));
    CHECK(r.m.IsCapturing());
    r.F();
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("enter", false);
    r.F();                                                              // arms
    CHECK(r.m.IsCapturing());
    r.Key("q", true);
    r.F();
    CHECK(!r.m.IsCapturing());
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetCaptureResult().binding == KeyB("q"));
    CHECK_EQ(r.m.GetCaptureResult().action, fire);
    CHECK_EQ(r.m.GetCaptureResult().slot, 0);
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("q"));
    CHECK_EQ((int)r.m.GetBindings(fire, 0).size(), 3);
    CHECK(!r.m.IsDown(fire));                                           // q is still held: ignored
    r.F();
    CHECK(!r.m.IsDown(fire));
    r.Key("q", false);
    r.F();
    r.Key("q", true);
    r.F();
    CHECK(r.m.IsDown(fire) && r.m.WasPressed(fire));
    r.Key("q", false);
    r.F();

    // a modifier held with a key is captured with it
    CHECK(r.m.StartCapture("fire", 0, 1));
    r.F();
    r.Key("lctrl", true);
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("x", true);
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetBindings(fire, 0)[1] == KeyB("x", kModCtrl));
    r.Key("x", false);
    r.Key("lctrl", false);
    r.F();

    // several modifiers
    CHECK(r.m.StartCapture(fire, 0, 1));
    r.F();
    r.Key("rshift", true);
    r.Key("lalt", true);
    r.F();
    r.Key("f5", true);
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[1] == KeyB("f5", kModShift | kModAlt));
    r.Key("rshift", false); r.Key("lalt", false); r.Key("f5", false);
    r.F();

    // a lone modifier is captured when released
    CHECK(r.m.StartCapture(fire, 0, 2));
    r.F();
    r.Key("lshift", true);
    r.F();
    CHECK(r.m.IsCapturing());
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("lshift", false);
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetBindings(fire, 0)[2] == KeyB("lshift"));
    r.F();

    // two modifiers: the last one pressed is the one captured
    CHECK(r.m.StartCapture(fire, 0, 2));
    r.F();
    r.Key("lshift", true);
    r.F();
    r.Key("lctrl", true);
    r.F();
    r.Key("lshift", false);
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("lctrl", false);
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[2] == KeyB("lctrl"));

    // a slot past the end fills the gap with unbound slots
    r.m.ClearBindings(fire, 0);
    CHECK(r.m.StartCapture(fire, 0, 3));
    r.F();
    r.Key("m", true);
    r.F();
    CHECK_EQ((int)r.m.GetBindings(fire, 0).size(), 4);
    CHECK(r.m.GetBindings(fire, 0)[0].source == InputSource::None);
    CHECK(r.m.GetBindings(fire, 0)[3] == KeyB("m"));
}

static void test_capture_cancel_timeout()
{
    Rig r;
    const int fire = r.H("fire");
    // cancel key (Escape)
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.Key("esc", true);
    r.F();
    CHECK(!r.m.IsCapturing());
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Cancelled);
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("space"));               // unchanged
    r.Key("esc", false);
    r.F();
    // Escape held when the capture starts is not a cancel
    r.Key("esc", true);
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("esc", false);
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("esc", true);                                                 // a fresh press cancels
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Cancelled);
    r.Key("esc", false);
    r.F();
    // a different cancel key; Escape then becomes a bindable key
    r.m.SetCaptureCancelKey(K("f1"));
    CHECK_EQ(r.m.GetCaptureCancelKey(), K("f1"));
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.Key("esc", true);
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("esc"));
    r.Key("esc", false);
    r.F();
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.Key("f1", true);
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Cancelled);
    r.Key("f1", false);
    r.F();
    r.m.SetCaptureCancelKey(K("esc"));

    // CancelCapture()
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.m.CancelCapture();
    CHECK(!r.m.IsCapturing());
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Cancelled);
    r.m.CancelCapture();                                                // harmless when idle
    r.m.ClearCaptureResult();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::None);

    // timeout
    const InputBinding keep = r.m.GetBindings(fire, 0)[0];
    r.m.StartCapture(fire, 0, 0, kCaptureAll, 1.0f);
    CHECK(Near(r.m.GetCaptureTimeLeft(), 1.0f));
    r.F(0.25f);                                                         // one frame is limited to 0.25 s
    CHECK(Near(r.m.GetCaptureTimeLeft(), 0.75f, 0.001f));
    r.F(0.25f);
    CHECK(r.m.IsCapturing());
    CHECK(Near(r.m.GetCaptureTimeLeft(), 0.5f, 0.001f));
    r.F(0.25f);
    CHECK(r.m.IsCapturing());
    r.F(0.25f);
    CHECK(!r.m.IsCapturing());
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::TimedOut);
    CHECK(r.m.GetBindings(fire, 0)[0] == keep);
    CHECK(Near(r.m.GetCaptureTimeLeft(), 0.0f));
    // default is 5 seconds
    r.m.StartCapture(fire, 0, 0);
    CHECK(Near(r.m.GetCaptureTimeLeft(), 5.0f));
    for (int i = 0; i < 19; ++i) r.F(0.25f);
    CHECK(r.m.IsCapturing());
    r.F(0.25f);
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::TimedOut);
    // no timeout when asked for none
    r.m.StartCapture(fire, 0, 0, kCaptureAll, 0.0f);
    for (int i = 0; i < 200; ++i) r.F(0.25f);
    CHECK(r.m.IsCapturing());
    r.m.CancelCapture();

    // invalid requests
    CHECK(!r.m.StartCapture(-1, 0, 0));
    CHECK(!r.m.StartCapture(fire, 0, -1));
    CHECK(!r.m.StartCapture(fire, 0, InputMapper::kMaxBindings));
    CHECK(!r.m.StartCapture(fire, 5, 0));
    CHECK(!r.m.StartCapture(fire, 0, 0, 0));
    CHECK(!r.m.StartCapture("nonexistent", 0, 0));
    CHECK(!r.m.IsCapturing());
}

static void test_capture_gates_actions()
{
    Rig r;
    const int fire = r.H("fire");
    r.Key("space", true);
    r.F();
    CHECK(r.m.IsDown(fire));
    r.m.StartCapture(r.H("jump"), 0, 0);
    r.F();
    CHECK(!r.m.IsDown(fire) && r.m.WasReleased(fire));                  // all actions read up
    r.Key("esc", true);
    r.F();                                                               // cancel
    CHECK(!r.m.IsCapturing());
    CHECK(!r.m.IsDown(r.H("ui_back")));                                  // the frame the capture ends is gated too
    r.Key("esc", false);
    r.F();
    r.F();
    CHECK(!r.m.IsDown(fire));                                            // space is still held: ignored
    r.Key("space", false);
    r.F();
    r.Key("space", true);
    r.F();
    CHECK(r.m.WasPressed(fire));
}

static void test_capture_pads()
{
    Rig r(2);
    ConnectPad(r.s, 0, "A");
    ConnectPad(r.s, 1, "B");
    r.F();
    const int fire = r.H("fire");
    // A is held when the capture starts
    r.s.pad[0].button[kPadBtnA] = true;
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].button[kPadBtnA] = false;
    r.F();
    CHECK(r.m.IsCapturing());
    // the other player's pad is refused
    r.s.pad[1].button[kPadBtnB] = true;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[1].button[kPadBtnB] = false;
    r.F();
    r.s.pad[0].button[kPadBtnX] = true;
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetCaptureResult().binding == PadBtn(kPadBtnX, kPadOwn));
    CHECK(r.m.GetBindings(fire, 0)[0] == PadBtn(kPadBtnX));
    CHECK(!r.m.IsDown(fire, 0));                                        // held: ignored
    r.s.pad[0].button[kPadBtnX] = false;
    r.F();

    // player 2 captures from its own pad only
    r.m.StartCapture(fire, 1, 0);
    r.F();
    r.s.pad[0].button[kPadBtnY] = true;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].button[kPadBtnY] = false;
    r.F();
    r.s.pad[1].button[kPadBtnY] = true;
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetBindings(fire, 1)[0] == PadBtn(kPadBtnY));
    r.s.pad[1].button[kPadBtnY] = false;
    r.F();

    // a non-per-player action takes any pad and stores "any pad"
    r.m.StartCapture(r.H("ui_accept"), 0, 0);
    r.F();
    r.s.pad[1].button[kPadBtnRB] = true;
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    CHECK(r.m.GetBindings(r.H("ui_accept"), 0)[0] == PadBtn(kPadBtnRB, kPadAny));
    r.s.pad[1].button[kPadBtnRB] = false;
    r.F();

    // axes: 0.5 is not enough, 0.65 is
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.pad[0].axis[0][0] = 0.5f;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].axis[0][0] = 0.65f;
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == PadAx(kPadAxisLeftX, 1));
    r.s.pad[0].axis[0][0] = 0.0f;
    r.F();
    // an axis held at the start must come back below 0.3 first
    r.s.pad[0].axis[1][1] = -0.9f;
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.pad[0].axis[1][1] = -0.5f;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].axis[1][1] = 0.2f;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].axis[1][1] = -0.7f;
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == PadAx(kPadAxisRightY, -1));
    r.s.pad[0].axis[1][1] = 0.0f;
    r.F();
    // a held axis also holds off a key capture
    r.s.pad[0].axis[0][1] = 0.8f;
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.Key("k", true);
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("k", false);
    r.s.pad[0].axis[0][1] = 0.0f;
    r.F();
    r.Key("k", true);
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("k"));
    r.Key("k", false);
    r.F();

    // triggers and the d-pad capture as standard buttons
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.pad[0].trigger[0] = 0.9f;
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == PadBtn(kPadBtnLT));
    r.s.pad[0].trigger[0] = 0.0f;
    r.F();
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.pad[0].dpadX = -1;
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == PadBtn(kPadBtnDpadLeft));
    r.s.pad[0].dpadX = 0;
    r.F();

    // not selected by flags
    r.m.StartCapture(fire, 0, 0, kCaptureKeyboard);
    r.F();
    r.s.pad[0].button[kPadBtnA] = true;
    r.s.mouseButton[0] = true;
    r.F();
    CHECK(r.m.IsCapturing());
    r.s.pad[0].button[kPadBtnA] = false;
    r.s.mouseButton[0] = false;
    r.Key("h", true);
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("h"));
    r.Key("h", false);
    r.F();
    r.m.StartCapture(fire, 0, 0, kCapturePad);
    r.F();
    r.Key("h", true);
    r.F();
    CHECK(r.m.IsCapturing());
    r.Key("h", false);
    r.F();
    r.s.pad[0].button[kPadBtnB] = true;
    r.F();
    CHECK(r.m.GetBindings(fire, 0)[0] == PadBtn(kPadBtnB));
    r.s.pad[0].button[kPadBtnB] = false;
    r.F();
}

static void test_capture_raw_and_mouse()
{
    Rig r(1);
    const int fire = r.H("fire");
    ConnectPad(r.s, 0, "RAW", false, false);
    InputPadState& p = r.s.pad[0];
    p.numButtons = 8;
    p.numSticks = 1;
    p.numAxes[0] = 3;
    p.axis[0][2] = -1.0f;                                                // a throttle resting at its end
    r.F();
    r.m.StartCapture(fire, 0, 0);
    r.F();                                                               // baseline and arm (the throttle does not block)
    p.axis[0][2] = -0.9f;
    r.F();
    CHECK(r.m.IsCapturing());
    p.axis[0][2] = 0.0f;
    r.F();
    CHECK(r.m.GetCaptureResult().status == InputCaptureStatus::Captured);
    InputBinding want; want.source = InputSource::JoyAxis; want.stick = 0; want.axis = 2; want.direction = 1;
    CHECK(r.m.GetCaptureResult().binding == want);
    p.axis[0][2] = -1.0f;
    r.F();
    // raw button
    r.m.StartCapture(fire, 0, 0);
    r.F();
    p.button[3] = true;
    r.F();
    InputBinding wantB; wantB.source = InputSource::JoyButton; wantB.code = 3;
    CHECK(r.m.GetBindings(fire, 0)[0] == wantB);
    p.button[3] = false;
    r.F();
    // the captured raw binding works
    p.button[3] = true;
    r.F();
    CHECK(r.m.IsDown(fire));
    p.button[3] = false;
    r.F();

    // mouse
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.mouseButton[1] = true;
    r.F();
    InputBinding wantM; wantM.source = InputSource::MouseButton; wantM.code = 1;
    CHECK(r.m.GetBindings(fire, 0)[0] == wantM);
    r.s.mouseButton[1] = false;
    r.F();
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.s.wheelDelta = -120;
    r.F();
    InputBinding wantW; wantW.source = InputSource::MouseWheel; wantW.direction = -1;
    CHECK(r.m.GetBindings(fire, 0)[0] == wantW);
    r.s.wheelDelta = 0;
    r.F();
    // a mouse button held at the start is not captured
    r.s.mouseButton[2] = true;
    r.m.StartCapture(fire, 0, 0);
    r.F();
    r.F();
    CHECK(r.m.IsCapturing());
    r.m.CancelCapture();
}

static void test_conflicts()
{
    Rig r(2);
    const int fire = r.H("fire"), jump = r.H("jump"), up = r.H("move_up");
    // key z is Jump's; asking for it on Fire reports Jump
    std::vector<InputConflict> c = r.m.FindConflicts(fire, 0, KeyB("z"));
    CHECK_EQ((int)c.size(), 1);
    CHECK(c.size() == 1 && c[0].action == jump && c[0].player == 0 && c[0].slot == 0);
    // not itself
    c = r.m.FindConflicts(fire, 0, KeyB("space"));
    CHECK(c.empty());
    // keys conflict across players
    c = r.m.FindConflicts(fire, 1, KeyB("z"));
    CHECK_EQ((int)c.size(), 1);
    c = r.m.FindConflicts(r.H("move_down"), 1, KeyB("up"));
    CHECK(c.size() == 1 && c[0].action == up && c[0].player == 0);     // ui_up is another context
    // a different context never conflicts
    c = r.m.FindConflicts(r.H("ui_accept"), 0, KeyB("space"));
    CHECK(c.empty());
    c = r.m.FindConflicts(fire, 0, KeyB("enter"));
    CHECK(c.empty());
    // pad bindings conflict within a player only
    c = r.m.FindConflicts(jump, 0, PadBtn(kPadBtnA));
    CHECK(c.size() == 1 && c[0].action == fire && c[0].player == 0);
    c = r.m.FindConflicts(jump, 1, PadBtn(kPadBtnA));
    CHECK(c.size() == 1 && c[0].action == fire && c[0].player == 1);
    // an explicit or any pad is a different binding
    c = r.m.FindConflicts(jump, 0, PadBtn(kPadBtnA, kPadAny));
    CHECK(c.empty());
    // dead zone is not part of the identity, direction is
    c = r.m.FindConflicts(jump, 0, PadAx(kPadAxisLeftX, -1, 0.5f));
    CHECK(c.size() == 1 && c[0].action == r.H("move_left"));
    c = r.m.FindConflicts(jump, 0, PadAx(kPadAxisLeftX, 1, 0.5f));
    CHECK(c.size() == 1 && c[0].action == r.H("move_right"));
    c = r.m.FindConflicts(jump, 0, PadAx(kPadAxisLeftX, 0));
    CHECK(c.empty());
    // modifiers distinguish
    c = r.m.FindConflicts(r.H("pause"), 0, KeyB("tab"));
    CHECK(c.empty());                                                    // ui_next is another context
    c = r.m.FindConflicts(r.H("ui_clear"), 0, KeyB("tab", kModShift));
    CHECK(c.size() == 1 && c[0].action == r.H("ui_prev"));
    c = r.m.FindConflicts(r.H("ui_clear"), 0, KeyB("tab", kModCtrl));
    CHECK(c.empty());
    // empty binding and bad handles
    c = r.m.FindConflicts(fire, 0, InputBinding());
    CHECK(c.empty());
    CHECK(r.m.FindConflicts(-1, 0, KeyB("z")).empty());
    CHECK(r.m.FindConflicts(fire, 9, KeyB("z")).empty());
    // two slots of one other action
    r.m.AddBinding(jump, 0, KeyB("x"));
    r.m.AddBinding(r.H("pause"), 0, KeyB("x"));
    c = r.m.FindConflicts(fire, 0, KeyB("x"));
    CHECK_EQ((int)c.size(), 2);
}

// ---------------------------------------------------------------------------
// Defaults and editing
// ---------------------------------------------------------------------------
static void test_defaults_and_editing()
{
    Rig r(2);
    const int fire = r.H("fire");
    CHECK(r.m.IsActionAtDefault(fire, 0));
    CHECK(r.m.SetBinding(fire, 0, 0, KeyB("q")));
    CHECK(!r.m.IsActionAtDefault(fire, 0));
    CHECK(r.m.IsActionAtDefault(fire, 1));                               // players are independent
    CHECK(r.m.IsActionAtDefault("fire", 1));
    CHECK(!r.m.IsActionAtDefault("fire", 0));
    CHECK(r.m.ResetActionToDefaults(fire, 0));
    CHECK(r.m.IsActionAtDefault(fire, 0));
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("space"));

    r.m.SetBinding("fire", 0, 1, KeyB("e"));
    r.m.SetBinding("fire", 1, 0, KeyB("r"));
    r.m.SetBinding("jump", 0, 0, KeyB("t"));
    r.m.ClearBindings("pause", 0);
    CHECK_EQ((int)r.m.GetBindings(r.H("pause"), 0).size(), 0);
    r.m.ResetToDefaults();
    CHECK(r.m.IsActionAtDefault(fire, 0) && r.m.IsActionAtDefault(fire, 1));
    CHECK(r.m.IsActionAtDefault(r.H("jump"), 0) && r.m.IsActionAtDefault(r.H("pause"), 0));
    CHECK_EQ((int)r.m.GetBindings(r.H("pause"), 0).size(), 2);

    // gaps, trailing none, removal
    CHECK(r.m.ClearBindings(fire, 0));
    CHECK(r.m.SetBinding(fire, 0, 2, KeyB("a")));
    CHECK_EQ((int)r.m.GetBindings(fire, 0).size(), 3);
    CHECK(r.m.GetBindings(fire, 0)[1].source == InputSource::None);
    CHECK(r.m.SetBinding(fire, 0, 2, InputBinding()));                    // unbinding the last slot trims
    CHECK_EQ((int)r.m.GetBindings(fire, 0).size(), 0);
    r.m.AddBinding(fire, 0, KeyB("a"));
    r.m.AddBinding(fire, 0, KeyB("b"));
    r.m.AddBinding(fire, 0, KeyB("c"));
    CHECK(r.m.RemoveBinding(fire, 0, 0));
    CHECK_EQ((int)r.m.GetBindings(fire, 0).size(), 2);
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("b"));
    CHECK(!r.m.RemoveBinding(fire, 0, 5));
    CHECK(!r.m.RemoveBinding(fire, 0, -1));
    CHECK(r.m.RemoveBinding("fire", 0, 1));
    CHECK(r.m.AddBinding("fire", 0, KeyB("z")));
    CHECK(!r.m.AddBinding("nonexistent", 0, KeyB("z")));
    // the limit
    r.m.ClearBindings(fire, 0);
    for (int i = 0; i < InputMapper::kMaxBindings; ++i) CHECK(r.m.AddBinding(fire, 0, KeyB("a")));
    CHECK(!r.m.AddBinding(fire, 0, KeyB("a")));
    CHECK(!r.m.SetBinding(fire, 0, InputMapper::kMaxBindings, KeyB("a")));
    CHECK(!r.m.SetBinding(fire, 0, -1, KeyB("a")));
    CHECK(!r.m.SetBinding(fire, 5, 0, KeyB("a")));
    CHECK(!r.m.SetBinding(-1, 0, 0, KeyB("a")));
    CHECK(!r.m.ClearBindings(99, 0));
    CHECK(!r.m.ResetActionToDefaults(99, 0));
    CHECK(r.m.IsActionAtDefault(99, 0));
    // programmatic defaults
    CHECK(r.m.SetActionDefaults(fire, "key:f,pad:y"));
    CHECK(r.m.GetBindings(fire, 0)[0] == KeyB("f"));
    CHECK_EQ((int)r.m.GetBindings(fire, 1).size(), 1);
    CHECK(!r.m.SetActionDefaults(fire, "bogus"));
    CHECK(!r.m.SetActionDefaults(-1, "key:a"));

    // an edited binding is live immediately
    Rig q(1);
    q.m.SetBinding("fire", 0, 0, KeyB("q"));
    q.Key("q", true);
    q.F();
    CHECK(q.m.IsDown("fire"));
    q.Key("q", false);
    q.F();
    q.Key("space", true);
    q.F();
    CHECK(!q.m.IsDown("fire"));                                          // replaced
}

static void test_config_copy()
{
    Rig a(2), b(2);
    CHECK(a.m.ConfigEquals(b.m));
    a.m.SetBinding("fire", 0, 0, KeyB("q"));
    CHECK(!a.m.ConfigEquals(b.m));
    b.m.CopyConfigFrom(a.m);
    CHECK(a.m.ConfigEquals(b.m));
    CHECK(b.m.GetBindings(b.H("fire"), 0)[0] == KeyB("q"));
    a.m.SetPlayerDeadzone(1, 0.4f);
    CHECK(!a.m.ConfigEquals(b.m));
    b.m.CopyConfigFrom(a.m);
    CHECK(Near(b.m.GetPlayerDeadzone(1), 0.4f));
    a.m.SetPlayerDevice(0, "X");
    CHECK(!a.m.ConfigEquals(b.m));
    b.m.CopyConfigFrom(a.m);
    CHECK(b.m.GetPlayerDevice(0) == "X");
    a.m.SetThresholds(0.6f, 0.4f);
    CHECK(!a.m.ConfigEquals(b.m));
    b.m.CopyConfigFrom(a.m);
    CHECK(Near(b.m.GetPressThreshold(), 0.6f));
    // runtime state is not copied
    a.Key("space", true);
    a.F();
    b.m.CopyConfigFrom(a.m);
    CHECK(!b.m.IsDown("fire"));
    // a mapper with extra actions
    b.m.AddAction("extra", "game", "Extra", false);
    CHECK(a.m.ConfigEquals(b.m));                                         // a has everything b needs for its own... one way
    CHECK(!b.m.ConfigEquals(a.m));
}

// ---------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------
static void test_serialize_layout()
{
    Rig r(2);
    KV kv = ToMap(r.m);
    CHECK(kv["version"] == "1");
    CHECK(kv["press_threshold"] == "0.50");
    CHECK(kv["release_threshold"] == "0.35");
    CHECK(kv["player_1_device"] == "auto");
    CHECK(kv["player_2_device"] == "auto");
    CHECK(kv["player_1_deadzone"] == "0.20");
    CHECK(kv.count("player_3_device") == 0);                              // only the players in use
    CHECK(kv["fire"] == "key:space,mouse:left,pad:a");
    CHECK(kv["fire.p2"] == "pad:a");
    CHECK(kv["ui_accept"] == "key:enter,pad*:a");
    CHECK(kv.count("ui_accept.p2") == 0);                                 // not per player
    CHECK(kv["move_left"] == "key:left,key:a,pad:leftx-,pad:dpadleft");
    CHECK(kv["move_left.p2"] == "pad:leftx-,pad:dpadleft");
    CHECK(kv.count("fire.p3") == 0);
    r.m.ClearBindings("jump", 0);
    r.m.SetPlayerDevice(1, "XINPUT:1");
    kv = ToMap(r.m);
    CHECK(kv["jump"] == "none");
    CHECK(kv["player_2_device"] == "XINPUT:1");
    // keys are saved by name, never by number
    r.m.SetBinding("pause", 0, 0, KeyB("f9"));
    kv = ToMap(r.m);
    CHECK(kv["pause"] == "key:f9,pad:start");
    // every value is parseable
    for (auto& p : kv)
        if (p.first != "version" && p.first.compare(0, 7, "player_") != 0 && p.first.find("threshold") == std::string::npos)
        {
            std::vector<InputBinding> v;
            int bad = 0;
            InputBindingListFromText(p.second, v, &bad);
            CHECK_EQ(bad, 0);
        }
}

static void test_serialize_roundtrip_and_merge()
{
    Rig a(2);
    a.m.SetBinding("fire", 0, 0, KeyB("q", kModCtrl));
    a.m.SetBinding("fire", 1, 0, PadBtn(kPadBtnLB));
    a.m.SetBinding("move_left", 1, 2, PadAx(kPadAxisRightX, -1, 0.35f, true));
    a.m.SetPlayerDeadzone(0, 0.3f);
    a.m.SetPlayerDevice(1, "DI:{abc}");
    a.m.SetThresholds(0.6f, 0.4f);
    KV kv = ToMap(a.m);

    Rig b(2);
    int n = b.m.Deserialize(Lookup(kv));
    CHECK(n > 0);
    CHECK(b.m.GetLoadReport().badTokens == 0);
    CHECK(!b.m.GetLoadReport().legacy);
    CHECK(a.m.ConfigEquals(b.m));
    CHECK(b.m.ConfigEquals(a.m));
    CHECK(b.m.GetBindings(b.H("fire"), 0)[0] == KeyB("q", kModCtrl));
    CHECK(b.m.GetPlayerDevice(1) == "DI:{abc}");
    CHECK(Near(b.m.GetPlayerDeadzone(0), 0.3f));
    CHECK(Near(b.m.GetPressThreshold(), 0.6f));

    // merge: a registered action missing from the file keeps its defaults
    Rig c(2);
    c.m.SetBinding("jump", 0, 0, KeyB("t"));                              // programmatic edit
    KV partial;
    partial["fire"] = "key:x";
    int applied = c.m.Deserialize(Lookup(partial));
    CHECK_EQ(applied, 1);
    CHECK(c.m.GetBindings(c.H("fire"), 0).size() == 1);
    CHECK(c.m.GetBindings(c.H("fire"), 0)[0] == KeyB("x"));
    CHECK(c.m.GetBindings(c.H("jump"), 0)[0] == KeyB("t"));               // untouched
    CHECK(c.m.IsActionAtDefault(c.H("pause"), 0));
    CHECK(c.m.GetBindings(c.H("fire"), 1)[0] == PadBtn(kPadBtnA));       // player 2 not in the file: default
    CHECK_EQ(c.m.GetLoadReport().actionsLoaded, 1);

    // a new game version adds an action the old file does not know
    Rig d(2);
    KV old = ToMap(d.m);
    old.erase("pause");
    old.erase("pause.p2");
    Rig e(2);
    e.m.Deserialize(Lookup(old));
    CHECK_EQ((int)e.m.GetBindings(e.H("pause"), 0).size(), 2);
    CHECK(e.m.IsActionAtDefault(e.H("pause"), 1));

    // deliberate unbind: empty and "none"
    Rig f(2);
    KV unb;
    unb["fire"] = "";
    unb["jump"] = "none";
    unb["pause"] = "  NONE ";
    unb["fire.p2"] = "none";
    f.m.Deserialize(Lookup(unb));
    CHECK(f.m.GetBindings(f.H("fire"), 0).empty());
    CHECK(f.m.GetBindings(f.H("jump"), 0).empty());
    CHECK(f.m.GetBindings(f.H("pause"), 0).empty());
    CHECK(f.m.GetBindings(f.H("fire"), 1).empty());
    CHECK(!f.m.IsActionAtDefault(f.H("fire"), 0));
    f.Key("space", true);
    f.F();
    CHECK(!f.m.IsDown("fire"));

    // keys for unknown actions are ignored
    Rig g(2);
    KV unk;
    unk["whatever"] = "key:a";
    unk["fire.p9"] = "key:a";
    unk["ui_accept.p2"] = "key:a";                                         // not per player
    unk["version"] = "1";
    CHECK_EQ(g.m.Deserialize(Lookup(unk)), 0);
    CHECK(g.m.IsActionAtDefault(g.H("fire"), 0) && g.m.IsActionAtDefault(g.H("ui_accept"), 0));

    // bad tokens are skipped and counted
    Rig h(2);
    KV badKv;
    badKv["fire"] = "key:space,bogus,pad:a,key:nope";
    badKv["jump"] = "total garbage";
    badKv["pause"] = "key:p,pad:zz";
    CHECK_EQ(h.m.Deserialize(Lookup(badKv)), 2);
    CHECK_EQ(h.m.GetLoadReport().badTokens, 4);
    CHECK_EQ((int)h.m.GetBindings(h.H("fire"), 0).size(), 2);
    CHECK(h.m.IsActionAtDefault(h.H("jump"), 0));                          // all garbage: kept
    CHECK_EQ((int)h.m.GetBindings(h.H("pause"), 0).size(), 1);

    // devices, auto, thresholds, dead zones
    Rig i(2);
    i.m.SetPlayerDevice(0, "old");
    KV dv;
    dv["player_1_device"] = "auto";
    dv["player_2_device"] = "XINPUT:3";
    dv["player_2_deadzone"] = "0.45";
    dv["player_3_device"] = "ignored";
    dv["press_threshold"] = "0.55";
    dv["release_threshold"] = "0.25";
    i.m.Deserialize(Lookup(dv));
    CHECK(i.m.GetPlayerDevice(0).empty());
    CHECK(i.m.GetPlayerDevice(1) == "XINPUT:3");
    CHECK(i.m.GetPlayerDevice(2).empty());
    CHECK(Near(i.m.GetPlayerDeadzone(1), 0.45f));
    CHECK(Near(i.m.GetPressThreshold(), 0.55f) && Near(i.m.GetReleaseThreshold(), 0.25f));
    KV junk;
    junk["press_threshold"] = "abc";
    junk["player_1_deadzone"] = "x";
    i.m.Deserialize(Lookup(junk));
    CHECK(Near(i.m.GetPressThreshold(), 0.55f));
    CHECK(Near(i.m.GetPlayerDeadzone(0), 0.2f));
    CHECK_EQ(i.m.Deserialize(InputLookupFn()), 0);
    // a mapper with more players than the file keeps the extra players' defaults
    Rig j(4);
    KV two = ToMap(a.m);
    j.m.Deserialize(Lookup(two));
    CHECK(j.m.IsActionAtDefault(j.H("fire"), 2) && j.m.IsActionAtDefault(j.H("fire"), 3));
}

static void test_legacy_import()
{
    std::map<std::pair<std::string, std::string>, std::string> ini;
    auto lookup = [&ini](const std::string& sec, const std::string& key, std::string& v) {
        auto it = ini.find({ sec, key });
        if (it == ini.end()) return false;
        v = it->second;
        return true;
    };
    ini[{ "input", "action_count" }] = "6";
    ini[{ "input", "max_players" }] = "4";
    ini[{ "input", "player_0_deadzone" }] = "0.3500";
    ini[{ "input", "action_0" }] = "fire";
    ini[{ "input", "action_1" }] = "ui_up";
    ini[{ "input", "action_2" }] = "move_left";
    ini[{ "input", "action_3" }] = "removed_action";
    ini[{ "input", "action_4" }] = "ui_accept";
    ini[{ "input", "action_5" }] = "pause";
    ini[{ "input.fire", "binding_count" }] = "4";
    ini[{ "input.fire", "binding_0" }] = "KeyboardKey,0,0,0,32,0,0.0000,0";           // space
    ini[{ "input.fire", "binding_1" }] = "MouseButton,0,0,0,1,0,0.0000,0";           // right button
    ini[{ "input.fire", "binding_2" }] = "JoyButton,0,0,0,0,0,0.0000,0";             // A
    ini[{ "input.fire", "binding_3" }] = "KeyboardKey,0,0";                           // too short
    ini[{ "input.ui_up", "binding_count" }] = "3";
    ini[{ "input.ui_up", "binding_0" }] = "KeyboardKey,0,0,0,38,0,0.0000,0";
    ini[{ "input.ui_up", "binding_1" }] = "JoyAxis,0,0,1,0,-1,0.3000,0";
    ini[{ "input.ui_up", "binding_2" }] = "JoyHat,0,0,0,4,0,0.0000,0";
    ini[{ "input.move_left", "binding_count" }] = "5";
    ini[{ "input.move_left", "binding_0" }] = "JoyAxis,0,1,0,0,-1,0.2000,0";          // right stick X, old default dead zone
    ini[{ "input.move_left", "binding_1" }] = "JoyAxis,0,2,1,0,1,0.2000,1";           // a third stick: raw
    ini[{ "input.move_left", "binding_2" }] = "JoyButton,0,0,0,20,0,0.0000,0";        // beyond the standard 16
    ini[{ "input.move_left", "binding_3" }] = "JoyHat,1,1,0,1,0,0.0000,0";            // device 2, hat on stick 1
    ini[{ "input.move_left", "binding_4" }] = "MouseWheel,0,0,0,0,1,0.0000,0";
    ini[{ "input.removed_action", "binding_count" }] = "1";
    ini[{ "input.removed_action", "binding_0" }] = "KeyboardKey,0,0,0,65,0,0.0000,0";
    ini[{ "input.ui_accept", "binding_count" }] = "0";                                 // deliberately unbound
    // pause: not in the files -> keeps its defaults

    Rig r(2);
    int n = r.m.ImportLegacy(lookup, "input");
    CHECK_EQ(n, 4);
    CHECK(r.m.GetLoadReport().legacy);
    CHECK_EQ(r.m.GetLoadReport().badTokens, 1);
    CHECK_EQ(r.m.GetLoadReport().actionsLoaded, 4);
    CHECK(Near(r.m.GetPlayerDeadzone(0), 0.35f));

    const std::vector<InputBinding>& fire = r.m.GetBindings(r.H("fire"), 0);
    CHECK_EQ((int)fire.size(), 3);
    CHECK(fire[0] == KeyB("space"));
    InputBinding mr; mr.source = InputSource::MouseButton; mr.code = 1;
    CHECK(fire[1] == mr);
    CHECK(fire[2] == PadBtn(kPadBtnA, kPadOwn));                         // device 0 on a per-player action

    const std::vector<InputBinding>& up = r.m.GetBindings(r.H("ui_up"), 0);
    CHECK_EQ((int)up.size(), 3);
    CHECK(up[0] == KeyB("up"));
    CHECK(SameB(up[1], PadAx(kPadAxisLeftY, -1, 0.30f, false, kPadAny)));  // any pad on a shared action
    CHECK(up[2] == PadBtn(kPadBtnDpadUp, kPadAny));

    const std::vector<InputBinding>& ml = r.m.GetBindings(r.H("move_left"), 0);
    CHECK_EQ((int)ml.size(), 5);
    CHECK(ml[0] == PadAx(kPadAxisRightX, -1, -1.0f, false, kPadOwn));    // 0.20 meant "player default"
    CHECK(ml[1].source == InputSource::JoyAxis && ml[1].stick == 2 && ml[1].axis == 1 &&
          ml[1].direction == 1 && ml[1].invert && ml[1].pad == kPadOwn);
    CHECK(ml[2].source == InputSource::JoyButton && ml[2].code == 20);
    CHECK(ml[3].source == InputSource::JoyHat && ml[3].stick == 1 && ml[3].code == 1 && ml[3].pad == 1);
    CHECK(ml[4].source == InputSource::MouseWheel && ml[4].direction == 1);

    CHECK(r.m.GetBindings(r.H("ui_accept"), 0).empty());
    CHECK(r.m.IsActionAtDefault(r.H("pause"), 0));
    CHECK(r.m.IsActionAtDefault(r.H("jump"), 0));
    CHECK(r.m.IsActionAtDefault(r.H("fire"), 1));                         // players >= 1 untouched

    // the imported bindings are usable
    ConnectPad(r.s, 0, "A");
    r.F();
    r.s.pad[0].button[kPadBtnA] = true;
    r.F();
    CHECK(r.m.IsDown("fire"));
    r.s.pad[0].button[kPadBtnA] = false;
    r.s.pad[0].dpadY = -1;
    r.F();
    CHECK(r.m.IsDown("ui_up"));

    // hat on stick 0: all four d-pad directions
    ini.clear();
    ini[{ "input", "action_count" }] = "1";
    ini[{ "input", "action_0" }] = "ui_up";
    ini[{ "input.ui_up", "binding_count" }] = "4";
    ini[{ "input.ui_up", "binding_0" }] = "JoyHat,0,0,0,1,0,0,0";
    ini[{ "input.ui_up", "binding_1" }] = "JoyHat,0,0,0,2,0,0,0";
    ini[{ "input.ui_up", "binding_2" }] = "JoyHat,0,0,0,3,0,0,0";
    ini[{ "input.ui_up", "binding_3" }] = "JoyHat,0,0,0,9,0,0,0";             // bad direction
    Rig r2(1);
    r2.m.ImportLegacy(lookup, "input");
    const std::vector<InputBinding>& hat = r2.m.GetBindings(r2.H("ui_up"), 0);
    CHECK_EQ((int)hat.size(), 3);
    CHECK(hat[0] == PadBtn(kPadBtnDpadLeft, kPadAny));
    CHECK(hat[1] == PadBtn(kPadBtnDpadDown, kPadAny));
    CHECK(hat[2] == PadBtn(kPadBtnDpadRight, kPadAny));
    CHECK_EQ(r2.m.GetLoadReport().badTokens, 1);
    // an empty file imports nothing
    ini.clear();
    CHECK_EQ(r2.m.ImportLegacy(lookup, "input"), 0);
    CHECK_EQ(r2.m.ImportLegacy(InputLegacyLookupFn(), "input"), 0);
    // unknown types and out-of-range codes are bad lines
    ini[{ "input", "action_count" }] = "1";
    ini[{ "input", "action_0" }] = "fire";
    ini[{ "input.fire", "binding_count" }] = "4";
    ini[{ "input.fire", "binding_0" }] = "Gesture,0,0,0,1,0,0,0";
    ini[{ "input.fire", "binding_1" }] = "KeyboardKey,0,0,0,999,0,0,0";
    ini[{ "input.fire", "binding_2" }] = "JoyButton,0,0,0,40,0,0,0";
    ini[{ "input.fire", "binding_3" }] = "KeyboardKey,x,0,0,65,0,0,0";
    Rig r3(1);
    r3.m.ImportLegacy(lookup, "input");
    CHECK_EQ(r3.m.GetLoadReport().badTokens, 4);
    CHECK(r3.m.GetBindings(r3.H("fire"), 0).empty());
}

// ---------------------------------------------------------------------------
// Settings menu
// ---------------------------------------------------------------------------
struct MenuRig
{
    InputMapper live;
    InputSnapshot s;
    InputSettingsMenu menu;
    int saves = 0;
    bool saveOk = true;
    explicit MenuRig(int players = 2, int slots = 2)
    {
        live.Initialize(players);
        bool ok = live.RegisterActions(kSpecs, kSpecCount);
        CHECK(ok);
        menu.Initialize(&live, slots, [this](const InputMapper&) { ++saves; return saveOk; });
    }
    void Tick(float dt = 0.016f)
    {
        live.Update(s, dt);
        menu.Update(dt);
    }
    void Key(const char* n, bool d) { s.key[K(n)] = d; }
    int H(const char* n) const { return live.FindAction(n); }
    int RowOf(InputMenuRowType t, const char* action = nullptr, int slot = -1, InputMenuCommand c = InputMenuCommand::None) const
    {
        const std::vector<InputMenuRow>& rows = menu.GetRows();
        const int h = action ? live.FindAction(action) : -1;
        for (int i = 0; i < (int)rows.size(); ++i)
        {
            const InputMenuRow& r = rows[i];
            if (r.type != t) continue;
            if (action && r.action != h) continue;
            if (slot >= 0 && r.slot != slot) continue;
            if (c != InputMenuCommand::None && r.command != c) continue;
            return i;
        }
        return -1;
    }
    bool Select(int row)
    {
        for (int i = 0; i < 200 && menu.GetSelectedRow() != row; ++i) menu.MoveSelection(1);
        return menu.GetSelectedRow() == row;
    }
    // Starts a capture on a binding slot through the menu's own controls.
    void StartCapture(const char* action, int slot)
    {
        CHECK(Select(RowOf(InputMenuRowType::Binding, action, slot)));
        menu.ActivateSelected();
    }
    void Idle(int frames = 2) { for (int i = 0; i < frames; ++i) Tick(); }
};

static void test_menu_rows()
{
    MenuRig m;
    CHECK(!m.menu.IsOpen());
    CHECK(m.menu.GetRows().empty());
    CHECK(m.menu.GetStatusLine() == "Closed");
    m.menu.Update(0.016f);                                                // closed: nothing happens
    m.menu.Open();
    CHECK(m.menu.IsOpen());
    CHECK(!m.menu.IsDirty());
    const std::vector<InputMenuRow>& rows = m.menu.GetRows();
    CHECK(rows.size() > 20);
    CHECK(rows[0].type == InputMenuRowType::PlayerSelect);
    CHECK(rows[1].type == InputMenuRowType::Device);
    CHECK(rows[2].type == InputMenuRowType::Deadzone);
    CHECK(rows[3].type == InputMenuRowType::Header);
    CHECK(rows[3].label == "Game");
    CHECK(!rows[3].enabled);
    CHECK(rows[0].selected);
    CHECK_EQ(m.menu.GetSelectedRow(), 0);
    CHECK(rows[0].value == "Player 1 of 2");
    CHECK(rows[1].value == "Auto");
    CHECK(rows[2].value == "0.20");
    int selectedCount = 0;
    for (const InputMenuRow& r : rows) if (r.selected) ++selectedCount;
    CHECK_EQ(selectedCount, 1);
    // slots: 3 bindings -> 4 rows (at least bindingsPerAction, plus a free one)
    int fireRows = 0, jumpRows = 0, acceptRows = 0;
    for (const InputMenuRow& r : rows)
        if (r.type == InputMenuRowType::Binding)
        {
            if (r.action == m.H("fire")) ++fireRows;
            if (r.action == m.H("jump")) ++jumpRows;
            if (r.action == m.H("ui_accept")) ++acceptRows;
            CHECK(r.shared == (m.live.GetActionName(r.action).compare(0, 3, "ui_") == 0));
        }
    CHECK_EQ(fireRows, 4);
    CHECK_EQ(jumpRows, 3);
    CHECK_EQ(acceptRows, 3);
    const int fr = m.RowOf(InputMenuRowType::Binding, "fire", 0);
    CHECK(rows[fr].label == "Fire [1]");
    CHECK(rows[fr].value == "Space");
    CHECK(rows[m.RowOf(InputMenuRowType::Binding, "fire", 1)].value == "Mouse Left");
    CHECK(rows[m.RowOf(InputMenuRowType::Binding, "fire", 2)].value == "Pad A");
    CHECK(rows[m.RowOf(InputMenuRowType::Binding, "fire", 3)].value == "Unbound");
    CHECK(rows[fr].atDefault);
    CHECK(!rows[fr].dirty);
    // reset rows are disabled while the action is at its defaults
    const int rr = m.RowOf(InputMenuRowType::Command, "fire", -1, InputMenuCommand::ResetAction);
    CHECK(rr >= 0 && !rows[rr].enabled);
    CHECK(rows[rr].label == "Reset this action");
    CHECK(rows[rr].value == "Fire");
    // a header per context
    int headers = 0;
    for (const InputMenuRow& r : rows) if (r.type == InputMenuRowType::Header) ++headers;
    CHECK(headers >= 3);                                                  // Game, Ui, Commands
    CHECK(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::Apply) >= 0);
    CHECK(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::Cancel) >= 0);
    CHECK(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::ResetAll) >= 0);
    CHECK(m.menu.GetStatusLine() == "No pending changes");
    CHECK(m.menu.GetFooterLine().size() > 10);

    // one player: no player selector
    MenuRig one(1);
    one.menu.Open();
    CHECK(one.menu.GetRows()[0].type == InputMenuRowType::Device);

    // labels, hidden actions, order
    m.menu.SetActionLabel("fire", "Shoot");
    m.menu.SetActionHidden("ui_clear");
    m.menu.SetActionOrder({ "jump", "fire" });
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 0)].label == "Shoot [1]");
    CHECK(m.RowOf(InputMenuRowType::Binding, "ui_clear", 0) < 0);
    CHECK(m.RowOf(InputMenuRowType::Binding, "jump", 0) < m.RowOf(InputMenuRowType::Binding, "fire", 0));
    CHECK(m.RowOf(InputMenuRowType::Binding, "fire", 0) < m.RowOf(InputMenuRowType::Binding, "move_left", 0));
    m.menu.SetActionHidden("ui_clear", false);
    CHECK(m.RowOf(InputMenuRowType::Binding, "ui_clear", 0) >= 0);
    m.menu.SetActionLabel("", "ignored");
    m.menu.CloseWithoutApply();
    CHECK(!m.menu.IsOpen());
    CHECK(m.menu.GetRows().empty());
}

static void test_menu_navigation_and_repeat()
{
    MenuRig m;
    m.menu.Open();
    m.Idle();                                                             // the first update after Open skips navigation
    CHECK_EQ(m.menu.GetSelectedRow(), 0);
    m.Key("down", true);
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), 1);
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), 1);                                 // no repeat yet
    m.Key("down", false);
    m.Tick();
    m.Key("down", true);
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), 2);
    m.Key("down", false);
    m.Tick();
    m.Key("up", true);
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), 1);
    m.Key("up", false);
    m.Tick();
    m.Key("up", true);
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), 0);
    m.Key("up", false);
    m.Tick();
    m.Key("up", true);                                                    // wraps to the last selectable row
    m.Tick();
    CHECK(m.menu.GetSelectedRow() == m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::ResetAll));
    m.Key("up", false);
    m.Tick();

    // headers and disabled rows are skipped
    m.Select(m.RowOf(InputMenuRowType::Deadzone));
    m.menu.MoveSelection(1);
    CHECK(m.menu.GetRows()[m.menu.GetSelectedRow()].type == InputMenuRowType::Binding);

    // direct selection (mouse click): selectable rows only
    {
        const int before = m.menu.GetSelectedRow();
        const int header = m.RowOf(InputMenuRowType::Header);
        const int target = m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::ResetAll);
        CHECK(header >= 0);
        CHECK(!m.menu.SetSelectedRow(header));
        CHECK(!m.menu.SetSelectedRow(-1));
        CHECK(!m.menu.SetSelectedRow((int)m.menu.GetRows().size()));
        CHECK_EQ(m.menu.GetSelectedRow(), before);
        CHECK(m.menu.SetSelectedRow(target));
        CHECK_EQ(m.menu.GetSelectedRow(), target);
        CHECK(m.menu.GetRows()[target].selected);
        CHECK(!m.menu.GetRows()[before].selected);
        CHECK(m.menu.SetSelectedRow(before));
    }

    // repeat: 0.35 s, then every 0.08 s (dt = 0.02)
    MenuRig r;
    r.menu.Open();
    r.Idle();
    std::vector<int> moves;
    int last = r.menu.GetSelectedRow();
    r.Key("down", true);
    for (int f = 0; f < 60; ++f)
    {
        r.Tick(0.02f);
        if (r.menu.GetSelectedRow() != last) { moves.push_back(f); last = r.menu.GetSelectedRow(); }
    }
    CHECK(moves.size() >= 6);
    if (moves.size() >= 6)
    {
        CHECK_EQ(moves[0], 0);
        CHECK_EQ(moves[1], 18);
        CHECK_EQ(moves[2], 22);
        CHECK_EQ(moves[3], 26);
        CHECK_EQ(moves[4], 30);
        CHECK_EQ(moves[5], 34);
    }
    // releasing stops it, a new press starts over
    r.Key("down", false);
    r.Tick(0.02f);
    int before = r.menu.GetSelectedRow();
    for (int f = 0; f < 30; ++f) r.Tick(0.02f);
    CHECK_EQ(r.menu.GetSelectedRow(), before);
    r.Key("down", true);
    r.Tick(0.02f);
    CHECK(r.menu.GetSelectedRow() != before);
    CHECK(InputSettingsMenu::kRepeatInitialDelay > 0.34f && InputSettingsMenu::kRepeatInterval > 0.07f);

    // gamepad navigation reads the live mapper's any-pad bindings
    MenuRig p;
    ConnectPad(p.s, 0, "A");
    p.menu.Open();
    p.Idle();
    p.s.pad[0].dpadY = 1;
    p.Tick();
    CHECK_EQ(p.menu.GetSelectedRow(), 1);
    p.s.pad[0].dpadY = 0;
    p.Tick();
    p.s.pad[0].axis[0][1] = 0.9f;
    p.Tick();
    CHECK_EQ(p.menu.GetSelectedRow(), 2);

    // configurable action names
    MenuRig c;
    InputMenuNavNames names;
    names.down = "move_down";
    c.menu.SetNavActions(names);
    c.menu.Open();
    c.Idle();
    c.Key("s", true);                                                     // move_down's own key
    c.Tick();
    CHECK_EQ(c.menu.GetSelectedRow(), 1);
    // missing action names are harmless
    InputMenuNavNames none;
    none.up = "nope"; none.down = "nope"; none.left = "nope"; none.right = "nope";
    none.accept = "nope"; none.back = "nope"; none.clear = "nope";
    c.menu.SetNavActions(none);
    c.Key("s", false);
    c.Tick();
    c.Key("down", true);
    c.Tick();
    CHECK_EQ(c.menu.GetSelectedRow(), 1);
}

static void test_menu_open_does_not_reuse_press()
{
    MenuRig m;
    m.Key("enter", true);
    m.live.Update(m.s, 0.016f);
    CHECK(m.live.WasPressed("ui_accept"));
    m.menu.Open();                                                        // the press that opened it
    m.menu.Update(0.016f);
    CHECK(!m.menu.IsCapturing());
    CHECK_EQ(m.menu.GetPlayerPage(), 0);
    m.Tick();                                                             // still held, no new edge
    CHECK_EQ(m.menu.GetPlayerPage(), 0);
    m.Key("enter", false);
    m.Tick();
    m.Key("enter", true);
    m.Tick();
    CHECK_EQ(m.menu.GetPlayerPage(), 1);                                  // a real press on the Player row
}

static void test_menu_capture_flow()
{
    MenuRig m;
    m.menu.Open();
    m.Idle();
    const int fire = m.H("fire");
    m.StartCapture("fire", 0);
    CHECK(m.menu.IsCapturing());
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 0)].capturing);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 0)].value == "Press an input...");
    CHECK(Has(m.menu.GetStatusLine(), "Fire [1]"));
    CHECK(Has(m.menu.GetStatusLine(), "5.0"));
    CHECK(Has(m.menu.GetFooterLine(), "Esc"));
    // navigation is frozen while capturing
    const int sel = m.menu.GetSelectedRow();
    m.menu.MoveSelection(1);
    CHECK_EQ(m.menu.GetSelectedRow(), sel);
    m.menu.ActivateSelected();
    CHECK(m.menu.IsCapturing());
    m.Key("enter", true);                                                 // the key that started it, held
    m.Tick();
    m.Tick();
    CHECK(m.menu.IsCapturing());
    m.Key("enter", false);
    m.Tick();
    CHECK(Has(m.menu.GetStatusLine(), "4.9") || Has(m.menu.GetStatusLine(), "5.0"));
    // pressing Down is captured and does not also move the selection
    m.Key("down", true);
    m.Tick();
    CHECK(!m.menu.IsCapturing());
    CHECK_EQ(m.menu.GetSelectedRow(), sel);
    CHECK(m.menu.IsDirty());
    CHECK(m.menu.GetWorkingMapper().GetBindings(fire, 0)[0] == KeyB("down"));
    CHECK(m.live.GetBindings(fire, 0)[0] == KeyB("space"));               // live is untouched until Apply
    const InputMenuRow& row = m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 0)];
    CHECK(row.value == "Down");
    CHECK(row.dirty);
    CHECK(row.conflict);
    CHECK(!row.capturing);
    CHECK(!row.atDefault);
    const std::string st = m.menu.GetStatusLine();
    CHECK(Has(st, "also used by"));
    CHECK(Has(st, "Move Down"));                                          // same context
    CHECK(!Has(st, "Menu Down"));                                         // another context
    CHECK(Has(st, "Player 1"));
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Command, "fire", -1, InputMenuCommand::ResetAction)].enabled);
    CHECK(Has(m.menu.GetRows()[m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::Apply)].value, "Save"));
    // the held Down is not a menu press either
    m.Tick();
    CHECK_EQ(m.menu.GetSelectedRow(), sel);
    m.Key("down", false);
    m.Tick();

    // a capture without a conflict
    m.StartCapture("fire", 1);
    m.Idle();
    m.Key("f9", true);
    m.Tick();
    CHECK(Has(m.menu.GetStatusLine(), "set to F9"));
    CHECK(!m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 1)].conflict);
    m.Key("f9", false);
    m.Tick();

    // cancel with Escape (and it is not also "Back")
    m.StartCapture("jump", 0);
    m.Idle();
    m.Key("esc", true);
    m.Tick();
    CHECK(!m.menu.IsCapturing());
    CHECK(m.menu.IsOpen());
    CHECK(m.menu.GetStatusLine() == "Capture cancelled");
    CHECK(m.menu.GetWorkingMapper().GetBindings(m.H("jump"), 0)[0] == KeyB("z"));
    m.Key("esc", false);
    m.Tick();

    // CancelOrBack cancels a capture first, then closes
    m.StartCapture("jump", 0);
    m.menu.CancelOrBack();
    CHECK(!m.menu.IsCapturing() && m.menu.IsOpen());
    m.menu.CancelOrBack();
    CHECK(!m.menu.IsOpen());
    CHECK_EQ(m.saves, 0);

    // timeout
    m.menu.Open();
    m.Idle();
    m.StartCapture("jump", 0);
    for (int i = 0; i < 25; ++i) m.Tick(0.25f);
    CHECK(!m.menu.IsCapturing());
    CHECK(m.menu.GetStatusLine() == "Capture timed out");
    CHECK(!m.menu.IsDirty());
    // a pad capture from a pad the player owns
    ConnectPad(m.s, 0, "A");
    m.Tick();
    m.StartCapture("jump", 0);
    m.Idle();
    m.s.pad[0].button[kPadBtnY] = true;
    m.Tick();
    CHECK(m.menu.GetWorkingMapper().GetBindings(m.H("jump"), 0)[0] == PadBtn(kPadBtnY));
    CHECK(Has(m.menu.GetStatusLine(), "Pad Y"));
}

static void test_menu_apply_cancel_dirty()
{
    MenuRig m;
    m.menu.Open();
    m.Idle();
    const int fire = m.H("fire");
    // edit, cancel: live unchanged, reopened menu is clean
    m.StartCapture("fire", 0);
    m.Idle();
    m.Key("q", true);
    m.Tick();
    m.Key("q", false);
    m.Tick();
    CHECK(m.menu.IsDirty());
    m.menu.CloseWithoutApply();
    CHECK(!m.menu.IsOpen());
    CHECK(m.live.GetBindings(fire, 0)[0] == KeyB("space"));
    CHECK_EQ(m.saves, 0);
    m.menu.Open();
    CHECK(!m.menu.IsDirty());
    CHECK(m.menu.GetWorkingMapper().GetBindings(fire, 0)[0] == KeyB("space"));
    m.Idle();
    // edit, apply
    m.StartCapture("fire", 0);
    m.Idle();
    m.Key("q", true);
    m.Tick();
    m.Key("q", false);
    m.Tick();
    CHECK(m.menu.ApplyAndClose());
    CHECK(!m.menu.IsOpen());
    CHECK_EQ(m.saves, 1);
    CHECK(m.live.GetBindings(fire, 0)[0] == KeyB("q"));
    // live runtime state survives an apply
    m.Key("q", true);
    m.live.Update(m.s, 0.016f);
    CHECK(m.live.IsDown("fire"));
    m.Key("q", false);
    m.Tick();

    // the Apply command row
    m.menu.Open();
    m.Idle();
    CHECK(m.Select(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::Apply)));
    m.menu.ActivateSelected();
    CHECK(!m.menu.IsOpen());
    CHECK_EQ(m.saves, 2);                                                  // saved even when nothing changed
    // the Cancel command row
    m.menu.Open();
    m.Idle();
    m.menu.GetWorkingMapperMutable().SetBinding(fire, 0, 0, KeyB("e"));
    m.menu.RefreshRows();
    CHECK(m.menu.IsDirty());
    CHECK(m.Select(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::Cancel)));
    m.menu.ActivateSelected();
    CHECK(!m.menu.IsOpen());
    CHECK(m.live.GetBindings(fire, 0)[0] == KeyB("q"));

    // a failed save keeps the menu open and says so
    m.menu.Open();
    m.Idle();
    m.menu.GetWorkingMapperMutable().SetBinding(fire, 0, 0, KeyB("e"));
    m.saveOk = false;
    CHECK(!m.menu.ApplyAndClose());
    CHECK(m.menu.IsOpen());
    CHECK(Has(m.menu.GetStatusLine(), "could not be saved"));
    CHECK(m.live.GetBindings(fire, 0)[0] == KeyB("e"));                    // the change itself was applied
    m.saveOk = true;
    CHECK(m.menu.ApplyAndClose());
    // apply with no save callback
    InputSettingsMenu bare;
    bare.Initialize(&m.live);
    bare.Open();
    CHECK(bare.ApplyAndClose());
    // closing a closed menu is harmless
    bare.CloseWithoutApply();
    CHECK(!bare.ApplyAndClose());
}

static void test_menu_lockout_and_clear()
{
    MenuRig m;
    m.menu.Open();
    m.Idle();
    // clearing keeps the other slots in place
    const int fire = m.H("fire");
    CHECK(m.Select(m.RowOf(InputMenuRowType::Binding, "fire", 0)));
    m.menu.ClearSelectedBinding();
    const std::vector<InputBinding>& wb = m.menu.GetWorkingMapper().GetBindings(fire, 0);
    CHECK_EQ((int)wb.size(), 3);
    CHECK(wb[0].source == InputSource::None);
    CHECK(wb[1].source == InputSource::MouseButton);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 0)].value == "Unbound");
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "fire", 1)].value == "Mouse Left");
    CHECK(m.menu.IsDirty());
    CHECK(Has(m.menu.GetStatusLine(), "cleared") || m.menu.GetStatusLine() == "Modified");
    // clearing an empty slot or a non-binding row does nothing
    CHECK(m.Select(m.RowOf(InputMenuRowType::Binding, "fire", 3)));
    m.menu.ClearSelectedBinding();
    CHECK_EQ((int)m.menu.GetWorkingMapper().GetBindings(fire, 0).size(), 3);
    m.Select(m.RowOf(InputMenuRowType::Deadzone));
    m.menu.ClearSelectedBinding();
    CHECK_EQ((int)m.menu.GetWorkingMapper().GetBindings(fire, 0).size(), 3);

    // the Clear action on the live mapper
    m.Select(m.RowOf(InputMenuRowType::Binding, "fire", 1));
    m.Key("delete", true);
    m.Tick();
    CHECK(m.menu.GetWorkingMapper().GetBindings(fire, 0)[1].source == InputSource::None);
    m.Key("delete", false);
    m.Tick();

    // lockout: no accept binding -> no save
    m.menu.CloseWithoutApply();
    m.menu.Open();
    m.Idle();
    CHECK(m.Select(m.RowOf(InputMenuRowType::Binding, "ui_accept", 0)));
    m.menu.ClearSelectedBinding();
    CHECK(m.Select(m.RowOf(InputMenuRowType::Binding, "ui_accept", 1)));
    m.menu.ClearSelectedBinding();
    CHECK(m.menu.GetWorkingMapper().GetBindings(m.H("ui_accept"), 0).empty());
    CHECK(!m.menu.ApplyAndClose());
    CHECK(m.menu.IsOpen());
    CHECK(Has(m.menu.GetStatusLine(), "Cannot apply"));
    CHECK(Has(m.menu.GetStatusLine(), "Menu Accept"));
    CHECK_EQ(m.saves, 0);
    CHECK(!m.live.GetBindings(m.H("ui_accept"), 0).empty());
    // reset that action, then it can be saved
    CHECK(m.Select(m.RowOf(InputMenuRowType::Command, "ui_accept", -1, InputMenuCommand::ResetAction)));
    m.menu.ActivateSelected();
    CHECK(m.menu.GetWorkingMapper().IsActionAtDefault(m.H("ui_accept"), 0));
    CHECK(Has(m.menu.GetStatusLine(), "reset"));
    CHECK(m.menu.ApplyAndClose());
    CHECK_EQ(m.saves, 1);
    // same for ui_down
    m.menu.Open();
    m.menu.GetWorkingMapperMutable().ClearBindings("ui_down", 0);
    CHECK(!m.menu.ApplyAndClose());
    m.menu.CloseWithoutApply();
}

static void test_menu_pages_devices_reset()
{
    MenuRig m;
    InputSnapshot& s = m.s;
    ConnectPad(s, 0, "XINPUT:0");
    ConnectPad(s, 1, "DI:{pro}");
    s.pad[0].name = "Xbox Controller";
    s.pad[1].name = "Pro Controller";
    m.Tick();
    m.menu.Open();
    m.Idle();
    CHECK_EQ(m.menu.GetPlayerPage(), 0);

    // player page
    CHECK(m.Select(m.RowOf(InputMenuRowType::PlayerSelect)));
    m.menu.AdjustSelected(+1.0f);
    CHECK_EQ(m.menu.GetPlayerPage(), 1);
    CHECK(m.menu.GetRows()[0].value == "Player 2 of 2");
    int fr = m.RowOf(InputMenuRowType::Binding, "fire", 0);
    CHECK(m.menu.GetRows()[fr].value == "Pad A");                          // player 2 has pad bindings only
    CHECK_EQ(m.menu.GetRows()[fr].player, 1);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "ui_accept", 0)].shared);
    CHECK_EQ(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "ui_accept", 0)].player, 0);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Binding, "ui_accept", 0)].value == "Enter");
    CHECK_EQ(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].player, 1);
    m.menu.AdjustSelected(+1.0f);                                          // wraps
    CHECK_EQ(m.menu.GetPlayerPage(), 0);
    m.menu.AdjustSelected(-1.0f);
    CHECK_EQ(m.menu.GetPlayerPage(), 1);
    m.menu.ActivateSelected();                                             // accept cycles forward
    CHECK_EQ(m.menu.GetPlayerPage(), 0);
    m.menu.SetPlayerPage(1);
    CHECK_EQ(m.menu.GetPlayerPage(), 1);
    m.menu.SetPlayerPage(9);
    CHECK_EQ(m.menu.GetPlayerPage(), 1);
    m.menu.SetPlayerPage(-4);
    CHECK_EQ(m.menu.GetPlayerPage(), 0);

    // device row: Auto -> pads -> Auto
    CHECK(m.Select(m.RowOf(InputMenuRowType::Device)));
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Auto");
    m.menu.ActivateSelected();
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Xbox Controller");
    CHECK(m.menu.GetWorkingMapper().GetPlayerDevice(0) == "XINPUT:0");
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].dirty);
    CHECK(m.menu.IsDirty());
    m.menu.ActivateSelected();
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Pro Controller");
    CHECK(m.menu.GetWorkingMapper().GetPlayerDevice(0) == "DI:{pro}");
    m.menu.ActivateSelected();
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Auto");
    CHECK(m.menu.GetWorkingMapper().GetPlayerDevice(0).empty());
    CHECK(!m.menu.IsDirty());
    m.menu.AdjustSelected(-1.0f);                                          // backwards from Auto
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Pro Controller");
    // an assigned device that is gone is still shown
    m.menu.GetWorkingMapperMutable().SetPlayerDevice(0, "XINPUT:9");
    m.menu.RefreshRows();
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "XINPUT:9 (not connected)");
    m.menu.ActivateSelected();                                             // the next option after it
    CHECK(m.menu.GetWorkingMapper().GetPlayerDevice(0) == "XINPUT:0");
    // a new pad appears while the menu is open
    ConnectPad(s, 4, "DI:{late}");
    s.pad[4].name = "Late Pad";
    m.Tick();
    m.menu.ActivateSelected();
    m.menu.ActivateSelected();
    CHECK(m.menu.GetWorkingMapper().GetPlayerDevice(0) == "DI:{late}");
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Device)].value == "Late Pad");
    // apply assigns the device for real
    CHECK(m.menu.ApplyAndClose());
    CHECK(m.live.GetPlayerDevice(0) == "DI:{late}");
    m.Tick();
    CHECK_EQ(m.live.GetPlayerPadSlot(0), 4);

    // dead zone row
    m.menu.Open();
    m.Idle();
    CHECK(m.Select(m.RowOf(InputMenuRowType::Deadzone)));
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].value == "0.20");
    m.menu.AdjustSelected(0.01f);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].value == "0.21");
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].dirty);
    m.menu.AdjustSelected(-0.5f);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].value == "0.00");
    m.menu.AdjustSelected(2.0f);
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].value == "0.95");
    m.menu.ActivateSelected();                                             // nothing to do on accept
    CHECK(m.menu.GetRows()[m.RowOf(InputMenuRowType::Deadzone)].value == "0.95");
    m.menu.CloseWithoutApply();

    // reset this action / reset all (bindings only)
    m.menu.Open();
    m.Idle();
    m.menu.GetWorkingMapperMutable().SetBinding("fire", 0, 0, KeyB("q"));
    m.menu.GetWorkingMapperMutable().SetBinding("jump", 0, 0, KeyB("r"));
    m.menu.GetWorkingMapperMutable().SetPlayerDeadzone(0, 0.4f);
    m.menu.RefreshRows();
    int rf = m.RowOf(InputMenuRowType::Command, "fire", -1, InputMenuCommand::ResetAction);
    CHECK(m.menu.GetRows()[rf].enabled);
    CHECK(m.Select(rf));
    m.menu.ActivateSelected();
    CHECK(m.menu.GetWorkingMapper().IsActionAtDefault(m.H("fire"), 0));
    CHECK(!m.menu.GetWorkingMapper().IsActionAtDefault(m.H("jump"), 0));
    CHECK(!m.menu.GetRows()[m.RowOf(InputMenuRowType::Command, "fire", -1, InputMenuCommand::ResetAction)].enabled);
    CHECK(m.menu.GetRows()[m.menu.GetSelectedRow()].enabled);               // selection moved off the disabled row
    CHECK(m.Select(m.RowOf(InputMenuRowType::Command, nullptr, -1, InputMenuCommand::ResetAll)));
    m.menu.ActivateSelected();
    CHECK(m.menu.IsOpen());
    CHECK(m.menu.GetWorkingMapper().IsActionAtDefault(m.H("jump"), 0));
    CHECK(Near(m.menu.GetWorkingMapper().GetPlayerDeadzone(0), 0.4f));      // dead zone is not a binding
    // player 2's page resets its own bindings
    m.menu.SetPlayerPage(1);
    m.menu.GetWorkingMapperMutable().SetBinding("fire", 1, 0, PadBtn(kPadBtnX));
    m.menu.RefreshRows();
    int rf2 = m.RowOf(InputMenuRowType::Command, "fire", -1, InputMenuCommand::ResetAction);
    CHECK(m.menu.GetRows()[rf2].enabled && m.menu.GetRows()[rf2].player == 1);
    CHECK(m.Select(rf2));
    m.menu.ActivateSelected();
    CHECK(m.menu.GetWorkingMapper().IsActionAtDefault(m.H("fire"), 1));
}

static void test_menu_bad_arguments()
{
    InputSettingsMenu menu;
    menu.Open();                                                            // no mapper
    CHECK(!menu.IsOpen());
    menu.MoveSelection(1);
    menu.ActivateSelected();
    menu.AdjustSelected(1.0f);
    menu.ClearSelectedBinding();
    menu.CancelOrBack();
    menu.Update(0.016f);
    CHECK(menu.GetRows().empty());
    CHECK(menu.GetLiveMapper() == nullptr);
    CHECK(menu.GetStatusLine() == "Closed");
    MenuRig m;
    m.menu.MoveSelection(1);                                                // closed
    m.menu.ActivateSelected();
    CHECK(!m.menu.IsOpen());
    CHECK(m.menu.GetLiveMapper() == &m.live);
    m.menu.Open();
    m.menu.MoveSelection(0);
    CHECK_EQ(m.menu.GetSelectedRow(), 0);
    m.menu.Open();                                                          // reopening is fine
    CHECK(m.menu.IsOpen());
}

// ---------------------------------------------------------------------------
// Robustness
// ---------------------------------------------------------------------------
static void test_robustness()
{
    Rig r(4);
    // wild values in a snapshot
    r.s.wheelDelta = 1 << 30;
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        ConnectPad(r.s, i, ("P" + std::to_string(i)).c_str());
        r.s.pad[i].numButtons = 99;
        r.s.pad[i].numSticks = 99;
        r.s.pad[i].axis[0][0] = 7.0f;
        r.s.pad[i].axis[0][1] = -7.0f;
        r.s.pad[i].trigger[0] = 3.0f;
    }
    r.F();
    for (int p = 0; p < 4; ++p) CHECK(Near(std::fabs(r.m.GetValue(r.H("move_right"), p)), 1.0f) || r.m.GetValue(r.H("move_right"), p) == 0.0f);
    r.F(-1.0f);                                                             // bad dt is tolerated
    r.F(0.0f);
    r.F(1000.0f);
    CHECK(Near(r.m.GetDeltaTime(), 0.25f));
    // a binding with a nonsense code reads nothing and does not crash
    InputBinding bad;
    bad.source = InputSource::Key; bad.code = 5000;
    r.m.AddBinding("fire", 0, bad);
    bad.source = InputSource::MouseButton; bad.code = -3;
    r.m.AddBinding("fire", 0, bad);
    bad.source = InputSource::PadAxis; bad.code = 40;
    r.m.AddBinding("fire", 0, bad);
    bad.source = InputSource::PadButton; bad.code = 3; bad.padModifier = 77; bad.pad = 9;
    r.m.AddBinding("fire", 0, bad);
    r.F();
    r.F();
    CHECK(true);
    // the same binding evaluated for four players
    for (int p = 0; p < 4; ++p) CHECK_EQ(r.m.GetPlayerPadSlot(p), p);

    // no backend: Update(dt) feeds an empty snapshot
    InputMapper m;
    m.Initialize(1);
    m.RegisterActions(kSpecs, kSpecCount);
    m.Update(0.016f);
    CHECK(!m.IsDown("fire"));
    CHECK(m.GetBackend() == nullptr);
    // a backend is polled
    struct Fake : InputBackend
    {
        int polls = 0;
        void Poll(InputSnapshot& out) override { ++polls; out.key[0x20] = true; }
    } fake;
    m.SetBackend(&fake);
    CHECK(m.GetBackend() == &fake);
    m.Update(0.016f);
    CHECK_EQ(fake.polls, 1);
    CHECK(m.IsDown("fire") && m.WasPressed("fire"));
    CHECK(m.LastSnapshot().key[0x20]);
    m.Update(0.016f);
    CHECK_EQ(fake.polls, 2);
    // Initialize clears everything
    m.Initialize(3);
    CHECK_EQ(m.GetActionCount(), 0);
    CHECK_EQ(m.GetMaxPlayers(), 3);
    m.Initialize(99);
    CHECK_EQ(m.GetMaxPlayers(), 4);
    m.Initialize(-5);
    CHECK_EQ(m.GetMaxPlayers(), 1);
    // copying a mapper copies its configuration
    Rig a(2);
    a.m.SetBinding("fire", 0, 0, KeyB("q"));
    InputMapper copy = a.m;
    CHECK(copy.GetBindings(copy.FindAction("fire"), 0)[0] == KeyB("q"));
    copy.SetBinding("fire", 0, 0, KeyB("w"));
    CHECK(a.m.GetBindings(a.H("fire"), 0)[0] == KeyB("q"));
}

// ---------------------------------------------------------------------------
// Sticky auto assignment
// ---------------------------------------------------------------------------
static void test_sticky_auto_assignment()
{
    // Two auto players; the driver swaps the slots: each keeps its pad, no edges.
    {
        Rig r(2);
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 0);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        const int fire = r.H("fire");
        r.s.pad[0].button[kPadBtnA] = true;
        r.s.pad[1].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 0) && r.m.IsDown(fire, 1));
        std::swap(r.s.pad[0], r.s.pad[1]);
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
        CHECK(r.m.IsDown(fire, 0) && r.m.IsDown(fire, 1));
        CHECK(!r.m.WasPressed(fire, 0) && !r.m.WasPressed(fire, 1));
        CHECK(!r.m.WasReleased(fire, 0) && !r.m.WasReleased(fire, 1));
        r.s.pad[0].button[kPadBtnA] = false;                              // P1's pad (B, now slot 0) lets go
        r.F();
        CHECK(r.m.IsDown(fire, 0) && !r.m.IsDown(fire, 1) && r.m.WasReleased(fire, 1));
        std::swap(r.s.pad[0], r.s.pad[1]);                                // and back again
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 0);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        CHECK(r.m.IsDown(fire, 0) && !r.m.WasPressed(fire, 0));
    }
    // A held pad disconnects: re-pick the lowest pad nobody holds.
    {
        Rig r(2);
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        ConnectPad(r.s, 2, "C");
        r.F();
        DisconnectPad(r.s, 0);
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 2);                             // B is player 2's, so C
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        // A comes back: it is not taken from whoever has a pad now
        ConnectPad(r.s, 0, "A");
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 2);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        // the re-picked pad was quiet until neutral
        r.s.pad[2].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(r.H("fire"), 0));
    }
    // Without a pad, the original player gets its pad back (not the lowest slot).
    {
        Rig r(2);
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        DisconnectPad(r.s, 0);
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), -1);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        ConnectPad(r.s, 0, "C");                                          // a stranger in the lowest slot
        ConnectPad(r.s, 3, "A");
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 3);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
        // a newcomer when the old pad never returns
        DisconnectPad(r.s, 3);
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 0);
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 1);
    }
    // An explicit assignment steals a pad an auto player is holding.
    {
        Rig r(2);
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        const int fire = r.H("fire");
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 0));
        r.m.SetPlayerDevice(1, "A");
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);                             // dropped A, took the free B
        CHECK(!r.m.IsDown(fire, 0) && r.m.WasReleased(fire, 0));
        CHECK(!r.m.IsDown(fire, 1) && !r.m.WasPressed(fire, 1));          // A is still held: quiet
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 1) && !r.m.IsDown(fire, 0));
        // clearing the assignment: player 2 keeps A, player 1 keeps B
        r.s.pad[0].button[kPadBtnA] = false;
        r.m.SetPlayerDevice(1, "");
        r.F();
        CHECK_EQ(r.m.GetPlayerPadSlot(1), 0);
        CHECK_EQ(r.m.GetPlayerPadSlot(0), 1);
    }
}

// ---------------------------------------------------------------------------
// Pad chords silence the plain buttons
// ---------------------------------------------------------------------------
static void test_pad_chords_silence_plain()
{
    auto chord = [](int pad) {
        InputBinding b = PadBtn(kPadBtnA, pad);
        b.padModifier = kPadBtnBack;
        return b;
    };
    // own pad
    {
        Rig r(2);
        r.m.AddAction("special", "game", "Special", true);
        r.m.AddAction("map", "game", "Map", true);
        r.m.AddBinding("special", 0, chord(kPadOwn));
        r.m.AddBinding("map", 0, PadBtn(kPadBtnBack));
        r.m.AddBinding("map", 1, PadBtn(kPadBtnBack));
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        const int fire = r.H("fire");
        // A alone
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 0) && !r.m.IsDown("special", 0));
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        // Back alone
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown("map", 0) && !r.m.IsDown("special", 0));
        r.s.pad[0].button[kPadBtnBack] = false;
        r.F();
        // both in one frame: only the chord
        r.s.pad[0].button[kPadBtnA] = true;
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown("special", 0));
        CHECK(!r.m.IsDown(fire, 0) && !r.m.WasPressed(fire, 0));
        CHECK(!r.m.IsDown("map", 0));
        CHECK(!r.m.IsDown("ui_accept"));                                   // any-pad plain A on the same pad
        // releasing Back first must not fire A
        r.s.pad[0].button[kPadBtnBack] = false;
        r.F();
        CHECK(!r.m.IsDown("special", 0));
        CHECK(!r.m.IsDown(fire, 0) && !r.m.WasPressed(fire, 0));
        CHECK(!r.m.IsDown("ui_accept"));
        r.F();
        CHECK(!r.m.IsDown(fire, 0));
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 0) && r.m.IsDown("ui_accept"));
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        // A first, then Back: A goes quiet while the chord is held
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 0));
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown("special", 0) && !r.m.IsDown(fire, 0) && r.m.WasReleased(fire, 0));
        // Back stays held after A is let go: the plain Back stays ignored too
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        CHECK(!r.m.IsDown("special", 0));
        CHECK(!r.m.IsDown("map", 0));
        r.s.pad[0].button[kPadBtnBack] = false;
        r.F();
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown("map", 0));
        r.s.pad[0].button[kPadBtnBack] = false;
        r.F();

        // a chord on player 1's pad does not silence player 2's A
        r.s.pad[0].button[kPadBtnA] = true;
        r.s.pad[0].button[kPadBtnBack] = true;
        r.s.pad[1].button[kPadBtnA] = true;
        r.F();
        CHECK(!r.m.IsDown(fire, 0));
        CHECK(r.m.IsDown(fire, 1));
        CHECK(r.m.IsDown("ui_accept"));                                    // any pad: pad B still gets through
        r.s.pad[0].button[kPadBtnA] = false;
        r.s.pad[0].button[kPadBtnBack] = false;
        r.s.pad[1].button[kPadBtnA] = false;
        r.F();
        // player 2's own Back+A is not a chord of player 1's binding
        r.s.pad[1].button[kPadBtnA] = true;
        r.s.pad[1].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown(fire, 1));                                        // no chord binding for player 2 here
        CHECK(!r.m.IsDown("special", 1));
        r.s.pad[1].button[kPadBtnA] = false;
        r.s.pad[1].button[kPadBtnBack] = false;
        r.F();
    }
    // any pad
    {
        Rig r(2);
        r.m.AddAction("special", "game", "Special", true);
        r.m.AddBinding("special", 0, chord(kPadAny));
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        const int fire = r.H("fire");
        r.s.pad[1].button[kPadBtnA] = true;
        r.s.pad[1].button[kPadBtnBack] = true;                             // the chord is held on player 2's pad
        r.s.pad[0].button[kPadBtnA] = true;                                // player 1 plays normally
        r.F();
        CHECK(r.m.IsDown("special", 0));
        CHECK(!r.m.IsDown(fire, 1));
        CHECK(r.m.IsDown(fire, 0));
        CHECK(r.m.IsDown("ui_accept"));                                    // pad A is not chorded
        r.s.pad[0].button[kPadBtnA] = false;
        r.F();
        CHECK(!r.m.IsDown("ui_accept"));                                   // only the silenced pad holds A
    }
    // explicit pad prefix: a chord on pad2 silences the plain A of the player that owns that pad
    {
        Rig r(2);
        r.m.AddAction("special", "game", "Special", true);
        r.m.AddBinding("special", 0, chord(1));
        ConnectPad(r.s, 0, "A");
        ConnectPad(r.s, 1, "B");
        r.F();
        r.s.pad[1].button[kPadBtnA] = true;
        r.s.pad[1].button[kPadBtnBack] = true;
        r.s.pad[0].button[kPadBtnA] = true;
        r.F();
        CHECK(r.m.IsDown("special", 0));
        CHECK(!r.m.IsDown(r.H("fire"), 1));
        CHECK(r.m.IsDown(r.H("fire"), 0));
    }
    // a chord in a disabled context silences nothing
    {
        Rig r(1);
        r.m.AddAction("special", "off", "Special", true);
        r.m.AddBinding("special", 0, chord(kPadOwn));
        r.m.SetContextEnabled("off", false);
        ConnectPad(r.s, 0, "A");
        r.F();
        r.s.pad[0].button[kPadBtnA] = true;
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(r.m.IsDown(r.H("fire"), 0));
        CHECK(!r.m.IsDown("special", 0));
    }
    // standard elements (and so chords) only exist on gamepad-class pads
    {
        Rig r(1);
        r.m.AddAction("special", "game", "Special", true);
        r.m.AddBinding("special", 0, chord(kPadOwn));
        ConnectPad(r.s, 0, "RAW", false, false);
        r.F();
        r.s.pad[0].button[kPadBtnA] = true;
        r.s.pad[0].button[kPadBtnBack] = true;
        r.F();
        CHECK(!r.m.IsDown("special", 0) && !r.m.IsDown(r.H("fire"), 0));
    }
}

// ---------------------------------------------------------------------------
// Shaping per stick
// ---------------------------------------------------------------------------
static void test_stick_shaped_per_stick()
{
    Rig r(1);
    const int look = r.m.AddAction("look", "game", "Look", true);
    r.m.AddBinding(look, 0, PadAx(kPadAxisRightX, 1));
    const int lx = r.m.AddAction("lx", "game", "LX", true);
    r.m.AddBinding(lx, 0, PadAx(kPadAxisLeftX, 1, 0.5f));
    const int gas = r.m.AddAction("gas", "game", "Gas", true);
    r.m.AddBinding(gas, 0, PadAx(kPadAxisRightTrigger, 1));
    const int raw0 = r.m.AddAction("raw0", "game", "Raw0", true);
    InputBinding jb; jb.source = InputSource::JoyAxis; jb.stick = 0; jb.axis = 1; jb.direction = 1;
    r.m.AddBinding(raw0, 0, jb);
    ConnectPad(r.s, 0, "A", true, false);                                // nothing shaped yet
    r.s.pad[0].stickShaped[0] = true;                                    // the left stick is, the right one is not
    r.F();
    r.s.pad[0].axis[0][0] = 0.3f;
    r.s.pad[0].axis[1][0] = 0.3f;
    r.s.pad[0].axis[0][1] = 0.3f;
    r.s.pad[0].trigger[1] = 0.3f;
    r.F();
    CHECK(Near(r.m.GetValue("move_right"), 0.3f));                       // shaped stick: no second dead zone
    CHECK(Near(r.m.GetValue(look), 0.125f));                             // unshaped stick: the player's 0.2
    CHECK(Near(r.m.GetValue(raw0), 0.3f));                               // raw element follows the stick's flag
    CHECK(Near(r.m.GetValue(gas), 0.125f));                              // unshaped triggers too
    r.s.pad[0].triggersShaped = true;
    r.F();
    CHECK(Near(r.m.GetValue(gas), 0.3f));
    // an explicit dead zone applies even on a shaped stick
    r.s.pad[0].axis[0][0] = 0.9f;
    r.F();
    CHECK(Near(r.m.GetValue(lx), 0.8f));
    r.s.pad[0].axis[0][0] = 0.4f;
    r.F();
    CHECK(Near(r.m.GetValue(lx), 0.0f));
    // flipping the flag changes the result
    r.s.pad[0].stickShaped[1] = true;
    r.F();
    CHECK(Near(r.m.GetValue(look), 0.3f));
    r.s.pad[0].stickShaped[0] = false;
    r.s.pad[0].axis[0][0] = 0.3f;
    r.F();
    CHECK(Near(r.m.GetValue("move_right"), 0.125f));
}

// ---------------------------------------------------------------------------
// Key name aliases
// ---------------------------------------------------------------------------
static void test_key_aliases()
{
    struct A { const char* alias; const char* canon; };
    const A al[] = {
        { "escape", "esc" }, { "Return", "enter" }, { "del", "delete" }, { "ins", "insert" },
        { "pgup", "pageup" }, { "pgdn", "pagedown" }, { "ctrl", "lctrl" }, { "Shift", "lshift" },
        { "ALT", "lalt" }, { "control", "lctrl" }, { "spacebar", "space" }, { "numpad5", "num5" },
        { "numpad0", "num0" }, { "caps", "capslock" }, { "bs", "backspace" }, { "grave", "tilde" },
        { "prtsc", "printscreen" },
    };
    for (const A& a : al)
    {
        CHECK_EQ(InputKeyCodeFromName(a.alias), InputKeyCodeFromName(a.canon));
        CHECK(InputKeyCodeFromName(a.alias) >= 0);
        InputBinding b;
        CHECK(InputBindingFromText(std::string("key:") + a.alias, b));
        CHECK(InputBindingToText(b) == std::string("key:") + a.canon);     // written canonically
    }
    InputBinding b;
    CHECK(InputBindingFromText("key:ctrl+shift+s", b));                    // modifier prefixes still win
    CHECK(b == KeyB("s", kModCtrl | kModShift));
    CHECK(InputBindingFromText("key:ctrl+shift", b));                      // modifier then the key named shift
    CHECK(b == KeyB("lshift", kModCtrl));
    CHECK(!InputBindingFromText("key:numpad", b));
    CHECK(!InputBindingFromText("key:numpad12", b));
}

static void run_all()
{
    test_sticky_auto_assignment();
    test_pad_chords_silence_plain();
    test_stick_shaped_per_stick();
    test_key_aliases();
    test_key_table();
    test_text_roundtrip_every_key();
    test_text_roundtrip_all_sources();
    test_display_names();
    test_malformed_tokens();
    test_list_text();
    test_registration();
    test_basic_keyboard_state();
    test_axis_and_vector_helpers();
    test_hysteresis();
    test_analog_binding_options();
    test_pad_standard_elements();
    test_raw_joy_elements();
    test_wheel_pulse();
    test_key_modifier_suppression();
    test_contexts();
    test_suppression_and_release_all();
    test_per_player_pads();
    test_pad_assignment();
    test_reenumeration();
    test_any_pad();
    test_hotplug_edges();
    test_capture_keyboard();
    test_capture_cancel_timeout();
    test_capture_gates_actions();
    test_capture_pads();
    test_capture_raw_and_mouse();
    test_conflicts();
    test_defaults_and_editing();
    test_config_copy();
    test_serialize_layout();
    test_serialize_roundtrip_and_merge();
    test_legacy_import();
    test_menu_rows();
    test_menu_navigation_and_repeat();
    test_menu_open_does_not_reuse_press();
    test_menu_capture_flow();
    test_menu_apply_cancel_dirty();
    test_menu_lockout_and_clear();
    test_menu_pages_devices_reset();
    test_menu_bad_arguments();
    test_robustness();
}

TEST_MAIN()
