// input_settings_menu.h -- renderer-free model of an input settings screen.
//
// It draws nothing. It keeps a list of rows for a renderer to draw, edits a
// working COPY of the live mapper, and on Apply copies the bindings back and
// calls a save callback (so this file needs no ini library).
//
//   InputSettingsMenu menu;
//   menu.Initialize(&input, 2, [](const InputMapper& m) { return InputMapperSaveIni(m); });
//   menu.SetActionOrder({ "move_left", "move_right", "fire" });  // optional
//   menu.Open();                      // enable your "ui" context while it is open
//   // each frame, after input.Update(dt):
//   menu.Update(dt);                  // navigation reads the LIVE mapper's ui_* actions
//   for (const InputMenuRow& r : menu.GetRows()) draw(r);
//   draw(menu.GetStatusLine()); draw(menu.GetFooterLine());
//
// Pages: a player selector row switches the page; a per-player action shows
// that player's bindings. An action that is not per-player appears on EVERY
// page and its rows are marked `shared`.
//
// Copyright Tim Cottrill. MIT License (see LICENSE).
#pragma once

#include "input_mapper.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

enum class InputMenuRowType { Header, PlayerSelect, Device, Deadzone, Binding, Command };
enum class InputMenuCommand { None, ResetAction, ResetAll, Apply, Cancel };

struct InputMenuRow
{
    InputMenuRowType type = InputMenuRowType::Header;
    std::string label;
    std::string value;
    bool selected = false;
    bool enabled = true;      // disabled rows are drawn dim and cannot be selected
    bool capturing = false;   // this binding slot is waiting for an input
    bool dirty = false;       // differs from the live mapper
    bool conflict = false;    // another action in the same context uses this binding
    bool shared = false;      // an action that is not per player
    bool atDefault = true;    // Binding/Command rows: the action's bindings are the defaults
    int action = -1;          // mapper handle
    int player = -1;
    int slot = -1;
    InputMenuCommand command = InputMenuCommand::None;
};

// Names of the live mapper's actions that drive the menu.
struct InputMenuNavNames
{
    std::string up = "ui_up", down = "ui_down", left = "ui_left", right = "ui_right";
    std::string accept = "ui_accept", back = "ui_back", clear = "ui_clear";
};

typedef std::function<bool(const InputMapper&)> InputMenuSaveFn;

class InputSettingsMenu
{
public:
    static constexpr float kRepeatInitialDelay = 0.35f;
    static constexpr float kRepeatInterval = 0.08f;
    static constexpr float kDeadzoneStep = 0.01f;

    // Call after the live mapper's actions are registered (the navigation
    // action handles are looked up here). live is not owned and must outlive
    // the menu. bindingsPerAction is the
    // minimum number of slots shown (an action with more bindings, or a full
    // set, gets one more, up to 8).
    void Initialize(InputMapper* live, int bindingsPerAction = 2, InputMenuSaveFn save = nullptr);
    void SetNavActions(const InputMenuNavNames& names);
    void SetActionOrder(const std::vector<std::string>& order);
    void SetActionLabel(const std::string& action, const std::string& label);
    void SetActionHidden(const std::string& action, bool hidden = true);
    void SetCaptureFlags(unsigned flags) { captureFlags_ = flags; }

    void Open();
    void CloseWithoutApply();
    // False (menu stays open, status says why) when the user would be locked
    // out of the menu or the save callback failed.
    bool ApplyAndClose();

    bool IsOpen() const { return open_; }
    bool IsDirty() const;
    bool IsCapturing() const { return open_ && work_.IsCapturing(); }

    // Reads the live mapper's last snapshot; call after live.Update().
    void Update(float dt);
    void Update(const InputSnapshot& snap, float dt);

    // External controls for UIs that do their own navigation.
    void MoveSelection(int delta);        // one selectable row in the direction of delta's sign
    // Select a row directly (mouse click). False, and nothing changes, if the
    // row is out of range, a header or disabled, or a capture is running.
    bool SetSelectedRow(int row);
    void ActivateSelected();
    void CancelOrBack();
    void AdjustSelected(float delta);     // Device/Player: sign picks the direction; Dead zone: adds delta
    void ClearSelectedBinding();          // sets the slot to unbound (other slots keep their place)

    void SetPlayerPage(int player);
    int GetPlayerPage() const { return page_; }

    const std::vector<InputMenuRow>& GetRows() const { return rows_; }
    int GetSelectedRow() const { return selected_; }
    const InputMapper& GetWorkingMapper() const { return work_; }
    // Editing through this does not touch the menu's own bookkeeping; call
    // RefreshRows() afterwards.
    InputMapper& GetWorkingMapperMutable() { return work_; }
    const InputMapper* GetLiveMapper() const { return live_; }
    void RefreshRows();

    std::string GetStatusLine() const;
    std::string GetFooterLine() const;

private:
    struct DeviceOption { std::string id; std::string name; bool connected = true; };

    void Rebuild();
    std::vector<int> OrderedActions() const;
    std::string LabelFor(int action) const;
    std::vector<DeviceOption> DeviceOptions() const;
    int SlotCount(int action, int player) const;
    void HandleNav(float dt);
    void FinishCapture();
    std::string ConflictText(const InputCaptureResult& r) const;
    void ResolveNavHandles();
    void KeepSelection(const InputMenuRow* prev);
    bool RowSelectable(const InputMenuRow& r) const;
    unsigned PadSignature(const InputSnapshot& s) const;

    InputMapper* live_ = nullptr;
    InputMapper work_;
    InputMenuSaveFn save_;
    InputMenuNavNames nav_;
    int navHandle_[7] = { -1, -1, -1, -1, -1, -1, -1 };   // up down left right accept back clear
    int bindingsPerAction_ = 2;
    unsigned captureFlags_ = kCaptureAll;

    struct CaptureTarget { int action = -1, player = 0, slot = 0; };
    CaptureTarget capRow_;       // the slot a running capture will fill
    bool skipNav_ = false;

    bool open_ = false;
    int page_ = 0;
    int selected_ = 0;
    std::string status_;
    unsigned padSig_ = 0;

    int heldNav_ = -1;
    float holdTimer_ = 0.0f;

    std::vector<std::string> order_;
    std::vector<std::string> hidden_;
    std::unordered_map<std::string, std::string> labels_;
    std::vector<InputMenuRow> rows_;
};
