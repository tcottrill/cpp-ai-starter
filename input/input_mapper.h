// input_mapper.h -- action mapping for keyboard, mouse and gamepads.
//
// Core of the shared input mapper. Standard library only: no windows.h, no
// rawinput, no joystick layer, no ini. A backend (input_backend.h) hands it one
// InputSnapshot per frame; saving goes through neutral key/value pairs
// (Serialize/Deserialize), and input_mapper_ini.h connects that to iniFile.
//
// Copyright Tim Cottrill. MIT License (see LICENSE).
//
// =============================================================================
// USAGE GUIDE
// =============================================================================
//
//   static const InputActionSpec kActions[] = {
//     // name        context  label        perPlayer  defaults (binding text)
//     { "move_left", "game",  "Move Left", true,  "key:left,key:a,pad:leftx-,pad:dpadleft" },
//     { "fire",      "game",  "Fire",      true,  "key:space,mouse:left,pad:a" },
//     { "ui_accept", "ui",    "Accept",    false, "key:enter,pad*:a" },
//   };
//   InputMapper input;
//   input.Initialize(2);                            // players; call before registering
//   input.SetBackend(backend);                      // not owned (or feed snapshots yourself)
//   input.RegisterActions(kActions, 3);
//   InputMapperLoadIni(input);                      // optional, input_mapper_ini.h
//   const int kFire = input.FindAction("fire");     // cache handles once
//   input.SetContextEnabled("ui", false);
//   // every frame:
//   input.Update(dt);                               // polls the backend
//   if (input.WasPressed(kFire, 0)) { ... }
//
// * Handles. An action is an int handle that stays valid for the mapper's
//   lifetime (there is no RemoveAction). Query by handle in per-frame code:
//   the by-name overloads build a std::string and look it up.
// * Players. A perPlayer action has separate bindings and state for players
//   0..maxPlayers-1; any other action has one binding set, read as player 0
//   (so a query for a non-per-player action ignores the player argument).
// * Contexts. Each action belongs to a named context ("game", "ui"...). An
//   action in a disabled context reads up (one `released` edge if it was down).
// * Held inputs are ignored. Whenever a binding stops being read (context
//   disabled, text field focus via SetSuppressed, capture running, ReleaseAll,
//   pad just connected) any input that is held at that moment is ignored until it
//   is released. The Enter that closed a menu cannot fire a game action.
// * Down/up uses hysteresis on |value|: down at >= press threshold (0.5),
//   up below the release threshold (0.35).
// * Rebinding: StartCapture, keep calling Update, then read GetCaptureResult().
//   The captured binding is already stored when the status is Captured.
//
// Threading: none. Call everything from one thread.
// =============================================================================
#pragma once

#include "input_backend.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Bindings
// ---------------------------------------------------------------------------
enum class InputSource
{
    None, Key, MouseButton, MouseWheel, PadButton, PadAxis, JoyButton, JoyAxis, JoyHat
};

// Which pad a Pad*/Joy* binding reads.
enum : int { kPadOwn = -1, kPadAny = -2 };      // else an explicit player index 0..3

enum : unsigned { kModCtrl = 1, kModShift = 2, kModAlt = 4 };

// Standard gamepad elements (PadButton code / PadAxis code).
enum InputPadButton : int
{
    kPadBtnA = 0, kPadBtnB, kPadBtnX, kPadBtnY, kPadBtnLB, kPadBtnRB,
    kPadBtnBack, kPadBtnStart, kPadBtnLStick, kPadBtnRStick,
    kPadBtnDpadUp, kPadBtnDpadDown, kPadBtnDpadLeft, kPadBtnDpadRight,
    kPadBtnLT, kPadBtnRT, kPadBtnCount
};
enum InputPadAxis : int
{
    kPadAxisLeftX = 0, kPadAxisLeftY, kPadAxisRightX, kPadAxisRightY,
    kPadAxisLeftTrigger, kPadAxisRightTrigger, kPadAxisCount
};

// Modifier key codes (Windows VK values, as in sys_input.h). Both the left and
// right key count for their modifier; the generic codes are honored if a
// backend ever sets them.
constexpr int kInputKeyLShift = 0xA0, kInputKeyRShift = 0xA1;
constexpr int kInputKeyLCtrl = 0xA2, kInputKeyRCtrl = 0xA3;
constexpr int kInputKeyLAlt = 0xA4, kInputKeyRAlt = 0xA5;
constexpr int kInputKeyEscape = 0x1B;

struct InputBinding
{
    InputSource source = InputSource::None;
    int code = 0;        // Key: key code; MouseButton: 0..4; PadButton: standard button 0..15;
                         // PadAxis: standard axis 0..5; JoyButton: raw index;
                         // JoyHat: 1 left, 2 down, 3 right, 4 up
    int stick = 0, axis = 0;   // JoyAxis / JoyHat raw addressing (JoyHat uses stick only)
    int direction = 0;   // -1 / +1 for axes and wheel; 0 = full signed axis
    int pad = kPadOwn;   // which pad a Pad*/Joy* binding reads
    unsigned mods = 0;   // Key: required modifiers, bits Ctrl=1 Shift=2 Alt=4
    int padModifier = -1;// PadButton: a second standard button that must also be held (chord), -1 none
    float deadzone = -1; // <0 = use the player's default
    bool invert = false;
};

bool operator==(const InputBinding& a, const InputBinding& b);   // every field
inline bool operator!=(const InputBinding& a, const InputBinding& b) { return !(a == b); }
// Same physical input (ignores dead zone), used for conflict detection.
bool InputBindingSameInput(const InputBinding& a, const InputBinding& b);
bool InputBindingIsKeyboardOrMouse(const InputBinding& b);

// ---------------------------------------------------------------------------
// Registration, state, capture and persistence types
// ---------------------------------------------------------------------------
struct InputActionSpec
{
    const char* name;      // letters, digits, '_' and '-' only (it is an ini key)
    const char* context;
    const char* label;     // shown by menus
    bool perPlayer;
    const char* defaults;  // binding text, see input_names.h
};

struct InputActionState
{
    bool down = false;
    bool pressed = false;
    bool released = false;
    float value = 0.0f;    // signed analog value of the strongest binding
};

enum InputCaptureFlags : unsigned
{
    kCaptureKeyboard = 1, kCaptureMouse = 2, kCapturePad = 4, kCaptureAll = 7
};

enum class InputCaptureStatus { None, Captured, Cancelled, TimedOut };

struct InputCaptureResult
{
    InputCaptureStatus status = InputCaptureStatus::None;
    InputBinding binding;
    int action = -1, player = 0, slot = 0;
};

struct InputConflict
{
    int action = -1;
    int player = 0;
    int slot = 0;
};

struct InputLoadReport
{
    int actionsLoaded = 0;   // binding lists replaced from the file
    int badTokens = 0;       // tokens that did not parse (skipped)
    bool legacy = false;     // the old action_count layout was imported
};

typedef std::function<bool(const std::string& key, std::string& value)> InputLookupFn;
// Legacy layout lives in several sections: base, and base + "." + action name.
typedef std::function<bool(const std::string& section, const std::string& key, std::string& value)> InputLegacyLookupFn;

// ---------------------------------------------------------------------------
class InputMapper
{
public:
    static constexpr int kMaxPlayers = 4;
    static constexpr int kMaxBindings = 16;      // per action and player

    InputMapper();

    // Clears every action, context and assignment. Call before registering.
    void Initialize(int maxPlayers = 4);
    int GetMaxPlayers() const { return maxPlayers_; }

    // ---- frame update ------------------------------------------------------
    void SetBackend(InputBackend* backend) { backend_ = backend; }   // not owned
    InputBackend* GetBackend() const { return backend_; }
    void Update(float dt);                                    // polls the backend
    void Update(const InputSnapshot& snap, float dt);         // or feed a snapshot
    const InputSnapshot& LastSnapshot() const { return snap_; }
    float GetDeltaTime() const { return dt_; }

    // ---- registration ------------------------------------------------------
    // Returns false if any entry was invalid (the others are still registered).
    bool RegisterActions(const InputActionSpec* specs, int count);
    // Returns the handle, or -1 for a bad name. Adding an existing name with the
    // same context and perPlayer returns its handle; a mismatch returns -1.
    int AddAction(const std::string& name, const std::string& context,
                  const std::string& label, bool perPlayer);
    // Replace an action's stored defaults (binding text). False if the action is
    // unknown or a token is malformed.
    bool SetActionDefaults(int action, const std::string& text);

    int FindAction(const std::string& name) const;            // -1 if unknown
    bool HasAction(const std::string& name) const { return FindAction(name) >= 0; }
    int GetActionCount() const { return (int)actions_.size(); }
    const std::string& GetActionName(int action) const;
    const std::string& GetActionContext(int action) const;
    const std::string& GetActionLabel(int action) const;
    bool IsActionPerPlayer(int action) const;

    // ---- bindings (slot order = list order) --------------------------------
    const std::vector<InputBinding>& GetBindings(int action, int player = 0) const;
    const std::vector<InputBinding>& GetDefaultBindings(int action, int player = 0) const;
    bool AddBinding(int action, int player, const InputBinding& b);
    // slot may equal the size (append) or exceed it (None slots fill the gap).
    bool SetBinding(int action, int player, int slot, const InputBinding& b);
    bool RemoveBinding(int action, int player, int slot);     // later slots move up
    bool ClearBindings(int action, int player);
    bool AddBinding(const std::string& action, int player, const InputBinding& b);
    bool SetBinding(const std::string& action, int player, int slot, const InputBinding& b);
    bool RemoveBinding(const std::string& action, int player, int slot);
    bool ClearBindings(const std::string& action, int player);

    void ResetToDefaults();                                   // bindings only
    bool ResetActionToDefaults(int action, int player);
    bool IsActionAtDefault(int action, int player) const;
    bool ResetActionToDefaults(const std::string& action, int player);
    bool IsActionAtDefault(const std::string& action, int player) const;

    // ---- queries (no allocation by handle) ---------------------------------
    bool IsDown(int action, int player = 0) const;
    bool WasPressed(int action, int player = 0) const;
    bool WasReleased(int action, int player = 0) const;
    float GetValue(int action, int player = 0) const;
    bool IsDown(const std::string& action, int player = 0) const;
    bool WasPressed(const std::string& action, int player = 0) const;
    bool WasReleased(const std::string& action, int player = 0) const;
    float GetValue(const std::string& action, int player = 0) const;

    // pos minus neg, clamped to -1..1.
    float GetAxis(int negAction, int posAction, int player = 0) const;
    // x/y clamped to the unit circle (so diagonals are not faster).
    void GetVector(int left, int right, int up, int down, int player,
                   float& x, float& y) const;

    // ---- contexts, suppression, focus --------------------------------------
    void SetContextEnabled(const std::string& name, bool enabled);
    bool IsContextEnabled(const std::string& name) const;     // unknown = false
    void SetSuppressed(bool suppressed) { suppressed_ = suppressed; }   // text field focus
    bool IsSuppressed() const { return suppressed_; }
    // Focus loss: everything reads up now; held inputs are ignored until released.
    void ReleaseAll();

    void SetThresholds(float press, float release);
    float GetPressThreshold() const { return press_; }
    float GetReleaseThreshold() const { return release_; }

    // ---- players and devices ----------------------------------------------
    // Empty id = auto. An assigned id that is not connected gets no pad.
    void SetPlayerDevice(int player, const std::string& id);
    const std::string& GetPlayerDevice(int player) const;
    // The pad slot a player reads after the last Update (-1 = none).
    int GetPlayerPadSlot(int player) const;
    void SetPlayerDeadzone(int player, float deadzone);
    float GetPlayerDeadzone(int player) const;

    // ---- capture (rebinding) ----------------------------------------------
    bool StartCapture(int action, int player, int slot,
                      unsigned flags = kCaptureAll, float timeoutSeconds = 5.0f);
    bool StartCapture(const std::string& action, int player, int slot,
                      unsigned flags = kCaptureAll, float timeoutSeconds = 5.0f);
    void CancelCapture();                       // result status becomes Cancelled
    bool IsCapturing() const { return capActive_; }
    float GetCaptureTimeLeft() const { return capActive_ ? capTimeLeft_ : 0.0f; }
    const InputCaptureResult& GetCaptureResult() const { return capResult_; }
    void ClearCaptureResult() { capResult_ = InputCaptureResult(); }
    void SetCaptureCancelKey(int keyCode) { capCancelKey_ = keyCode; }
    int GetCaptureCancelKey() const { return capCancelKey_; }

    // Other actions in the same context using an equal binding: same player for
    // pad bindings, any player for keyboard and mouse.
    std::vector<InputConflict> FindConflicts(int action, int player,
                                             const InputBinding& b) const;

    // ---- persistence (neutral key/value pairs) -----------------------------
    void Serialize(std::vector<std::pair<std::string, std::string>>& out) const;
    // Merge: only actions present in the lookup replace their bindings. Returns
    // the number of binding lists replaced; see GetLoadReport().
    int Deserialize(const InputLookupFn& lookup);
    // Old action_count layout (see MAPPER.md). Same merge rule.
    int ImportLegacy(const InputLegacyLookupFn& lookup, const std::string& baseSection);
    const InputLoadReport& GetLoadReport() const { return loadReport_; }

    // Bindings, dead zones, devices and thresholds only (no runtime state).
    // Actions are matched by name. Used by the settings menu for Apply.
    void CopyConfigFrom(const InputMapper& other);
    bool ConfigEquals(const InputMapper& other) const;

private:
    struct ActionData
    {
        std::string name, context, label;
        int ctx = 0;
        bool perPlayer = false;
        std::vector<InputBinding> bind[kMaxPlayers];
        std::vector<InputBinding> def[kMaxPlayers];
        std::vector<unsigned char> blocked[kMaxPlayers];   // parallel to bind: ignore until released
        InputActionState st[kMaxPlayers];
    };
    struct Context { std::string name; bool enabled = true; };

    int PlayerCount(const ActionData& a) const { return a.perPlayer ? maxPlayers_ : 1; }
    int NormPlayer(int action, int player) const;     // -1 if invalid
    int GetOrCreateContext(const std::string& name);
    void SyncBlocked(ActionData& a, int player);
    static void TrimTrailingNone(std::vector<InputBinding>& v);
    void BuildPlayerDefaults(ActionData& a, const std::vector<InputBinding>& parsed);

    // evaluation
    void ResolvePads();
    void BuildModifierTable();
    void EvaluateActions(bool captureGated);
    // chordHeld (optional) is set when the value is only being withheld because
    // a pad chord using the same button is held (the caller then gates it).
    float EvalBinding(const InputBinding& b, int player, bool* chordHeld) const;
    float EvalPadBinding(const InputBinding& b, const InputPadState& p, int player) const;
    float EvalPadSlot(const InputBinding& b, const InputPadState& p, int player, bool& chordHeld) const;
    float EvalAxisValue(float v, const InputBinding& b, bool shaped, int player) const;
    int SlotOfPad(const InputPadState& p) const;
    bool StdButtonDown(const InputPadState& p, int code) const;
    const InputPadState* PlayerPad(int player) const;
    unsigned HeldMods() const;
    static bool IsModifierKey(int code);
    bool PadNeutral(const InputPadState& p) const;

    // capture
    void ProcessCapture(float dt);
    bool CaptureFromKeyboard(InputBinding& out);
    bool CaptureFromMouse(InputBinding& out);
    bool CaptureFromPads(InputBinding& out);
    void FinishCapture(InputCaptureStatus status, const InputBinding* b);

    // members
    int maxPlayers_ = 4;
    InputBackend* backend_ = nullptr;
    InputSnapshot snap_;           // last snapshot (copy)
    InputSnapshot poll_;           // scratch for backend polling
    float dt_ = 0.016f;
    float press_ = 0.5f, release_ = 0.35f;
    bool suppressed_ = false;

    std::vector<ActionData> actions_;
    std::unordered_map<std::string, int> byName_;
    std::vector<Context> contexts_;
    std::unordered_map<std::string, int> ctxByName_;
    std::vector<InputBinding> emptyBindings_;
    std::string emptyString_;

    // players and pads
    std::string device_[kMaxPlayers];
    float playerDeadzone_[kMaxPlayers];
    int slotOf_[kMaxPlayers];
    std::string playerPadId_[kMaxPlayers];
    std::string playerLastId_[kMaxPlayers];     // last pad id the player resolved to (sticky auto assignment)
    unsigned short chordSup_[kInputMaxPads];    // per pad slot: buttons silenced because a chord holds them
    bool playerQuarantine_[kMaxPlayers];
    bool prevConnected_[kInputMaxPads];
    std::string prevPadId_[kInputMaxPads];
    bool padQuarantine_[kInputMaxPads];
    InputPadState neutralPad_;

    // per-frame key table: bit m set = an enabled binding with modifier set m on this key is fully held
    unsigned char present_[kInputMaxKeys];
    unsigned heldMods_ = 0;

    // capture state
    bool capActive_ = false;
    int capAction_ = -1, capPlayer_ = 0, capSlot_ = 0;
    unsigned capFlags_ = kCaptureAll;
    float capTimeLeft_ = 0.0f;
    bool capArmed_ = false, capStarted_ = false;
    bool capPrevCancel_ = false;
    int capCancelKey_ = kInputKeyEscape;
    int capLoneMod_ = -1;
    bool capPrevMod_[6];
    float capBase_[kInputMaxPads][kInputMaxPadSticks][kInputMaxPadAxes];
    InputCaptureResult capResult_;

    InputLoadReport loadReport_;
};
