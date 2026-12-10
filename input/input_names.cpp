// input_names.cpp -- binding text parse/format and display names.
// Standard library only; the key table lives in input_names.h.
#include "input_names.h"

#include <cstdio>
#include <cstring>

namespace
{

const char* const kPadButtonNames[kPadBtnCount] = {
    "a", "b", "x", "y", "lb", "rb", "back", "start", "lstick", "rstick",
    "dpadup", "dpaddown", "dpadleft", "dpadright", "lt", "rt"
};
const char* const kPadButtonDisplay[kPadBtnCount] = {
    "A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Left Stick Click", "Right Stick Click",
    "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right", "LT", "RT"
};
const char* const kPadAxisNames[kPadAxisCount] = {
    "leftx", "lefty", "rightx", "righty", "lt", "rt"
};

struct KeyAlias { const char* alias; const char* name; };
const KeyAlias kKeyAliases[] = {
    { "escape", "esc" }, { "return", "enter" }, { "del", "delete" }, { "ins", "insert" },
    { "pgup", "pageup" }, { "pgdn", "pagedown" }, { "bksp", "backspace" },
    { "grave", "tilde" }, { "backquote", "tilde" }, { "dot", "period" }, { "stop", "period" },
    { "openbrace", "lbracket" }, { "closebrace", "rbracket" }, { "colon", "semicolon" },
    { "prtscr", "printscreen" }, { "lcontrol", "lctrl" }, { "rcontrol", "rctrl" },
    { "lmenu", "lalt" }, { "rmenu", "ralt" }, { "altgr", "ralt" },
    { "scrlock", "scrolllock" },
    // typed by hand: a bare modifier name means the left key
    { "ctrl", "lctrl" }, { "control", "lctrl" }, { "shift", "lshift" }, { "alt", "lalt" },
    { "spacebar", "space" }, { "caps", "capslock" }, { "apostrophe", "quote" },
    { "leftbracket", "lbracket" }, { "rightbracket", "rbracket" }, { "printscr", "printscreen" },
    { "prtsc", "printscreen" }, { "bs", "backspace" }, { "pagedn", "pagedown" },
    { "numpadenter", "numenter" }, { "numpadplus", "numplus" }, { "numpadminus", "numminus" },
    { "numpaddivide", "numdivide" }, { "numpadmultiply", "nummultiply" },
};

std::string Lower(const std::string& s)
{
    std::string r = s;
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return r;
}

std::string Trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

// Digits only, at most 6 of them.
bool ParseUInt(const std::string& s, int& v)
{
    if (s.empty() || s.size() > 6) return false;
    int r = 0;
    for (char c : s)
    {
        if (c < '0' || c > '9') return false;
        r = r * 10 + (c - '0');
    }
    v = r;
    return true;
}

// digits [. digits], locale independent. Result must be 0..0.99.
bool ParseDeadzone(const std::string& s, float& out)
{
    if (s.empty() || s.size() > 8) return false;
    size_t dot = s.find('.');
    std::string whole = (dot == std::string::npos) ? s : s.substr(0, dot);
    std::string frac = (dot == std::string::npos) ? std::string() : s.substr(dot + 1);
    if (dot != std::string::npos && frac.empty()) return false;
    if (whole.empty()) whole = "0";
    int w = 0;
    if (!ParseUInt(whole, w) || w > 1) return false;
    double v = (double)w, scale = 0.1;
    for (char c : frac)
    {
        if (c < '0' || c > '9') return false;
        v += (c - '0') * scale;
        scale *= 0.1;
    }
    if (v > 0.99) return false;
    out = (float)v;
    return true;
}

std::string FormatDeadzone(float dz)
{
    int h = (int)(dz * 100.0f + 0.5f);
    if (h < 0) h = 0;
    if (h > 99) h = 99;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0.%02d", h);
    return buf;
}

int FindPadButton(const std::string& n)
{
    for (int i = 0; i < kPadBtnCount; ++i)
        if (n == kPadButtonNames[i]) return i;
    return -1;
}

// Axis name only (no sign). -1 if none.
int FindPadAxis(const std::string& n)
{
    for (int i = 0; i < kPadAxisCount; ++i)
        if (n == kPadAxisNames[i]) return i;
    return -1;
}

// "pad", "pad2", "pad*" for base "pad".
bool ParsePadPrefix(const std::string& prefix, const char* base, int& pad)
{
    size_t bl = std::strlen(base);
    if (prefix.compare(0, bl, base) != 0) return false;
    std::string rest = prefix.substr(bl);
    if (rest.empty()) { pad = kPadOwn; return true; }
    if (rest == "*") { pad = kPadAny; return true; }
    int n = 0;
    if (!ParseUInt(rest, n) || n < 1 || n > InputMapper::kMaxPlayers) return false;
    pad = n - 1;
    return true;
}

std::string PadPrefixText(const char* base, int pad)
{
    std::string r = base;
    if (pad == kPadAny) r += "*";
    else if (pad >= 0) r += std::to_string(pad + 1);
    return r + ":";
}

bool ParseKeyBody(std::string body, InputBinding& out)
{
    unsigned mods = 0;
    for (;;)
    {
        if (body.compare(0, 5, "ctrl+") == 0 && body.size() > 5) { mods |= kModCtrl; body.erase(0, 5); }
        else if (body.compare(0, 6, "shift+") == 0 && body.size() > 6) { mods |= kModShift; body.erase(0, 6); }
        else if (body.compare(0, 4, "alt+") == 0 && body.size() > 4) { mods |= kModAlt; body.erase(0, 4); }
        else break;
    }
    int code = InputKeyCodeFromName(body);
    if (code < 0) return false;
    out.source = InputSource::Key;
    out.code = code;
    out.mods = mods;
    return true;
}

bool ParseMouseBody(const std::string& body, InputBinding& out)
{
    if (body == "left") { out.source = InputSource::MouseButton; out.code = 0; return true; }
    if (body == "right") { out.source = InputSource::MouseButton; out.code = 1; return true; }
    if (body == "middle") { out.source = InputSource::MouseButton; out.code = 2; return true; }
    if (body == "x1") { out.source = InputSource::MouseButton; out.code = 3; return true; }
    if (body == "x2") { out.source = InputSource::MouseButton; out.code = 4; return true; }
    if (body == "wheel+") { out.source = InputSource::MouseWheel; out.direction = 1; return true; }
    if (body == "wheel-") { out.source = InputSource::MouseWheel; out.direction = -1; return true; }
    return false;
}

bool ParsePadBody(std::string body, InputBinding& out)
{
    // Axis: name with an optional trailing sign.
    {
        int dir = 0;
        std::string name = body;
        if (!name.empty() && (name.back() == '+' || name.back() == '-'))
        {
            dir = (name.back() == '+') ? 1 : -1;
            name.pop_back();
        }
        int ax = FindPadAxis(name);
        bool trigger = (ax == kPadAxisLeftTrigger || ax == kPadAxisRightTrigger);
        if (ax >= 0 && (!trigger || dir > 0))      // a bare "lt" is the button
        {
            out.source = InputSource::PadAxis;
            out.code = ax;
            out.direction = dir;
            return true;
        }
        if (dir != 0 && ax >= 0) return false;    // "lt-"
    }
    // Button, or chord "mod+button".
    size_t plus = body.find('+');
    if (plus == std::string::npos)
    {
        int b = FindPadButton(body);
        if (b < 0) return false;
        out.source = InputSource::PadButton;
        out.code = b;
        return true;
    }
    int m = FindPadButton(body.substr(0, plus));
    int b = FindPadButton(body.substr(plus + 1));
    if (m < 0 || b < 0 || m == b) return false;
    out.source = InputSource::PadButton;
    out.code = b;
    out.padModifier = m;
    return true;
}

bool ParseJoyBody(const std::string& body, InputBinding& out)
{
    if (body.empty()) return false;
    if (body[0] == 'b')
    {
        int n = 0;
        if (!ParseUInt(body.substr(1), n) || n >= kInputMaxPadButtons) return false;
        out.source = InputSource::JoyButton;
        out.code = n;
        return true;
    }
    if (body[0] == 's')
    {
        size_t a = body.find('a');
        if (a == std::string::npos) return false;
        int s = 0, ax = 0;
        if (!ParseUInt(body.substr(1, a - 1), s) || s >= kInputMaxPadSticks) return false;
        std::string rest = body.substr(a + 1);
        int dir = 0;
        if (!rest.empty() && (rest.back() == '+' || rest.back() == '-'))
        {
            dir = (rest.back() == '+') ? 1 : -1;
            rest.pop_back();
        }
        if (!ParseUInt(rest, ax) || ax >= kInputMaxPadAxes) return false;
        out.source = InputSource::JoyAxis;
        out.stick = s;
        out.axis = ax;
        out.direction = dir;
        return true;
    }
    if (body[0] == 'h')
    {
        size_t dot = body.find('.');
        if (dot == std::string::npos) return false;
        int s = 0;
        if (!ParseUInt(body.substr(1, dot - 1), s) || s >= kInputMaxPadSticks) return false;
        std::string d = body.substr(dot + 1);
        int code = (d == "left") ? 1 : (d == "down") ? 2 : (d == "right") ? 3 : (d == "up") ? 4 : 0;
        if (code == 0) return false;
        out.source = InputSource::JoyHat;
        out.stick = s;
        out.code = code;
        return true;
    }
    return false;
}

const char* HatName(int code)
{
    switch (code) { case 1: return "left"; case 2: return "down"; case 3: return "right"; case 4: return "up"; }
    return nullptr;
}
const char* HatDisplay(int code)
{
    switch (code) { case 1: return "Left"; case 2: return "Down"; case 3: return "Right"; case 4: return "Up"; }
    return "?";
}

std::string AxisDisplay(int code, int dir)
{
    switch (code)
    {
    case kPadAxisLeftX:  return dir < 0 ? "Left Stick Left" : dir > 0 ? "Left Stick Right" : "Left Stick X";
    case kPadAxisLeftY:  return dir < 0 ? "Left Stick Up" : dir > 0 ? "Left Stick Down" : "Left Stick Y";
    case kPadAxisRightX: return dir < 0 ? "Right Stick Left" : dir > 0 ? "Right Stick Right" : "Right Stick X";
    case kPadAxisRightY: return dir < 0 ? "Right Stick Up" : dir > 0 ? "Right Stick Down" : "Right Stick Y";
    case kPadAxisLeftTrigger:  return "Left Trigger";
    case kPadAxisRightTrigger: return "Right Trigger";
    }
    return "Axis ?";
}

} // namespace

const InputKeyEntry* InputKeyEntryByCode(int code)
{
    for (int i = 0; i < kInputKeyTableCount; ++i)
        if (kInputKeyTable[i].code == code) return &kInputKeyTable[i];
    return nullptr;
}

int InputKeyCodeFromName(const std::string& nameIn)
{
    std::string name = Lower(Trim(nameIn));
    if (name.empty()) return -1;
    if (name[0] == '#')
    {
        int n = 0;
        if (!ParseUInt(name.substr(1), n) || n >= kInputMaxKeys) return -1;
        return n;
    }
    if (name.size() == 7 && name.compare(0, 6, "numpad") == 0 && name[6] >= '0' && name[6] <= '9')
        name = "num" + name.substr(6);
    for (int i = 0; i < kInputKeyTableCount; ++i)
        if (name == kInputKeyTable[i].name) return kInputKeyTable[i].code;
    for (const KeyAlias& a : kKeyAliases)
        if (name == a.alias)
        {
            for (int i = 0; i < kInputKeyTableCount; ++i)
                if (std::strcmp(a.name, kInputKeyTable[i].name) == 0) return kInputKeyTable[i].code;
        }
    return -1;
}

const char* InputPadButtonName(int code)
{
    return (code >= 0 && code < kPadBtnCount) ? kPadButtonNames[code] : nullptr;
}
const char* InputPadAxisName(int code)
{
    return (code >= 0 && code < kPadAxisCount) ? kPadAxisNames[code] : nullptr;
}

// ---------------------------------------------------------------------------
std::string InputBindingToText(const InputBinding& b)
{
    std::string t;
    switch (b.source)
    {
    case InputSource::Key:
    {
        t = "key:";
        if (b.mods & kModCtrl) t += "ctrl+";
        if (b.mods & kModShift) t += "shift+";
        if (b.mods & kModAlt) t += "alt+";
        const InputKeyEntry* e = InputKeyEntryByCode(b.code);
        if (e) t += e->name;
        else t += "#" + std::to_string(b.code);
        break;
    }
    case InputSource::MouseButton:
    {
        static const char* const n[kInputMaxMouseButtons] = { "left", "right", "middle", "x1", "x2" };
        if (b.code < 0 || b.code >= kInputMaxMouseButtons) return "none";
        t = std::string("mouse:") + n[b.code];
        break;
    }
    case InputSource::MouseWheel:
        t = (b.direction < 0) ? "mouse:wheel-" : "mouse:wheel+";
        break;
    case InputSource::PadButton:
    {
        const char* n = InputPadButtonName(b.code);
        if (!n) return "none";
        t = PadPrefixText("pad", b.pad);
        if (b.padModifier >= 0 && InputPadButtonName(b.padModifier))
            t += std::string(InputPadButtonName(b.padModifier)) + "+";
        t += n;
        break;
    }
    case InputSource::PadAxis:
    {
        const char* n = InputPadAxisName(b.code);
        if (!n) return "none";
        t = PadPrefixText("pad", b.pad) + n;
        bool trigger = (b.code == kPadAxisLeftTrigger || b.code == kPadAxisRightTrigger);
        if (trigger) t += "+";
        else if (b.direction < 0) t += "-";
        else if (b.direction > 0) t += "+";
        break;
    }
    case InputSource::JoyButton:
        t = PadPrefixText("joy", b.pad) + "b" + std::to_string(b.code);
        break;
    case InputSource::JoyAxis:
        t = PadPrefixText("joy", b.pad) + "s" + std::to_string(b.stick) + "a" + std::to_string(b.axis);
        if (b.direction < 0) t += "-";
        else if (b.direction > 0) t += "+";
        break;
    case InputSource::JoyHat:
    {
        const char* h = HatName(b.code);
        if (!h) return "none";
        t = PadPrefixText("joy", b.pad) + "h" + std::to_string(b.stick) + "." + h;
        break;
    }
    default:
        return "none";
    }
    if (b.deadzone >= 0.0f) t += "@" + FormatDeadzone(b.deadzone);
    if (b.invert) t += "~";
    return t;
}

bool InputBindingFromText(const std::string& tokenIn, InputBinding& out)
{
    std::string tok = Lower(Trim(tokenIn));
    if (tok.empty()) return false;
    InputBinding b;
    if (tok == "none") { out = b; return true; }

    // Suffixes: "@dz" and "~" in either order.
    bool invert = false;
    float dz = -1.0f;
    if (!tok.empty() && tok.back() == '~') { invert = true; tok.pop_back(); }
    size_t at = tok.find('@');
    if (at != std::string::npos)
    {
        std::string tail = tok.substr(at + 1);
        tok.resize(at);
        if (!tok.empty() && tok.back() == '~') { invert = true; tok.pop_back(); }
        if (!ParseDeadzone(tail, dz)) return false;
    }

    size_t colon = tok.find(':');
    if (colon == std::string::npos) return false;
    std::string prefix = tok.substr(0, colon);
    std::string body = tok.substr(colon + 1);
    if (body.empty()) return false;

    bool ok = false;
    int padSel = kPadOwn;
    if (prefix == "key") ok = ParseKeyBody(body, b);
    else if (prefix == "mouse") ok = ParseMouseBody(body, b);
    else if (ParsePadPrefix(prefix, "pad", padSel)) { ok = ParsePadBody(body, b); b.pad = padSel; }
    else if (ParsePadPrefix(prefix, "joy", padSel)) { ok = ParseJoyBody(body, b); b.pad = padSel; }
    if (!ok) return false;

    b.deadzone = dz;
    b.invert = invert;
    out = b;
    return true;
}

std::string InputBindingListToText(const std::vector<InputBinding>& list)
{
    size_t n = list.size();
    while (n > 0 && list[n - 1].source == InputSource::None) --n;
    if (n == 0) return "none";
    std::string t;
    for (size_t i = 0; i < n; ++i)
    {
        if (i) t += ",";
        t += InputBindingToText(list[i]);
    }
    return t;
}

int InputBindingListFromText(const std::string& text, std::vector<InputBinding>& out, int* badTokens)
{
    out.clear();
    int good = 0, bad = 0;
    std::string t = Trim(text);
    if (!t.empty())
    {
        size_t pos = 0;
        for (;;)
        {
            size_t comma = t.find(',', pos);
            std::string tok = Trim(t.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
            InputBinding b;
            if (tok.empty())
            {
                // An empty token between commas is an empty slot.
                if ((int)out.size() < InputMapper::kMaxBindings) out.push_back(b); else ++bad;
            }
            else if (InputBindingFromText(tok, b))
            {
                if ((int)out.size() < InputMapper::kMaxBindings) { out.push_back(b); ++good; }
                else ++bad;
            }
            else
                ++bad;
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    while (!out.empty() && out.back().source == InputSource::None) out.pop_back();
    if (badTokens) *badTokens += bad;
    return good;
}

std::string InputBindingDisplayName(const InputBinding& b)
{
    auto padPrefix = [&](const char* base) -> std::string {
        if (b.pad == kPadAny) return std::string("Any ") + base + " ";
        if (b.pad >= 0) return "P" + std::to_string(b.pad + 1) + " " + base + " ";
        return std::string(base) + " ";
    };
    switch (b.source)
    {
    case InputSource::Key:
    {
        std::string t;
        if (b.mods & kModCtrl) t += "Ctrl+";
        if (b.mods & kModShift) t += "Shift+";
        if (b.mods & kModAlt) t += "Alt+";
        const InputKeyEntry* e = InputKeyEntryByCode(b.code);
        t += e ? std::string(e->display) : "Key #" + std::to_string(b.code);
        return t;
    }
    case InputSource::MouseButton:
    {
        static const char* const n[kInputMaxMouseButtons] = { "Left", "Right", "Middle", "X1", "X2" };
        if (b.code < 0 || b.code >= kInputMaxMouseButtons) return "Mouse ?";
        return std::string("Mouse ") + n[b.code];
    }
    case InputSource::MouseWheel:
        return b.direction < 0 ? "Mouse Wheel Down" : "Mouse Wheel Up";
    case InputSource::PadButton:
    {
        if (b.code < 0 || b.code >= kPadBtnCount) return "Pad ?";
        std::string t = padPrefix("Pad");
        if (b.padModifier >= 0 && b.padModifier < kPadBtnCount)
            t += std::string(kPadButtonDisplay[b.padModifier]) + " + ";
        return t + kPadButtonDisplay[b.code];
    }
    case InputSource::PadAxis:
        return padPrefix("Pad") + AxisDisplay(b.code, b.direction);
    case InputSource::JoyButton:
        return padPrefix("Joy") + "Button " + std::to_string(b.code);
    case InputSource::JoyAxis:
    {
        std::string t = padPrefix("Joy") + "Stick " + std::to_string(b.stick) + " Axis " + std::to_string(b.axis);
        if (b.direction < 0) t += " -";
        else if (b.direction > 0) t += " +";
        return t;
    }
    case InputSource::JoyHat:
        return padPrefix("Joy") + "Hat " + std::to_string(b.stick) + " " + HatDisplay(b.code);
    default:
        return "Unbound";
    }
}
