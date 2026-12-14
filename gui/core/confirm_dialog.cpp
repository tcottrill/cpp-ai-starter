// SPDX-License-Identifier: MIT
// confirm_dialog.cpp
//
// Implements the generic modal Yes/No prompt. All visuals go into the shared
// UI draw list inside one Overlay UIDrawStackScope, so the dialog paints above
// the screen beneath it. Within the scope the renderer sorts by layer and keeps
// emission order within a layer, so the box (emitted first) sits under the
// buttons.
//
// ui_back and the No button both run the same path (FireNoAndClose_) so
// cancel behavior is consistent regardless of how the user dismisses the
// dialog. Keyboard/gamepad navigation between Yes and No drives a focus
// index that maps to UIElement.focused on each button so UIButton_Update
// draws the focused button in the Hovered visual state.
//
// ASCII-only comments.

#include "confirm_dialog.h"

#include "ui_draw.h"
#include "ui_theme.h"
#include "ui_input.h"
#include "ui_widgets.h"     // UIChrome_TryDrawSkinned for the optional panel skin
#include "screen_theme.h"   // g_screenTheme (panelSkin lookup)
#include "winfont.h"        // FontHandle, Font_MeasureTextWidthScaled
#include "winfont_textbox.h" // UIFontSet, GameTextGetFont, GAME_FONT_TITLE

#include "ui_retained_host.h"

#include "sys_log.h"

#include <algorithm>        // std::max, std::min

#include "MathUtils.h"
using Vec2 = aae::math::vec2;
using Vec4 = aae::math::vec4;

// Draw list, input, fonts and canvas size come from the host (UIRetainedHost);
// g_uiTheme and g_screenTheme are owned by the module (screen_theme.cpp).

namespace
{
    // Dialog geometry (top-down canvas coords, matching UIButton).
    //
    // Width is computed per-Open() so the dialog auto-expands to fit the
    // prompt; the minimum width (kMinDlgW below) reproduces the original
    // hard-coded layout for short prompts like "Quit". Buttons stay anchored
    // at kEdgePad from each inner edge, so the gap between them grows as
    // the dialog widens.
    //
    // Height is fixed -- only the horizontal layout reacts to the prompt.
    // All dimensions derive from named constants so a single tweak ripples.
    // Global size multiplier for the whole dialog. 1.0 = original layout;
    // 0.8 shrinks panel, buttons, text inset, etc. by 20% across the board.
    // The prompt text style scale lives in Render() below and is multiplied
    // by the same factor so the text shrinks proportionally.
    constexpr float kScale     = 0.8f;

    constexpr float kBtnW      = 160.0f * kScale;
    constexpr float kBtnH      = 60.0f  * kScale;
    constexpr float kBtnGap    = 30.0f  * kScale;  // minimum gap (= gap at minimum width)
    constexpr float kEdgePad   = 30.0f  * kScale;
    constexpr float kTopPad    = 20.0f  * kScale;
    constexpr float kTextToBtn = 18.0f  * kScale;
    constexpr float kBottomPad = 25.0f  * kScale;
    constexpr float kTextH     = 70.0f  * kScale;

    // Prompt text scale matches the value used in Render(); duplicated here
    // so UpdateLayout_ can measure the rendered width without reaching into
    // the renderer. If you change one, change both.
    constexpr float kPromptScale   = 1.4f * kScale;
    constexpr float kTextSidePad   = 12.0f * kScale;  // inner padding on each side of prompt text

    // Minimum dialog width: enough room for two buttons plus their edge
    // padding and the minimum gap. Matches the pre-auto-expand constexpr.
    constexpr float kMinDlgW = kEdgePad + kBtnW + kBtnGap + kBtnW + kEdgePad;

    // Maximum dialog width: leave a small margin off each canvas edge so
    // a very long prompt does not bleed off-screen. Prompts that exceed
    // this measure are clipped by the text style at the canvas margin --
    // single-line confirm dialogs are not the right home for paragraph text.
    constexpr float kCanvasMargin = 80.0f;   // total, both edges

    constexpr float kDlgH = kTopPad + kTextH + kTextToBtn + kBtnH + kBottomPad;
}

void ConfirmDialog::Init()
{
    if (built_) return;

    yesBtn_.element.name = "confirm_dialog_yes";
    noBtn_.element.name  = "confirm_dialog_no";
    // label + onClick are bound at Open() time so each open call can carry
    // its own action and label without mutating shared state.

    // Seed the geometry with the default minimum-width layout. Open() will
    // recompute via UpdateLayout_(textWidth) once it has a prompt to measure;
    // this initial call exists so the dialog has sensible button rects even
    // before the first Open (defensive against any code that pokes at the
    // buttons between Init and Open).
    UpdateLayout_(0.0f);

    built_ = true;
}

void ConfirmDialog::UpdateLayout_(float textWidth)
{
    // Width grows to fit the prompt with kTextSidePad on each side; clamps
    // to [kMinDlgW, kMaxDlgW] so short prompts keep the original look and
    // very long prompts stop before bleeding off-canvas.
    const Vec2 canvas = UIRetainedHost_Get().canvas;
    canvas_ = canvas;
    promptW_ = textWidth;
    const float maxDlgW = canvas.x - kCanvasMargin;

    const float requiredFromText = textWidth + 2.0f * kTextSidePad;
    dlgW_ = std::max(kMinDlgW, requiredFromText);
    dlgW_ = std::min(dlgW_, maxDlgW);

    // Center on the canvas.
    dlgX_ = (canvas.x - dlgW_) * 0.5f;
    dlgY_ = (canvas.y - kDlgH) * 0.5f;
    const float btnY = dlgY_ + kDlgH - kBottomPad - kBtnH;

    // Buttons anchor at the inner edges (kEdgePad in from each side). The
    // gap between them = dlgW_ - 2*kEdgePad - 2*kBtnW. At dlgW_ == kMinDlgW
    // this collapses to exactly kBtnGap, matching the pre-auto-expand
    // layout. As dlgW_ grows the gap grows with it.
    yesBtnX_ = dlgX_ + kEdgePad;
    noBtnX_  = dlgX_ + dlgW_ - kEdgePad - kBtnW;

    yesBtn_.element.rect = Rect2D(yesBtnX_, btnY, kBtnW, kBtnH);
    noBtn_.element.rect  = Rect2D(noBtnX_,  btnY, kBtnW, kBtnH);

    // Bound the hover/focus expansion to the (current) dialog box so the
    // active-state visual cannot bleed outside the modal. clampExpandToBounds
    // is true by default on UIButton; setting expandBounds is what activates
    // it. Re-pushed each layout pass so re-opens with a different prompt
    // pick up the new bounds.
    const Rect2D dialogRect(dlgX_, dlgY_, dlgW_, kDlgH);
    yesBtn_.expandBounds = dialogRect;
    noBtn_.expandBounds  = dialogRect;
}

void ConfirmDialog::SetActionInput(const UIInputState* input)
{
    focus_.SetActionInput(input);
}

void ConfirmDialog::Open(Callback    onYes,
                         const char* prompt,
                         Callback    onNo,
                         const char* yesLabel,
                         const char* noLabel)
{
    Init();   // defensive: callers may Open without explicit Init.

    if (isOpen_)
    {
        LOG_INFO("ConfirmDialog::Open called while already open -- ignoring");
        return;
    }

    onYes_  = std::move(onYes);
    onNo_   = std::move(onNo);
    prompt_ = (prompt && prompt[0]) ? prompt : "Quit";

    yesBtn_.label = (yesLabel && yesLabel[0]) ? yesLabel : "Yes";
    noBtn_.label  = (noLabel  && noLabel[0])  ? noLabel  : "No";

    // Auto-fit the dialog width to the prompt. Title font may be null if
    // the font system failed to init -- in that case fall back to the
    // default minimum-width layout (UpdateLayout_(0.0f) reproduces the
    // pre-auto-expand geometry byte-for-byte).
    float promptW = 0.0f;
    const UIRetainedHost& host = UIRetainedHost_Get();
    FontHandle titleFont = host.fonts ? GameTextGetFont(*host.fonts, GAME_FONT_TITLE) : FontHandle();
    if (titleFont && !prompt_.empty())
    {
        promptW = Font_MeasureTextWidthScaled(titleFont, prompt_.c_str(), kPromptScale);
        if (promptW < 0.0f) promptW = 0.0f;
    }
    UpdateLayout_(promptW);

    // Yes button: close first so any scene swap kicked off by onYes_ sees a
    // clean (closed) dialog. Then run onYes_.
    yesBtn_.onClick = [this](const UIButton& /*self*/)
    {
        Callback action = onYes_;
        Close();
        if (action) action();
    };

    // No button: fire onNo_ then close. Same path as ui_back cancel below.
    noBtn_.onClick = [this](const UIButton& /*self*/)
    {
        FireNoAndClose_();
    };

    // Build the dialog's focus chain and activate. "Both" orientation means
    // all four arrows toggle between the two side-by-side buttons. Save the
    // prior active group so Close() can restore the scene's chain.
    priorActive_ = UIFocusGroup::ActiveGroup();
    // The scene that owned priorActive_ will stop ticking its focus groups
    // while the dialog is up (see SettingsScene::OnUpdate's early-return).
    // Clear the prior group's focused flags now so its previously-focused
    // row stops drawing under the dialog. Index is preserved -- when
    // Close() reactivates priorActive_, the next Update writes the flags
    // back in.
    if (priorActive_) priorActive_->ClearFocusedFlags();
    focus_.Clear();
    focus_.SetOrientation(UIFocusGroup::Orientation::Both);
    focus_.Add(&yesBtn_.element);
    focus_.Add(&noBtn_.element);
    focus_.SetIndex(0);   // default focus on Yes -- standard confirm-quit UX
    // Activate() is deferred to the first Update() after Open. This keeps
    // the scene's focus group active for the opening frame so the keypress
    // that triggered Open (typically ui_back via Esc, but possibly ui_accept
    // via Enter from a scene-level button) is not visible to the dialog's
    // own widgets on the same frame.

    // justOpened_ swallows one frame of focus-driven input so the keypress
    // that opened the dialog (typically ui_back from the scene) doesn't get
    // re-read as cancel by the dialog's own Update on the same frame.
    justOpened_ = true;

    isOpen_  = true;
    LOG_INFO("ConfirmDialog: opened (\"%s\")", prompt_.c_str());
}

void ConfirmDialog::Close()
{
    if (!isOpen_) return;
    isOpen_     = false;
    justOpened_ = false;

    // Restore whoever owned focus before Open(). If nothing was active before
    // we opened, the focus stack just goes empty -- that matches the
    // pre-open state.
    if (priorActive_) priorActive_->Activate();
    priorActive_ = nullptr;

    onYes_      = nullptr;
    onNo_       = nullptr;
    LOG_INFO("ConfirmDialog: closed");
}

void ConfirmDialog::FireNoAndClose_()
{
    Callback action = onNo_;
    Close();
    if (action) action();
}

void ConfirmDialog::Update(float dt)
{
    // Capture dt unconditionally so a Render that follows Close() (rare
    // but possible during a fade-out frame) still uses a sensible value.
    lastDt_ = dt;

    if (!isOpen_) return;

    // First-frame-after-Open: claim focus and arm one-frame input
    // suppression so the keypress that opened the dialog cannot be
    // re-observed by its own widgets or by the ui_back cancel check
    // below on this same frame. The suppression spans this Update plus
    // the following Render (where yesBtn_/noBtn_ tick and call the
    // static WasFooPressed helpers); UIFocusGroup auto-clears it on
    // the NEXT Update so frame two reads input normally.
    //
    // We no longer early-return here -- the flag does the gating and the
    // rest of the function runs normally, which keeps focused flags
    // written and any future per-frame work (animation, etc.) ticked
    // even on the opening frame.
    if (justOpened_)
    {
        justOpened_ = false;
        focus_.Activate();
        focus_.SuppressInputForOneFrame();
    }

    // Tick the focus group. It writes element.focused on the buttons; the
    // UIButton_Update calls inside Render() pick that up to draw the
    // focused button in the Hovered visual state. UIButton_Update also
    // reads UIFocusGroup::WasAcceptPressed() and fires onClick when the
    // active button is focused, so we don't need to handle ui_accept here.
    focus_.Update();

    // ui_back: cancel == clicking No. Static helper queries the active group
    // so we don't need our own input pointer.
    if (focus_.IsActive() && UIFocusGroup::WasBackPressed())
    {
        FireNoAndClose_();
        return;
    }
}

void ConfirmDialog::Render()
{
    const float dt = lastDt_;
    if (!isOpen_) return;

    // No host wired (or no input): nothing to draw into this frame.
    const UIRetainedHost& host = UIRetainedHost_Get();
    if (!host.draw || !host.input) return;
    UIDrawList&   drawList   = *host.draw;
    UIInputState& inputState = *host.input;

    // Canvas changed since the layout was computed (resolution change).
    if (host.canvas.x != canvas_.x || host.canvas.y != canvas_.y)
        UpdateLayout_(promptW_);

    // Own Overlay stacking scope: the whole dialog paints above the screen
    // underneath, which uses the same Content/ContentFront layers. Inside the
    // scope, layers order the box (Content) under its border, prompt and the
    // buttons; ties keep emission order, so the buttons ticked after the box
    // land on top of it.
    UIDrawStackScope dialogScope(drawList, UIDrawLayer::Overlay);

    // Chrome comes from the active ScreenTheme. If g_screenTheme.panelSkin is
    // enabled and the atlas region resolves, the dialog box renders as a
    // skinned (optionally 9-sliced) bitmap -- the Stardew/Kenney path. If the
    // skin is disabled OR the atlas lookup fails, fall back to the legacy
    // color-drawn fill + border using panel.colors so themes without a panel
    // skin look identical to before this change.
    //
    // dlgX_/dlgW_ are populated by UpdateLayout_; for the default-width case
    // (short prompts) the dialogRect is byte-for-byte the pre-auto-expand
    // rect, so themed and unthemed paths both look unchanged.
    const Rect2D dialogRect(dlgX_, dlgY_, dlgW_, kDlgH);

    const bool drewSkinned = UIChrome_TryDrawSkinned(
        drawList,
        dialogRect,
        g_screenTheme.panelSkin,
        UIVisualState::Normal,
        UIDrawLayer::Content,
        0);

    if (!drewSkinned)
    {
        // 1. Dialog box fill (slight rounded corners).
        drawList.AddRect(
            dialogRect,
            g_uiTheme.panel.colors.normalFill,
            UIDrawLayer::Content,
            0,
            8.0f);

        // 2. Dialog border on top of the fill.
        drawList.AddBorder(
            dialogRect,
            g_uiTheme.panel.colors.normalBorder,
            2.0f,
            UIDrawLayer::ContentFront,
            0,
            8.0f);
    }

    // 3. Prompt text centered in the band above the buttons.
    {
        // Text scale tracks the panel-wide kScale so a shrunk dialog also
        // shrinks the prompt. Must match kPromptScale used in UpdateLayout_
        // for the measured width to agree with the rendered width.
        UITextStyle style = UIHelpers_MakeTextStyle(
            UITextRole::Title,
            g_uiTheme.titleText,
            UITextAlign::Center,
            UITextVAlign::Middle,
            kPromptScale);

        Rect2D textRect(
            dlgX_ + kTextSidePad,
            dlgY_ + kTopPad,
            dlgW_ - kTextSidePad * 2.0f,
            kTextH);

        drawList.AddText(
            textRect,
            prompt_,
            style,
            UIDrawLayer::ContentFront,
            0);
    }

    // 4. Yes / No buttons. UIButton_Update does hit-testing+callbacks AND
    //    emits the visuals at the moment it's called -- so doing it here,
    //    after the box, makes the buttons paint on top.
    UIButton_Update(yesBtn_, drawList, inputState, g_uiTheme, dt);
    UIButton_Update(noBtn_,  drawList, inputState, g_uiTheme, dt);
}
