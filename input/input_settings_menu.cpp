// input_settings_menu.cpp -- see input_settings_menu.h. Standard library only.
#include "input_settings_menu.h"
#include "input_names.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
constexpr int kMaxSlotsShown = 8;

bool SameRowIdentity(const InputMenuRow& a, const InputMenuRow& b)
{
    return a.type == b.type && a.action == b.action && a.player == b.player &&
           a.slot == b.slot && a.command == b.command;
}

std::string Title(const std::string& s)
{
    std::string r = s;
    if (!r.empty() && r[0] >= 'a' && r[0] <= 'z') r[0] = (char)(r[0] - 'a' + 'A');
    return r;
}

std::string Fmt2(float v)
{
    int h = (int)(v * 100.0f + 0.5f);
    if (h < 0) h = 0;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d.%02d", h / 100, h % 100);
    return buf;
}
}

// ---------------------------------------------------------------------------
void InputSettingsMenu::Initialize(InputMapper* live, int bindingsPerAction, InputMenuSaveFn save)
{
    live_ = live;
    save_ = std::move(save);
    bindingsPerAction_ = std::max(1, std::min(kMaxSlotsShown, bindingsPerAction));
    open_ = false;
    page_ = 0;
    selected_ = 0;
    status_.clear();
    heldNav_ = -1;
    if (live_) work_ = *live_;
    ResolveNavHandles();
    rows_.clear();
}

void InputSettingsMenu::ResolveNavHandles()
{
    const std::string* names[7] = { &nav_.up, &nav_.down, &nav_.left, &nav_.right,
                                    &nav_.accept, &nav_.back, &nav_.clear };
    for (int i = 0; i < 7; ++i)
        navHandle_[i] = live_ ? live_->FindAction(*names[i]) : -1;
}

void InputSettingsMenu::SetNavActions(const InputMenuNavNames& names)
{
    nav_ = names;
    ResolveNavHandles();
}

void InputSettingsMenu::SetActionOrder(const std::vector<std::string>& order)
{
    order_ = order;
    if (open_) Rebuild();
}

void InputSettingsMenu::SetActionLabel(const std::string& action, const std::string& label)
{
    if (action.empty()) return;
    labels_[action] = label;
    if (open_) Rebuild();
}

void InputSettingsMenu::SetActionHidden(const std::string& action, bool hidden)
{
    auto it = std::find(hidden_.begin(), hidden_.end(), action);
    if (hidden && it == hidden_.end()) hidden_.push_back(action);
    if (!hidden && it != hidden_.end()) hidden_.erase(it);
    if (open_) Rebuild();
}

// ---------------------------------------------------------------------------
void InputSettingsMenu::Open()
{
    if (!live_) return;
    work_ = *live_;
    work_.CancelCapture();
    work_.ClearCaptureResult();
    open_ = true;
    status_.clear();
    heldNav_ = -1;
    skipNav_ = true;     // the press that opened the menu must not also activate a row
    page_ = std::max(0, std::min(page_, work_.GetMaxPlayers() - 1));
    padSig_ = PadSignature(live_->LastSnapshot());
    selected_ = 0;
    rows_.clear();
    Rebuild();
}

void InputSettingsMenu::CloseWithoutApply()
{
    if (!open_) return;
    work_.CancelCapture();
    if (live_) work_ = *live_;
    open_ = false;
    status_.clear();
    Rebuild();
}

bool InputSettingsMenu::ApplyAndClose()
{
    if (!open_ || !live_) return false;
    work_.CancelCapture();

    // Lockout protection: refuse a save that leaves the menu unreachable.
    const int need[2] = { navHandle_[4], navHandle_[1] };     // accept, down
    for (int h : need)
    {
        if (h < 0) continue;
        if (work_.GetBindings(h, 0).empty())
        {
            status_ = "Cannot apply: \"" + LabelFor(h) + "\" has no binding, so the menu could not be used";
            Rebuild();
            return false;
        }
    }
    live_->CopyConfigFrom(work_);
    if (save_ && !save_(*live_))
    {
        status_ = "Applied, but the settings could not be saved";
        Rebuild();
        return false;
    }
    open_ = false;
    status_.clear();
    Rebuild();
    return true;
}

bool InputSettingsMenu::IsDirty() const
{
    return open_ && live_ && !work_.ConfigEquals(*live_);
}

// ---------------------------------------------------------------------------
unsigned InputSettingsMenu::PadSignature(const InputSnapshot& s) const
{
    unsigned h = 2166136261u;
    for (int i = 0; i < kInputMaxPads; ++i)
    {
        if (!s.pad[i].connected) continue;
        h = (h ^ (unsigned)(i + 1)) * 16777619u;
        for (char c : s.pad[i].id) h = (h ^ (unsigned char)c) * 16777619u;
        for (char c : s.pad[i].name) h = (h ^ (unsigned char)c) * 16777619u;
    }
    return h;
}

void InputSettingsMenu::Update(float dt)
{
    if (live_) Update(live_->LastSnapshot(), dt);
}

void InputSettingsMenu::Update(const InputSnapshot& snap, float dt)
{
    if (!open_ || !live_) return;
    const bool wasCapturing = work_.IsCapturing();
    work_.Update(snap, dt);
    bool changed = false;
    if (wasCapturing)
    {
        // Navigation is frozen on every frame of a capture, including the one
        // that ends it: the input that was captured is also a menu input.
        heldNav_ = -1;
        if (!work_.IsCapturing()) { FinishCapture(); changed = true; }
    }
    else if (skipNav_)
        skipNav_ = false;
    else
        HandleNav(dt);

    const unsigned sig = PadSignature(snap);
    if (sig != padSig_) { padSig_ = sig; changed = true; }
    if (changed && open_) Rebuild();
}

void InputSettingsMenu::HandleNav(float dt)
{
    // up, down, left, right repeat while held; the rest fire once per press.
    int fired = -1;
    for (int i = 0; i < 4 && fired < 0; ++i)
        if (live_->WasPressed(navHandle_[i], 0))
        {
            fired = i;
            heldNav_ = i;
            holdTimer_ = kRepeatInitialDelay;
        }
    if (fired < 0 && heldNav_ >= 0)
    {
        if (live_->IsDown(navHandle_[heldNav_], 0))
        {
            holdTimer_ -= dt;
            if (holdTimer_ <= 0.0f)
            {
                fired = heldNav_;
                holdTimer_ += kRepeatInterval;
                if (holdTimer_ <= 0.0f) holdTimer_ = kRepeatInterval;
            }
        }
        else
            heldNav_ = -1;
    }
    if (fired >= 0)
    {
        switch (fired)
        {
        case 0: MoveSelection(-1); break;
        case 1: MoveSelection(+1); break;
        case 2: AdjustSelected(-kDeadzoneStep); break;
        case 3: AdjustSelected(+kDeadzoneStep); break;
        }
        return;
    }
    if (live_->WasPressed(navHandle_[4], 0)) ActivateSelected();
    else if (live_->WasPressed(navHandle_[5], 0)) CancelOrBack();
    else if (live_->WasPressed(navHandle_[6], 0)) ClearSelectedBinding();
}

void InputSettingsMenu::FinishCapture()
{
    const InputCaptureResult& r = work_.GetCaptureResult();
    switch (r.status)
    {
    case InputCaptureStatus::Captured: status_ = ConflictText(r); break;
    case InputCaptureStatus::Cancelled: status_ = "Capture cancelled"; break;
    case InputCaptureStatus::TimedOut: status_ = "Capture timed out"; break;
    default: break;
    }
}

std::string InputSettingsMenu::ConflictText(const InputCaptureResult& r) const
{
    const std::string disp = InputBindingDisplayName(r.binding);
    std::vector<InputConflict> c = work_.FindConflicts(r.action, r.player, r.binding);
    if (c.empty())
        return LabelFor(r.action) + " [" + std::to_string(r.slot + 1) + "] set to " + disp;
    std::string t = disp + " is also used by ";
    for (size_t i = 0; i < c.size(); ++i)
    {
        if (i) t += ", ";
        t += LabelFor(c[i].action);
        if (work_.IsActionPerPlayer(c[i].action) && work_.GetMaxPlayers() > 1)
            t += " (Player " + std::to_string(c[i].player + 1) + ")";
    }
    return t;
}

// ---------------------------------------------------------------------------
bool InputSettingsMenu::RowSelectable(const InputMenuRow& r) const
{
    return r.enabled && r.type != InputMenuRowType::Header;
}

void InputSettingsMenu::MoveSelection(int delta)
{
    if (!open_ || rows_.empty() || delta == 0 || work_.IsCapturing()) return;
    const int n = (int)rows_.size();
    int idx = selected_;
    for (int step = 0; step < n; ++step)
    {
        idx = ((idx + (delta > 0 ? 1 : -1)) % n + n) % n;
        if (RowSelectable(rows_[idx]))
        {
            rows_[selected_].selected = false;
            selected_ = idx;
            rows_[selected_].selected = true;
            status_.clear();
            return;
        }
    }
}

bool InputSettingsMenu::SetSelectedRow(int row)
{
    if (!open_ || work_.IsCapturing()) return false;
    if (row < 0 || row >= (int)rows_.size() || !RowSelectable(rows_[row])) return false;
    if (row == selected_ && rows_[row].selected) return true;
    if (selected_ >= 0 && selected_ < (int)rows_.size()) rows_[selected_].selected = false;
    selected_ = row;
    rows_[selected_].selected = true;
    status_.clear();
    return true;
}

void InputSettingsMenu::ActivateSelected()
{
    if (!open_ || selected_ < 0 || selected_ >= (int)rows_.size() || work_.IsCapturing()) return;
    const InputMenuRow row = rows_[selected_];
    status_.clear();
    switch (row.type)
    {
    case InputMenuRowType::Binding:
        if (work_.StartCapture(row.action, row.player, row.slot, captureFlags_))
        {
            capRow_.action = row.action;
            capRow_.player = row.player;
            capRow_.slot = row.slot;
        }
        else
            status_ = "This binding cannot be changed";
        break;
    case InputMenuRowType::PlayerSelect:
    case InputMenuRowType::Device:
        AdjustSelected(+1.0f);
        return;
    case InputMenuRowType::Command:
        switch (row.command)
        {
        case InputMenuCommand::Apply: ApplyAndClose(); return;
        case InputMenuCommand::Cancel: CloseWithoutApply(); return;
        case InputMenuCommand::ResetAll:
            work_.ResetToDefaults();
            status_ = "All bindings reset to the defaults";
            break;
        case InputMenuCommand::ResetAction:
            work_.ResetActionToDefaults(row.action, row.player);
            status_ = LabelFor(row.action) + " reset to the defaults";
            break;
        default: break;
        }
        break;
    default:
        break;
    }
    Rebuild();
}

void InputSettingsMenu::CancelOrBack()
{
    if (!open_) return;
    if (work_.IsCapturing())
    {
        work_.CancelCapture();
        FinishCapture();
        Rebuild();
    }
    else
        CloseWithoutApply();
}

std::vector<InputSettingsMenu::DeviceOption> InputSettingsMenu::DeviceOptions() const
{
    std::vector<DeviceOption> opts;
    DeviceOption autoOpt;
    autoOpt.name = "Auto";
    opts.push_back(autoOpt);
    const std::string& cur = work_.GetPlayerDevice(page_);
    bool found = cur.empty();
    if (live_)
    {
        const InputSnapshot& s = live_->LastSnapshot();
        for (int i = 0; i < kInputMaxPads; ++i)
        {
            if (!s.pad[i].connected) continue;
            DeviceOption o;
            o.id = s.pad[i].id;
            o.name = s.pad[i].name.empty() ? s.pad[i].id : s.pad[i].name;
            if (o.id == cur) found = true;
            opts.push_back(o);
        }
    }
    if (!found)
    {
        DeviceOption o;
        o.id = cur;
        o.name = cur + " (not connected)";
        o.connected = false;
        opts.insert(opts.begin() + 1, o);
    }
    return opts;
}

void InputSettingsMenu::AdjustSelected(float delta)
{
    if (!open_ || selected_ < 0 || selected_ >= (int)rows_.size() || work_.IsCapturing()) return;
    const InputMenuRow row = rows_[selected_];
    const int dir = delta < 0 ? -1 : 1;
    switch (row.type)
    {
    case InputMenuRowType::PlayerSelect:
    {
        const int n = work_.GetMaxPlayers();
        page_ = ((page_ + dir) % n + n) % n;
        break;
    }
    case InputMenuRowType::Device:
    {
        std::vector<DeviceOption> opts = DeviceOptions();
        const std::string& cur = work_.GetPlayerDevice(page_);
        int idx = 0;
        for (int i = 0; i < (int)opts.size(); ++i)
            if (opts[i].id == cur) { idx = i; break; }
        idx = ((idx + dir) % (int)opts.size() + (int)opts.size()) % (int)opts.size();
        work_.SetPlayerDevice(page_, opts[idx].id);
        break;
    }
    case InputMenuRowType::Deadzone:
    {
        float v = work_.GetPlayerDeadzone(page_) + delta;
        v = std::floor(v * 100.0f + 0.5f) / 100.0f;
        work_.SetPlayerDeadzone(page_, v);
        break;
    }
    default:
        return;
    }
    status_.clear();
    Rebuild();
}

void InputSettingsMenu::ClearSelectedBinding()
{
    if (!open_ || selected_ < 0 || selected_ >= (int)rows_.size() || work_.IsCapturing()) return;
    const InputMenuRow row = rows_[selected_];
    if (row.type != InputMenuRowType::Binding) return;
    // Unbind the slot but keep the others where they are.
    if (row.slot < (int)work_.GetBindings(row.action, row.player).size())
    {
        work_.SetBinding(row.action, row.player, row.slot, InputBinding());
        status_ = LabelFor(row.action) + " [" + std::to_string(row.slot + 1) + "] cleared";
    }
    Rebuild();
}

void InputSettingsMenu::SetPlayerPage(int player)
{
    page_ = std::max(0, std::min(player, work_.GetMaxPlayers() - 1));
    if (open_) Rebuild();
}

void InputSettingsMenu::RefreshRows()
{
    if (open_) Rebuild();
}

// ---------------------------------------------------------------------------
std::string InputSettingsMenu::LabelFor(int action) const
{
    const std::string& name = work_.GetActionName(action);
    auto it = labels_.find(name);
    if (it != labels_.end() && !it->second.empty()) return it->second;
    return work_.GetActionLabel(action);
}

std::vector<int> InputSettingsMenu::OrderedActions() const
{
    std::vector<int> out;
    std::vector<bool> used((size_t)work_.GetActionCount(), false);
    auto visible = [&](int h) {
        return std::find(hidden_.begin(), hidden_.end(), work_.GetActionName(h)) == hidden_.end();
    };
    for (const std::string& n : order_)
    {
        int h = work_.FindAction(n);
        if (h >= 0 && !used[(size_t)h]) { used[(size_t)h] = true; if (visible(h)) out.push_back(h); }
    }
    for (int h = 0; h < work_.GetActionCount(); ++h)
        if (!used[(size_t)h] && visible(h)) out.push_back(h);
    return out;
}

int InputSettingsMenu::SlotCount(int action, int player) const
{
    const int have = (int)work_.GetBindings(action, player).size();
    return std::min(kMaxSlotsShown, std::max(bindingsPerAction_, have + 1));
}

void InputSettingsMenu::KeepSelection(const InputMenuRow* prev)
{
    int pick = -1;
    if (prev)
        for (int i = 0; i < (int)rows_.size(); ++i)
            if (SameRowIdentity(rows_[i], *prev) && RowSelectable(rows_[i])) { pick = i; break; }
    if (pick < 0 && !rows_.empty())
    {
        int start = std::max(0, std::min(selected_, (int)rows_.size() - 1));
        for (int i = 0; i < (int)rows_.size() && pick < 0; ++i)
        {
            int idx = (start + i) % (int)rows_.size();
            if (RowSelectable(rows_[idx])) pick = idx;
        }
    }
    selected_ = pick < 0 ? 0 : pick;
    for (int i = 0; i < (int)rows_.size(); ++i) rows_[i].selected = (i == selected_) && pick >= 0;
}

void InputSettingsMenu::Rebuild()
{
    InputMenuRow prevRow;
    const bool hadPrev = selected_ >= 0 && selected_ < (int)rows_.size();
    if (hadPrev) prevRow = rows_[selected_];
    rows_.clear();
    if (!live_ || !open_) return;

    const int players = work_.GetMaxPlayers();
    page_ = std::max(0, std::min(page_, players - 1));
    const bool capturing = work_.IsCapturing();

    if (players > 1)
    {
        InputMenuRow r;
        r.type = InputMenuRowType::PlayerSelect;
        r.label = "Player";
        r.value = "Player " + std::to_string(page_ + 1) + " of " + std::to_string(players);
        r.player = page_;
        rows_.push_back(r);
    }
    {
        InputMenuRow r;
        r.type = InputMenuRowType::Device;
        r.label = "Device";
        r.player = page_;
        const std::string& cur = work_.GetPlayerDevice(page_);
        for (const DeviceOption& o : DeviceOptions())
            if (o.id == cur) { r.value = o.name; break; }
        r.dirty = live_->GetPlayerDevice(page_) != cur;
        rows_.push_back(r);
    }
    {
        InputMenuRow r;
        r.type = InputMenuRowType::Deadzone;
        r.label = "Stick dead zone";
        r.player = page_;
        r.value = Fmt2(work_.GetPlayerDeadzone(page_));
        r.dirty = live_->GetPlayerDeadzone(page_) != work_.GetPlayerDeadzone(page_);
        rows_.push_back(r);
    }

    std::string lastCtx;
    for (int h : OrderedActions())
    {
        if (work_.GetActionContext(h) != lastCtx)
        {
            lastCtx = work_.GetActionContext(h);
            InputMenuRow hr;
            hr.type = InputMenuRowType::Header;
            hr.label = Title(lastCtx);
            hr.enabled = false;
            rows_.push_back(hr);
        }
        const bool perPlayer = work_.IsActionPerPlayer(h);
        const int player = perPlayer ? page_ : 0;
        const std::vector<InputBinding>& bl = work_.GetBindings(h, player);
        const bool atDefault = work_.IsActionAtDefault(h, player);
        const bool dirty = !(bl == live_->GetBindings(h, player));
        const int slots = SlotCount(h, player);
        for (int s = 0; s < slots; ++s)
        {
            InputMenuRow r;
            r.type = InputMenuRowType::Binding;
            r.label = LabelFor(h) + " [" + std::to_string(s + 1) + "]";
            r.action = h;
            r.player = player;
            r.slot = s;
            r.shared = !perPlayer;
            r.atDefault = atDefault;
            r.dirty = dirty;
            if (s < (int)bl.size() && bl[s].source != InputSource::None)
            {
                r.value = InputBindingDisplayName(bl[s]);
                r.conflict = !work_.FindConflicts(h, player, bl[s]).empty();
            }
            else
                r.value = "Unbound";
            rows_.push_back(r);
        }
        InputMenuRow rr;
        rr.type = InputMenuRowType::Command;
        rr.command = InputMenuCommand::ResetAction;
        rr.label = "Reset this action";
        rr.value = LabelFor(h);
        rr.action = h;
        rr.player = player;
        rr.shared = !perPlayer;
        rr.atDefault = atDefault;
        rr.enabled = !atDefault;
        rows_.push_back(rr);
    }

    {
        InputMenuRow hr;
        hr.type = InputMenuRowType::Header;
        hr.label = "Commands";
        hr.enabled = false;
        rows_.push_back(hr);
        InputMenuRow r;
        r.type = InputMenuRowType::Command;
        r.command = InputMenuCommand::Apply;
        r.label = "Apply";
        r.value = IsDirty() ? "Save changes" : "No changes";
        r.dirty = IsDirty();
        rows_.push_back(r);
        r = InputMenuRow();
        r.type = InputMenuRowType::Command;
        r.command = InputMenuCommand::Cancel;
        r.label = "Cancel";
        r.value = "Discard changes";
        rows_.push_back(r);
        r = InputMenuRow();
        r.type = InputMenuRowType::Command;
        r.command = InputMenuCommand::ResetAll;
        r.label = "Reset all";
        r.value = "Restore the default bindings";
        rows_.push_back(r);
    }

    // Mark the slot being captured.
    if (capturing && capRow_.action >= 0)
        for (InputMenuRow& r : rows_)
            if (r.type == InputMenuRowType::Binding && r.action == capRow_.action &&
                r.player == capRow_.player && r.slot == capRow_.slot)
            {
                r.capturing = true;
                r.value = "Press an input...";
            }

    KeepSelection(hadPrev ? &prevRow : nullptr);
}

// ---------------------------------------------------------------------------
std::string InputSettingsMenu::GetStatusLine() const
{
    if (!open_) return "Closed";
    if (work_.IsCapturing())
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.1f", work_.GetCaptureTimeLeft());
        return "Press the new input for " + LabelFor(capRow_.action) + " [" +
               std::to_string(capRow_.slot + 1) + "] (" + buf + " s)";
    }
    if (!status_.empty()) return status_;
    return IsDirty() ? "Modified" : "No pending changes";
}

std::string InputSettingsMenu::GetFooterLine() const
{
    if (open_ && work_.IsCapturing())
    {
        const InputKeyEntry* e = InputKeyEntryByCode(work_.GetCaptureCancelKey());
        return std::string(e ? e->display : "The cancel key") + " = cancel";
    }
    return "Up/Down = select   Left/Right = change   Accept = edit   Clear = unbind   Back = cancel";
}
