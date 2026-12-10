// SPDX-License-Identifier: MIT
// ===========================================================================
// hello_window.cpp - the smallest Windows program that uses four modules
// together: window (the window and event loop), sys_log (the log file),
// audio (one generated beep) and input (gamepads).
//
//   Space, or button 1 on any pad   play the beep
//   Alt+Enter                       borderless fullscreen (done by the window module)
//   Escape, or close the window     quit
//
// The window stays blank: there is no renderer here. Add one from step 6 of
// "How to integrate" in the window section of AGENTS.md.
//
// Build and run: build.bat (MSVC). The log goes to hello_window.log.
// ===========================================================================
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "sys_window.h"
#include "window_args.h"
#include "window_keys.h"
#include "win32/win32_args.h"
#include "win32/win32_private.h"   // win_get_window(); includes <windows.h>
#include <mmsystem.h>              // timeBeginPeriod

#include "joystick.h"
#include "mixer.h"
#include "sys_log.h"

namespace {

constexpr int kSampleRate = 44100;
constexpr int kFramesPerSecond = 60;
constexpr int kBeepChannel = 0;

int g_beepSample = -1;

// The window and input modules log through a callback so that they do not
// depend on sys_log. level: 0 info, 1 warning, 2 error.
void ModuleLog(int level, const char* message)
{
	if (level >= 2)      LOG_ERROR("%s", message);
	else if (level == 1) LOG_WARN("%s", message);
	else                 LOG_INFO("%s", message);
}

void AppendLe(std::vector<uint8_t>& out, uint32_t value, int bytes)
{
	for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

// A complete 16-bit mono WAV file in memory: 0.15 s of 880 Hz with a short
// fade at each end. The mixer loads WAV data from a buffer; reading a file is
// the caller's job.
std::vector<uint8_t> MakeBeepWav()
{
	const int frames = kSampleRate * 15 / 100;
	const uint32_t dataBytes = static_cast<uint32_t>(frames) * 2;
	std::vector<uint8_t> wav;
	wav.insert(wav.end(), { 'R', 'I', 'F', 'F' });
	AppendLe(wav, 36 + dataBytes, 4);
	wav.insert(wav.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
	AppendLe(wav, 16, 4);                 // fmt chunk size
	AppendLe(wav, 1, 2);                  // PCM
	AppendLe(wav, 1, 2);                  // mono
	AppendLe(wav, kSampleRate, 4);
	AppendLe(wav, kSampleRate * 2, 4);    // bytes per second
	AppendLe(wav, 2, 2);                  // block align
	AppendLe(wav, 16, 2);                 // bits per sample
	wav.insert(wav.end(), { 'd', 'a', 't', 'a' });
	AppendLe(wav, dataBytes, 4);
	const int fade = kSampleRate / 200;   // 5 ms
	for (int i = 0; i < frames; ++i) {
		double gain = 0.5;
		if (i < fade) gain *= static_cast<double>(i) / fade;
		if (i >= frames - fade) gain *= static_cast<double>(frames - 1 - i) / fade;
		const double s = std::sin(2.0 * 3.14159265358979323846 * 880.0 * i / kSampleRate);
		AppendLe(wav, static_cast<uint16_t>(static_cast<int16_t>(s * gain * 32767.0)), 2);
	}
	return wav;
}

void PlayBeep()
{
	if (g_beepSample >= 0) sample_start(kBeepChannel, g_beepSample, 0);
}

class HelloEvents : public IWindowEvents {
public:
	bool OnKeyDown(uint32_t nativeKey, bool repeat) override
	{
		if (nativeKey == WKEY_ESCAPE) {
			GetSystemWindow().RequestQuit(0);
			return true;
		}
		if (nativeKey == WKEY_SPACE && !repeat) {
			PlayBeep();
			return true;
		}
		return false;
	}

	// The module calls this while the user drags or resizes the window, when
	// the main loop is not running. Run the same frame so nothing freezes.
	void OnModalFrame() override { RunFrame(); }

	void RunFrame()
	{
		if (inFrame_) return;             // guard against re-entry
		inFrame_ = true;

		poll_joystick();
		bool pressed = false;
		for (int i = 0; i < num_joysticks; ++i) pressed = pressed || joy[i].button[0].b != 0;
		if (pressed && !wasPressed_) PlayBeep();
		wasPressed_ = pressed;

		if (num_joysticks != shownPads_) {
			shownPads_ = num_joysticks;
			char title[96];
			std::snprintf(title, sizeof title, "hello_window - %d pad(s) - Space: beep, Esc: quit", shownPads_);
			GetSystemWindow().SetTitle(title);
		}

		mixer_update();                   // once per frame
		inFrame_ = false;
	}

private:
	bool inFrame_ = false;
	bool wasPressed_ = false;
	int  shownPads_ = -1;
};

int AppMain(int argc, char** argv)
{
	LogOpen("hello_window.log");
	Window_SetLogCallback(ModuleLog);
	joystick_set_log_callback(ModuleLog);

	// With -selftest the program runs 30 frames and quits. build.bat and CI
	// use it to prove the modules link and start together.
	bool selfTest = false;
	for (int i = 1; i < argc; ++i) selfTest = selfTest || std::strcmp(argv[i], "-selftest") == 0;

	WindowConfig config;
	config.title = "hello_window";
	config.nativeClassName = "HelloWindow";
	config.clientWidth = 960;             // physical pixels
	config.clientHeight = 540;
	WindowArgs_Apply(config, argc, argv); // -fullscreen, -width N, -monitor N, ...

	HelloEvents events;
	ISystemWindow& window = GetSystemWindow();
	if (!window.Create(config, &events)) {
		LOG_ERROR("window creation failed");
		LogClose();
		return 1;
	}

	joystick_set_window(win_get_window());   // before install_joystick()
	install_joystick();                      // succeeds with no pad attached

	const bool audioOk = mixer_init(kSampleRate, kFramesPerSecond) != 0;
	if (audioOk) {
		const std::vector<uint8_t> wav = MakeBeepWav();
		g_beepSample = load_sample_from_buffer(wav.data(), wav.size(), "beep");
		if (selfTest) PlayBeep();
	} else {
		LOG_WARN("no audio device; continuing without sound");
	}
	LOG_INFO("running: audio=%d beep sample=%d", audioOk ? 1 : 0, g_beepSample);

	int frames = 0;
	auto next = std::chrono::steady_clock::now();
	while (window.PumpEvents()) {
		events.RunFrame();
		if (selfTest && ++frames >= 30) window.RequestQuit(0);
		next += std::chrono::microseconds(1000000 / kFramesPerSecond);
		std::this_thread::sleep_until(next);   // a renderer would wait on vsync instead
	}

	// Shut down in reverse order; the window goes last.
	if (audioOk) mixer_end();
	remove_joystick();
	window.Destroy();
	const int code = window.ExitCode();
	LOG_INFO("exit code %d", code);
	LogClose();
	return code;
}

} // namespace

// The only Windows-specific entry code: turn the command line into UTF-8
// argc/argv and call the portable AppMain.
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	int argc = 0;
	char** argv = nullptr;
	Win32_BuildUtf8Args(argc, argv);
	timeBeginPeriod(1);                   // 1 ms sleeps, so the 60 Hz loop below keeps time
	const int code = AppMain(argc, argv);
	timeEndPeriod(1);
	return code;
}
