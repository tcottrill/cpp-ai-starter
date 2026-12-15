// SPDX-License-Identifier: MIT
#pragma once

#ifndef UI_WIDGETS_H
#define UI_WIDGETS_H

#include <set>
#include <string>

#include "ui_draw.h"
#include "ui_theme.h"
#include "ui_panel_layout.h"
#include "ui_input.h"
#include "ui_widget_visual.h"   // UIElement_ResolveVisualState (4-bool overload)
#include "ui_atlas_cache.h"     // UIAtlas_FindRegion + UIAtlasRegion (skin helper)
#include "screen_theme.h"       // UIChromeSkin (skin helper)
#include "rect2d.h"
#include "sys_log.h"

// -----------------------------------------------------------------------------
// Two-API model
//
// This file holds the STATELESS (immediate-mode) UI helpers: UIHitTestButton /
// UIEmitButton / UIEmitCheckbox / UIEmitPanelBacking / etc. They take an
// explicit UIWidgetState every call and emit straight to a UIDrawList. They
// are convenient for debug overlays, in-game tools, and any one-off UI where
// retaining per-widget state would be overkill.
//
// The struct-based widgets (UIButton + UIButton_Update, UICheckbox, etc.) are
// the preferred API for production UI: they own a UIElement (with auto id,
// edge-detected click events, focus integration, hover-style modes, etc.) and
// thread their data through UIButton_Update each frame.
//
// Both APIs share the same canonical state ladder via
// UIElement_ResolveVisualState (in ui_widget_visual.h) and the same chrome
// helper UIEmit_StatefulRect below, so there is only ONE drawing path even
// though there are two entry-point shapes. Pick whichever shape fits the
// surface; the visuals stay in lockstep.
//
// -----------------------------------------------------------------------------
// UIWidgetState
// Simple hover/pressed/clicked state used by hit-testable widgets.
//
// `selected` is set externally (by higher-level navigation, e.g. the focused
// button in a modal dialog) and is drawn using UIVisualState::Selected so
// focused buttons stand out distinctly from mouse-hovered ones.
//
// `enabled` defaults to true; set false when an immediate-mode caller wants
// the widget to draw greyed out (the stateless API has no other way to
// signal Disabled, since it does not own a UIElement).
// -----------------------------------------------------------------------------
struct UIWidgetState
{
	bool hovered = false;
	bool pressed = false;
	bool clicked = false;
	bool selected = false;
	bool enabled  = true;
};


// -----------------------------------------------------------------------------
// UIEmit_StatefulRect
//
// The shared "draw a state-driven rect chrome" helper that both the stateless
// emit functions and the struct widgets route their fill+border path through.
// Picks fill via colors.FillFor(vs), border via colors.BorderFor(vs); skips
// the fill draw when its alpha is 0 (common for popup rows that should only
// draw backing when hovered/selected) and skips the border when thickness is
// 0. Layer + zOrder are chosen by the caller to fit their draw stack.
// -----------------------------------------------------------------------------
inline void UIEmit_StatefulRect(
	UIDrawList& list,
	const Rect2D& rect,
	UIVisualState vs,
	const UIColorSet& colors,
	float borderThickness,
	UIDrawLayer fillLayer,
	int fillZ,
	UIDrawLayer borderLayer,
	int borderZ)
{
	const Vec4 fill = colors.FillFor(vs);
	if (fill.a > 0.0f)
		list.AddRect(rect, fill, fillLayer, fillZ);

	if (borderThickness > 0.0f)
	{
		list.AddBorder(rect, colors.BorderFor(vs),
			borderThickness, borderLayer, borderZ);
	}
}


// -----------------------------------------------------------------------------
// Corner scaling helpers (UIChromeSkin::cornerScale). One place decides the
// size the border cells are drawn at, so the drawing and the text inset of a
// skinned text field cannot disagree.
//
// The scale is computed from the size of the skin's BASE region (regionName),
// never from a per-state region: hover/pressed/selected art may have another
// source size, and the corners must not change size between states.
// -----------------------------------------------------------------------------
inline bool UIChrome_FindBaseRegion(const UIChromeSkin& skin, UIAtlasRegion& region)
{
	return UIAtlas_FindRegion(skin.atlasName, skin.regionName, region) && region.texture != 0;
}

inline float UIChrome_CornerDrawScale(const UIChromeSkin& skin, int baseRegionW, int baseRegionH, const Rect2D& rect)
{
	if (!(skin.cornerScale > 0.0f) || baseRegionW <= 0 || baseRegionH <= 0)
		return 1.0f;
	float s = skin.cornerScale;
	const float sh = rect.height / (float)baseRegionH;
	const float sw = rect.width / (float)baseRegionW;
	if (sh < s) s = sh;
	if (sw < s) s = sw;
	return s;
}

// The four border edges (left, top, right, bottom, in source pixels) a nine-patch
// draws for `region`: the skin's own border when any of its four is non-zero,
// else the border authored with the region in the atlas's regions file. The ONE
// place that decides this: UIChrome_TryDrawSkinned (the drawing) and
// UIChrome_DrawnBorderMax (the text inset) both call it, so they cannot disagree.
inline void UIChrome_NineSliceBorder(const UIChromeSkin& skin, const UIAtlasRegion& region, int out[4])
{
	const bool skinBorderSet =
		skin.border[0] != 0 || skin.border[1] != 0 ||
		skin.border[2] != 0 || skin.border[3] != 0;
	for (int i = 0; i < 4; ++i)
		out[i] = skinBorderSet ? skin.border[i] : region.border[i];
}

// The largest border edge of a nine-patch skin as it is drawn into `rect`, in
// screen pixels. 0 when the skin is not an enabled nine-patch or has no border.
//
// The rule, which the text inset of a skinned text field follows:
//  - cornerScale > 0 and the base region resolves: exactly the border the
//    nine-slice draws, i.e. UIChrome_NineSliceBorder (the skin's border if any of
//    the four is set, else the region's own authored border) times
//    UIChrome_CornerDrawScale (the same scale the drawing uses).
//  - cornerScale 0 (or the base region does not resolve): unchanged from before
//    skins could scale their corners: only the skin's own border counts, at scale 1,
//    so a border written in the regions file gives no inset. Existing screens keep
//    their text positions.
inline float UIChrome_DrawnBorderMax(const UIChromeSkin& skin, const Rect2D& rect)
{
	if (!skin.enabled || !skin.isNinePatch)
		return 0.0f;
	if (skin.cornerScale > 0.0f)
	{
		UIAtlasRegion base;
		if (UIChrome_FindBaseRegion(skin, base) && base.pxWidth > 0 && base.pxHeight > 0)
		{
			int edge[4];
			UIChrome_NineSliceBorder(skin, base, edge);
			const int border = (std::max)((std::max)(edge[0], edge[1]), (std::max)(edge[2], edge[3]));
			if (border <= 0)
				return 0.0f;
			return (float)border * UIChrome_CornerDrawScale(skin, base.pxWidth, base.pxHeight, rect);
		}
	}
	const int border = (std::max)((std::max)(skin.border[0], skin.border[1]),
		(std::max)(skin.border[2], skin.border[3]));
	return border > 0 ? (float)border : 0.0f;
}

// Distance a text field's text keeps from the rect edge so it clears the drawn
// frame: the skin's contentInset, else the drawn border plus a small gap.
inline float UIChrome_TextFrameInset(const UIChromeSkin& skin, const Rect2D& rect)
{
	if (!skin.enabled || !skin.isNinePatch)
		return 0.0f;
	if (skin.contentInset > 0)
		return (float)skin.contentInset;
	const float border = UIChrome_DrawnBorderMax(skin, rect);
	return border > 0.0f ? border + 4.0f : 0.0f;
}

// A tiled nine-patch that would need more than kNinePatchMaxTileQuads quads is
// drawn stretched instead; this logs that once per skin slot (keyed by the slot's
// address, which is stable inside g_screenTheme).
inline bool UIChrome_NoteTileFallback(const UIChromeSkin& skin)
{
	static std::set<const UIChromeSkin*> reported;
	if (!reported.insert(&skin).second)
		return false;
	LOG_WARN("UI skin: a tiled nine-slice (atlas '%s', region '%s') needs more than %lld quads; drawn stretched",
		skin.atlasName.c_str(), skin.regionName.c_str(), (long long)kNinePatchMaxTileQuads);
	return true;
}

// -----------------------------------------------------------------------------
// UIChrome_TryDrawSkinned
//
// Generic "if this skin is enabled and resolvable, emit it into the draw list"
// helper. Lifts the logic that used to live inline in UIButton_Update so any
// rectangular widget chrome (button, dialog/panel frame, tooltip, slider
// track, tab head, scrollbar thumb, ...) can opt in with one call.
//
// Returns true if it emitted skinned chrome (and the caller should skip its
// color-path fallback); false if the skin is disabled OR the atlas lookup
// failed (the caller should draw its color chrome instead). On lookup miss
// the atlas cache logs the issue, so callers do not need to log again.
//
// Per-state region selection follows the same rule as UIButton: try the
// state-specific region name (Pressed -> pressedRegionName, Hovered ->
// hoverRegionName) first, fall back to the base regionName if the specific
// one is empty or fails to resolve. This keeps single-region skins (the
// common case) working with state differentiated only by brightness.
//
// 9-slice border: if skin.isNinePatch is true, the helper draws via
// AddNinePatch with skin.border (when any value is non-zero) or the atlas-
// region's authored border (loaded from the JSON's "border":[L,T,R,B]).
// If both are zero AddNinePatch degenerates to a single AddSpriteRect, so
// the call is safe even with a misconfigured skin.
// -----------------------------------------------------------------------------
inline bool UIChrome_TryDrawSkinned(
	UIDrawList& list,
	const Rect2D& rect,
	const UIChromeSkin& skin,
	UIVisualState vs,
	UIDrawLayer layer = UIDrawLayer::Content,
	int zOrder = 0)
{
	if (!skin.enabled)
		return false;

	// Pick the region by state. Per-state names override the base when
	// present and resolvable; otherwise we fall through to the base region.
	const std::string* regionPick = &skin.regionName;
	if (vs == UIVisualState::Pressed && !skin.pressedRegionName.empty())
		regionPick = &skin.pressedRegionName;
	else if (vs == UIVisualState::Hovered && !skin.hoverRegionName.empty())
		regionPick = &skin.hoverRegionName;
	else if (vs == UIVisualState::Selected && !skin.selectedRegionName.empty())
		regionPick = &skin.selectedRegionName;

	UIAtlasRegion region;
	bool regionOk = UIAtlas_FindRegion(skin.atlasName, *regionPick, region)
		&& region.texture != 0;

	// State-specific region failed -- try the base. Keeps the widget rendering
	// something rather than vanishing on a typo in the state-region name.
	if (!regionOk && regionPick != &skin.regionName)
	{
		regionOk = UIAtlas_FindRegion(skin.atlasName, skin.regionName, region)
			&& region.texture != 0;
	}

	if (!regionOk)
		return false;

	// Pick brightness by state. Disabled keeps normalBrightness (greying is
	// handled by the caller's text-color path, not by darkening the skin).
	float brightness = skin.normalBrightness;
	if (vs == UIVisualState::Pressed)       brightness = skin.pressedBrightness;
	else if (vs == UIVisualState::Hovered)  brightness = skin.hoverBrightness;
	else if (vs == UIVisualState::Selected) brightness = skin.selectedBrightness;

	if (skin.isNinePatch)
	{
		// Theme-level border override beats the atlas-authored value when
		// non-zero; otherwise take the value baked into the region by the
		// JSON loader. AddNinePatch degenerates to AddSpriteRect when all
		// four borders are zero.
		int edge[4];
		bool tileFellBack = false;
		UIChrome_NineSliceBorder(skin, region, edge);
		const int bL = edge[0], bT = edge[1], bR = edge[2], bB = edge[3];

		if (skin.cornerScale > 0.0f && region.pxWidth > 0 && region.pxHeight > 0)
		{
			// Opt-in corner scaling: the border cells are drawn at
			// border * s screen pixels, s = min(cornerScale, targetH / sourceH,
			// targetW / sourceW), the source size being that of the BASE
			// region so every state draws the same corners. The source UVs
			// are unchanged.
			int baseW = region.pxWidth, baseH = region.pxHeight;
			if (regionPick != &skin.regionName)
			{
				UIAtlasRegion base;
				if (UIChrome_FindBaseRegion(skin, base) && base.pxWidth > 0 && base.pxHeight > 0)
				{
					baseW = base.pxWidth;
					baseH = base.pxHeight;
				}
			}
			const float s = UIChrome_CornerDrawScale(skin, baseW, baseH, rect);
			list.AddNinePatch(rect,
				region.texture,
				region.uv,
				region.pxWidth, region.pxHeight,
				bL, bT, bR, bB,
				Vec4(1.0f, 1.0f, 1.0f, 1.0f),
				brightness,
				layer, zOrder,
				s, skin.tile, &tileFellBack);
		}
		else
		{
			list.AddNinePatch(rect,
				region.texture,
				region.uv,
				region.pxWidth, region.pxHeight,
				bL, bT, bR, bB,
				Vec4(1.0f, 1.0f, 1.0f, 1.0f),
				brightness,
				layer, zOrder,
				1.0f, skin.tile, &tileFellBack);
		}
		if (tileFellBack)
			UIChrome_NoteTileFallback(skin);
	}
	else
	{
		// Single sprite path -- honors skin.rotation so themes can swap the
		// sprite orientation (e.g. slide_hangle drawn 90 CW for vertical
		// scrollbar thumb) without authoring a separate atlas region.
		list.AddSpriteRect(rect,
			region.texture,
			region.uv,
			Vec4(1.0f, 1.0f, 1.0f, 1.0f),
			brightness,
			layer, zOrder,
			skin.rotation);
	}

	return true;
}


// -----------------------------------------------------------------------------
// UIHitTestButton
// Returns an empty state (no hover/press/click) if ui.inputConsumed is set,
// so widgets drawn beneath a modal do not react.
// -----------------------------------------------------------------------------
static inline UIWidgetState UIHitTestButton(const Rect2D& rect, const UIInputState& ui)
{
	UIWidgetState s;

	if (ui.inputConsumed)
		return s;

	UIRect r{
		(int)rect.x,
		(int)rect.y,
		(int)rect.width,
		(int)rect.height
	};

	s.hovered = ui.IsMouseOver(r);
	s.pressed = s.hovered && ui.IsLDown();
	s.clicked = s.hovered && ui.WasLClicked();

	return s;
}

// -----------------------------------------------------------------------------
// UIHitTestPanel
// -----------------------------------------------------------------------------
static inline UIWidgetState UIHitTestPanel(const UIPanelLayout& layout, const UIInputState& ui)
{
	UIWidgetState s;

	if (ui.inputConsumed)
		return s;

	UIRect r{ layout.x, layout.y, layout.w, layout.h };

	s.hovered = ui.IsMouseOver(r);
	return s;
}

// -----------------------------------------------------------------------------
// UIEmitPanelBacking (hover-aware)
// -----------------------------------------------------------------------------
static inline void UIEmitPanelBacking(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const UITheme& theme,
	const UIWidgetState& state)
{
	const Rect2D outer = layout.OuterRect();

	const UIVisualState vs = UIElement_ResolveVisualState(
		/*enabled*/          state.enabled,
		/*pressed*/          state.pressed,
		/*selected*/         false,
		/*hoveredOrFocused*/ state.hovered);

	// Panel fill quirk: legacy callers expect "hoveredFill overrides normalFill
	// only when alpha > 0". We honor that without going through the standard
	// FillFor() path so older themes that leave hoveredFill at zero keep
	// drawing their normalFill instead of an invisible panel.
	const Vec4 hoverFill = theme.panel.colors.hoveredFill;
	const Vec4 fill = (state.hovered && hoverFill.a > 0.0f)
		? hoverFill
		: theme.panel.colors.normalFill;

	list.AddRect(outer, fill, UIDrawLayer::PanelBack, 0);

	if (theme.panel.borderThickness > 0.0f)
	{
		list.AddBorder(
			outer,
			theme.panel.colors.BorderFor(vs),
			theme.panel.borderThickness,
			UIDrawLayer::PanelChrome,
			0
		);
	}
}

// -----------------------------------------------------------------------------
// UIEmitPanelBacking (simple)
// -----------------------------------------------------------------------------
static inline void UIEmitPanelBacking(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const UITheme& theme)
{
	UIWidgetState none{};
	UIEmitPanelBacking(list, layout, theme, none);
}

// -----------------------------------------------------------------------------
// UIEmitPanelTitle
// -----------------------------------------------------------------------------
static inline void UIEmitPanelTitle(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const std::string& text,
	const UITheme& theme)
{
	if (layout.TitleH() <= 0)
		return;

	UITextStyle style;
	style.role = UITextRole::Title;
	style.color = theme.titleText;
	style.align = UITextAlign::Center;
	style.vAlign = UITextVAlign::Middle;
	style.flags = UI_TEXT_CLIP;

	list.AddText(layout.TitleRect(), text, style, UIDrawLayer::ContentFront, 0);
}

// -----------------------------------------------------------------------------
// UIEmitPanelFooter
// -----------------------------------------------------------------------------
static inline void UIEmitPanelFooter(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const std::string& text,
	const UITheme& theme)
{
	if (layout.FooterH() <= 0)
		return;

	UITextStyle style;
	style.role = UITextRole::Footer;
	style.color = theme.footerText;
	style.align = UITextAlign::Center;
	style.vAlign = UITextVAlign::Middle;
	style.flags = UI_TEXT_CLIP;

	list.AddText(layout.FooterRect(), text, style, UIDrawLayer::ContentFront, 0);
}

// -----------------------------------------------------------------------------
// UIEmitBodyText
// -----------------------------------------------------------------------------
static inline void UIEmitBodyText(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const std::string& text,
	const UITheme& theme,
	UITextAlign align = UITextAlign::Left,
	UITextVAlign vAlign = UITextVAlign::Top)
{
	if (layout.BodyH() <= 0)
		return;

	UITextStyle style;
	style.role = UITextRole::Body;
	style.color = theme.bodyText;
	style.align = align;
	style.vAlign = vAlign;
	style.flags = UI_TEXT_WRAP | UI_TEXT_CLIP;

	list.AddText(layout.BodyRect(), text, style, UIDrawLayer::ContentFront, 0);
}

// -----------------------------------------------------------------------------
// UIEmitInfoPanel
// Non-modal info panel: backing + title + body text in one call. Does NOT
// block input; use UIMessageBox from ui_modal.h for modal dialogs.
// -----------------------------------------------------------------------------
static inline void UIEmitInfoPanel(
	UIDrawList& list,
	const UIPanelLayout& layout,
	const std::string& title,
	const std::string& body,
	const UITheme& theme,
	UITextAlign bodyAlign = UITextAlign::Left,
	UITextVAlign bodyVAlign = UITextVAlign::Top)
{
	UIEmitPanelBacking(list, layout, theme);

	if (!title.empty())
		UIEmitPanelTitle(list, layout, title, theme);

	if (!body.empty())
		UIEmitBodyText(list, layout, body, theme, bodyAlign, bodyVAlign);
}

// -----------------------------------------------------------------------------
// UIEmitButton
// Resolves visual state in priority order: Pressed > Selected > Hovered
// > Normal. "Selected" is set externally for focus indicators (keyboard nav,
// modal focus, etc.) and uses theme.button.colors.selectedFill/Border/Text
// so it is distinct from mouse hover.
// -----------------------------------------------------------------------------
static inline void UIEmitButton(
	UIDrawList& list,
	const Rect2D& rect,
	const std::string& label,
	const UIWidgetState& state,
	const UITheme& theme)
{
	const UIVisualState vs = UIElement_ResolveVisualState(
		/*enabled*/          state.enabled,
		/*pressed*/          state.pressed,
		/*selected*/         state.selected,
		/*hoveredOrFocused*/ state.hovered);

	// Chrome (fill + border) goes through the shared helper so the struct
	// widgets and this stateless helper agree byte-for-byte on how state
	// drives fill/border. Layers below reflect the immediate-mode
	// convention of panel-footer buttons: fill behind, border in front.
	UIEmit_StatefulRect(list, rect, vs,
		theme.button.colors,
		theme.button.borderThickness,
		UIDrawLayer::ContentBack,  0,
		UIDrawLayer::ContentFront, 0);

	UITextStyle style;
	// Use the selected text role when the button is focused or mouse-hovered
	// so the label gets any bright/bold styling defined in the theme.
	const bool useSelectedText = state.selected || state.hovered;
	style.role = useSelectedText ? UITextRole::FooterButtonSelected : UITextRole::FooterButton;
	style.color = theme.button.colors.TextFor(vs);
	style.align = UITextAlign::Center;
	style.vAlign = UITextVAlign::Middle;
	style.flags = UI_TEXT_CLIP;

	list.AddText(rect, label, style, UIDrawLayer::ContentFront, 0);
}

// -----------------------------------------------------------------------------
// (A convenience UIButton() function used to live here. It was removed when
// the new UIButton struct + UIButton_Update() widget landed in ui_button.h,
// which takes over the name. The function had no callers anywhere in the
// codebase; if any legacy call-site appears, switch it to the new widget.)
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// UIEmitCheckbox
// Emits a square icon (with a filled check if checked) plus a label to the
// right. Icon size matches rect.height. Uses theme.button colors for state.
// -----------------------------------------------------------------------------
static inline void UIEmitCheckbox(
	UIDrawList& list,
	const Rect2D& rect,
	const std::string& label,
	bool checked,
	const UIWidgetState& state,
	const UITheme& theme)
{
	const UIVisualState vs = UIElement_ResolveVisualState(
		/*enabled*/          state.enabled,
		/*pressed*/          state.pressed,
		/*selected*/         state.selected,
		/*hoveredOrFocused*/ state.hovered);

	const float iconSize = rect.height;
	const float gap = 8.0f;

	Rect2D iconRect(rect.x, rect.y, iconSize, iconSize);
	Rect2D labelRect(
		rect.x + iconSize + gap,
		rect.y,
		rect.width - iconSize - gap,
		rect.height
	);

	// Icon chrome through the shared helper.
	UIEmit_StatefulRect(list, iconRect, vs,
		theme.button.colors,
		theme.button.borderThickness,
		UIDrawLayer::ContentBack,  0,
		UIDrawLayer::ContentFront, 0);

	if (checked)
	{
		const float inset = iconSize * 0.25f;
		Rect2D tickRect(
			iconRect.x + inset,
			iconRect.y + inset,
			iconRect.width - inset * 2.0f,
			iconRect.height - inset * 2.0f
		);
		list.AddRect(
			tickRect,
			theme.button.colors.TextFor(vs),
			UIDrawLayer::ContentFront,
			1
		);
	}

	if (!label.empty() && labelRect.width > 0.0f)
	{
		UITextStyle style;
		style.role = UITextRole::Body;
		style.color = theme.button.colors.TextFor(vs);
		style.align = UITextAlign::Left;
		style.vAlign = UITextVAlign::Middle;
		style.flags = UI_TEXT_CLIP;

		list.AddText(labelRect, label, style, UIDrawLayer::ContentFront, 0);
	}
}

// -----------------------------------------------------------------------------
// (An inline UICheckbox() function used to live here. It was removed when
// the new UICheckbox struct + UICheckbox_Update() widget landed in
// ui_checkbox.h, which takes over the name. Old callers migrated in the
// same pass.)
// -----------------------------------------------------------------------------

#endif // UI_WIDGETS_H
