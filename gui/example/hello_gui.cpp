// SPDX-License-Identifier: MIT
// ===========================================================================
// hello_gui.cpp - a program that uses the shared gui module and nothing else
// of a game: a window from the window module, a Vulkan or OpenGL surface, the
// gui renderers and fonts, and the widgets of hello_demo.cpp.
//
//   hello_gui [--backend=gl|vk] [--font=<ttf>] [--shot=<png>] [--script=resize|minimize|input]
//             [--validation] [--modal]
//
//   --backend     vk (default) or gl
//   --font        a TrueType file; default is Arial from the Windows fonts folder
//   --shot        draw a fixed number of frames, save the last one as a PNG, exit 0
//   --script      resize: resize the window, open the modal popup, check it fits
//                 minimize: minimize, run frames, restore, check a frame is drawn
//                 input: feed pointer and key events through the same event
//                 handlers the window calls, check what the widgets did
//                 (all exit 1 on a failed check, and need no person)
//   --validation  Vulkan: the Khronos validation layer (with synchronization checks)
//   --modal       open the modal popup at start
//
// This file is the host: window events in, frames out. The widgets are in
// hello_demo.cpp; the two graphics backends are in hello_vk.cpp and hello_gl.cpp.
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
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "hello_backend.h"
#include "hello_demo.h"
#include "hello_win32.h"

#include "png_loader.h"
#include "sys_log.h"
#include "sys_window.h"
#include "ui_edit_keys.h"
#include "ui_input.h"
#include "ui_key_mods.h"
#include "ui_navigation_events.h"
#include "ui_navigation_win32.h"
#include "ui_platform_win32.h"
#include "ui_text_input_events.h"
#include "vk_core.h"
#include "window_keys.h"
#include "win32/win32_args.h"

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
        s.wheelAccum = g_in.wheel;
        s.clientWidth = ws.clientWidth;
        s.clientHeight = ws.clientHeight;
        s.focused = g_in.focused || g_in.assumeFocused;
        s.keyMods = UIPlatformWin32_KeyMods();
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
        }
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
            const uint32_t mods = UIPlatformWin32_KeyMods();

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

        void OnKeyUp(uint32_t key) override { g_in.heldNav.erase(key); }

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
            const int canvasW = ws.clientWidth;    // canvas = client size, scale 1
            const int canvasH = ws.clientHeight;

            bool presented = false;
            if (backend_.BeginFrame(canvasW, canvasH))
            {
                std::vector<UINavigationKey> held;
                for (const auto& entry : g_in.heldNav)
                    held.push_back(entry.second);
                UINavigationEvents::SetHeld(held);

                demo_.Build(canvasW, canvasH, dt);
                backend_.Render(demo_.Context().DrawList(), demo_.Fonts(), demo_.Styles(), canvasW, canvasH);

                const bool wantShot = !options_.shot.empty() && presentedFrames_ + 1 >= kShotFrames;
                presented = backend_.EndFrame(wantShot ? &shot_ : nullptr);
                if (wantShot && presented)
                    shotTaken_ = true;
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
        }

        bool Failed() const { return failed_; }
        bool ShotTaken() const { return shotTaken_; }
        const HelloImage& Shot() const { return shot_; }
        int  Frames() const { return frames_; }
        int  PresentedFrames() const { return presentedFrames_; }
        int  SkippedFrames() const { return skippedFrames_; }
        bool ScriptDone() const { return step_ == Step::Done; }

    private:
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
                const Stage& st = stages[stage_];
                if (st.w > 0 && !hello_win32::ResizeClient(st.w, st.h))
                    Fail("the OS refused to resize the window to %dx%d", st.w, st.h);
                if (stage_ == 0)
                    demo_.RequestModal();   // the same flag a click on the button sets
            }
            ++stageFrame_;
            if (stageFrame_ < kSettle)
                return;

            const Stage& st = stages[stage_];
            const int cw = window.ClientWidth(), ch = window.ClientHeight();
            if (st.w > 0 && (cw != st.w || ch != st.h))
                Fail("asked for a %dx%d client area, the window has %dx%d", st.w, st.h, cw, ch);

            const Vec2 canvas = demo_.Context().CanvasSize();
            if (static_cast<int>(canvas.x) != cw || static_cast<int>(canvas.y) != ch)
                Fail("canvas %.0fx%.0f differs from the client area %dx%d", canvas.x, canvas.y, cw, ch);

            Rect2D modal;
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
                    if (presentedFrames_ == 0)
                        Fail("no frame was presented before minimizing");
                    if (!hello_win32::Minimize())
                        Fail("the OS refused to minimize the window");
                    step_ = Step::Minimized;
                    stageFrame_ = 0;
                    presentedAtMinimize_ = presentedFrames_;
                }
                break;
            case Step::Minimized:
                if (stageFrame_ == 1 && !window.State().minimized)
                    LOG_WARN("minimize: the window does not report minimized yet");
                if (stageFrame_ >= 40)   // frames run with a zero client area
                {
                    LOG_INFO("minimize check: minimized=%d client=%dx%d, %d frames skipped, %d presented while minimized",
                             window.State().minimized ? 1 : 0, window.ClientWidth(), window.ClientHeight(),
                             skippedFrames_, presentedFrames_ - presentedAtMinimize_);
                    if (!window.State().minimized)
                        Fail("the window never reported minimized");
                    if (!hello_win32::Restore())
                        Fail("the OS refused to restore the window");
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

        void Aim(const Rect2D& r) { OnPointerMove(static_cast<int>(r.x + r.width * 0.5f), static_cast<int>(r.y + r.height * 0.5f)); }
        void Press() { OnPointerButton(PointerButton::Left, true, g_in.x, g_in.y); }
        void Release() { OnPointerButton(PointerButton::Left, false, g_in.x, g_in.y); }
        void Check(std::function<bool()> test, std::string what)
        {
            inputSteps_.push_back([this, test, what]() {
                if (test()) LOG_INFO("input check ok: %s", what.c_str());
                else        Fail("input check: %s", what.c_str());
            });
        }

        void BuildInputSteps()
        {
            auto rects = [this]() { return demo_.WidgetRects(); };
            inputSteps_.push_back([]() {});   // a settling frame; the widgets draw first
            // A button click: the skinned button counts clicks.
            inputSteps_.push_back([this, rects]() { Aim(rects().skinned); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            Check([this]() { return demo_.Clicks() == 1; }, "a click on the skinned button counted once");
            // A checkbox: starts checked, one click clears it.
            inputSteps_.push_back([this, rects]() { Aim(rects().check); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            Check([this]() { return !demo_.Checked(); }, "a click on the checkbox cleared it");
            // The cursor: the OS asks the window (WM_SETCURSOR), the window module's
            // hook answers with the shape the gui chose for the widget under the pointer.
            Check([]() { return hello_win32::CursorAfterSetCursor() == 1; }, "the cursor over a checkbox is the arrow");
            // A text field: click it, go to the end, type two letters, delete one.
            inputSteps_.push_back([this, rects]() { Aim(rects().name); });
            inputSteps_.push_back([this]() { Press(); });
            inputSteps_.push_back([this]() { Release(); });
            inputSteps_.push_back([this]() { OnKeyDown(WKEY_END, false); OnKeyUp(WKEY_END); });
            inputSteps_.push_back([this]() { OnTextInput('A'); OnTextInput('B'); });
            Check([this]() { return demo_.Name() == "type hereAB"; }, "typed letters reached the text field");
            Check([]() { return hello_win32::CursorAfterSetCursor() == 2; }, "the cursor over a text field is the text beam");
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

        Step step_ = Step::Warmup;
        int  stage_ = 0;
        int  stageFrame_ = 0;
        std::vector<std::function<void()>> inputSteps_;
        size_t inputIndex_ = 0;
        int    inputWait_ = 0;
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
        if (!o.script.empty() && o.script != "resize" && o.script != "minimize" && o.script != "input")
        {
            std::fprintf(stderr, "hello_gui: --script must be resize, minimize or input, not \"%s\"\n", o.script.c_str());
            return false;
        }
        if (!o.script.empty() && !o.shot.empty())
        {
            std::fprintf(stderr, "hello_gui: use --shot or --script, not both\n");
            return false;
        }
        return true;
    }

    // The atlas lives beside the sources; look next to the executable first (a
    // copy there wins), then one folder up (the build folder is inside the
    // source folder). When neither exists the second path is passed on anyway,
    // so the texture loader reports the missing file by name.
    void FindAtlas(HelloDemo::Options& d)
    {
        const std::string exeDir = hello_win32::ExeDir();
        const std::string candidates[] = { exeDir + "hello_atlas.png", exeDir + "..\\hello_atlas.png" };
        std::string png = candidates[1];
        for (const std::string& c : candidates)
            if (std::filesystem::exists(std::filesystem::u8path(c))) { png = c; break; }
        d.atlasPng = png;
        d.atlasJson = png.substr(0, png.size() - 4) + ".json";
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
        g_in.assumeFocused = options.script == "input";

        LogOpen((hello_win32::ExeDir() + "hello_gui.log").c_str());
        Window_SetLogCallback(ModuleLog);
        VK_SetLogCallback(ModuleLog);
        int result = 1;

        // The font is checked before any window exists, so a wrong path ends the
        // run with one clear line and no window flashing on screen.
        HelloDemo::Options demoOptions;
        demoOptions.fontPath = options.font.empty() ? hello_win32::DefaultFontPath() : options.font;
        if (demoOptions.fontPath.empty() ||
            !std::filesystem::is_regular_file(std::filesystem::u8path(demoOptions.fontPath)))
        {
            LOG_ERROR("font file not found: %s", demoOptions.fontPath.c_str());
            LogClose();
            return 1;
        }
        FindAtlas(demoOptions);
        demoOptions.openModal = options.modal;

        std::unique_ptr<IHelloBackend> backend =
            options.backend == "gl" ? CreateOpenGLBackend() : CreateVulkanBackend();
        HelloDemo demo;
        App app(*backend, demo, options);

        WindowConfig config;
        config.title = std::string("hello_gui - ") + backend->Name();
        config.nativeClassName = "HelloGui";
        config.clientWidth = 960;
        config.clientHeight = 540;
        config.lockAspect = false;   // the scripted checks resize to other shapes
        ISystemWindow& window = GetSystemWindow();
        if (!window.Create(config, &app))
        {
            LOG_ERROR("window creation failed");
            LogClose();
            return 1;
        }

        if (options.validation)
        {
            // Synchronization validation, as the vk_core tests switch it on.
            _putenv_s("VK_KHRONOS_VALIDATION_VALIDATE_SYNC", "true");
        }

        bool ready = false;
        if (backend->Init(window, options.validation))
        {
            LOG_INFO("backend: %s", backend->Describe());
            hello_win32::InstallPlatform();            // clipboard, cursors, WM_SETCURSOR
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
                if (!presented)
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));   // minimized: do not spin
            }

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
            }
            if (backend->ProblemCount() > 0)
            {
                LOG_ERROR("%d graphics problem(s) were reported (validation or GL errors)", backend->ProblemCount());
                ok = false;
            }
            result = ok ? 0 : 1;
        }

        // Shutdown in reverse: the atlas and fonts need the device, so they go
        // first; then the renderer, the font backend and the device; the window last.
        demo.Shutdown();
        backend->Shutdown();
        hello_win32::RemovePlatform();
        window.Destroy();
        if (ready)
            LOG_INFO("exit code %d (%d frames, %d presented, %d graphics problems)", result,
                     app.Frames(), app.PresentedFrames(), backend->ProblemCount());
        LogClose();
        return result;
    }
}

int main()
{
    int argc = 0;
    char** argv = nullptr;
    Win32_BuildUtf8Args(argc, argv);
    return AppMain(argc, argv);
}
