// SPDX-License-Identifier: MIT
// ===========================================================================
// hello_gui.cpp - a program that uses the shared gui module and nothing else
// of a game: a window from the window module, a Vulkan or OpenGL surface, the
// gui renderers and fonts, and the widgets of hello_demo.cpp.
//
//   hello_gui [--backend=gl|vk] [--font=<ttf>] [--shot=<png>] [--script=resize|minimize|input|scale] [--skin-fields]
//             [--skin=<name>] [--skins=<folder>] [--switcher] [--validation] [--modal] [--border-editor] [-x11|-wayland (Linux)]
//
//   --backend     vk (default) or gl
//   --font        a TrueType file; default is the platform's (Arial on Windows,
//                 DejaVu Sans or another common font on Linux)
//   --shot        draw a fixed number of frames, save the last one as a PNG, exit 0
//   --script      resize: resize the window, open the modal popup, check it fits
//                 minimize: minimize, run frames, restore, check a frame is drawn
//                 input: feed pointer and key events through the same event
//                 handlers the window calls, check what the widgets did
//                 (all exit 1 on a failed check, and need no person; a script that the
//                 platform cannot run says SKIP with the reason and exits 77)
//   --validation  Vulkan: the Khronos validation layer (with synchronization checks)
//   --modal       open the modal popup at start
//   --skin-fields print the field reference of the skin file format and exit (no window)
//   --skin        start with this skin or theme (a skin of the skins folder, or default,
//                 windows-light, windows-dark) instead of hello-skin
//   --skins       the folder of *.skin.json files; default: "skins" beside the atlas
//   --border-editor  test only: draw the style editor's skin art panel (the border editor) on the skin in use
//   --switcher    draw the "Skins" window in a --shot run too (a --shot run leaves it out
//                 so its picture stays the same as before the window existed)
// Keys: F5 reloads the skin files that changed; F6 opens the style editor (borders, "Save as
// skin" into the skins folder).
//
// This file is the host: window events in, frames out. The widgets are in
// hello_demo.cpp; the two graphics backends are in hello_vk.cpp and hello_gl.cpp;
// everything that differs per operating system is behind hello_platform.h.
// It includes no OS header.
// ===========================================================================
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "hello_app.h"
#include "hello_backend.h"
#include "hello_demo.h"
#include "hello_platform.h"

#include "png_loader.h"
#include "sys_log.h"
#include "sys_window.h"
#include "ui_edit_keys.h"
#include "ui_input.h"
#include "ui_key_mods.h"
#include "ui_navigation_events.h"
#include "ui_navigation_win32.h"
#include "ui_skin_file.h"
#include "ui_text_input_events.h"
#include "vk_core.h"
#include "window_keys.h"

namespace
{
    constexpr int kShotFrames = 12;        // frames drawn before the picture is taken
    // Only --shot and --script runs have a frame budget: one that is not done by then
    // has failed. A plain run has no limit and ends when the window is closed.
    constexpr int kFrameBudget = 3000;

    // ---------------------------------------------------------------- logging
    // Module log lines (window, vk_core) go to the log file and the console.
    void ModuleLog(int level, const char* message)
    {
        if (level >= 2)      LOG_ERROR("%s", message);
        else if (level == 1) LOG_WARN("%s", message);
        else                 LOG_INFO("%s", message);
    }

    // ---------------------------------------------------------------- input
    // What the window tells us, kept until the gui asks for a sample.
    struct InputState
    {
        int  x = -10000, y = -10000;       // client pixels; far away while the pointer is outside
        bool left = false, right = false, middle = false;
        uint32_t leftPresses = 0, rightPresses = 0, middlePresses = 0;   // so a quick tap is not lost
        int  wheel = 0;                    // running counter, 120 per notch
        bool focused = true;
        bool assumeFocused = false;        // the input script feeds events by hand, whatever has the focus
        std::map<uint32_t, UINavigationKey> heldNav;   // virtual key -> navigation key
    };
    InputState g_in;

    UIInputSample SampleInput(bool /*asOpenGLCoords*/)
    {
        const WindowState& ws = GetSystemWindow().State();
        UIInputSample s;
        s.x = g_in.x;
        s.y = g_in.y;
        s.leftDown = g_in.left;
        s.rightDown = g_in.right;
        s.middleDown = g_in.middle;
        s.leftPresses = g_in.leftPresses;
        s.rightPresses = g_in.rightPresses;
        s.middlePresses = g_in.middlePresses;
        s.wheelAccum = g_in.wheel;
        s.clientWidth = ws.clientWidth;
        s.clientHeight = ws.clientHeight;
        s.focused = g_in.focused || g_in.assumeFocused;
        s.keyMods = hello_platform::KeyMods();
        s.timeSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        return s;
    }

    // ---------------------------------------------------------------- the app
    struct Options
    {
        std::string backend = "vk";
        std::string font;
        std::string shot;
        std::string script;
        bool validation = false;
        bool modal = false;
        bool skinFields = false;   // print the skin field reference and exit
        std::string skin;          // --skin=
        std::string skinsFolder;   // --skins=
        bool switcher = false;     // --switcher
        bool borderEditor = false; // --border-editor
        std::string uiScale;       // --ui-scale=; empty: the monitor's, and 1 in a --shot or --script run
        std::string text;          // --text=
        bool widgets = false;      // --widgets
    };

    class App final : public IWindowEvents
    {
    public:
        App(IHelloBackend& backend, HelloDemo& demo, const Options& options)
            : backend_(backend), demo_(demo), options_(options) {}

        // ---- window events -------------------------------------------------
        void OnResize(int, int) override { backend_.OnResize(); }
        void OnModalFrame() override { RunFrame(); }   // the window is being dragged or resized

        void OnFocusChanged(bool focused) override
        {
            g_in.focused = focused;
            if (!focused)
            {
                g_in.left = g_in.right = g_in.middle = false;
                g_in.heldNav.clear();
                UINavigationEvents::Clear();
                hello_platform::ClearKeys();   // a key released while unfocused must not stay held
            }
        }

        void OnPointerMove(int x, int y) override { g_in.x = x; g_in.y = y; }
        void OnPointerHover(bool inside) override
        {
            if (!inside) { g_in.x = -10000; g_in.y = -10000; }
        }
        void OnPointerButton(PointerButton button, bool pressed, int x, int y) override
        {
            g_in.x = x;
            g_in.y = y;
            if (button == PointerButton::Left)   g_in.left = pressed;
            if (button == PointerButton::Right)  g_in.right = pressed;
            if (button == PointerButton::Middle) g_in.middle = pressed;
            if (pressed && button == PointerButton::Left)   ++g_in.leftPresses;
            if (pressed && button == PointerButton::Right)  ++g_in.rightPresses;
            if (pressed && button == PointerButton::Middle) ++g_in.middlePresses;
        }
        void OnFilesDropped(const std::vector<std::string>& paths, int, int) override { demo_.NoteDrop(paths); }
        void OnPointerWheel(double, double dy) override
        {
            g_in.wheel += static_cast<int>(std::lround(dy * 120.0));
        }

        void OnTextInput(uint32_t utf16Unit) override
        {
            // Control characters (Ctrl+A and friends) are edit keys, not text.
            if (UITextInputEvents::AnyFocused() && utf16Unit >= 0x20)
                UITextInputEvents::PushChar(utf16Unit);
        }

        bool OnKeyDown(uint32_t key, bool repeat) override
        {
            hello_platform::NoteKey(key, true);
            const uint32_t mods = hello_platform::KeyMods();

            // Where a window has no title bar and no Alt+F4 (a desktop in Game Mode), Escape
            // with nothing to close, or Ctrl+Q, ends the program. File > Quit does too. Ctrl+Q
            // is deliberately not guarded: it is not a text-edit key (only Ctrl+A/C/X/V/Z/Y are),
            // AltGr counts as Alt so it never triggers it, and it is the quit that works while
            // a text field or popup has the keyboard.
            if (hello_platform::EscapeQuits() && !repeat)
            {
                const bool nothingOpen = !UITextInputEvents::AnyFocused() && !demo_.AnyPopupOpen();
                if ((key == WKEY_ESCAPE && nothingOpen) || (key == 'Q' && UIKeyMods_IsShortcut(mods)))
                {
                    LOG_INFO("quit requested by the keyboard");
                    ++quitKeys_;
                    if (!captureQuit_)   // the input script counts these instead, to try both keys
                        GetSystemWindow().RequestQuit(0);
                    return true;
                }
            }

            UIKeyEvents::Push(key, mods, repeat);   // for UIContext::Shortcut

            // F5 reloads the skin files that changed on disk (edit hello.skin.json while the
            // program runs, press F5, see the change).
            if (key == WKEY_F5 && !repeat)
            {
                demo_.ReloadSkins();
                return true;
            }
            // F6 opens and closes the style editor (with its border editor and "Save as skin").
            if (key == WKEY_F6 && !repeat)
            {
                demo_.ToggleStyleEditor();
                return true;
            }

            // Ctrl+Plus, Ctrl+Minus, Ctrl+0: the UI scale, as in a web browser.
            if (UIKeyMods_IsShortcut(mods) &&
                (key == WKEY_OEM_PLUS || key == WKEY_ADD || key == WKEY_OEM_MINUS || key == WKEY_SUBTRACT ||
                 key == '0' || key == WKEY_NUMPAD0))
            {
                demo_.StepScale((key == WKEY_OEM_PLUS || key == WKEY_ADD) ? 1
                                : (key == WKEY_OEM_MINUS || key == WKEY_SUBTRACT) ? -1 : 0);
                return true;
            }

            UINavigationKey nav;
            if (UINavigationWin32::TryMapVirtualKey(key, nav, (mods & UI_KEYMOD_SHIFT) != 0))
            {
                UINavigationEvents::Push(nav, repeat);
                g_in.heldNav[key] = nav;
            }

            if (UITextInputEvents::AnyFocused())
            {
                if (UIKeyMods_IsShortcut(mods) &&
                    (key == 'A' || key == 'C' || key == 'X' || key == 'V' || key == 'Z' || key == 'Y'))
                {
                    UITextInputEvents::PushEditKey(key, mods);
                    return true;
                }
                switch (key)
                {
                case WKEY_BACK: case WKEY_DELETE: case WKEY_LEFT: case WKEY_RIGHT:
                case WKEY_UP: case WKEY_DOWN: case WKEY_HOME: case WKEY_END:
                case WKEY_RETURN: case WKEY_ESCAPE:
                    UITextInputEvents::PushEditKey(key, mods);
                    return true;
                default:
                    break;
                }
            }
            return false;
        }

        void OnKeyUp(uint32_t key) override
        {
            hello_platform::NoteKey(key, false);
            g_in.heldNav.erase(key);
        }

        // ---- one frame -----------------------------------------------------
        // Returns true when a frame was presented.
        bool RunFrame()
        {
            if (inFrame_)
                return false;   // guards against re-entry from OnModalFrame
            inFrame_ = true;

            const auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - last_).count();
            last_ = now;
            dt = (std::min)((std::max)(dt, 0.0001f), 0.1f);

            const WindowState& ws = GetSystemWindow().State();
            // The canvas is the client area in UI pixels: real pixels / UI scale. The fonts
            // are baked for that scale here, before the frame is opened.
            const float scale = demo_.UpdateScale(ws.clientWidth, ws.clientHeight, ws.dpiScale, dt);
            const float spanW = static_cast<float>(ws.clientWidth) / scale;
            const float spanH = static_cast<float>(ws.clientHeight) / scale;
            const int canvasW = static_cast<int>(std::lround(spanW));
            const int canvasH = static_cast<int>(std::lround(spanH));

            bool presented = false;
            if (backend_.BeginFrame(canvasW, canvasH, ws.clientWidth, ws.clientHeight))
            {
                std::vector<UINavigationKey> held;
                for (const auto& entry : g_in.heldNav)
                    held.push_back(entry.second);
                UINavigationEvents::SetHeld(held);

                demo_.Build(canvasW, canvasH, dt);
                backend_.Render(demo_.Context().DrawList(), demo_.Fonts(), demo_.Styles(), spanW, spanH);

                const bool wantShot = !options_.shot.empty() && presentedFrames_ + 1 >= kShotFrames;
                const bool wantCapture = captureNext_ && !wantShot;   // the input script's own picture
                presented = backend_.EndFrame(wantShot ? &shot_ : wantCapture ? &capture_ : nullptr);
                if (wantShot && presented)
                    shotTaken_ = true;
                if (wantCapture && presented)
                {
                    captureNext_ = false;
                    captureReady_ = true;
                }
            }
            else
            {
                ++skippedFrames_;
            }
            if (presented)
                ++presentedFrames_;
            ++frames_;
            inFrame_ = false;
            return presented;
        }

        // ---- the scripted checks -------------------------------------------
        enum class Step { Warmup, Resized, Minimized, Restored, Done };

        // Called once per loop iteration after RunFrame. Sets failed_ on a failed
        // check and asks the window to quit when the script is finished.
        void StepScript(ISystemWindow& window)
        {
            if (options_.script == "resize")
                StepResize(window);
            else if (options_.script == "minimize")
                StepMinimize(window);
            else if (options_.script == "input")
                StepInput(window);
            else if (options_.script == "scale")
                StepUiScale(window);
        }

        bool Failed() const { return failed_; }
        int  ChecksRun() const { return checks_; }
        int  ChecksSkipped() const { return skippedChecks_; }
        // The whole script could not run on this platform (SKIP, exit 77).
        bool ScriptSkipped() const { return scriptSkipped_; }
        const std::string& SkipReason() const { return skipReason_; }
        bool ShotTaken() const { return shotTaken_; }
        const HelloImage& Shot() const { return shot_; }
        int  Frames() const { return frames_; }
        int  PresentedFrames() const { return presentedFrames_; }
        int  SkippedFrames() const { return skippedFrames_; }
        bool ScriptDone() const { return step_ == Step::Done; }

        // The main loop ended. If the script's last step was a quit request, the loop
        // ending is what proves it worked.
        void NoteLoopEnded()
        {
            if (expectQuit_)
            {
                expectQuit_ = false;
                ++checks_;
                LOG_INFO("input check ok: the quit request ended the main loop");
                step_ = Step::Done;
            }
        }

    private:
        // The script cannot go on here: say so, finish it, and let the exit code
        // (77, not 0) and the summary line carry it.
        void SkipScript(const std::string& reason, ISystemWindow& window)
        {
            LOG_WARN("script SKIPPED: %s", reason.c_str());
            scriptSkipped_ = true;
            skipReason_ = reason;
            step_ = Step::Done;
            window.RequestQuit(failed_ ? 1 : 0);
        }

        void Fail(const char* fmt, ...)
        {
            char text[512];
            va_list ap;
            va_start(ap, fmt);
            std::vsnprintf(text, sizeof(text), fmt, ap);
            va_end(ap);
            LOG_ERROR("script check failed: %s", text);
            failed_ = true;
        }

        // scale: at several UI scales and in "fit window", the canvas must be the client size
        // divided by the scale, the fonts baked for that scale exactly once per change, the text
        // measured as wide as at 100% (no layout change), and a click aimed in real pixels must
        // reach the button.
        void StepUiScale(ISystemWindow& window)
        {
            if (burst_ > 0)
            {
                StepBurst(window);
                return;
            }
            static const char* const choices[] = { "1", "1.5", "1.37", "3", "fit", "0.75", "1" };
            // At 3 the canvas is 320x180: the panel is squeezed and the button is out of view.
            const bool click = std::strcmp(choices[stage_], "3") != 0;
            constexpr int kSettle = 24;
            UIFontSet& fonts = demo_.Fonts();
            const char* const sample = "Text of the same width at every scale";
            if (stageFrame_ == 0)
            {
                bakesBefore_ = demo_.FontBakes();
                scaleBefore_ = demo_.UiScale();
                clicksBefore_ = demo_.Clicks();
                if (!demo_.SetScaleChoice(choices[stage_]))
                    Fail("the scale choice \"%s\" was refused", choices[stage_]);
                settleUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
            }
            ++stageFrame_;
            const float s = demo_.UiScale();
            if (stageFrame_ == 6) AimScaled(demo_.WidgetRects().skinned, s);
            if (stageFrame_ == 9 && click) Press();
            if (stageFrame_ == 12 && click) Release();
            if (stageFrame_ < kSettle || std::chrono::steady_clock::now() < settleUntil_)
                return;

            const float cw = static_cast<float>(window.ClientWidth()), ch = static_cast<float>(window.ClientHeight());
            const bool fit = std::strcmp(choices[stage_], "fit") == 0;
            const float want = fit ? (std::min)(cw / HelloDemo::kDesignW, ch / HelloDemo::kDesignH)
                                   : std::strtof(choices[stage_], nullptr);
            const Vec2 canvas = demo_.Context().CanvasSize();
            const float width = Font_MeasureTextWidthScaled(fonts.ui, sample, 1.f);
            if (stage_ == 0)
                width100_ = width;
            const int bakes = demo_.FontBakes() - bakesBefore_;
            const int wantBakes = std::fabs(want - scaleBefore_) > 1e-4f ? 1 : 0;
            const Rect2D panel = demo_.Context().WindowRect("Hello gui");
            if (stage_ == 0)
                panel100_ = panel;
            checks_ += 6;
            if (std::fabs(s - want) > 1e-3f)
                Fail("scale %s: the UI scale is %.3f, wanted %.3f", choices[stage_], s, want);
            if (std::fabs(canvas.x - cw / s) > 0.51f || std::fabs(canvas.y - ch / s) > 0.51f)
                Fail("scale %s: canvas %.1fx%.1f is not the client area %.0fx%.0f / %.3f", choices[stage_], canvas.x, canvas.y, cw, ch, s);
            if (std::fabs(fonts.ui->bakeScale - s * g_uiTheme.textScale) > 1e-3f || bakes != wantBakes)
                Fail("scale %s: the text is baked for %.3f after %d bake(s), wanted %.3f after %d", choices[stage_],
                     fonts.ui->bakeScale, bakes, s * g_uiTheme.textScale, wantBakes);
            if (std::fabs(width - width100_) > 0.05f)
                Fail("scale %s: the sample text measures %.3f, at 100%% it was %.3f", choices[stage_], width, width100_);
            if (demo_.Clicks() != clicksBefore_ + (click ? 1 : 0))
                Fail("scale %s: the click on the skinned button did not count once", choices[stage_]);
            if (std::strcmp(choices[stage_], "1") == 0 &&
                (panel.width != panel100_.width || panel.height != panel100_.height || panel.x != panel100_.x || panel.y != panel100_.y))
                Fail("scale %s: the panel did not get its size back after the small canvas", choices[stage_]);
            LOG_INFO("scale check %s: scale %.3f, canvas %.0fx%.0f, text width %.2f, %d bake(s)", choices[stage_], s,
                     canvas.x, canvas.y, width, bakes);

            stageFrame_ = 0;
            if (++stage_ >= static_cast<int>(std::size(choices)))
            {
                burst_ = 40;   // see below
                return;
            }
        }

        // Many bakes, one per frame: a backend must not run out of anything.
        void StepBurst(ISystemWindow& window)
        {
            if (--burst_ > 0)
            {
                demo_.SetScaleChoice(burst_ % 2 ? "1" : "1.25");
                return;
            }
            {
                ++checks_;
                const UIFontSet& fonts = demo_.Fonts();
                if (!fonts.ui->initialized || !fonts.hud->initialized || !fonts.title->initialized || !fonts.debug->initialized)
                    Fail("a font was lost after 40 scale changes");
                else
                    LOG_INFO("scale check: 40 scale changes in 40 frames, every font still there (%d bakes)", demo_.FontBakes());
                step_ = Step::Done;
                window.RequestQuit(failed_ ? 1 : 0);
            }
        }

        // resize: 960x540 as created, then 1280x720, then 800x600, then 360x240 (smaller
        // than the popup's preferred width, so the popup must shrink). At each size
        // the modal popup must be open, inside the client area, and the canvas the
        // context reports must equal the client size.
        void StepResize(ISystemWindow& window)
        {
            struct Stage { int w, h; };
            static const Stage stages[] = { { 0, 0 }, { 1280, 720 }, { 800, 600 }, { 360, 240 } };   // 0 = as created
            constexpr int kSettle = 12;   // frames for the swapchain, the popup measure and placement

            if (stageFrame_ == 0)
            {
                stageAsked_ = std::chrono::steady_clock::now();
                lateSize_ = false;
                const Stage& st = stages[stage_];
                std::string why;
                if (st.w > 0)
                {
                    const hello_platform::WindowOp op = hello_platform::ResizeClient(st.w, st.h, &why);
                    if (op == hello_platform::WindowOp::Unsupported)
                    {
                        SkipScript("this platform cannot resize the window: " + why, window);
                        return;
                    }
                    if (op == hello_platform::WindowOp::Refused)
                        Fail("the OS refused to resize the window to %dx%d (%s)", st.w, st.h, why.c_str());
                }
                if (stage_ == 0)
                    demo_.RequestModal();   // the same flag a click on the button sets
            }
            ++stageFrame_;
            if (stageFrame_ < kSettle)
                return;

            const Stage& st = stages[stage_];
            const int cw = window.ClientWidth(), ch = window.ClientHeight();
            // Where the window manager answers a resize request later (Linux), wait for the
            // new size for a bounded number of seconds, then give the swapchain and the popup
            // their settling frames at that size. A size that never comes is a failure below.
            const bool sizeOk = st.w == 0 || (cw == st.w && ch == st.h);
            const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - stageAsked_).count();
            if (!sizeOk && waited < hello_platform::ResizeWaitSeconds())
            {
                lateSize_ = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));   // a bounded wait, not a spin
                return;
            }
            if (sizeOk && lateSize_)
            {
                lateSize_ = false;
                stageFrame_ = 1;   // the size just arrived: settle again at it
                return;
            }
            ++checks_;
            if (st.w > 0 && (cw != st.w || ch != st.h))
                Fail("asked for a %dx%d client area, the window has %dx%d", st.w, st.h, cw, ch);

            const Vec2 canvas = demo_.Context().CanvasSize();
            ++checks_;
            if (static_cast<int>(canvas.x) != cw || static_cast<int>(canvas.y) != ch)
                Fail("canvas %.0fx%.0f differs from the client area %dx%d", canvas.x, canvas.y, cw, ch);

            Rect2D modal;
            ++checks_;
            if (!demo_.ModalRect(modal))
            {
                Fail("%dx%d: the modal popup panel was not drawn", cw, ch);
            }
            else
            {
                const float eps = 0.5f;
                const bool inside = modal.x >= -eps && modal.y >= -eps &&
                                    modal.x + modal.width <= static_cast<float>(cw) + eps &&
                                    modal.y + modal.height <= static_cast<float>(ch) + eps;
                LOG_INFO("resize check %dx%d: modal rect x=%.1f y=%.1f w=%.1f h=%.1f, canvas %.0fx%.0f, %s",
                         cw, ch, modal.x, modal.y, modal.width, modal.height, canvas.x, canvas.y,
                         inside ? "inside" : "OUTSIDE");
                if (!inside)
                    Fail("%dx%d: the modal rect is not inside the client area", cw, ch);
            }

            stageFrame_ = 0;
            if (++stage_ >= static_cast<int>(sizeof(stages) / sizeof(stages[0])))
            {
                step_ = Step::Done;
                window.RequestQuit(failed_ ? 1 : 0);
            }
        }

        // minimize: minimize, run frames with a 0x0 client area, restore, and
        // require that a frame is drawn afterwards.
        void StepMinimize(ISystemWindow& window)
        {
            ++stageFrame_;
            switch (step_)
            {
            case Step::Warmup:
                if (stageFrame_ == 8)
                {
                    ++checks_;
                    if (presentedFrames_ == 0)
                        Fail("no frame was presented before minimizing");
                    std::string why;
                    const hello_platform::WindowOp op = hello_platform::Minimize(&why);
                    if (op == hello_platform::WindowOp::Unsupported)
                    {
                        SkipScript("this platform cannot minimize the window: " + why, window);
                        break;
                    }
                    if (op == hello_platform::WindowOp::Refused)
                        Fail("the OS refused to minimize the window (%s)", why.c_str());
                    step_ = Step::Minimized;
                    stageFrame_ = 0;
                    presentedAtMinimize_ = presentedFrames_;
                    minimizeAsked_ = std::chrono::steady_clock::now();
                }
                break;
            case Step::Minimized:
                if (stageFrame_ == 1 && !window.State().minimized)
                    LOG_WARN("minimize: the window does not report minimized yet");
                if (stageFrame_ >= 40)   // frames run with a zero client area
                {
                    // Where the window manager may take its time (Linux), the answer is awaited
                    // for a bounded number of seconds; a manager that never answers ignored the
                    // request, which is a SKIP, not a pass and not a failure.
                    const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - minimizeAsked_).count();
                    if (!window.State().minimized && waited < hello_platform::MinimizeWaitSeconds())
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));   // a bounded wait, not a spin
                        break;
                    }
                    LOG_INFO("minimize check: minimized=%d client=%dx%d, %d frames skipped, %d presented while minimized",
                             window.State().minimized ? 1 : 0, window.ClientWidth(), window.ClientHeight(),
                             skippedFrames_, presentedFrames_ - presentedAtMinimize_);
                    if (!window.State().minimized && hello_platform::MinimizeWaitSeconds() > 0.0)
                    {
                        char reason[160];
                        std::snprintf(reason, sizeof(reason),
                                      "the window manager did not report the window minimized within %.0f s (it ignored the request)",
                                      hello_platform::MinimizeWaitSeconds());
                        SkipScript(reason, window);
                        break;
                    }
                    ++checks_;
                    if (!window.State().minimized)
                        Fail("the window never reported minimized");
                    std::string why;
                    if (hello_platform::Restore(&why) != hello_platform::WindowOp::Done)
                        Fail("the OS refused to restore the window (%s)", why.c_str());
                    step_ = Step::Restored;
                    stageFrame_ = 0;
                    presentedAtRestore_ = presentedFrames_;
                }
                break;
            case Step::Restored:
                if (stageFrame_ >= 20)
                {
                    const int drawn = presentedFrames_ - presentedAtRestore_;
                    LOG_INFO("minimize check: restored, client %dx%d, %d frames presented after the restore",
                             window.ClientWidth(), window.ClientHeight(), drawn);
                    checks_ += 2;
                    if (window.State().minimized || window.ClientWidth() <= 0)
                        Fail("the window is still minimized after the restore");
                    if (drawn <= 0)
                        Fail("no frame was presented after the restore");
                    step_ = Step::Done;
                    window.RequestQuit(failed_ ? 1 : 0);
                }
                break;
            default:
                break;
            }
        }

        // input: events go through this class's own handlers (OnPointerMove,
        // OnTextInput, OnKeyDown, ...), the code real window events reach, and the
        // pointer is aimed with the widget rectangles the demo reports. Every step
        // waits a few frames so the gui sees the press and the release.
        void StepInput(ISystemWindow& window)
        {
            if (expectQuit_)
            {
                // The final quit key was sent; the loop must end by itself (PumpEvents false)
                // before this runs again. Reaching here means it did not.
                if (++quitWait_ > 30)
                {
                    ++checks_;
                    Fail("input check: the quit request did not end the main loop within 30 frames");
                    expectQuit_ = false;
                    step_ = Step::Done;
                    window.RequestQuit(1);
                }
                return;
            }
            if (inputSteps_.empty())
                BuildInputSteps();
            if (inputWait_ > 0)
            {
                --inputWait_;
                return;
            }
            if (inputIndex_ >= inputSteps_.size())
            {
                step_ = Step::Done;
                window.RequestQuit(failed_ ? 1 : 0);
                return;
            }
            inputSteps_[inputIndex_++]();
            inputWait_ = 3;
        }

        // A picture of the window is not blank when many pixels differ from its first pixel.
        static bool PictureNonBlank(const HelloImage& img)
        {
            if (img.w <= 0 || img.h <= 0 || img.rgba.size() < static_cast<size_t>(img.w) * img.h * 4)
                return false;
            size_t other = 0;
            for (size_t i = 4; i + 2 < img.rgba.size(); i += 4)
                if (img.rgba[i] != img.rgba[0] || img.rgba[i + 1] != img.rgba[1] || img.rgba[i + 2] != img.rgba[2])
                    ++other;
            return other > 2000;
        }
        // Pixels whose colour differs between two pictures of the same size.
        static int PictureDifference(const HelloImage& a, const HelloImage& b)
        {
            if (a.w != b.w || a.h != b.h || a.rgba.size() != b.rgba.size())
                return a.w * a.h;
            int count = 0;
            for (size_t i = 0; i + 2 < a.rgba.size(); i += 4)
                if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2])
                    ++count;
            return count;
        }

        void Aim(const Rect2D& r) { OnPointerMove(static_cast<int>(r.x + r.width * 0.5f), static_cast<int>(r.y + r.height * 0.5f)); }
        // The pointer is in real pixels, widget rectangles are in UI pixels.
        void AimScaled(const Rect2D& r, float s)
        {
            OnPointerMove(static_cast<int>((r.x + r.width * 0.5f) * s), static_cast<int>((r.y + r.height * 0.5f) * s));
        }
        void Press() { OnPointerButton(PointerButton::Left, true, g_in.x, g_in.y); }
        void Release() { OnPointerButton(PointerButton::Left, false, g_in.x, g_in.y); }
        void Check(std::function<bool()> test, std::string what)
        {
            inputSteps_.push_back([this, test, what]() {
                ++checks_;
                if (test()) LOG_INFO("input check ok: %s", what.c_str());
                else        Fail("input check: %s", what.c_str());
            });
        }

        // The cursor shape after the OS asked for it (Windows: WM_SETCURSOR). A platform
        // with no cursor shapes (Linux) skips the check with its reason; it is counted
        // as skipped, not as passed.
        void CheckCursor(int expected, std::string what)
        {
            inputSteps_.push_back([this, expected, what]() {
                std::string why;
                const int now = hello_platform::CursorAfterSetCursor(&why);
                if (now < 0)
                {
                    ++skippedChecks_;
                    LOG_WARN("input check SKIPPED: %s (%s)", what.c_str(), why.c_str());
                    return;
                }
                ++checks_;
                if (now == expected) LOG_INFO("input check ok: %s", what.c_str());
                else                 Fail("input check: %s", what.c_str());
            });
        }

        void BuildInputSteps()
        {
            auto rects = [this]() { return demo_.WidgetRects(); };
            inputSteps_.push_back([]() {});   // a settling frame; the widgets draw first

            // The skins: the sample skins loaded cleanly, a switch away and back gives the same
            // theme, a file with an error does not stop the others; then each skin is drawn and
            // its picture must be a real one and differ from the start-up picture; then the
            // drop-down itself is clicked and a skin picked with the keyboard.
            auto checkWhy = [this](bool (HelloDemo::*test)(std::string*), std::string what) {
                Check([this, test, what]() {
                    std::string why;
                    const bool ok = (demo_.*test)(&why);
                    if (!ok)
                        LOG_ERROR("input check detail: %s", why.c_str());
                    return ok;
                }, what);
            };
            checkWhy(&HelloDemo::SamplesLoadedClean, "the sample skins are registered and loading their folder gave no error or warning");
            checkWhy(&HelloDemo::SwitchRoundTrips, "switching to each sample skin, away and back gives the same theme");
            checkWhy(&HelloDemo::BadFileIsHarmless, "a skin file with an error is reported and the other skins still load");
            inputSteps_.push_back([this]() { captureReady_ = false; captureNext_ = true; });
            Check([this]() {
                defaultPicture_ = capture_;
                return captureReady_ && PictureNonBlank(defaultPicture_);
            }, "the picture of the start-up skin is not blank");
            for (const char* skin : { "hello-skin", "sample-colours", "sample-light-roomy", "sample-art" })
            {
                const std::string name = skin;
                inputSteps_.push_back([this, name]() { demo_.SelectSkin(name); });
                inputSteps_.push_back([]() {});
                inputSteps_.push_back([this]() { captureReady_ = false; captureNext_ = true; });
                Check([this, name]() {
                    const int different = PictureDifference(capture_, defaultPicture_);
                    LOG_INFO("skin %s: %d pixels differ from the start-up picture", name.c_str(), different);
                    return captureReady_ && PictureNonBlank(capture_) && different > 100;
                }, "the picture of the skin " + name + " is not blank and differs from the start-up picture");
            }
            // Window art: sample-art puts art on the window, its title strip and (when one is open)
            // popups; sample-colours has none of those slots.
            inputSteps_.push_back([this]() { demo_.SelectSkin("sample-art"); });
            inputSteps_.push_back([]() {});
            Check([this]() {
                const int body = demo_.WindowArtCells("art_window"), title = demo_.WindowArtCells("art_window_title");
                LOG_INFO("window art cells: body %d, title %d", body, title);
                return body > 9 && title >= 9;
            }, "with sample-art the windows are drawn with art: a tiled body (many cells) and a title strip");
            inputSteps_.push_back([this]() { demo_.SelectSkin("sample-colours"); });
            inputSteps_.push_back([]() {});
            Check([this]() { return demo_.WindowArtCells("art_window") == 0 && demo_.WindowArtCells("art_window_title") == 0; },
                  "with sample-colours no window art is drawn");
            inputSteps_.push_back([this]() { demo_.ResetToStartupSkin(); });
            inputSteps_.push_back([]() {});
            inputSteps_.push_back([this, rects]() { Aim(rects().skinCombo); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            inputSteps_.push_back([]() {});
            Check([this]() { return demo_.SkinListOpen(); }, "a click on the Skin drop-down opened its list");
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_DOWN, false); OnKeyUp(WKEY_DOWN); });
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_RETURN, false); OnKeyUp(WKEY_RETURN); });
            inputSteps_.push_back([]() {});
            Check([this]() {
                LOG_INFO("skin in use after the drop-down pick: %s", demo_.ActiveSkin().c_str());
                return demo_.ActiveSkin() == "sample-art" && !demo_.SkinListOpen();
            }, "choosing the next entry in the Skin drop-down switched to that skin");
            inputSteps_.push_back([this]() { demo_.ResetToStartupSkin(); });
            inputSteps_.push_back([]() {});
            // Skin files reload: a scratch skin is loaded, one colour in its file is changed,
            // F5 (the key that reloads skins) is pressed, and the theme must show the change.
            inputSteps_.push_back([this]() {
                skinCheckReady_ = demo_.PrepareSkinCheck();
                OnKeyDown(WKEY_F5, false);
                OnKeyUp(WKEY_F5);
            });
            Check([this]() { return skinCheckReady_ && demo_.SkinCheckPassed(); },
                  "a skin file changed on disk reloads when F5 is pressed and the theme shows the new colour");
            // F5 with a folder that changes: a file that failed at start-up and was fixed, a new
            // file (a copy of a skin under a new name) and the skin in use whose file breaks, is
            // fixed, is renamed inside or is deleted. Scratch folder, never the skins folder.
            for (int stage = 0; stage <= 5; ++stage)
            {
                static const char* const what[] = {
                    "a scratch skins folder with one good and one bad file loads the good one and names the bad one",
                    "F5 loads a fixed file and a new copy under a new name, lists both, and the new skin can be picked",
                    "F5 with the file of the skin in use broken keeps it listed and in use, and names the error",
                    "F5 with that file fixed again clears the error and loads the change",
                    "F5 with a file renamed inside or deleted keeps its skin listed and says what is wrong",
                    "the real skins folder is put back and the list is the real one again" };
                if (stage <= 4)
                    inputSteps_.push_back([this, stage]() {
                        folderCheckReady_ = demo_.FolderCheckPrepare(stage);
                        if (stage >= 1 && stage <= 4)
                        {
                            OnKeyDown(WKEY_F5, false);
                            OnKeyUp(WKEY_F5);
                        }
                    });
                Check([this, stage]() {
                    std::string why;
                    const bool ok = folderCheckReady_ && demo_.FolderCheckVerify(stage, &why);
                    if (!ok)
                        LOG_ERROR("input check detail (stage %d): %s", stage, why.c_str());
                    return ok;
                }, what[stage]);
            }
            // The style editor (F6): the key opens it, an edit made in it reaches the live theme at the next
            // frame (ApplyPending runs every frame) and its save writes a file that loads. The save goes
            // to a scratch folder, never the skins folder.
            inputSteps_.push_back([this]() {
                editorReady_ = demo_.StyleEditorCheckPrepare();
                OnKeyDown(WKEY_F6, false);
                OnKeyUp(WKEY_F6);
            });
            inputSteps_.push_back([]() {});
            Check([this]() { return editorReady_ && demo_.StyleEditorOpen(); }, "F6 opens the style editor");
            Check([this]() { return demo_.StyleEditorEditApplied(); },
                  "an edit made in the style editor reaches the live theme at the next frame (ApplyPending runs every frame)");
            Check([this]() {
                std::string why;
                const bool ok = demo_.StyleEditorSaveWorks(&why);
                if (!ok)
                    LOG_ERROR("input check detail (style editor save): %s", why.c_str());
                return ok;
            }, "the style editor's save writes a skin file into the scratch skins folder and the file loads");
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_F6, false); OnKeyUp(WKEY_F6); });
            inputSteps_.push_back([]() {});
            Check([this]() { return !demo_.StyleEditorOpen(); }, "F6 closes the style editor again");
            inputSteps_.push_back([]() {});
            // A button click: the skinned button counts clicks.
            inputSteps_.push_back([this, rects]() { Aim(rects().skinned); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            Check([this]() { return demo_.Clicks() == 1; }, "a click on the skinned button counted once");
            // A tap: pressed and released before the next frame is drawn.
            inputSteps_.push_back([this]() { Press(); Release(); });
            Check([this]() { return demo_.Clicks() == 2; }, "a press and release within one frame is a click");
            Check([this]() { return demo_.Context().DuplicateIds() == 0; }, "no two widgets share an id");
            // A checkbox: starts checked, one click clears it.
            inputSteps_.push_back([this, rects]() { Aim(rects().check); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            Check([this]() { return !demo_.Checked(); }, "a click on the checkbox cleared it");
            // The cursor: the OS asks the window (WM_SETCURSOR), the window module's
            // hook answers with the shape the gui chose for the widget under the pointer.
            CheckCursor(1, "the cursor over a checkbox is the arrow");
            // A text field: click it, go to the end, type two letters, delete one.
            inputSteps_.push_back([this, rects]() { Aim(rects().name); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_END, false); OnKeyUp(WKEY_END); });
            inputSteps_.push_back([this]() { OnTextInput('A'); OnTextInput('B'); });
            Check([this]() { return demo_.Name() == "type hereAB"; }, "typed letters reached the text field");
            CheckCursor(2, "the cursor over a text field is the text beam");
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_BACK, false); OnKeyUp(WKEY_BACK); });
            Check([this]() { return demo_.Name() == "type hereA"; }, "Backspace edited the text field");
            // The modal popup: open it with a click, close it with Escape.
            inputSteps_.push_back([this, rects]() { Aim(rects().open); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            inputSteps_.push_back([]() {});
            Check([this]() { return demo_.ModalOpen(); }, "a click on the button opened the modal popup");
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_ESCAPE, false); OnKeyUp(WKEY_ESCAPE); });
            Check([this]() { return !demo_.ModalOpen(); }, "Escape closed the modal popup");

            // Focus loss: a modifier pressed and never released because the window lost the
            // focus must not be held when it comes back. (On Windows the modifiers are read from
            // the OS, so this only shows nothing is stuck; on Linux they come from the program's
            // own held-key table, which focus loss has to clear.)
            inputSteps_.push_back([this]() {
                OnKeyDown(WKEY_MENU, false);
                OnFocusChanged(false);
                OnFocusChanged(true);
            });
            Check([]() { return (hello_platform::KeyMods() & UI_KEYMOD_ALT) == 0; },
                  "a modifier held when the focus was lost is not held after it returns");

            // Where Escape and Ctrl+Q quit the program (no title bar to close it by): Escape must
            // not quit while the popup or a text field has the keyboard (Ctrl+Q always quits, see
            // OnKeyDown); with nothing open both count as a quit request (counted, not acted on);
            // then Escape quits for real.
            if (hello_platform::EscapeQuits())
            {
                inputSteps_.push_back([this]() { captureQuit_ = true; quitKeys_ = 0; });
                Check([this]() { return quitKeys_ == 0; }, "Escape that closed the popup did not also quit");
                inputSteps_.push_back([this]() { OnKeyDown(WKEY_ESCAPE, false); OnKeyUp(WKEY_ESCAPE); });
                Check([this]() { return quitKeys_ == 1; }, "Escape with nothing open is a quit request");
                inputSteps_.push_back([this]() {
                    OnKeyDown(WKEY_CONTROL, false);
                    OnKeyDown('Q', false);
                    OnKeyUp('Q');
                    OnKeyUp(WKEY_CONTROL);
                });
                Check([this]() { return quitKeys_ == 2; }, "Ctrl+Q is a quit request");
                inputSteps_.push_back([this]() { captureQuit_ = false; });
            }

            // The last step, on every platform: a real quit. Where Escape quits it is Escape with
            // nothing open; elsewhere it is the flag File > Quit sets. It passes only when the
            // main loop ends because of it (NoteLoopEnded) within a few frames; otherwise
            // StepInput fails the script.
            inputSteps_.push_back([this]() {
                expectQuit_ = true;
                quitWait_ = 0;
                if (hello_platform::EscapeQuits())
                {
                    OnKeyDown(WKEY_ESCAPE, false);
                    OnKeyUp(WKEY_ESCAPE);
                }
                else
                {
                    demo_.RequestQuit();
                }
            });
        }

        IHelloBackend& backend_;
        HelloDemo&     demo_;
        const Options& options_;

        std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
        bool inFrame_ = false;
        bool failed_ = false;
        bool shotTaken_ = false;
        HelloImage shot_;
        int frames_ = 0, presentedFrames_ = 0, skippedFrames_ = 0;

        int  checks_ = 0, skippedChecks_ = 0;
        bool folderCheckReady_ = false;   // input script: the scratch folder check is set up
        bool skinCheckReady_ = false;   // input script: the scratch skin was written and loaded
        bool editorReady_ = false;      // input script: the style editor check was prepared
        bool captureNext_ = false;      // input script: keep the next presented frame as a picture
        bool captureReady_ = false;
        HelloImage capture_;
        HelloImage defaultPicture_;     // input script: the start-up look, to compare the skins with
        bool expectQuit_ = false;    // input script: the last step asked to quit; the loop must end
        int  quitWait_ = 0;
        bool captureQuit_ = false;   // input script: count quit keys instead of quitting
        int  quitKeys_ = 0;
        bool scriptSkipped_ = false;
        bool lateSize_ = false;
        std::chrono::steady_clock::time_point stageAsked_ = std::chrono::steady_clock::now();
        std::string skipReason_;
        std::chrono::steady_clock::time_point minimizeAsked_ = std::chrono::steady_clock::now();

        Step step_ = Step::Warmup;
        int  stage_ = 0;
        int  stageFrame_ = 0;
        std::vector<std::function<void()>> inputSteps_;
        size_t inputIndex_ = 0;
        int    inputWait_ = 0;
        int   burst_ = 0;
        int   bakesBefore_ = 0, clicksBefore_ = 0;   // scale script
        float scaleBefore_ = 1.f, width100_ = 0.f;
        Rect2D panel100_;
        std::chrono::steady_clock::time_point settleUntil_{};
        int  presentedAtMinimize_ = 0, presentedAtRestore_ = 0;
    };

    // ---------------------------------------------------------------- arguments
    bool StartsWith(const char* s, const char* prefix) { return std::strncmp(s, prefix, std::strlen(prefix)) == 0; }

    bool ParseArgs(int argc, char** argv, Options& o)
    {
        for (int i = 1; i < argc; ++i)
        {
            const char* a = argv[i];
            if (StartsWith(a, "--backend="))        o.backend = a + 10;
            else if (StartsWith(a, "--font="))      o.font = a + 7;
            else if (StartsWith(a, "--shot="))      o.shot = a + 7;
            else if (StartsWith(a, "--script="))    o.script = a + 9;
            else if (std::strcmp(a, "--validation") == 0) o.validation = true;
            else if (std::strcmp(a, "--modal") == 0)      o.modal = true;
            else if (std::strcmp(a, "--skin-fields") == 0) o.skinFields = true;
            else if (StartsWith(a, "--skin="))      o.skin = a + 7;
            else if (StartsWith(a, "--skins="))     o.skinsFolder = a + 8;
            else if (StartsWith(a, "--ui-scale="))  o.uiScale = a + 11;
            else if (StartsWith(a, "--text="))      o.text = a + 7;
            else if (std::strcmp(a, "--widgets") == 0)    o.widgets = true;
            else if (std::strcmp(a, "--switcher") == 0)   o.switcher = true;
            else if (std::strcmp(a, "--border-editor") == 0) o.borderEditor = true;
            else if (hello_platform::IsPlatformArg(a))    {}   // the platform's own words (-x11, -wayland), read by PrepareWindow
            else
            {
                std::fprintf(stderr, "hello_gui: unknown argument \"%s\"\n", a);
                return false;
            }
        }
        if (o.backend != "vk" && o.backend != "gl")
        {
            std::fprintf(stderr, "hello_gui: --backend must be gl or vk, not \"%s\"\n", o.backend.c_str());
            return false;
        }
        if (!o.script.empty() && o.script != "resize" && o.script != "minimize" && o.script != "input" && o.script != "scale")
        {
            std::fprintf(stderr, "hello_gui: --script must be resize, minimize, input or scale, not \"%s\"\n", o.script.c_str());
            return false;
        }
        if (!o.script.empty() && !o.shot.empty())
        {
            std::fprintf(stderr, "hello_gui: use --shot or --script, not both\n");
            return false;
        }
        return true;
    }

    // The platform lists where the atlas may be, best first. When none exists the
    // last path is passed on anyway, so the texture loader reports the missing
    // file by name.
    void FindAtlas(HelloDemo::Options& d, const std::string& skinsOverride)
    {
        const std::vector<std::string> candidates = hello_platform::AtlasCandidates();
        std::string png = candidates.back();
        for (const std::string& c : candidates)
            if (std::filesystem::exists(std::filesystem::u8path(c))) { png = c; break; }
        // The skins folder sits next to the atlas the skins name (the same lookup finds both),
        // unless --skins= says where it is.
        const std::filesystem::path skins = skinsOverride.empty()
            ? std::filesystem::u8path(png).parent_path() / "skins" : std::filesystem::u8path(skinsOverride);
        d.skinFolder = skins.generic_u8string();
    }

    bool SaveShot(const std::string& path, const HelloImage& img)
    {
        std::vector<uint8_t> opaque = img.rgba;
        for (size_t i = 3; i < opaque.size(); i += 4)
            opaque[i] = 255;   // the window is opaque; the capture should say so
        return png_loader::write_png(std::filesystem::u8path(path), img.w, img.h, 4, opaque.data());
    }

    // ---------------------------------------------------------------- AppMain
    int AppMain(int argc, char** argv)
    {
        Options options;
        if (!ParseArgs(argc, argv, options))
            return 2;
        if (options.skinFields)
        {
            // The field reference of the skin file format (gui/README.md, "Skins"), no window.
            std::fputs(UISkin_FieldReference().c_str(), stdout);
            return 0;
        }
        g_in.assumeFocused = options.script == "input" || options.script == "scale";

        LogOpen(hello_platform::LogPath().c_str());
        Window_SetLogCallback(ModuleLog);
        VK_SetLogCallback(ModuleLog);
        int result = 1;

        // The font is checked before any window exists, so a wrong path ends the
        // run with one clear line and no window flashing on screen.
        HelloDemo::Options demoOptions;
        std::string fontTried;
        demoOptions.fontPath = options.font.empty() ? hello_platform::DefaultFontPath(&fontTried) : options.font;
        if (!options.font.empty())
            fontTried = options.font;
        if (demoOptions.fontPath.empty() ||
            !std::filesystem::is_regular_file(std::filesystem::u8path(demoOptions.fontPath)))
        {
            LOG_ERROR("font file not found: %s", fontTried.c_str());
            LogClose();
            return 1;
        }
        LOG_INFO("font: %s", demoOptions.fontPath.c_str());
        FindAtlas(demoOptions, options.skinsFolder);
        demoOptions.startSkin = options.skin;
        // A --shot run has no skin window unless it is asked for: the plain picture is the
        // one the README describes, and the same bytes as before the window existed.
        demoOptions.showSwitcher = (options.shot.empty() && options.script != "scale") || options.switcher;
        demoOptions.openModal = options.modal;
        demoOptions.borderEditor = options.borderEditor;
        demoOptions.moreWidgets = options.widgets;
        // Pictures and scripted checks must not depend on the monitor they run on.
        const bool automatedRun = !options.shot.empty() || !options.script.empty();
        demoOptions.uiScale = !options.uiScale.empty() ? options.uiScale : automatedRun ? "1" : "monitor";
        if (!options.text.empty())
            demoOptions.textLook = options.text;

        std::unique_ptr<IHelloBackend> backend =
            options.backend == "gl" ? CreateOpenGLBackend() : CreateVulkanBackend();
        HelloDemo demo;
        App app(*backend, demo, options);

        WindowConfig config;
        config.title = std::string("hello_gui - ") + backend->Name();
        config.nativeClassName = hello_platform::WindowClassName();
        config.clientWidth = 960;
        config.clientHeight = 540;
        config.lockAspect = false;   // the scripted checks resize to other shapes
        hello_platform::PrepareWindow(argc, argv, options.backend == "gl");
        ISystemWindow& window = GetSystemWindow();
        if (!window.Create(config, &app))
        {
            LOG_ERROR("window creation failed");
            LogClose();
            return 1;
        }
        // The window module takes real pixels: the same window on a 150% monitor needs 1.5
        // times as many. The scale is known only now that the window is on its monitor.
        if (!automatedRun && window.DpiScale() > 1.01f)
        {
            std::string why;
            if (hello_platform::GrowToStartSize(static_cast<int>(std::lround(config.clientWidth * window.DpiScale())),
                                                static_cast<int>(std::lround(config.clientHeight * window.DpiScale())), &why)
                != hello_platform::WindowOp::Done)
                LOG_WARN("the window keeps its start size: %s", why.c_str());
        }
        const std::string windowSystem = hello_platform::DescribeWindowSystem();
        if (!windowSystem.empty())
            LOG_INFO("window system: %s", windowSystem.c_str());

        if (options.validation)
        {
            // Synchronization validation, as the vk_core tests switch it on.
            hello_platform::SetEnvVar("VK_KHRONOS_VALIDATION_VALIDATE_SYNC", "true");
        }

        bool ready = false;
        if (backend->Init(window, options.validation))
        {
            LOG_INFO("backend: %s", backend->Describe());
            hello_platform::InstallPlatform();         // clipboard, cursors, WM_SETCURSOR
            UIInput_SetSampler(&SampleInput);
            ready = demo.Init(backend->TextureBackend(), demoOptions, backend->Name());
        }
        else
        {
            if (backend->ValidationMissing())
                result = 3;   // the layer was requested and is not installed: the backend already logged its one error line (build.bat selftest tells this code apart)
            else
                LOG_ERROR("the %s backend could not be started", backend->Name());
        }

        if (ready)
        {
            const bool scripted = !options.script.empty();
            const bool shooting = !options.shot.empty();
            const bool automated = scripted || shooting;   // only these have a frame budget
            int automatedFrames = 0;
            const auto loopStart = std::chrono::steady_clock::now();
            while (window.PumpEvents())
            {
                if (automated && ++automatedFrames > kFrameBudget)
                    break;   // the script or the shot did not finish: failed, reported below
                const bool presented = app.RunFrame();
                if (backend->DeviceLost())
                {
                    LOG_ERROR("the Vulkan device was lost");
                    window.RequestQuit(1);
                    break;
                }
                if (scripted)
                    app.StepScript(window);
                if (shooting && app.ShotTaken())
                    break;
                if (demo.QuitRequested())
                    window.RequestQuit(0);
                if (presented)
                    backend->PaceFrame();   // Vulkan: the frame limiter, while the present mode does not block
                else
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));   // minimized or rebuilding: do not spin
            }
            const double loopSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - loopStart).count();
            LOG_INFO("pacing: %d frames presented in %.2f s, %.1f frames/s average; %s", app.PresentedFrames(),
                     loopSeconds, loopSeconds > 0.0 ? app.PresentedFrames() / loopSeconds : 0.0, backend->PacingNote());

            app.NoteLoopEnded();
            bool ok = true;
            if (shooting)
            {
                if (!app.ShotTaken())
                {
                    LOG_ERROR("no frame could be captured (%d frames run, %d presented)", app.Frames(), app.PresentedFrames());
                    ok = false;
                }
                else if (!SaveShot(options.shot, app.Shot()))
                {
                    LOG_ERROR("cannot write %s", options.shot.c_str());
                    ok = false;
                }
                else
                {
                    LOG_INFO("saved %dx%d frame to %s", app.Shot().w, app.Shot().h, options.shot.c_str());
                }
            }
            if (scripted)
            {
                if (!app.ScriptDone())
                {
                    LOG_ERROR("script \"%s\" did not finish within %d frames", options.script.c_str(), kFrameBudget);
                    ok = false;
                }
                if (app.Failed())
                    ok = false;
                // One summary line that says what ran and what did not.
                if (app.ScriptSkipped())
                    LOG_WARN("script %s: SKIP (%s); %d checks ran before it stopped", options.script.c_str(),
                             app.SkipReason().c_str(), app.ChecksRun());
                else if (!ok)
                    LOG_ERROR("script %s: FAIL (%d checks ran, %d skipped)", options.script.c_str(),
                              app.ChecksRun(), app.ChecksSkipped());
                else if (app.ChecksSkipped() > 0)
                    LOG_WARN("script %s: PASS with %d check(s) SKIPPED (%d ran and passed)", options.script.c_str(),
                             app.ChecksSkipped(), app.ChecksRun());
                else
                    LOG_INFO("script %s: PASS (%d checks ran)", options.script.c_str(), app.ChecksRun());
            }
            if (backend->ProblemCount() > 0)
            {
                LOG_ERROR("%d graphics problem(s) were reported (validation or GL errors)", backend->ProblemCount());
                ok = false;
            }
            result = ok ? 0 : 1;
            // A script the platform could not run is a SKIP (77): not a pass, not a failure.
            if (ok && scripted && app.ScriptSkipped())
                result = 77;
        }

        // Shutdown in reverse: the atlas and fonts need the device, so they go
        // first; then the renderer, the font backend and the device; the window last.
        demo.Shutdown();
        backend->Shutdown();
        hello_platform::RemovePlatform();
        window.Destroy();
        if (ready)
            LOG_INFO("exit code %d (%d frames, %d presented, %d graphics problems)", result,
                     app.Frames(), app.PresentedFrames(), backend->ProblemCount());
        LogClose();
        return result;
    }
}

int HelloAppMain(int argc, char** argv)
{
    return AppMain(argc, argv);
}
