#pragma once
// ft_steps.h - the field test's step table. A step is data: id, title,
// instruction, how it is answered, and up to three small functions (setup,
// tick, finish). The runner in window_fieldtest.cpp owns timing, answers and
// the log; steps only act on the window and judge what the runner observed.
#include <cstdint>
#include <string>
#include <vector>

#include "sys_window.h"

enum class Mode { Info, Ask, Auto };
enum class Verdict { Pending, Pass, Fail };
enum class Result { Pending, Pass, Fail, Skip, NoAnswer, AutoSkip, Crashed, NotRun };

struct KeyEv { uint32_t key; bool down; bool repeat; double t; };
struct BtnEv { PointerButton button; bool down; double t; };

// Everything the window reported since the current step began.
struct Obs {
	std::vector<KeyEv> keys;
	std::vector<BtnEv> buttons;
	std::u32string typed;                 // text so far; Backspace removes the last character
	int textEvents = 0;
	double wheelDx = 0, wheelDy = 0, wheelPos = 0, wheelNeg = 0;   // totals; |positive| and |negative| dy separately
	int wheelEvents = 0, wheelFirstSign = 0;
	int moves = 0;
	int minX = 1 << 30, maxX = -(1 << 30), minY = 1 << 30, maxY = -(1 << 30);
	bool corner[4] = {false, false, false, false};   // top-left, top-right, bottom-left, bottom-right
	int relCount = 0, relPos = 0, relNeg = 0;
	double relSumX = 0, relSumY = 0, relFirstT = -1, relLastT = -1;
	int pointerEvents = 0;                // moves, buttons, hover, relative, wheel
	int hoverIn = 0, hoverOut = 0;
	int focusChanges = 0;
	int closeRefusals = 0;
	std::vector<std::pair<int, int>> resizes;
	int dpiChanges = 0;
};

struct Ctx {
	ISystemWindow* win = nullptr;
	bool autoMode = false;                // --auto smoke run
	bool gamescope = false;
	double stepT = 0;                     // seconds since the step began
	double stepStart = 0;                 // log time (FtLog::Now) at which it began; Obs times are on that clock
	Obs obs;
	std::vector<std::string> envInfo;     // set by the program for the environment step
	int totalPointerEvents = 0;           // since the window was created (moves, buttons, hover, relative, wheel)
	bool dynSmall = false;                // draw the dyn lines in the small font

	// Scratch for the current step; the runner zeroes it at each step.
	int phase = 0;
	double phaseT = 0;
	size_t keyIdx = 0;
	int prog[8] = {0, 0, 0, 0, 0, 0, 0, 0};
	int startW = 0, startH = 0;

	double lockUntil = 0;                 // stepT before which answers are ignored
	std::vector<std::string> dyn;         // extra lines shown under the instruction (rebuilt by tick)
	std::string note;                     // goes into the step's log line
	bool refuseNextClose = false;         // OnCloseRequested returns false once, then clears this
	bool crashRequested = false;          // the crash step asks the runner to do the crash sequence

	// Timed internals shrink in the smoke run.
	double Scale(double seconds) const { return autoMode ? seconds * 0.05 : seconds; }
	void Reset()
	{
		phase = 0; phaseT = 0; keyIdx = 0; for (int& p : prog) p = 0; startW = startH = 0;
		lockUntil = 0; dyn.clear(); note.clear(); crashRequested = false; dynSmall = false;
	}
};

enum : uint8_t { kAnsY = 1, kAnsN = 2, kAnsS = 4, kAnsAll = 7 };

struct Step {
	const char* id;
	const char* title;
	std::vector<std::string> lines;       // the instruction; the runner wraps it
	Mode mode;
	double timeout;                       // seconds; 0 = the default
	bool mouseAnswers;                    // left / right / middle click answer pass / fail / skip
	uint8_t letterAnswers;                // which of Y, N, S answer
	const char* (*setup)(Ctx&);           // returns a reason to skip the step, or nullptr
	Verdict (*tick)(Ctx&);                // called every frame
	void (*finish)(Ctx&);                 // called when the step ends, whatever the result
	bool (*skipPasses)(Ctx&);             // S counts as PASS when this says so
	bool hidden;                          // not in the default run (after-crash)
};

const std::vector<Step>& AllSteps();

const char* ResultName(Result r);
char ResultLetter(Result r);
std::string KeyName(uint32_t wkey);       // "A (0x41)" style
std::string Utf8(char32_t c);
std::string PrintableText(const std::u32string& s);   // non-ASCII shown as <U+XXXX>
