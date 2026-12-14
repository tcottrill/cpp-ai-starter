// SPDX-License-Identifier: MIT
#include "ui_tooltip.h"

#include <vector>
#include <utility>

#include "ui_draw.h"
#include "ui_input.h"
#include "ui_theme.h"
#include "ui_widgets.h"     // UIChrome_TryDrawSkinned for the optional tooltip skin
#include "screen_theme.h"   // g_screenTheme (tooltipSkin lookup)
#include "winfont.h"


// -----------------------------------------------------------------------------
// Internal state
// One global tooltip system. Per frame we collect a LIST of registrations
// (multiple widgets can register), then at emit time pick the last-registered
// rect the mouse is actually over. Last-registered wins in tie cases so
// nested widgets naturally override their outer container (inner registers
// after outer).
// -----------------------------------------------------------------------------
namespace
{
	struct Registration
	{
		Rect2D      rect;
		std::string text;
	};

	struct TooltipState
	{
		// Per-frame registration bookkeeping. Reset each BeginFrame.
		std::vector<Registration> registrations;

		// Persistent dwell bookkeeping. activeRect is the rect the user has
		// currently been dwelling on. When the winning rect changes between
		// frames, we reset dwellElapsed.
		Rect2D activeRect{};
		bool   haveActive = false;
		float  dwellElapsed = 0.0f;

		// Delay before the tooltip appears.
		float  dwellSeconds = 0.5f;
	};

	TooltipState g_state;

	// Approximate equality for the rect-changed check. Float-exact comparison
	// is fine because rects are usually recomputed identically each frame, but
	// a small epsilon keeps sub-pixel jitter from resetting the timer.
	bool RectsEqual(const Rect2D& a, const Rect2D& b)
	{
		const float eps = 0.5f;
		auto absf = [](float v) { return v < 0.0f ? -v : v; };
		return absf(a.x - b.x) < eps
		    && absf(a.y - b.y) < eps
		    && absf(a.width - b.width) < eps
		    && absf(a.height - b.height) < eps;
	}

	bool PointInRect(float px, float py, const Rect2D& r)
	{
		return px >= r.x && px < r.x + r.width
		    && py >= r.y && py < r.y + r.height;
	}

	// ---- Word-wrap helper ----------------------------------------------------
	// Break 'text' into visual lines that each fit within 'wrapWidth' pixels
	// when measured with the given font. Word boundaries are spaces and '\n'.
	// Words longer than wrapWidth hard-break inside the word.
	//
	// This duplicates some of UITextInput_WrapText's logic but is deliberately
	// simpler -- tooltips don't need byte-offset tracking or caret bookkeeping.
	void WrapTooltipText(
		FontHandle font,
		const std::string& text,
		float wrapWidth,
		std::vector<std::string>& outLines)
	{
		outLines.clear();
		if (text.empty() || wrapWidth <= 0.0f)
		{
			outLines.push_back(text);
			return;
		}

		std::string current;   // accumulating the current line
		std::string word;      // accumulating the current word

		auto lineWidth = [&](const std::string& s) -> float {
			return Font_MeasureTextWidthScaled(font, s.c_str(), 1.0f);
		};

		// Try to push 'w' onto 'current'. Returns the new line ('current' if
		// it fits, fresh line starting with 'w' if not).
		auto flushWord = [&]() {
			if (word.empty()) return;

			// Candidate = current line + (space if needed) + word.
			std::string candidate = current;
			if (!candidate.empty()) candidate += ' ';
			candidate += word;

			if (current.empty() || lineWidth(candidate) <= wrapWidth)
			{
				current = candidate;
			}
			else
			{
				// Doesn't fit on current line. Push current, start new.
				outLines.push_back(current);
				// If the word ITSELF is too wide for a line, hard-break it.
				if (lineWidth(word) > wrapWidth)
				{
					std::string chunk;
					for (char c : word)
					{
						std::string trial = chunk + c;
						if (lineWidth(trial) <= wrapWidth || chunk.empty())
						{
							chunk = trial;
						}
						else
						{
							outLines.push_back(chunk);
							chunk.clear();
							chunk += c;
						}
					}
					current = chunk;
				}
				else
				{
					current = word;
				}
			}
			word.clear();
		};

		for (size_t i = 0; i < text.size(); ++i)
		{
			char c = text[i];
			if (c == '\n')
			{
				flushWord();
				outLines.push_back(current);
				current.clear();
			}
			else if (c == ' ')
			{
				flushWord();
			}
			else
			{
				word.push_back(c);
			}
		}
		flushWord();
		if (!current.empty())
			outLines.push_back(current);

		if (outLines.empty())
			outLines.push_back("");
	}
}


// -----------------------------------------------------------------------------
// UITooltip_BeginFrame
// -----------------------------------------------------------------------------
void UITooltip_BeginFrame()
{
	g_state.registrations.clear();
}


// -----------------------------------------------------------------------------
// UITooltip_ForRect
// Record a registration. No hit-testing here; the end-of-frame pass scans
// all registrations and picks the one the mouse is actually over, preferring
// later registrations on ties (so inner widgets override outer containers).
// -----------------------------------------------------------------------------
void UITooltip_ForRect(const Rect2D& rect, const std::string& text)
{
	if (text.empty())
		return;
	if (rect.width <= 0.0f || rect.height <= 0.0f)
		return;

	Registration r;
	r.rect = rect;
	r.text = text;
	g_state.registrations.push_back(r);
}


// -----------------------------------------------------------------------------
// UITooltip_SetDwellSeconds
// -----------------------------------------------------------------------------
void UITooltip_SetDwellSeconds(float seconds)
{
	// Clamp to a small positive so tooltip dwell logic stays well-defined.
	if (seconds < 0.01f)
		seconds = 0.01f;
	g_state.dwellSeconds = seconds;
}


// -----------------------------------------------------------------------------
// UITooltip_EndFrameAndEmit
// -----------------------------------------------------------------------------
void UITooltip_EndFrameAndEmit(
	UIDrawList& drawList,
	const UIInputState& ui,
	const UITheme& theme,
	FontHandle font,
	int screenW,
	int screenH,
	float dt)
{
	// Step 1: find the eligible registration. Scan backward through the list
	// so later registrations (inner widgets) win over earlier ones (outer
	// containers). Take the first one whose rect contains the mouse.
	bool   haveEligible = false;
	Rect2D eligibleRect{};
	std::string eligibleText;

	const float mx = (float)ui.mouse.pos.x;
	const float my = (float)ui.mouse.pos.y;

	for (int i = (int)g_state.registrations.size() - 1; i >= 0; --i)
	{
		const Registration& r = g_state.registrations[i];
		if (PointInRect(mx, my, r.rect))
		{
			haveEligible = true;
			eligibleRect = r.rect;
			eligibleText = r.text;
			break;
		}
	}

	// Step 2: update dwell state. Rules:
	//   - Eligible rect matches the active rect: accumulate dwell time.
	//   - Eligible rect differs (or disappeared): reset the timer and
	//     remember the new rect (if any) as the new active rect.
	if (haveEligible)
	{
		if (g_state.haveActive && RectsEqual(g_state.activeRect, eligibleRect))
		{
			g_state.dwellElapsed += dt;
		}
		else
		{
			g_state.haveActive = true;
			g_state.activeRect = eligibleRect;
			g_state.dwellElapsed = 0.0f;
		}
	}
	else
	{
		g_state.haveActive = false;
		g_state.activeRect = Rect2D();
		g_state.dwellElapsed = 0.0f;
	}

	// Step 3: decide whether to actually draw this frame.
	if (!haveEligible)
		return;
	if (g_state.dwellElapsed < g_state.dwellSeconds)
		return;
	if (!font)
		return;

	// Step 4: wrap the text, if needed.
	// Wrap width = theme maxWidth - horizontal padding. If maxWidth is zero
	// or negative, skip wrapping entirely (single-line box).
	const UITooltipTheme& tt = theme.tooltip;
	const float padL = tt.padding.left;
	const float padT = tt.padding.top;
	const float padR = tt.padding.right;
	const float padB = tt.padding.bottom;

	std::vector<std::string> lines;
	if (tt.maxWidth > 0.0f)
	{
		const float wrapW = tt.maxWidth - padL - padR;
		if (wrapW > 0.0f)
			WrapTooltipText(font, eligibleText, wrapW, lines);
		else
			lines.push_back(eligibleText);
	}
	else
	{
		lines.push_back(eligibleText);
	}

	if (lines.empty())
		lines.push_back("");

	// Step 5: measure. Take the widest line as the content width; height is
	// line_count * lineHeight.
	float maxLineWidth = 0.0f;
	for (const std::string& ln : lines)
	{
		const float w = Font_MeasureTextWidthScaled(font, ln.c_str(), 1.0f);
		if (w > maxLineWidth) maxLineWidth = w;
	}

	float lineHeight = Font_MeasureTextHeightScaled(font, "Ag", 1.0f);
	if (lineHeight <= 0.0f) lineHeight = 16.0f;

	const float contentW = maxLineWidth;
	const float contentH = lineHeight * (float)lines.size();

	const float boxW = contentW + padL + padR;
	const float boxH = contentH + padT + padB;

	// Step 6: position. Anchor below the widget centered on its midpoint.
	// Flip above if below would clip the bottom edge. Nudge horizontally if
	// off-screen on either side.
	const float gap = 6.0f;
	const Rect2D& w = eligibleRect;

	float boxX = w.x + w.width * 0.5f - boxW * 0.5f;
	float boxY = w.y + w.height + gap;

	if (boxY + boxH > (float)screenH)
	{
		const float aboveY = w.y - gap - boxH;
		if (aboveY >= 0.0f)
			boxY = aboveY;
	}

	if (boxX < 0.0f)
		boxX = 0.0f;
	if (boxX + boxW > (float)screenW)
		boxX = (float)screenW - boxW;
	if (boxX < 0.0f)
		boxX = 0.0f;

	const Rect2D boxRect(boxX, boxY, boxW, boxH);

	// Step 7: draw. Own Tooltip stacking scope: above every screen and popup,
	// whatever order they were emitted in.
	UIDrawStackScope tooltipScope(drawList, UIDrawLayer::Tooltip);
	const int zBase = 9500;

	// Chrome comes from the active ScreenTheme. If g_screenTheme.tooltipSkin is
	// enabled and the atlas region resolves, the tooltip box renders as a
	// skinned (optionally 9-sliced) bitmap. If the skin is disabled OR the
	// atlas lookup fails, fall back to the legacy color-drawn fill + border so
	// themes without a tooltip skin look identical to before this change.
	// Tooltips have no hover/press semantics on themselves, so Normal is used.
	const bool drewSkinned = UIChrome_TryDrawSkinned(
		drawList,
		boxRect,
		g_screenTheme.tooltipSkin,
		UIVisualState::Normal,
		UIDrawLayer::Overlay,
		zBase + 0);

	if (!drewSkinned)
	{
		drawList.AddRect(boxRect,
			tt.colors.normalFill,
			UIDrawLayer::Overlay, zBase + 0);

		if (tt.borderThickness > 0.0f)
		{
			drawList.AddBorder(boxRect,
				tt.colors.normalBorder,
				tt.borderThickness,
				UIDrawLayer::Overlay, zBase + 1);
		}
	}

	// Draw each wrapped line at its own y offset.
	UITextStyle ts;
	ts.role = UITextRole::Body;
	ts.color = tt.colors.normalText;
	ts.align = UITextAlign::Left;
	ts.vAlign = UITextVAlign::Top;
	ts.flags = UI_TEXT_CLIP;
	ts.scale = 1.0f;

	for (size_t i = 0; i < lines.size(); ++i)
	{
		const Rect2D lineRect(
			boxRect.x + padL,
			boxRect.y + padT + lineHeight * (float)i,
			boxRect.width - padL - padR,
			lineHeight);

		drawList.AddText(lineRect, lines[i], ts,
			UIDrawLayer::Overlay, zBase + 2);
	}
}

struct UITooltipContext::Impl
{
    TooltipState state;
};

namespace
{
    // Reuse the retained renderer and dwell rules without sharing ownership
    // between independently submitted immediate contexts.
    class TooltipStateScope
    {
    public:
        explicit TooltipStateScope(TooltipState& state) : state_(state)
        {
            std::swap(g_state, state_);
        }

        ~TooltipStateScope()
        {
            std::swap(g_state, state_);
        }

    private:
        TooltipState& state_;
    };
}

UITooltipContext::UITooltipContext() : impl_(new Impl)
{
}

UITooltipContext::~UITooltipContext() = default;

void UITooltipContext::BeginFrame()
{
    TooltipStateScope scope(impl_->state);
    UITooltip_BeginFrame();
}

void UITooltipContext::ForRect(const Rect2D& rect, const std::string& text)
{
    TooltipStateScope scope(impl_->state);
    UITooltip_ForRect(rect, text);
}

void UITooltipContext::EndFrameAndEmit(UIDrawList& drawList, const UIInputState& input,
    const UITheme& theme, FontHandle font, int width, int height, float dt)
{
    TooltipStateScope scope(impl_->state);
    UITooltip_EndFrameAndEmit(drawList, input, theme, font, width, height, dt);
}
