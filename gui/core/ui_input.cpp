// SPDX-License-Identifier: MIT
#include "ui_input.h"
#include "ui_platform.h"

namespace
{
    UIInputSampler sampler = nullptr;
}

void UIInput_SetSampler(UIInputSampler value)
{
    sampler = value;
}

void UIInputState::BeginFrame(bool asOpenGLCoords, int logicalW, int logicalH)
{
	UIPlatform_Get()->SetMouseCursor(UIMouseCursor::Arrow);
	useOpenGLCoords = asOpenGLCoords;
	inputConsumed = false;
	actionNav = UIActionNav{};
	hitClips.clear();
	UITextInputEvents::DrainFrameInput(textEvents, typedCodepoints, pressedEditKeys);
	UINavigationEvents::DrainFrame(pressedNavigationKeys, navigationEdges);
	navigationEdgesAvailable = true;
	// Sampled by the platform layer (the host's window code), not polled here.
	heldNavigationKeys = UINavigationEvents::HeldKeys();

	const UIInputSample ms = sampler ? sampler(asOpenGLCoords) : UIInputSample{};
	keyMods = ms.focused ? ms.keyMods : 0;

	if (!initialized)
	{
		prevLeftDown = ms.leftDown;
		prevRightDown = ms.rightDown;
		prevMiddleDown = ms.middleDown;

		rawWheelLast = ms.wheelAccum;
		initialized = true;
	}

	// Convert the new raw sample exactly once; the stored previous point
	// is already logical. Resizing resets the delta instead of dragging UI.
	const auto& ws = ms;
	const auto motion = coordinates.Update(ms.x, ms.y, ws.clientWidth,
		ws.clientHeight, logicalW, logicalH, asOpenGLCoords);
	mouse.pos = { motion.current.x, motion.current.y };
	mouse.prevPos = { motion.previous.x, motion.previous.y };
	mouse.dx = motion.dx;
	mouse.dy = motion.dy;
	mouse.coordinatesChanged = motion.mappingChanged;
	mouse.moved = (mouse.dx != 0) || (mouse.dy != 0);

	mouse.leftDown = ms.leftDown;
	mouse.rightDown = ms.rightDown;
	mouse.middleDown = ms.middleDown;

	mouse.leftPressed = (mouse.leftDown && !prevLeftDown);
	mouse.rightPressed = (mouse.rightDown && !prevRightDown);
	mouse.middlePressed = (mouse.middleDown && !prevMiddleDown);

	mouse.leftReleased = (!mouse.leftDown && prevLeftDown);
	mouse.rightReleased = (!mouse.rightDown && prevRightDown);
	mouse.middleReleased = (!mouse.middleDown && prevMiddleDown);

	if (!ms.focused || mouse.coordinatesChanged)
		doubleClick.Reset();
	mouse.leftDoubleClicked = ms.focused && doubleClick.Update(
		mouse.leftPressed, ms.x, ms.y, ms.timeSeconds, UIPlatform_Get()->DoubleClickSeconds());
	mouse.leftClicked = mouse.leftReleased;
	mouse.rightClicked = mouse.rightReleased;
	mouse.middleClicked = mouse.middleReleased;

	mouse.draggingLeft = mouse.leftDown && ((mouse.dx > dragThreshold) || (mouse.dx < -dragThreshold) || (mouse.dy > dragThreshold) || (mouse.dy < -dragThreshold));
	mouse.draggingRight = mouse.rightDown && ((mouse.dx > dragThreshold) || (mouse.dx < -dragThreshold) || (mouse.dy > dragThreshold) || (mouse.dy < -dragThreshold));
	mouse.draggingMiddle = mouse.middleDown && ((mouse.dx > dragThreshold) || (mouse.dx < -dragThreshold) || (mouse.dy > dragThreshold) || (mouse.dy < -dragThreshold));

	const int rawWheelNow = ms.wheelAccum;
	mouse.wheelDelta = wheel.Update(rawWheelNow, ws.focused);
	rawWheelLast = rawWheelNow;
	mouse.wheelAccum += mouse.wheelDelta;

	mouse.anyPressed =
		mouse.leftPressed ||
		mouse.rightPressed ||
		mouse.middlePressed;

	mouse.anyReleased =
		mouse.leftReleased ||
		mouse.rightReleased ||
		mouse.middleReleased;

	prevLeftDown = mouse.leftDown;
	prevRightDown = mouse.rightDown;
	prevMiddleDown = mouse.middleDown;
}

