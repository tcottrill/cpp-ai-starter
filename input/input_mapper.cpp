// input_mapper.cpp -- see input_mapper.h. Standard library only.
#include "input_mapper.h"
#include "input_names.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{

constexpr float kCaptureAxisArm = 0.30f;     // an axis must be below this before capture starts
constexpr float kCaptureAxisHit = 0.60f;     // and reach this to be captured

bool ValidActionName(const std::string& n)
{
    if (n.empty() || n.size() > 64) return false;
    for (char c : n)
    {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-';
        if (!ok) return false;
    }
    // These collide with the fixed ini keys.
    if (n == "version" || n == "press_threshold" || n == "release_threshold" ||
        n == "action_count" || n == "max_players")
        return false;
    if (n.compare(0, 7, "player_") == 0) return false;
    return true;
}

float ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

float ApplyDeadzone(float v, float dz)
{
    if (dz <= 0.0f) return v;
    float av = std::fabs(v);
    if (av <= dz) return 0.0f;
    if (dz >= 0.99f) return 0.0f;
    float s = (av - dz) / (1.0f - dz);
    if (s > 1.0f) s = 1.0f;
    return v < 0.0f ? -s : s;
}

std::string Fmt2(float v)
{
    if (v < 0.0f) v = 0.0f;
    int h = (int)(v * 100.0f + 0.5f);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d.%02d", h / 100, h % 100);
    return buf;
}

// Locale independent: [-]digits[.digits]
bool ParseFloat(const std::string& s, float& out)
{
    size_t i = 0;
    bool neg = false;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) { neg = (s[i] == '-'); ++i; }
    double v = 0.0;
    int digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') { v = v * 10.0 + (s[i] - '0'); ++i; ++digits; }
    if (i < s.size() && s[i] == '.')
    {
        ++i;
        double scale = 0.1;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { v += (s[i] - '0') * scale; scale *= 0.1; ++i; ++digits; }
    }
    if (digits == 0) return false;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) ++i;
    if (i != s.size()) return false;
    out = (float)(neg ? -v : v);
    return true;
}

bool ParseInt(const std::string& s, int& out)
{
    float f = 0;
    if (!ParseFloat(s, f)) return false;
    if (f < -1e6f || f > 1e6f) return false;
    out = (int)f;
    return true;
}

std::string Trimmed(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string PlayerKey(int player1Based, const char* tail)
{
    return "player_" + std::to_string(player1Based) + "_" + tail;
}

} // namespace

// ---------------------------------------------------------------------------
// Binding helpers
// ---------------------------------------------------------------------------
bool operator==(const InputBinding& a, const InputBinding& b)
{
    return a.source == b.source && a.code == b.code && a.stick == b.stick && a.axis == b.axis &&
           a.direction == b.direction && a.pad == b.pad && a.mods == b.mods &&
           a.padModifier == b.padModifier && a.deadzone == b.deadzone && a.invert == b.invert;
}

bool InputBindingSameInput(const InputBinding& a, const InputBinding& b)
{
    return a.source == b.source && a.code == b.code && a.stick == b.stick && a.axis == b.axis &&
           a.direction == b.direction && a.pad == b.pad && a.mods == b.mods &&
           a.padModifier == b.padModifier && a.invert == b.invert;
}

bool InputBindingIsKeyboardOrMouse(const InputBinding& b)
{
    return b.source == InputSource::Key || b.source == InputSource::MouseButton ||
           b.source == InputSource::MouseWheel;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------
InputMapper::InputMapper()
{
    Initialize(4);
}

void InputMapper::Initialize(int maxPlayers)
{
    maxPlayers_ = (int)ClampF((float)maxPlayers, 1.0f, (float)kMaxPlayers);
    actions_.clear();
    byName_.clear();
    contexts_.clear();
    ctxByName_.clear();
    snap_ = InputSnapshot();
    poll_ = InputSnapshot();
    dt_ = 0.016f;
    press_ = 0.5f;
    release_ = 0.35f;
    suppressed_ = false;
    for (int p = 0; p < kMaxPlayers; ++p)
    {
        device_[p].clear();
        playerDeadzone_[p] = 0.20f;
        slotOf_[p] = -1;
        playerPadId_[p].clear();
        playerLastId_[p].clear();
        playerQuarantine_[p] = false;
    }
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        chordSup_[i] = 0;
        prevConnected_[i] = false;
        prevPadId_[i].clear();
        padQuarantine_[i] = false;
    }
    neutralPad_ = InputPadState();
    neutralPad_.connected = true;
    std::memset(present_, 0, sizeof(present_));
    heldMods_ = 0;
    capActive_ = false;
    capResult_ = InputCaptureResult();
    capCancelKey_ = kInputKeyEscape;
    std::memset(capBase_, 0, sizeof(capBase_));
    for (bool& b : capPrevMod_) b = false;
    loadReport_ = InputLoadReport();
}

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------
int InputMapper::GetOrCreateContext(const std::string& name)
{
    auto it = ctxByName_.find(name);
    if (it != ctxByName_.end()) return it->second;
    Context c;
    c.name = name;
    contexts_.push_back(c);
    int id = (int)contexts_.size() - 1;
    ctxByName_[name] = id;
    return id;
}

int InputMapper::AddAction(const std::string& name, const std::string& context,
                           const std::string& label, bool perPlayer)
{
    if (!ValidActionName(name)) return -1;
    const std::string ctxName = context.empty() ? std::string("default") : context;
    auto it = byName_.find(name);
    if (it != byName_.end())
    {
        const ActionData& a = actions_[it->second];
        return (a.context == ctxName && a.perPlayer == perPlayer) ? it->second : -1;
    }
    ActionData a;
    a.name = name;
    a.context = ctxName;
    a.label = label.empty() ? name : label;
    a.ctx = GetOrCreateContext(ctxName);
    a.perPlayer = perPlayer;
    actions_.push_back(std::move(a));
    int h = (int)actions_.size() - 1;
    byName_[name] = h;
    return h;
}

void InputMapper::BuildPlayerDefaults(ActionData& a, const std::vector<InputBinding>& parsed)
{
    for (int p = 0; p < kMaxPlayers; ++p)
    {
        a.def[p].clear();
        if (p == 0)
            a.def[p] = parsed;
        else if (a.perPlayer)
        {
            // Other players start with pad bindings only; "own pad" already
            // means that player's pad.
            for (const InputBinding& b : parsed)
                if (b.source != InputSource::None && !InputBindingIsKeyboardOrMouse(b))
                    a.def[p].push_back(b);
        }
        a.bind[p] = a.def[p];
        a.blocked[p].assign(a.bind[p].size(), 0);
    }
}

bool InputMapper::SetActionDefaults(int action, const std::string& text)
{
    if (action < 0 || action >= (int)actions_.size()) return false;
    std::vector<InputBinding> parsed;
    int bad = 0;
    InputBindingListFromText(text, parsed, &bad);
    BuildPlayerDefaults(actions_[action], parsed);
    return bad == 0;
}

bool InputMapper::RegisterActions(const InputActionSpec* specs, int count)
{
    bool ok = true;
    if (!specs) return count <= 0;
    for (int i = 0; i < count; ++i)
    {
        const InputActionSpec& s = specs[i];
        if (!s.name) { ok = false; continue; }
        int h = AddAction(s.name, s.context ? s.context : "", s.label ? s.label : "", s.perPlayer);
        if (h < 0) { ok = false; continue; }
        if (!SetActionDefaults(h, s.defaults ? s.defaults : "")) ok = false;
    }
    return ok;
}

int InputMapper::FindAction(const std::string& name) const
{
    auto it = byName_.find(name);
    return it == byName_.end() ? -1 : it->second;
}

const std::string& InputMapper::GetActionName(int a) const
{
    return (a >= 0 && a < (int)actions_.size()) ? actions_[a].name : emptyString_;
}
const std::string& InputMapper::GetActionContext(int a) const
{
    return (a >= 0 && a < (int)actions_.size()) ? actions_[a].context : emptyString_;
}
const std::string& InputMapper::GetActionLabel(int a) const
{
    return (a >= 0 && a < (int)actions_.size()) ? actions_[a].label : emptyString_;
}
bool InputMapper::IsActionPerPlayer(int a) const
{
    return a >= 0 && a < (int)actions_.size() && actions_[a].perPlayer;
}

int InputMapper::NormPlayer(int action, int player) const
{
    if (action < 0 || action >= (int)actions_.size()) return -1;
    if (!actions_[action].perPlayer) return 0;
    return (player >= 0 && player < maxPlayers_) ? player : -1;
}

// ---------------------------------------------------------------------------
// Bindings
// ---------------------------------------------------------------------------
void InputMapper::SyncBlocked(ActionData& a, int p)
{
    a.blocked[p].resize(a.bind[p].size(), 0);
}

void InputMapper::TrimTrailingNone(std::vector<InputBinding>& v)
{
    while (!v.empty() && v.back().source == InputSource::None) v.pop_back();
}

const std::vector<InputBinding>& InputMapper::GetBindings(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p < 0 ? emptyBindings_ : actions_[action].bind[p];
}

const std::vector<InputBinding>& InputMapper::GetDefaultBindings(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p < 0 ? emptyBindings_ : actions_[action].def[p];
}

bool InputMapper::AddBinding(int action, int player, const InputBinding& b)
{
    int p = NormPlayer(action, player);
    if (p < 0) return false;
    ActionData& a = actions_[action];
    if ((int)a.bind[p].size() >= kMaxBindings) return false;
    a.bind[p].push_back(b);
    a.blocked[p].push_back(0);
    return true;
}

bool InputMapper::SetBinding(int action, int player, int slot, const InputBinding& b)
{
    int p = NormPlayer(action, player);
    if (p < 0 || slot < 0 || slot >= kMaxBindings) return false;
    ActionData& a = actions_[action];
    if ((int)a.bind[p].size() <= slot)
        a.bind[p].resize((size_t)slot + 1);        // None slots fill the gap
    a.bind[p][slot] = b;
    SyncBlocked(a, p);
    a.blocked[p][slot] = 0;
    TrimTrailingNone(a.bind[p]);
    a.blocked[p].resize(a.bind[p].size());
    return true;
}

bool InputMapper::RemoveBinding(int action, int player, int slot)
{
    int p = NormPlayer(action, player);
    if (p < 0 || slot < 0) return false;
    ActionData& a = actions_[action];
    if (slot >= (int)a.bind[p].size()) return false;
    a.bind[p].erase(a.bind[p].begin() + slot);
    SyncBlocked(a, p);
    if (slot < (int)a.blocked[p].size()) a.blocked[p].erase(a.blocked[p].begin() + slot);
    TrimTrailingNone(a.bind[p]);
    a.blocked[p].resize(a.bind[p].size());
    return true;
}

bool InputMapper::ClearBindings(int action, int player)
{
    int p = NormPlayer(action, player);
    if (p < 0) return false;
    actions_[action].bind[p].clear();
    actions_[action].blocked[p].clear();
    return true;
}

bool InputMapper::AddBinding(const std::string& n, int pl, const InputBinding& b) { return AddBinding(FindAction(n), pl, b); }
bool InputMapper::SetBinding(const std::string& n, int pl, int s, const InputBinding& b) { return SetBinding(FindAction(n), pl, s, b); }
bool InputMapper::RemoveBinding(const std::string& n, int pl, int s) { return RemoveBinding(FindAction(n), pl, s); }
bool InputMapper::ClearBindings(const std::string& n, int pl) { return ClearBindings(FindAction(n), pl); }

void InputMapper::ResetToDefaults()
{
    for (ActionData& a : actions_)
        for (int p = 0; p < kMaxPlayers; ++p)
        {
            a.bind[p] = a.def[p];
            a.blocked[p].assign(a.bind[p].size(), 0);
        }
}

bool InputMapper::ResetActionToDefaults(int action, int player)
{
    int p = NormPlayer(action, player);
    if (p < 0) return false;
    ActionData& a = actions_[action];
    a.bind[p] = a.def[p];
    a.blocked[p].assign(a.bind[p].size(), 0);
    return true;
}

bool InputMapper::IsActionAtDefault(int action, int player) const
{
    int p = NormPlayer(action, player);
    if (p < 0) return true;
    return actions_[action].bind[p] == actions_[action].def[p];
}

bool InputMapper::ResetActionToDefaults(const std::string& n, int pl) { return ResetActionToDefaults(FindAction(n), pl); }
bool InputMapper::IsActionAtDefault(const std::string& n, int pl) const { return IsActionAtDefault(FindAction(n), pl); }

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------
bool InputMapper::IsDown(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p >= 0 && actions_[action].st[p].down;
}
bool InputMapper::WasPressed(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p >= 0 && actions_[action].st[p].pressed;
}
bool InputMapper::WasReleased(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p >= 0 && actions_[action].st[p].released;
}
float InputMapper::GetValue(int action, int player) const
{
    int p = NormPlayer(action, player);
    return p < 0 ? 0.0f : actions_[action].st[p].value;
}
bool InputMapper::IsDown(const std::string& n, int pl) const { return IsDown(FindAction(n), pl); }
bool InputMapper::WasPressed(const std::string& n, int pl) const { return WasPressed(FindAction(n), pl); }
bool InputMapper::WasReleased(const std::string& n, int pl) const { return WasReleased(FindAction(n), pl); }
float InputMapper::GetValue(const std::string& n, int pl) const { return GetValue(FindAction(n), pl); }

float InputMapper::GetAxis(int neg, int pos, int player) const
{
    return ClampF(GetValue(pos, player) - GetValue(neg, player), -1.0f, 1.0f);
}

void InputMapper::GetVector(int left, int right, int up, int down, int player,
                            float& x, float& y) const
{
    x = GetValue(right, player) - GetValue(left, player);
    y = GetValue(down, player) - GetValue(up, player);
    x = ClampF(x, -1.0f, 1.0f);
    y = ClampF(y, -1.0f, 1.0f);
    float len = std::sqrt(x * x + y * y);
    if (len > 1.0f) { x /= len; y /= len; }
}

// ---------------------------------------------------------------------------
// Contexts, suppression, thresholds
// ---------------------------------------------------------------------------
void InputMapper::SetContextEnabled(const std::string& name, bool enabled)
{
    contexts_[GetOrCreateContext(name)].enabled = enabled;
}

bool InputMapper::IsContextEnabled(const std::string& name) const
{
    auto it = ctxByName_.find(name);
    return it != ctxByName_.end() && contexts_[it->second].enabled;
}

void InputMapper::ReleaseAll()
{
    for (ActionData& a : actions_)
        for (int p = 0; p < kMaxPlayers; ++p)
        {
            InputActionState& st = a.st[p];
            st.released = st.down;
            st.down = false;
            st.pressed = false;
            st.value = 0.0f;
            a.blocked[p].assign(a.bind[p].size(), 1);
        }
}

void InputMapper::SetThresholds(float press, float release)
{
    press = ClampF(press, 0.05f, 1.0f);
    release = ClampF(release, 0.0f, press);
    press_ = press;
    release_ = release;
}

// ---------------------------------------------------------------------------
// Players and devices
// ---------------------------------------------------------------------------
void InputMapper::SetPlayerDevice(int player, const std::string& id)
{
    if (player >= 0 && player < kMaxPlayers) device_[player] = id;
}
const std::string& InputMapper::GetPlayerDevice(int player) const
{
    return (player >= 0 && player < kMaxPlayers) ? device_[player] : emptyString_;
}
int InputMapper::GetPlayerPadSlot(int player) const
{
    return (player >= 0 && player < maxPlayers_) ? slotOf_[player] : -1;
}
void InputMapper::SetPlayerDeadzone(int player, float dz)
{
    if (player >= 0 && player < kMaxPlayers) playerDeadzone_[player] = ClampF(dz, 0.0f, 0.95f);
}
float InputMapper::GetPlayerDeadzone(int player) const
{
    return (player >= 0 && player < kMaxPlayers) ? playerDeadzone_[player] : 0.20f;
}

bool InputMapper::PadNeutral(const InputPadState& p) const
{
    for (int i = 0; i < kInputMaxPadButtons; ++i)
        if (p.button[i]) return false;
    if (p.dpadX != 0 || p.dpadY != 0) return false;
    if (p.isGamepad)
    {
        // Raw devices rest at arbitrary axis positions (throttles), so only
        // standard gamepads are tested on their sticks and triggers.
        for (int s = 0; s < 2; ++s)
            for (int a = 0; a < 2; ++a)
                if (std::fabs(p.axis[s][a]) >= kCaptureAxisArm) return false;
        if (p.trigger[0] >= kCaptureAxisArm || p.trigger[1] >= kCaptureAxisArm) return false;
    }
    return true;
}

// Maps players to pad slots and keeps hotplugged pads quiet until neutral.
void InputMapper::ResolvePads()
{
    // Pad-level: a pad that just connected (or changed identity) is ignored
    // until nothing is held on it, so no "pressed" edge comes from it.
    // A device that merely moved to another slot (the driver re-enumerated)
    // is not new: its id was connected somewhere last frame.
    bool fresh[kInputMaxPads];
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        const InputPadState& pad = snap_.pad[i];
        fresh[i] = false;
        if (!pad.connected) continue;
        if (prevConnected_[i] && prevPadId_[i] == pad.id) continue;
        bool moved = false;
        if (!pad.id.empty())
            for (int j = 0; j < kInputMaxPads && !moved; ++j)
                moved = prevConnected_[j] && prevPadId_[j] == pad.id;
        fresh[i] = !moved;
    }
    bool movedQuarantine[kInputMaxPads];
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        movedQuarantine[i] = false;
        // Carry an existing quarantine along with the device that has it.
        if (snap_.pad[i].connected && !snap_.pad[i].id.empty() && !fresh[i] &&
            !(prevConnected_[i] && prevPadId_[i] == snap_.pad[i].id))
            for (int j = 0; j < kInputMaxPads; ++j)
                if (prevConnected_[j] && prevPadId_[j] == snap_.pad[i].id && padQuarantine_[j])
                    movedQuarantine[i] = true;
    }
    bool newQuarantine[kInputMaxPads];
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        const InputPadState& pad = snap_.pad[i];
        if (!pad.connected) { newQuarantine[i] = false; continue; }
        bool q;
        if (fresh[i]) q = true;
        else if (movedQuarantine[i]) q = true;
        else if (prevConnected_[i] && prevPadId_[i] == pad.id) q = padQuarantine_[i];
        else q = false;                       // moved device that had no quarantine
        if (q && PadNeutral(pad)) q = false;
        newQuarantine[i] = q;
    }
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        const InputPadState& pad = snap_.pad[i];
        padQuarantine_[i] = newQuarantine[i];
        prevConnected_[i] = pad.connected;
        if (pad.connected && prevPadId_[i] != pad.id) prevPadId_[i] = pad.id;
    }

    // Player -> slot. Assignments first, then auto players in player order.
    bool claimed[kInputMaxPads] = {};
    int newSlot[kMaxPlayers];
    for (int p = 0; p < kMaxPlayers; ++p) newSlot[p] = -1;
    for (int p = 0; p < maxPlayers_; ++p)
    {
        if (device_[p].empty()) continue;
        for (int i = 0; i < kInputMaxPads; ++i)
            if (snap_.pad[i].connected && snap_.pad[i].id == device_[p])
            {
                newSlot[p] = i;
                claimed[i] = true;
                break;
            }
    }
    // Sticky auto: an auto player keeps the pad it had last (wherever the
    // driver put it now) while that pad is connected and not explicitly
    // assigned to someone else. A player without a pad takes its old pad back
    // only if nobody holds it now.
    for (int p = 0; p < maxPlayers_; ++p)
    {
        if (!device_[p].empty() || playerLastId_[p].empty()) continue;
        for (int i = 0; i < kInputMaxPads; ++i)
            if (snap_.pad[i].connected && !claimed[i] && snap_.pad[i].id == playerLastId_[p])
            {
                newSlot[p] = i;
                claimed[i] = true;
                break;
            }
    }
    // Everyone still without a pad: the lowest connected pad nobody has.
    for (int p = 0; p < maxPlayers_; ++p)
    {
        if (!device_[p].empty() || newSlot[p] >= 0) continue;
        for (int i = 0; i < kInputMaxPads; ++i)
            if (snap_.pad[i].connected && !claimed[i])
            {
                newSlot[p] = i;
                claimed[i] = true;
                break;
            }
    }

    // Player-level: switching a player to a different physical pad is also
    // quiet until that pad is neutral.
    for (int p = 0; p < kMaxPlayers; ++p)
    {
        slotOf_[p] = newSlot[p];
        if (newSlot[p] < 0)
        {
            playerPadId_[p].clear();
            playerQuarantine_[p] = false;
            continue;
        }
        const InputPadState& pad = snap_.pad[newSlot[p]];
        if (playerPadId_[p] != pad.id)
        {
            playerQuarantine_[p] = true;
            playerPadId_[p] = pad.id;
        }
        if (playerLastId_[p] != pad.id) playerLastId_[p] = pad.id;
        if (playerQuarantine_[p] && PadNeutral(pad)) playerQuarantine_[p] = false;
    }
}

const InputPadState* InputMapper::PlayerPad(int player) const
{
    if (player < 0 || player >= maxPlayers_) return nullptr;
    int slot = slotOf_[player];
    if (slot < 0) return nullptr;
    if (padQuarantine_[slot] || playerQuarantine_[player]) return &neutralPad_;
    return &snap_.pad[slot];
}

// ---------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------
bool InputMapper::IsModifierKey(int code)
{
    return (code >= kInputKeyLShift && code <= kInputKeyRAlt) || (code >= 0x10 && code <= 0x12);
}

unsigned InputMapper::HeldMods() const
{
    const bool* k = snap_.key;
    unsigned m = 0;
    if (k[kInputKeyLCtrl] || k[kInputKeyRCtrl] || k[0x11]) m |= kModCtrl;
    if (k[kInputKeyLShift] || k[kInputKeyRShift] || k[0x10]) m |= kModShift;
    if (k[kInputKeyLAlt] || k[kInputKeyRAlt] || k[0x12]) m |= kModAlt;
    return m;
}

void InputMapper::BuildModifierTable()
{
    heldMods_ = HeldMods();
    std::memset(present_, 0, sizeof(present_));
    for (int i = 0; i < kInputMaxPads; ++i) chordSup_[i] = 0;
    for (const ActionData& a : actions_)
    {
        if (!contexts_[a.ctx].enabled) continue;
        const int np = PlayerCount(a);
        for (int p = 0; p < np; ++p)
            for (const InputBinding& b : a.bind[p])
            {
                // Pad chord fully held on a pad: its button and its modifier
                // button are silenced for plain bindings on that same pad.
                if (b.source == InputSource::PadButton && b.padModifier >= 0 &&
                    b.padModifier < kPadBtnCount && b.code >= 0 && b.code < kPadBtnCount)
                {
                    const unsigned short bits = (unsigned short)((1u << b.code) | (1u << b.padModifier));
                    for (int s = 0; s < kInputMaxPads; ++s)
                    {
                        const InputPadState& pad = snap_.pad[s];
                        if (!pad.connected || !pad.isGamepad || padQuarantine_[s]) continue;
                        bool reads;
                        if (b.pad == kPadAny) reads = true;
                        else
                        {
                            const int owner = (b.pad == kPadOwn) ? p : b.pad;
                            reads = owner >= 0 && owner < maxPlayers_ && slotOf_[owner] == s &&
                                    !playerQuarantine_[owner];
                        }
                        if (reads && StdButtonDown(pad, b.code) && StdButtonDown(pad, b.padModifier))
                            chordSup_[s] = (unsigned short)(chordSup_[s] | bits);
                    }
                    continue;
                }
                if (b.source != InputSource::Key) continue;
                if (b.code < 0 || b.code >= kInputMaxKeys || IsModifierKey(b.code)) continue;
                if (!snap_.key[b.code] || (b.mods & ~heldMods_) != 0) continue;
                present_[b.code] = (unsigned char)(present_[b.code] | (1u << (b.mods & 7u)));
            }
    }
}

bool InputMapper::StdButtonDown(const InputPadState& p, int code) const
{
    switch (code)
    {
    case kPadBtnDpadUp:    return p.button[10] || p.dpadY < 0;
    case kPadBtnDpadDown:  return p.button[11] || p.dpadY > 0;
    case kPadBtnDpadLeft:  return p.button[12] || p.dpadX < 0;
    case kPadBtnDpadRight: return p.button[13] || p.dpadX > 0;
    case kPadBtnLT:        return p.button[14] || p.trigger[0] >= press_;
    case kPadBtnRT:        return p.button[15] || p.trigger[1] >= press_;
    default:
        return code >= 0 && code < 10 && p.button[code];
    }
}

float InputMapper::EvalAxisValue(float v, const InputBinding& b, bool shaped, int player) const
{
    if (b.invert) v = -v;
    float dz = b.deadzone;
    if (dz < 0.0f)
    {
        // A shaped stick (or trigger) already has its dead zone; applying it
        // twice would stretch the travel. A binding's own dead zone always applies.
        dz = shaped ? 0.0f : playerDeadzone_[(player >= 0 && player < kMaxPlayers) ? player : 0];
    }
    v = ApplyDeadzone(v, dz);
    if (b.direction < 0) return ClampF(-v, 0.0f, 1.0f);
    if (b.direction > 0) return ClampF(v, 0.0f, 1.0f);
    return ClampF(v, -1.0f, 1.0f);
}

float InputMapper::EvalPadBinding(const InputBinding& b, const InputPadState& p, int player) const
{
    if (!p.connected) return 0.0f;
    switch (b.source)
    {
    case InputSource::PadButton:
    {
        if (!p.isGamepad || b.code < 0 || b.code >= kPadBtnCount) return 0.0f;
        if (!StdButtonDown(p, b.code)) return 0.0f;
        if (b.padModifier >= 0)
        {
            if (b.padModifier >= kPadBtnCount || !StdButtonDown(p, b.padModifier)) return 0.0f;
        }
        return 1.0f;
    }
    case InputSource::PadAxis:
    {
        if (!p.isGamepad || b.code < 0 || b.code >= kPadAxisCount) return 0.0f;
        if (b.code >= kPadAxisLeftTrigger)
            return EvalAxisValue(p.trigger[b.code - kPadAxisLeftTrigger], b, p.triggersShaped, player);
        return EvalAxisValue(p.axis[b.code / 2][b.code % 2], b, p.stickShaped[b.code / 2], player);
    }
    case InputSource::JoyButton:
        if (b.code < 0 || b.code >= kInputMaxPadButtons) return 0.0f;
        return p.button[b.code] ? 1.0f : 0.0f;
    case InputSource::JoyAxis:
        if (b.stick < 0 || b.stick >= kInputMaxPadSticks || b.stick >= p.numSticks) return 0.0f;
        if (b.axis < 0 || b.axis >= kInputMaxPadAxes || b.axis >= p.numAxes[b.stick]) return 0.0f;
        return EvalAxisValue(p.axis[b.stick][b.axis], b, p.stickShaped[b.stick], player);
    case InputSource::JoyHat:
    {
        if (b.stick < 0 || b.stick >= kInputMaxPadSticks || b.stick >= p.numSticks) return 0.0f;
        if (p.numAxes[b.stick] < 2) return 0.0f;
        const float x = p.axis[b.stick][0], y = p.axis[b.stick][1];
        switch (b.code)
        {
        case 1: return x <= -0.5f ? 1.0f : 0.0f;
        case 2: return y >= 0.5f ? 1.0f : 0.0f;
        case 3: return x >= 0.5f ? 1.0f : 0.0f;
        case 4: return y <= -0.5f ? 1.0f : 0.0f;
        }
        return 0.0f;
    }
    default:
        return 0.0f;
    }
}

int InputMapper::SlotOfPad(const InputPadState& p) const
{
    if (&p >= snap_.pad && &p < snap_.pad + kInputMaxPads) return (int)(&p - snap_.pad);
    return -1;
}

// One pad's value for a binding. A plain button whose pad currently holds a
// chord that uses it reads as withheld: the held value is returned with
// chordHeld set, so the caller can gate it (ignore until released).
float InputMapper::EvalPadSlot(const InputBinding& b, const InputPadState& p, int player, bool& chordHeld) const
{
    chordHeld = false;
    const float v = EvalPadBinding(b, p, player);
    if (v != 0.0f && b.source == InputSource::PadButton && b.padModifier < 0 &&
        b.code >= 0 && b.code < kPadBtnCount)
    {
        const int slot = SlotOfPad(p);
        if (slot >= 0 && ((chordSup_[slot] >> b.code) & 1u)) chordHeld = true;
    }
    return v;
}

float InputMapper::EvalBinding(const InputBinding& b, int player, bool* chordHeld) const
{
    if (chordHeld) *chordHeld = false;
    switch (b.source)
    {
    case InputSource::Key:
    {
        if (b.code < 0 || b.code >= kInputMaxKeys || !snap_.key[b.code]) return 0.0f;
        if ((b.mods & ~heldMods_) != 0) return 0.0f;
        if (!IsModifierKey(b.code))
        {
            // A binding with more modifiers on this key, fully held, wins.
            const unsigned pr = present_[b.code];
            for (unsigned m = 0; m < 8; ++m)
                if ((pr >> m & 1u) && m != (b.mods & 7u) && (m & b.mods) == (b.mods & 7u))
                    return 0.0f;
        }
        return 1.0f;
    }
    case InputSource::MouseButton:
        return (b.code >= 0 && b.code < kInputMaxMouseButtons && snap_.mouseButton[b.code]) ? 1.0f : 0.0f;
    case InputSource::MouseWheel:
        if (b.direction > 0) return snap_.wheelDelta > 0 ? 1.0f : 0.0f;
        if (b.direction < 0) return snap_.wheelDelta < 0 ? 1.0f : 0.0f;
        return snap_.wheelDelta != 0 ? 1.0f : 0.0f;
    case InputSource::PadButton:
    case InputSource::PadAxis:
    case InputSource::JoyButton:
    case InputSource::JoyAxis:
    case InputSource::JoyHat:
    {
        if (b.pad == kPadAny)
        {
            // The strongest pad that is not withheld by a chord; if only
            // withheld pads hold it, report that (flagged) so it gets gated.
            float best = 0.0f, withheld = 0.0f;
            for (int i = 0; i < kInputMaxPads; ++i)
            {
                if (!snap_.pad[i].connected || padQuarantine_[i]) continue;
                bool held = false;
                const float v = EvalPadSlot(b, snap_.pad[i], player, held);
                if (held) { if (std::fabs(v) > std::fabs(withheld)) withheld = v; }
                else if (std::fabs(v) > std::fabs(best)) best = v;
            }
            if (best == 0.0f && withheld != 0.0f)
            {
                if (chordHeld) *chordHeld = true;
                return withheld;
            }
            return best;
        }
        const int owner = (b.pad == kPadOwn) ? player : b.pad;
        const InputPadState* p = PlayerPad(owner);
        if (!p) return 0.0f;
        bool held = false;
        const float v = EvalPadSlot(b, *p, owner, held);
        if (held && chordHeld) *chordHeld = true;
        return v;
    }
    default:
        return 0.0f;
    }
}

void InputMapper::EvaluateActions(bool captureGated)
{
    for (ActionData& a : actions_)
    {
        const bool gateAll = captureGated || !contexts_[a.ctx].enabled;
        const int np = PlayerCount(a);
        for (int p = 0; p < np; ++p)
        {
            InputActionState& st = a.st[p];
            const bool wasDown = st.down;
            float best = 0.0f;
            const std::vector<InputBinding>& bl = a.bind[p];
            std::vector<unsigned char>& blk = a.blocked[p];
            for (size_t i = 0; i < bl.size() && i < blk.size(); ++i)
            {
                bool chordHeld = false;
                const float v = EvalBinding(bl[i], p, &chordHeld);
                const bool mag = std::fabs(v) >= release_;
                // While a binding is not being read, remember whether it is
                // held; it then stays ignored until it is let go.
                if (gateAll || chordHeld || (suppressed_ && bl[i].source == InputSource::Key))
                {
                    blk[i] = mag ? 1 : 0;
                    continue;
                }
                if (blk[i])
                {
                    if (!mag) blk[i] = 0;
                    continue;
                }
                if (std::fabs(v) > std::fabs(best)) best = v;
            }
            st.value = best;
            const float m = std::fabs(best);
            const bool down = wasDown ? (m >= release_ && m > 0.0f) : (m >= press_);
            st.down = down;
            st.pressed = down && !wasDown;
            st.released = !down && wasDown;
        }
    }
}

void InputMapper::Update(float dt)
{
    if (backend_) backend_->Poll(poll_);
    else poll_ = InputSnapshot();
    Update(poll_, dt);
}

void InputMapper::Update(const InputSnapshot& snap, float dt)
{
    if (!(dt > 0.0f)) dt = 0.001f;
    if (dt > 0.25f) dt = 0.25f;
    dt_ = dt;
    if (&snap != &snap_) snap_ = snap;
    ResolvePads();
    BuildModifierTable();
    const bool gated = capActive_;       // the frame a capture ends is still gated
    ProcessCapture(dt);
    EvaluateActions(gated);
}

// ---------------------------------------------------------------------------
// Capture
// ---------------------------------------------------------------------------
bool InputMapper::StartCapture(int action, int player, int slot, unsigned flags, float timeout)
{
    int p = NormPlayer(action, player);
    if (p < 0 || slot < 0 || slot >= kMaxBindings || (flags & kCaptureAll) == 0) return false;
    capActive_ = true;
    capAction_ = action;
    capPlayer_ = p;
    capSlot_ = slot;
    capFlags_ = flags & kCaptureAll;
    capTimeLeft_ = timeout > 0.0f ? timeout : 1.0e9f;
    capArmed_ = false;
    capStarted_ = false;
    capLoneMod_ = -1;
    capResult_ = InputCaptureResult();
    return true;
}

bool InputMapper::StartCapture(const std::string& action, int player, int slot, unsigned flags, float timeout)
{
    return StartCapture(FindAction(action), player, slot, flags, timeout);
}

void InputMapper::CancelCapture()
{
    if (capActive_) FinishCapture(InputCaptureStatus::Cancelled, nullptr);
}

void InputMapper::FinishCapture(InputCaptureStatus status, const InputBinding* b)
{
    capActive_ = false;
    capResult_ = InputCaptureResult();
    capResult_.status = status;
    capResult_.action = capAction_;
    capResult_.player = capPlayer_;
    capResult_.slot = capSlot_;
    if (status == InputCaptureStatus::Captured && b)
    {
        capResult_.binding = *b;
        if (SetBinding(capAction_, capPlayer_, capSlot_, *b))
        {
            // The input is still held: ignore it until it is let go.
            ActionData& a = actions_[capAction_];
            const int p = a.perPlayer ? capPlayer_ : 0;
            if (capSlot_ < (int)a.blocked[p].size()) a.blocked[p][capSlot_] = 1;
        }
    }
}

bool InputMapper::CaptureFromKeyboard(InputBinding& out)
{
    for (int k = 0; k < kInputMaxKeys; ++k)
    {
        if (!snap_.key[k] || IsModifierKey(k) || k == capCancelKey_) continue;
        out = InputBinding();
        out.source = InputSource::Key;
        out.code = k;
        out.mods = heldMods_;
        return true;
    }
    // A modifier on its own counts when it is released with nothing else pressed.
    bool anyMod = false;
    for (int i = 0; i < 6; ++i)
    {
        const bool d = snap_.key[kInputKeyLShift + i];
        if (d && !capPrevMod_[i]) capLoneMod_ = kInputKeyLShift + i;
        capPrevMod_[i] = d;
        anyMod = anyMod || d;
    }
    if (!anyMod && capLoneMod_ >= 0)
    {
        out = InputBinding();
        out.source = InputSource::Key;
        out.code = capLoneMod_;
        capLoneMod_ = -1;
        return true;
    }
    return false;
}

bool InputMapper::CaptureFromMouse(InputBinding& out)
{
    for (int m = 0; m < kInputMaxMouseButtons; ++m)
        if (snap_.mouseButton[m])
        {
            out = InputBinding();
            out.source = InputSource::MouseButton;
            out.code = m;
            return true;
        }
    if (snap_.wheelDelta != 0)
    {
        out = InputBinding();
        out.source = InputSource::MouseWheel;
        out.direction = snap_.wheelDelta > 0 ? 1 : -1;
        return true;
    }
    return false;
}

bool InputMapper::CaptureFromPads(InputBinding& out)
{
    const bool perPlayer = actions_[capAction_].perPlayer;
    const int padField = perPlayer ? kPadOwn : kPadAny;
    for (int slot = 0; slot < kInputMaxPads; ++slot)
    {
        const InputPadState& p = snap_.pad[slot];
        if (!p.connected || padQuarantine_[slot]) continue;
        // A per-player action only takes its own player's pad, so players
        // cannot bind each other's pads by accident.
        if (perPlayer && slot != slotOf_[capPlayer_]) continue;
        InputBinding b;
        b.pad = padField;
        if (p.isGamepad)
        {
            for (int i = 0; i < 10; ++i)
                if (p.button[i]) { b.source = InputSource::PadButton; b.code = i; out = b; return true; }
            for (int c = kPadBtnDpadUp; c <= kPadBtnRT; ++c)
                if (StdButtonDown(p, c)) { b.source = InputSource::PadButton; b.code = c; out = b; return true; }
            for (int st = 0; st < 2; ++st)
                for (int ax = 0; ax < 2; ++ax)
                {
                    const float v = p.axis[st][ax];
                    if (std::fabs(v) >= kCaptureAxisHit)
                    {
                        b.source = InputSource::PadAxis;
                        b.code = st * 2 + ax;
                        b.direction = v < 0 ? -1 : 1;
                        out = b;
                        return true;
                    }
                }
        }
        else
        {
            for (int i = 0; i < kInputMaxPadButtons; ++i)
                if (p.button[i]) { b.source = InputSource::JoyButton; b.code = i; out = b; return true; }
            for (int st = 0; st < p.numSticks && st < kInputMaxPadSticks; ++st)
                for (int ax = 0; ax < p.numAxes[st] && ax < kInputMaxPadAxes; ++ax)
                {
                    const float d = p.axis[st][ax] - capBase_[slot][st][ax];
                    if (std::fabs(d) >= kCaptureAxisHit)
                    {
                        b.source = InputSource::JoyAxis;
                        b.stick = st;
                        b.axis = ax;
                        b.direction = d < 0 ? -1 : 1;
                        out = b;
                        return true;
                    }
                }
        }
    }
    return false;
}

void InputMapper::ProcessCapture(float dt)
{
    if (!capActive_) return;
    if (!capStarted_)
    {
        capStarted_ = true;
        capPrevCancel_ = capCancelKey_ >= 0 && capCancelKey_ < kInputMaxKeys && snap_.key[capCancelKey_];
        for (int s = 0; s < kInputMaxPads; ++s)
            for (int st = 0; st < kInputMaxPadSticks; ++st)
                for (int ax = 0; ax < kInputMaxPadAxes; ++ax)
                    capBase_[s][st][ax] = snap_.pad[s].axis[st][ax];
    }
    const bool cd = capCancelKey_ >= 0 && capCancelKey_ < kInputMaxKeys && snap_.key[capCancelKey_];
    const bool cancelEdge = cd && !capPrevCancel_;
    capPrevCancel_ = cd;
    if (cancelEdge)
    {
        FinishCapture(InputCaptureStatus::Cancelled, nullptr);
        return;
    }
    capTimeLeft_ -= dt;

    InputBinding found;
    bool have = false;
    if (!capArmed_)
    {
        // Wait until everything is let go, so the Enter or A that started the
        // capture is not captured.
        bool neutral = true;
        if (capFlags_ & kCaptureKeyboard)
            for (int k = 0; k < kInputMaxKeys && neutral; ++k)
                if (snap_.key[k]) neutral = false;
        if ((capFlags_ & kCaptureMouse) && neutral)
            for (int m = 0; m < kInputMaxMouseButtons; ++m)
                if (snap_.mouseButton[m]) neutral = false;
        if ((capFlags_ & kCapturePad) && neutral)
            for (int s = 0; s < kInputMaxPads; ++s)
                if (snap_.pad[s].connected && !PadNeutral(snap_.pad[s])) neutral = false;
        if (neutral)
        {
            capArmed_ = true;
            capLoneMod_ = -1;
            for (bool& b : capPrevMod_) b = false;
        }
    }
    else
    {
        if (capFlags_ & kCaptureKeyboard) have = CaptureFromKeyboard(found);
        if (!have && (capFlags_ & kCaptureMouse)) have = CaptureFromMouse(found);
        if (!have && (capFlags_ & kCapturePad)) have = CaptureFromPads(found);
    }
    if (have) { FinishCapture(InputCaptureStatus::Captured, &found); return; }
    if (capTimeLeft_ <= 0.0f) FinishCapture(InputCaptureStatus::TimedOut, nullptr);
}

// ---------------------------------------------------------------------------
// Conflicts
// ---------------------------------------------------------------------------
std::vector<InputConflict> InputMapper::FindConflicts(int action, int player, const InputBinding& b) const
{
    std::vector<InputConflict> r;
    int p0 = NormPlayer(action, player);
    if (p0 < 0 || b.source == InputSource::None) return r;
    const bool shared = InputBindingIsKeyboardOrMouse(b);
    const int ctx = actions_[action].ctx;
    for (int ai = 0; ai < (int)actions_.size(); ++ai)
    {
        const ActionData& a = actions_[ai];
        if (a.ctx != ctx) continue;
        const int np = PlayerCount(a);
        for (int p = 0; p < np; ++p)
        {
            if (ai == action && p == p0) continue;
            if (!shared && p != p0) continue;
            for (int s = 0; s < (int)a.bind[p].size(); ++s)
                if (InputBindingSameInput(a.bind[p][s], b))
                {
                    InputConflict c;
                    c.action = ai; c.player = p; c.slot = s;
                    r.push_back(c);
                }
        }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------
void InputMapper::Serialize(std::vector<std::pair<std::string, std::string>>& out) const
{
    out.push_back({ "version", "1" });
    out.push_back({ "press_threshold", Fmt2(press_) });
    out.push_back({ "release_threshold", Fmt2(release_) });
    for (int p = 0; p < maxPlayers_; ++p)
    {
        out.push_back({ PlayerKey(p + 1, "device"), device_[p].empty() ? std::string("auto") : device_[p] });
        out.push_back({ PlayerKey(p + 1, "deadzone"), Fmt2(playerDeadzone_[p]) });
    }
    for (const ActionData& a : actions_)
    {
        const int np = PlayerCount(a);
        for (int p = 0; p < np; ++p)
        {
            std::string key = a.name;
            if (p > 0) key += ".p" + std::to_string(p + 1);
            out.push_back({ key, InputBindingListToText(a.bind[p]) });
        }
    }
}

int InputMapper::Deserialize(const InputLookupFn& lookup)
{
    loadReport_ = InputLoadReport();
    if (!lookup) return 0;
    std::string v;
    float f = 0.0f;
    float pr = press_, rl = release_;
    if (lookup("press_threshold", v) && ParseFloat(v, f)) pr = f;
    if (lookup("release_threshold", v) && ParseFloat(v, f)) rl = f;
    SetThresholds(pr, rl);
    for (int p = 0; p < maxPlayers_; ++p)
    {
        if (lookup(PlayerKey(p + 1, "device"), v))
        {
            v = Trimmed(v);
            device_[p] = (v == "auto" || v == "none") ? std::string() : v;
        }
        if (lookup(PlayerKey(p + 1, "deadzone"), v) && ParseFloat(v, f)) SetPlayerDeadzone(p, f);
    }
    int applied = 0;
    std::vector<InputBinding> list;
    for (ActionData& a : actions_)
    {
        const int np = PlayerCount(a);
        for (int p = 0; p < np; ++p)
        {
            std::string key = a.name;
            if (p > 0) key += ".p" + std::to_string(p + 1);
            if (!lookup(key, v)) continue;
            int bad = 0;
            int good = InputBindingListFromText(v, list, &bad);
            loadReport_.badTokens += bad;
            if (good == 0 && bad > 0) continue;       // all garbage: keep what we have
            a.bind[p] = list;
            a.blocked[p].assign(list.size(), 0);
            ++applied;
        }
    }
    loadReport_.actionsLoaded = applied;
    return applied;
}

namespace
{

// Old section naming: base + "." + name with every odd character as '_'.
std::string LegacySectionName(const std::string& base, const std::string& action)
{
    std::string out = base + ".";
    for (char c : action)
    {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-';
        out.push_back(ok ? c : '_');
    }
    return out;
}

bool ConvertLegacy(const std::vector<std::string>& f, bool perPlayer, InputBinding& b)
{
    // type, deviceIndex, stick, axis, code, direction, deadzone, invert
    int dev = 0, stick = 0, axis = 0, code = 0, dir = 0, inv = 0;
    float dz = 0.0f;
    if (!ParseInt(f[1], dev) || !ParseInt(f[2], stick) || !ParseInt(f[3], axis) ||
        !ParseInt(f[4], code) || !ParseInt(f[5], dir) || !ParseFloat(f[6], dz) || !ParseInt(f[7], inv))
        return false;
    b = InputBinding();
    // Device 0 meant "the first pad": per-player actions follow their own
    // player's pad, the rest listen to any pad.
    b.pad = (dev == 0) ? (perPlayer ? kPadOwn : kPadAny) : ((dev > 0 && dev < InputMapper::kMaxPlayers) ? dev : kPadAny);
    b.direction = dir < 0 ? -1 : (dir > 0 ? 1 : 0);
    b.invert = inv != 0;
    // The old default of 0.20 meant "use the player's value".
    b.deadzone = (dz > 0.0f && dz <= 0.99f && std::fabs(dz - 0.2f) > 0.001f) ? dz : -1.0f;
    const std::string& t = f[0];
    if (t == "KeyboardKey")
    {
        if (code < 0 || code >= kInputMaxKeys) return false;
        b.source = InputSource::Key; b.code = code; b.direction = 0; b.deadzone = -1; b.invert = false; b.pad = kPadOwn;
        return true;
    }
    if (t == "MouseButton")
    {
        if (code < 0 || code >= kInputMaxMouseButtons) return false;
        b.source = InputSource::MouseButton; b.code = code; b.direction = 0; b.deadzone = -1; b.invert = false; b.pad = kPadOwn;
        return true;
    }
    if (t == "MouseWheel")
    {
        b.source = InputSource::MouseWheel; b.direction = dir < 0 ? -1 : 1; b.deadzone = -1; b.invert = false; b.pad = kPadOwn;
        return true;
    }
    if (t == "JoyButton")
    {
        b.direction = 0; b.deadzone = -1; b.invert = false;
        if (code >= 0 && code < kPadBtnCount) { b.source = InputSource::PadButton; b.code = code; return true; }
        if (code >= kPadBtnCount && code < kInputMaxPadButtons) { b.source = InputSource::JoyButton; b.code = code; return true; }
        return false;
    }
    if (t == "JoyAxis")
    {
        if (stick >= 0 && stick <= 1 && axis >= 0 && axis <= 1)
        {
            b.source = InputSource::PadAxis; b.code = stick * 2 + axis;
            return true;
        }
        if (stick < 0 || stick >= kInputMaxPadSticks || axis < 0 || axis >= kInputMaxPadAxes) return false;
        b.source = InputSource::JoyAxis; b.stick = stick; b.axis = axis;
        return true;
    }
    if (t == "JoyHat")
    {
        b.direction = 0; b.deadzone = -1; b.invert = false;
        if (code < 1 || code > 4) return false;
        if (stick == 0)
        {
            static const int dpad[5] = { 0, kPadBtnDpadLeft, kPadBtnDpadDown, kPadBtnDpadRight, kPadBtnDpadUp };
            b.source = InputSource::PadButton; b.code = dpad[code];
            return true;
        }
        if (stick < 0 || stick >= kInputMaxPadSticks) return false;
        b.source = InputSource::JoyHat; b.stick = stick; b.code = code;
        return true;
    }
    return false;
}

} // namespace

int InputMapper::ImportLegacy(const InputLegacyLookupFn& lookup, const std::string& base)
{
    loadReport_ = InputLoadReport();
    loadReport_.legacy = true;
    if (!lookup) return 0;
    std::string v;
    float f = 0.0f;
    for (int p = 0; p < kMaxPlayers; ++p)
        if (lookup(base, "player_" + std::to_string(p) + "_deadzone", v) && ParseFloat(v, f))
            SetPlayerDeadzone(p, f);
    int count = 0;
    if (!lookup(base, "action_count", v) || !ParseInt(v, count)) return 0;
    if (count > 512) count = 512;
    int applied = 0;
    for (int i = 0; i < count; ++i)
    {
        if (!lookup(base, "action_" + std::to_string(i), v)) continue;
        const std::string name = Trimmed(v);
        const int h = FindAction(name);
        if (h < 0) continue;                      // an action this program no longer has
        const std::string section = LegacySectionName(base, name);
        int bc = 0;
        // Listed but without a count: the old writer always wrote one, so
        // this is damage, not "unbound". Keep the defaults.
        if (!lookup(section, "binding_count", v) || !ParseInt(v, bc)) continue;
        if (bc > 64) bc = 64;
        std::vector<InputBinding> list;
        for (int bi = 0; bi < bc; ++bi)
        {
            if (!lookup(section, "binding_" + std::to_string(bi), v)) continue;
            std::vector<std::string> fields;
            size_t pos = 0;
            for (;;)
            {
                size_t c = v.find(',', pos);
                fields.push_back(Trimmed(v.substr(pos, c == std::string::npos ? std::string::npos : c - pos)));
                if (c == std::string::npos) break;
                pos = c + 1;
            }
            InputBinding b;
            if (fields.size() < 8 || !ConvertLegacy(fields, actions_[h].perPlayer, b))
            {
                ++loadReport_.badTokens;
                continue;
            }
            if ((int)list.size() < kMaxBindings) list.push_back(b);
        }
        actions_[h].bind[0] = list;
        actions_[h].blocked[0].assign(list.size(), 0);
        ++applied;
    }
    loadReport_.actionsLoaded = applied;
    return applied;
}

void InputMapper::CopyConfigFrom(const InputMapper& o)
{
    press_ = o.press_;
    release_ = o.release_;
    for (int p = 0; p < kMaxPlayers; ++p)
    {
        device_[p] = o.device_[p];
        playerDeadzone_[p] = o.playerDeadzone_[p];
    }
    for (ActionData& a : actions_)
    {
        const int oi = o.FindAction(a.name);
        if (oi < 0) continue;
        for (int p = 0; p < kMaxPlayers; ++p)
        {
            a.bind[p] = o.actions_[oi].bind[p];
            a.blocked[p].assign(a.bind[p].size(), 0);
        }
    }
}

bool InputMapper::ConfigEquals(const InputMapper& o) const
{
    if (press_ != o.press_ || release_ != o.release_) return false;
    for (int p = 0; p < kMaxPlayers; ++p)
        if (device_[p] != o.device_[p] || playerDeadzone_[p] != o.playerDeadzone_[p]) return false;
    for (const ActionData& a : actions_)
    {
        const int oi = o.FindAction(a.name);
        if (oi < 0) return false;
        for (int p = 0; p < kMaxPlayers; ++p)
            if (!(a.bind[p] == o.actions_[oi].bind[p])) return false;
    }
    return true;
}
