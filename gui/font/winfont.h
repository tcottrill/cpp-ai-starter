// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// winfont.h
// Header-only, renderer-agnostic font drawing core.
//
// - Bakes ASCII glyphs (32..126) into an R8 atlas using stb_truetype's
//   pack API (stbtt_PackBegin / stbtt_PackSetOversampling / PackFontRange)
//   with prefiltered oversampling and optional supersampled bake size.
// - Builds CPU-side vertex geometry (FontVertex).
// - Delegates all GPU work to an IFontBackend that the caller injects.
// - Supports printf/vprintf formatting, scaling, kerning, measurement,
//   alignment, wrapping, shadow, outline, pixel snapping, and a scissor /
//   clip-rect stack (delegated to the backend).
//
// Backend contract:
//   See IFontBackend below. An OpenGL implementation lives in
//   winfont_backend_gl.h. A Vulkan implementation can provide the same
//   interface without touching this file.
//
// Usage:
//   winfont::UseGL();               // or winfont::UseVK(vkContext); once, before
//                                   // creating fonts: it makes the backend the
//                                   // default that every font resolves to
//   winfont::Font font;
//   font.InitFromFile(18.0f, "fonts/ui.ttf");
//   font.SetScreenSize(w, h);
//
//   font.Begin(mvp);
//     font.DrawTextScaled(10, 10, color, 1.0f, "Hello");
//   font.End();
//
// Or bind a backend to one font (font.SetBackend(&backend)) or to a font set
// (UIFontSet::SetBackendAll) before InitFromFile: baking keeps it. With neither
// a bound backend nor a default, InitFromFile logs an error and returns false.
//
// stb_truetype:
//   In EXACTLY one translation unit, define WINFONT_IMPLEMENTATION (or the
//   legacy WINFONT_GL4_IMPLEMENTATION) before including this header.
// -----------------------------------------------------------------------------

#include <cstdint>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <memory>

#include "sys_log.h"
#include "rect2d.h"

#ifndef WINFONT_ASSERT
#include <cassert>
#define WINFONT_ASSERT(x) assert(x)
#endif

#if defined(WINFONT_IMPLEMENTATION) || defined(WINFONT_GL4_IMPLEMENTATION)
#ifndef STB_TRUETYPE_IMPLEMENTATION
#define STB_TRUETYPE_IMPLEMENTATION
#endif
#endif

#include "stb_truetype.h"
#include "MathUtils.h"

using Vec2 = aae::math::vec2;
using Vec4 = aae::math::vec4;

namespace winfont
{
	// -------------------------------------------------------------------------
	// Backend contract
	//
	// Mat4 is an opaque 4x4 column-major float matrix. We don't reuse
	// aae::math::mat4 here on purpose so the backend interface stays
	// decoupled from your math library.
	// -------------------------------------------------------------------------

	struct Mat4
	{
		float m[16];
	};

	struct FontVertex
	{
		float x, y;
		float u, v;
		float r, g, b, a;
	};

	class IFontBackend
	{
	public:
		virtual ~IFontBackend() = default;

		// atlas handle is opaque to the core; backend returns/destroys a handle.
		// 0 = invalid / no atlas.
		using AtlasId = uint64_t;
		virtual AtlasId CreateAtlas(const uint8_t* pixels, int width, int height) = 0;
		virtual void    DestroyAtlas(AtlasId atlas) = 0;
		virtual void    BindAtlas(AtlasId atlas) = 0;   // called from BeginPass context

		// Called once per Font::Begin. Binds pipeline, atlas, sets MVP uniform.
		virtual void BeginPass(const Mat4& mvp, AtlasId atlas) = 0;

		// Submit one batch of triangles. count = number of vertices (multiple of 3).
		virtual void DrawGeometry(const FontVertex* vertices, size_t count) = 0;

		// Called once per Font::End.
		virtual void EndPass() = 0;

		// Scissor rect in framebuffer pixels (y-up, GL-style: origin bottom-left).
		virtual void SetScissor(int x, int y, int w, int h) = 0;
		virtual void DisableScissor() = 0;

		// Framebuffer scale. The winfont core lays out and clips everything in
		// "canvas" pixels (whatever screen size the Font was told about). When
		// the canvas is drawn 1:1 into its own framebuffer this is (1,1) and a
		// no-op. When text is drawn straight to a larger framebuffer (the
		// native-resolution UI pass: a 1920x1080 canvas rendered into the real
		// window), the backend multiplies its viewport and scissor by this
		// factor so canvas coords map onto the actual pixels. Default no-op so
		// backends that don't need it (and the RT pass, scale 1) are unaffected.
		virtual void SetFramebufferScale(float /*sx*/, float /*sy*/) {}
	};

	// -------------------------------------------------------------------------
	// Helpers
	// -------------------------------------------------------------------------

	static inline bool ReadFileBytes(const char* path, std::vector<uint8_t>& out)
	{
		out.clear();

		if (!path || !path[0])
			return false;

		std::ifstream f(path, std::ios::binary);
		if (!f)
			return false;

		f.seekg(0, std::ios::end);
		std::streamoff len = f.tellg();
		if (len <= 0)
			return false;

		f.seekg(0, std::ios::beg);

		out.resize((size_t)len);
		f.read((char*)out.data(), len);
		return f.good();
	}

	struct Rect
	{
		float x = 0.0f;
		float y = 0.0f;
		float w = 0.0f;
		float h = 0.0f;

		Rect() = default;
		Rect(float inX, float inY, float inW, float inH)
			: x(inX), y(inY), w(inW), h(inH) {
		}
	};

	struct ClipRect
	{
		int x = 0;
		int y = 0;
		int w = 0;
		int h = 0;

		ClipRect() = default;
		ClipRect(int inX, int inY, int inW, int inH)
			: x(inX), y(inY), w(inW), h(inH) {
		}
	};

	// -------------------------------------------------------------------------
	// Font
	//
	// Owns the stb_truetype baking, CPU-side vertex buffer, and layout logic.
	// Rendering is delegated to an IFontBackend* the caller injects via
	// SetBackend(). Not owned; backend lifetime is the caller's responsibility.
	// -------------------------------------------------------------------------

	// Forward declaration so Font::GetBackend() (defined below) can fall back
	// to the namespace-level default backend slot. The actual definition lives
	// further down with the other free functions; we just need the symbol
	// visible here.
	inline IFontBackend* GetDefaultBackend();

	struct Font
	{
		static constexpr int kFirst = 32;
		static constexpr int kCount = 95; // 32..126

		enum Align
		{
			ALIGN_LEFT = 0,
			ALIGN_CENTER = 1,
			ALIGN_RIGHT = 2
		};

		enum VAlign
		{
			VALIGN_TOP = 0,
			VALIGN_MIDDLE = 1,
			VALIGN_BOTTOM = 2
		};

		// ---- Backend ---------------------------------------------------------

		IFontBackend* backend = nullptr;

		void SetBackend(IFontBackend* b)
		{
			backend = b;
		}

		// Dynamic resolution. If the local backend pointer is null, fall back
		// to whatever GetDefaultBackend() currently returns. This insulates
		// long-lived Font instances from per-session backend lifetimes: when
		// the graphics backend is destroyed and a new one is installed,
		// existing fonts whose local backend was never set (or was cleared
		// by Destroy()) automatically resolve to the new default on the next
		// call. Without this, a Font that cached a backend pointer from the
		// previous session dereferences a dangling pointer (e.g., in
		// ApplyCurrentClip's scissor calls) and crashes -- exactly the bug
		// hit when a screen was left and a new GL backend replaced the old one.
		IFontBackend* GetBackend() const
		{
			return backend ? backend : GetDefaultBackend();
		}

		// ---- Static utilities ------------------------------------------------

		static int ClampInt(int v, int lo, int hi)
		{
			return (v < lo) ? lo : ((v > hi) ? hi : v);
		}

		static ClipRect IntersectClipRects(const ClipRect& a, const ClipRect& b)
		{
			int x0 = (a.x > b.x) ? a.x : b.x;
			int y0 = (a.y > b.y) ? a.y : b.y;
			int x1 = ((a.x + a.w) < (b.x + b.w)) ? (a.x + a.w) : (b.x + b.w);
			int y1 = ((a.y + a.h) < (b.y + b.h)) ? (a.y + a.h) : (b.y + b.h);

			if (x1 < x0) x1 = x0;
			if (y1 < y0) y1 = y0;

			return ClipRect(x0, y0, x1 - x0, y1 - y0);
		}

		int CountLines(const char* s) const
		{
			if (!s || !s[0])
				return 1;

			int lines = 1;
			for (const char* p = s; *p; ++p)
			{
				if (*p == '\n')
					++lines;
			}
			return lines;
		}

		// ---- Drawing in rects (alignment / wrapping) -------------------------

		void DrawInRectScaled(
			const Rect& rect,
			float scale,
			Vec4 color,
			Align align,
			VAlign vAlign,
			const char* s)
		{
			if (!initialized || !s || scale <= 0.0f)
				return;

			float textW = MeasureTextWidthScaled(s, scale);
			float textH = MeasureTextHeightScaled(s, scale);

			float drawX = rect.x;
			float drawY = rect.y;

			if (align == ALIGN_CENTER)
				drawX = rect.x + (rect.w - textW) * 0.5f;
			else if (align == ALIGN_RIGHT)
				drawX = rect.x + rect.w - textW;

			if (vAlign == VALIGN_MIDDLE)
				drawY = rect.y + (rect.h - textH) * 0.5f;
			else if (vAlign == VALIGN_BOTTOM)
				drawY = rect.y + rect.h - textH;

			DrawTextScaled(drawX, drawY, color, scale, s);
		}

		void DrawWrappedInRectScaled(
			const Rect& rect,
			float scale,
			Vec4 color,
			Align align,
			VAlign vAlign,
			const char* s)
		{
			if (!initialized || !s || scale <= 0.0f)
				return;

			float textH = MeasureWrappedHeightScaled(s, rect.w, scale);
			float drawY = rect.y;

			if (vAlign == VALIGN_MIDDLE)
				drawY = rect.y + (rect.h - textH) * 0.5f;
			else if (vAlign == VALIGN_BOTTOM)
				drawY = rect.y + rect.h - textH;

			if (align == ALIGN_LEFT)
			{
				DrawWrappedScaled(rect.x, drawY, rect.w, scale, color, s);
				return;
			}

			float lineAdvance = GetLineAdvance(scale);
			std::vector<std::string> lines;
			const float spaceWidth = MeasureTextWidthScaled(" ", scale);

			std::string current;
			float currentWidth = 0.0f;
			const char* p = s;

			while (*p)
			{
				if (*p == '\n')
				{
					lines.push_back(current);
					current.clear();
					currentWidth = 0.0f;
					++p;
					continue;
				}

				if (*p == ' ')
				{
					if (!current.empty())
					{
						current += ' ';
						currentWidth += spaceWidth;
					}
					++p;
					continue;
				}

				const char* wordStart = p;
				while (*p && *p != ' ' && *p != '\n')
					++p;

				std::string word(wordStart, (size_t)(p - wordStart));
				float wordWidth = MeasureTextWidthScaled(word.c_str(), scale);

				if (!current.empty() && (currentWidth + wordWidth) > rect.w)
				{
					lines.push_back(current);
					current = word;
					currentWidth = wordWidth;
				}
				else
				{
					current += word;
					currentWidth += wordWidth;
				}
			}

			if (!current.empty())
				lines.push_back(current);

			float y = drawY;
			for (size_t i = 0; i < lines.size(); ++i)
			{
				float lineW = MeasureTextWidthScaled(lines[i].c_str(), scale);
				float x = rect.x;

				if (align == ALIGN_CENTER)
					x = rect.x + (rect.w - lineW) * 0.5f;
				else if (align == ALIGN_RIGHT)
					x = rect.x + rect.w - lineW;

				DrawTextScaled(x, y, color, scale, lines[i].c_str());
				y += (yDown ? lineAdvance : -lineAdvance);
			}
		}

		float MeasureTextHeightScaled(const char* s, float scale) const
		{
			if (!initialized || !s || scale <= 0.0f)
				return 0.0f;

			return (float)CountLines(s) * GetLineAdvance(scale);
		}

		float MeasureTextHeight(const char* s) const
		{
			return MeasureTextHeightScaled(s, drawScale);
		}

		void SetScreenSize(int w, int h)
		{
			screenW = w;
			screenH = h;
		}

		// =====================================================================
		// !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!
		// !! KNOWN BUG: Scissor-vs-batch ordering.
		// !!
		// !! Push/Pop/ClearClipRects change the backend scissor immediately,
		// !! but DO NOT flush pending vertices first. All vertices queued
		// !! across clip changes are drawn together in Flush() at End() time
		// !! under whatever scissor was set LAST.
		// !!
		// !! Symptom: text that should be clipped to region A ends up clipped
		// !! to region B (the next push), or not clipped at all (pop to none).
		// !! Only manifests when there are DrawText* calls BETWEEN clip pushes
		// !! within one Begin/End block. Current usage in the demo doesn't
		// !! hit this because text always goes inside one clip scope or has
		// !! no mid-stream clip changes.
		// !!
		// !! Proper fix (enable WINFONT_FIX_SCISSOR_BATCHING): auto-flush on
		// !! every scissor change. This is safe but was left disabled to keep
		// !! behavior bit-identical with the existing header-only version.
		// !! When heavy UI scissoring starts misbehaving, flip the define and
		// !! retest -- it's the first thing to try.
		// !!
		// !! A debug-only runtime sniffer in ApplyCurrentClip() logs the first
		// !! time this condition is actually hit, so the bug becomes visible
		// !! instead of silent.
		// !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!
		// =====================================================================

		// Uncomment the line below to auto-flush pending vertices on every
		// scissor state change. This is the correct behavior for UIs with
		// mid-stream clip pushes; it's off by default to preserve the exact
		// ordering of the legacy code path.
		#define WINFONT_FIX_SCISSOR_BATCHING

		// ---- Clip-rect stack (scissor) ---------------------------------------

		void ApplyCurrentClip()
		{
			IFontBackend* activeBackend = GetBackend();
			if (!activeBackend)
				return;

#if defined(WINFONT_FIX_SCISSOR_BATCHING)
			// Correct behavior: flush anything already queued under the PREVIOUS
			// scissor state before swapping to the new one. Guarantees that each
			// DrawText* call renders under the clip active at the moment it was
			// issued.
			Flush();
#else
			// Legacy behavior. If pending vertices exist at a clip change, warn
			// exactly once per run so the bug doesn't stay silent. The warning
			// does NOT repair the draw -- it just makes the problem visible.
			if (!verts.empty())
			{
				static bool s_warnedOnce = false;
				if (!s_warnedOnce)
				{
					s_warnedOnce = true;
					LOG_ERROR("winfont: scissor changed with %zu vertices still "
						"queued. Those vertices will draw under the NEW scissor, "
						"not the old one. This is the known batching bug noted "
						"above ApplyCurrentClip(). Define WINFONT_FIX_SCISSOR_BATCHING "
						"to auto-flush on clip change.",
						verts.size());
				}
			}
#endif

			SendClip(activeBackend, clipStack);
		}

		// The scissor for the top of a clip stack. `sent` remembers it, because an atlas
		// change inside a pass has to set it again.
		void SendClip(IFontBackend* activeBackend, const std::vector<ClipRect>& stack)
		{
			clipSent = !stack.empty();
			if (clipSent)
				sentClip = stack.back();
			ResendClip(activeBackend);
		}

		void ResendClip(IFontBackend* activeBackend)
		{
			if (!clipSent)
			{
				activeBackend->DisableScissor();
				return;
			}

			if (screenW <= 0 || screenH <= 0)
			{
				activeBackend->DisableScissor();
				return;
			}

			const ClipRect& r = sentClip;

			// Convert top-left UI space to y-up framebuffer space for GL-style
			// scissor. Vulkan backends typically want the same convention or
			// invert internally; the backend is responsible for any further
			// adjustment.
			int sx = r.x;
			int sy = screenH - (r.y + r.h);
			int sw = r.w;
			int sh = r.h;

			if (sw < 0) sw = 0;
			if (sh < 0) sh = 0;

			activeBackend->SetScissor(sx, sy, sw, sh);
		}

		void PushClipRectPixels(int x, int y, int w, int h)
		{
			ClipRect next(x, y, w, h);

			if (!clipStack.empty())
				next = IntersectClipRects(clipStack.back(), next);

			clipStack.push_back(next);
			ApplyCurrentClip();
		}

		void PushClipRect(const Rect& r)
		{
			int x = (int)std::floor(r.x + 0.5f);
			int y = (int)std::floor(r.y + 0.5f);
			int w = (int)std::floor(r.w + 0.5f);
			int h = (int)std::floor(r.h + 0.5f);

			PushClipRectPixels(x, y, w, h);
		}

		void PopClipRect()
		{
			if (!clipStack.empty())
				clipStack.pop_back();

			ApplyCurrentClip();
		}

		void ClearClipRects()
		{
			clipStack.clear();
			ApplyCurrentClip();
		}

		// ---- State -----------------------------------------------------------

		int atlasW = 512;
		int atlasH = 512;

		float pixelHeight = 18.0f;
		float drawScale = 1.0f;

		bool yDown = true;
		bool enableKerning = false;
		bool pixelSnap = true;

		int screenW = 0;
		int screenH = 0;
		std::vector<ClipRect> clipStack;

		// ---- Bake quality knobs (set BEFORE InitFromTTF / InitFromFile) ------
		//
		// supersample: bake the atlas at N x the requested pixel height while
		// keeping every layout metric in the requested (logical) size. The
		// glyph quads then sample a larger raster, so text survives being
		// drawn onto a canvas that is later upscaled (1080p scene RT -> 4K
		// window). 1 = bake exactly at the requested size (legacy behavior).
		//
		// oversampleH / oversampleV: stb_truetype pack-API prefiltered
		// oversampling. Greatly improves bilinear-sampled text at subpixel
		// positions and non-integer scales. 2x2 is the stb-recommended sweet
		// spot; values above 3 burn atlas space for little visible gain.
		int supersample = 2;
		int oversampleH = 2;
		int oversampleV = 2;

		// bakeScale: real screen pixels per logical pixel (a monitor at 150%
		// draws a UI canvas at 1.5). The glyphs are rasterised at
		// pixelHeight x bakeScale, any fraction, so they land 1:1 on the
		// screen when the canvas is drawn at that framebuffer scale; every
		// metric stays logical, so no layout changes. 1 = the canvas is the
		// screen. Change it on a baked font with Rebake().
		float bakeScale = 1.0f;

		stbtt_packedchar packed[kCount]{};

		stbtt_fontinfo fontInfo{};
		bool fontInfoValid = false;

		int ascent = 0;
		int descent = 0;
		int lineGap = 0;
		float bakedFontScale = 1.0f;
		float bakedLineAdvance = 18.0f;

		std::vector<uint8_t> ttfBytes;
		std::vector<FontVertex> verts;

		// MVP is stored as the backend-facing Mat4, not aae::math::mat4, so the
		// core never has to include the math header in its interface.
		Mat4 currentMVP{};
		IFontBackend::AtlasId atlas = 0;
		bool initialized = false;

		ClipRect sentClip;
		bool clipSent = false;

		// ---- Characters outside plain ASCII ---------------------------------
		//
		// The main atlas holds 32..126 and is made when the font is baked. Any other
		// character is rasterised the first time it is measured or drawn, from this
		// font or, when it has none, from the fallback fonts (AddFallbackFont), onto
		// extra atlases ("pages"). A page is sent to the backend again when it has
		// gained characters, at most once per flush. No shaping: a character is one
		// picture, so Arabic and Indic scripts are shown unjoined and in memory order.

		struct GlyphPage
		{
			int size = 0;
			std::vector<uint8_t> pixels;
			stbtt_pack_context pack{};
			// Set once packing has begun. A pointer, so that a file which only holds fonts
			// does not need stb_truetype's code to link.
			void (*endPacking)(stbtt_pack_context*) = nullptr;
			bool dirty = false;
			IFontBackend::AtlasId atlas = 0;
			std::vector<FontVertex> verts;
			GlyphPage() = default;
			GlyphPage(const GlyphPage&) = delete;
			GlyphPage& operator=(const GlyphPage&) = delete;
			~GlyphPage() { if (endPacking) endPacking(&pack); }
		};
		static constexpr int kMainAtlas = -2;   // ExtraGlyph::page: drawn from the main atlas
		static constexpr int kNoPicture = -1;   // a space
		static constexpr size_t kMaxPages = 8;  // some thousand CJK characters at 4K sizes
		struct ExtraGlyph
		{
			stbtt_packedchar glyph{};           // metrics in logical pixels, like packed[]
			int  page = kNoPicture;
			bool foreign = false;               // from a fallback font
			bool ignore = false;                // invisible: a joiner, a byte order mark
		};
		mutable std::unordered_map<int, ExtraGlyph> extras;
		mutable std::vector<std::unique_ptr<GlyphPage>> pages;

		// The character at p; moves p past it. A byte that is not UTF-8 gives U+FFFD.
		static int NextCodepoint(const unsigned char*& p)
		{
			const unsigned c = *p++;
			if (c < 0x80)
				return (int)c;
			const int more = (c >= 0xC2 && c <= 0xDF) ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c >= 0xF0 && c <= 0xF4) ? 3 : 0;
			if (!more)
				return 0xFFFD;
			unsigned value = c & (0x3Fu >> more);
			for (int i = 0; i < more; ++i)
			{
				if ((p[i] & 0xC0) != 0x80)   // also stops at the end of the string
					return 0xFFFD;
				value = (value << 6) | (p[i] & 0x3Fu);
			}
			if ((more == 2 && value < 0x800) || (more == 3 && value < 0x10000) || value > 0x10FFFF ||
				(value >= 0xD800 && value <= 0xDFFF))
				return 0xFFFD;
			p += more;
			return (int)value;
		}

		static bool IsInvisible(int c)
		{
			return c < kFirst || (c >= 127 && c < 160) || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) ||
				(c >= 0x2060 && c <= 0x2064) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF;
		}

		// The glyph of a character that is not on the main atlas; nullptr: draw nothing.
		const ExtraGlyph* FindExtra(int codepoint) const
		{
			const auto known = extras.find(codepoint);
			if (known != extras.end())
				return known->second.ignore ? nullptr : &known->second;
			ExtraGlyph& entry = extras[codepoint];
			if (IsInvisible(codepoint))
			{
				entry.ignore = true;
				return nullptr;
			}
			if (!MakeGlyph(codepoint, entry) && !MakeGlyph(0xFFFD, entry))
			{
				entry = ExtraGlyph{};
				entry.glyph = packed['?' - kFirst];
				entry.page = kMainAtlas;
			}
			return &entry;
		}

		bool MakeGlyph(int codepoint, ExtraGlyph& out) const;   // below, after the fallback list

		// ---- Destroy ---------------------------------------------------------

		void Destroy()
		{
			IFontBackend* activeBackend = GetBackend();
			if (activeBackend && atlas)
				activeBackend->DestroyAtlas(atlas);
			atlas = 0;
			for (auto& page : pages)
				if (activeBackend && page->atlas)
					activeBackend->DestroyAtlas(page->atlas);
			pages.clear();
			extras.clear();

			verts.clear();
			ttfBytes.clear();

			fontInfo = stbtt_fontinfo{};
			fontInfoValid = false;

			ascent = 0;
			descent = 0;
			lineGap = 0;
			bakedFontScale = 1.0f;
			bakedLineAdvance = pixelHeight;

			// Clear the local backend pointer so the next call to GetBackend()
			// resolves to the CURRENT default backend, not whatever was bound
			// before. Without this, a font that was bound to a backend which
			// has since been destroyed would still cache the dangling pointer
			// here and crash on the next access.
			backend = nullptr;

			initialized = false;
		}

		// ---- Metrics ---------------------------------------------------------

		// Snaps to a real screen pixel: 1 / bakeScale of a logical one.
		float SnapCoord(float v, bool enable) const
		{
			const float s = EffectiveBakeScale();
			return enable ? floorf(v * s + 0.5f) / s : v;
		}

		// bakeScale kept to a usable range; not a number or <= 0 counts as 1.
		float EffectiveBakeScale() const
		{
			if (!(bakeScale > 0.0f))
				return 1.0f;
			return bakeScale < 0.25f ? 0.25f : (bakeScale > 8.0f ? 8.0f : bakeScale);
		}

		float GetLineAdvance(float scale) const
		{
			return bakedLineAdvance * scale;
		}

		float GetBaselineOffset(float scale) const
		{
			return (float)ascent * bakedFontScale * scale;
		}

		float GetKerningAdvance(int prevCodepoint, int codepoint, float scale) const
		{
			if (!enableKerning || !fontInfoValid)
				return 0.0f;

			if (prevCodepoint <= 0 || codepoint <= 0)
				return 0.0f;

			int kern = stbtt_GetCodepointKernAdvance(
				const_cast<stbtt_fontinfo*>(&fontInfo),
				prevCodepoint,
				codepoint
			);

			return (float)kern * bakedFontScale * scale;
		}

		// ---- Init ------------------------------------------------------------

		bool InitFromTTF(const uint8_t* ttfData, size_t ttfSize, float sizePixels,
			int inAtlasW = 512, int inAtlasH = 512)
		{
			// Re-initialising a font keeps the backend the caller bound to it with
			// SetBackend(); Destroy() on its own still clears that pointer.
			IFontBackend* const boundBackend = backend;
			Destroy();
			backend = boundBackend;

			IFontBackend* activeBackend = GetBackend();
			if (!activeBackend)
			{
				LOG_ERROR("winfont: no font backend is bound to this font and none is installed "
					"as the default; call SetBackend() or winfont::UseGL() / UseVK() first");
				return false;
			}

			if (!ttfData || ttfSize == 0)
				return false;

			atlasW = inAtlasW;
			atlasH = inAtlasH;
			pixelHeight = sizePixels;
			drawScale = 1.0f;

			ttfBytes.assign(ttfData, ttfData + ttfSize);

			// stb_truetype reads the signature without a length check (4 bytes; 16 for a
			// font collection's header) and returns -1 when the data is not a font; that
			// -1 must not reach stbtt_InitFont, which would read before the buffer.
			constexpr size_t kMinFontBytes = 16;
			const int fontOffset = ttfBytes.size() >= kMinFontBytes
				? stbtt_GetFontOffsetForIndex(ttfBytes.data(), 0) : -1;
			if (fontOffset < 0)
			{
				LOG_ERROR("winfont: the data is not a TrueType/OpenType font (no font signature, or fewer than %d bytes)",
					(int)kMinFontBytes);
				Destroy();
				backend = boundBackend;   // a rejected font keeps the bound backend, like the other failures
				return false;
			}
			if (!stbtt_InitFont(&fontInfo, ttfBytes.data(), fontOffset))
			{
				Destroy();
				backend = boundBackend;   // a failed bake keeps the bound backend, like the opening one
				return false;
			}
			fontInfoValid = true;

			// Layout metrics stay in LOGICAL pixels (the size the caller asked
			// for). Only the atlas raster is scaled up by supersample below.
			stbtt_GetFontVMetrics(&fontInfo, &ascent, &descent, &lineGap);
			bakedFontScale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
			bakedLineAdvance = (float)(ascent - descent + lineGap) * bakedFontScale;

			const int ss = (supersample < 1) ? 1 : supersample;
			const int osH = (oversampleH < 1) ? 1 : oversampleH;
			const int osV = (oversampleV < 1) ? 1 : oversampleV;
			const float bakeFactor = (float)ss * EffectiveBakeScale();
			const float bakePixelHeight = sizePixels * bakeFactor;

			// Pack-API bake with prefiltered oversampling. Replaces the legacy
			// stbtt_BakeFontBitmap path, which rasterized each glyph exactly
			// once at integer positions with no oversampling -- the main
			// source of jagged text once the canvas gets upscaled.
			//
			// Supersampled + oversampled glyphs may not fit the requested
			// atlas, so grow (double the smaller dimension) and retry, capped
			// at 4096 x 4096, before giving up.
			std::vector<uint8_t> bitmap;
			bool packOk = false;
			int tryW = atlasW;
			int tryH = atlasH;

			for (;;)
			{
				bitmap.assign((size_t)tryW * (size_t)tryH, 0);

				stbtt_pack_context packCtx;
				if (!stbtt_PackBegin(&packCtx, bitmap.data(), tryW, tryH, 0, 1, nullptr))
					break;

				stbtt_PackSetOversampling(&packCtx, (unsigned)osH, (unsigned)osV);

				const int fit = stbtt_PackFontRange(
					&packCtx,
					ttfBytes.data(),
					0,
					bakePixelHeight,
					kFirst,
					kCount,
					packed
				);

				stbtt_PackEnd(&packCtx);

				if (fit)
				{
					packOk = true;
					atlasW = tryW;
					atlasH = tryH;
					break;
				}

				if (tryW >= 4096 && tryH >= 4096)
					break;

				if (tryW <= tryH)
					tryW *= 2;
				else
					tryH *= 2;
			}

			if (!packOk)
			{
				LOG_ERROR("winfont: atlas pack failed at %.1fpx "
					"(supersample %d, oversample %dx%d) even at 4096x4096",
					bakePixelHeight, ss, osH, osV);
				Destroy();
				backend = boundBackend;
				return false;
			}

			// Normalize packed metrics from bake-pixel space back to
			// logical-pixel space so the draw / measure code consumes them
			// unchanged. UV fields (x0..y1, atlas texels) stay as packed.
			if (bakeFactor != 1.0f)
			{
				const float inv = 1.0f / bakeFactor;
				for (int i = 0; i < kCount; ++i)
				{
					packed[i].xoff     *= inv;
					packed[i].yoff     *= inv;
					packed[i].xoff2    *= inv;
					packed[i].yoff2    *= inv;
					packed[i].xadvance *= inv;
				}
			}

			atlas = activeBackend->CreateAtlas(bitmap.data(), atlasW, atlasH);
			if (!atlas)
			{
				Destroy();
				backend = boundBackend;
				return false;
			}

			initialized = true;
			return true;
		}

		// Bakes the font again from the bytes it was loaded from, at the same
		// logical size, with the quality knobs as they are now. The handle, the
		// bound backend, the draw scale and the clip stack are kept. Call it
		// between frames. On failure the font is left uninitialised.
		bool Rebake()
		{
			if (!initialized || ttfBytes.empty())
				return false;
			const std::vector<uint8_t> bytes = ttfBytes;
			const float keepScale = drawScale;
			const bool ok = InitFromTTF(bytes.data(), bytes.size(), pixelHeight);
			drawScale = keepScale;
			return ok;
		}

		bool InitFromFile(float sizePixels, const char* ttfPath,
			int inAtlasW = 512, int inAtlasH = 512)
		{
#ifdef _WIN32
			const char* defaultPath = "C:/Windows/Fonts/arial.ttf";
#else
			const char* defaultPath = nullptr;
#endif
			const char* path = (ttfPath && ttfPath[0]) ? ttfPath : defaultPath;
			if (!path)
				return false;

			std::vector<uint8_t> bytes;
			if (!ReadFileBytes(path, bytes))
				return false;

			return InitFromTTF(bytes.data(), bytes.size(), sizePixels, inAtlasW, inAtlasH);
		}

		// ---- Frame lifecycle -------------------------------------------------

		// Overload that takes the backend-facing Mat4 directly. Prefer this in
		// new code.
		void Begin(const Mat4& mvp)
		{
			IFontBackend* activeBackend = GetBackend();
			if (!initialized || !activeBackend)
				return;

			currentMVP = mvp;
			verts.clear();
			for (auto& page : pages)
				page->verts.clear();

			activeBackend->BeginPass(currentMVP, atlas);
			ApplyCurrentClip();
		}

		// Legacy overload for callers passing aae::math::mat4 (the old API).
		// The math type is expected to have a .m[16] column-major float array,
		// matching the original winfont_gl4 contract.
		void Begin(const aae::math::mat4& mvp)
		{
			Mat4 m;
			std::memcpy(m.m, mvp.m, sizeof(m.m));
			Begin(m);
		}

		void End()
		{
			IFontBackend* activeBackend = GetBackend();
			if (!initialized || !activeBackend)
				return;

			Flush();
			activeBackend->EndPass();

			if (clipStack.empty())
				activeBackend->DisableScissor();
		}

		void Flush()
		{
			IFontBackend* activeBackend = GetBackend();
			if (!initialized || !activeBackend)
				return;

			if (!verts.empty())
				activeBackend->DrawGeometry(verts.data(), verts.size());
			verts.clear();

			// Then the characters that live on other atlases, one pass each.
			bool switched = false;
			for (auto& entry : pages)
			{
				GlyphPage& page = *entry;
				if (page.verts.empty())
					continue;
				if (page.dirty)
				{
					page.dirty = false;
					if (page.atlas)
						activeBackend->DestroyAtlas(page.atlas);
					page.atlas = activeBackend->CreateAtlas(page.pixels.data(), page.size, page.size);
				}
				if (page.atlas)
				{
					activeBackend->EndPass();
					activeBackend->BeginPass(currentMVP, page.atlas);
					ResendClip(activeBackend);
					activeBackend->DrawGeometry(page.verts.data(), page.verts.size());
					switched = true;
				}
				page.verts.clear();
			}
			if (switched)
			{
				activeBackend->EndPass();
				activeBackend->BeginPass(currentMVP, atlas);
				ResendClip(activeBackend);
			}
		}

		// ---- Geometry building ----------------------------------------------

		void DrawGlyphQuad(
			float x0, float y0,
			float x1, float y1,
			float u0, float v0,
			float u1, float v1,
			Vec4 color)
		{
			if (pixelSnap)
			{
				// Snap the HORIZONTAL origin only; preserve the extent.
				// Independently snapping both corners can stretch or compress
				// each glyph by up to a pixel, which scales the UV region onto
				// a slightly wrong destination rectangle. Bilinear filtering
				// then pulls the atlas's fringe into adjacent pixels -- you
				// see flat glyph tops and the occasional missing bottom row.
				//
				// The VERTICAL position is deliberately NOT snapped here.
				// Each glyph's y0 = baseline + its own top bearing, and
				// bearings differ by a fraction of a pixel between letters.
				// Snapping y0 per glyph rounds neighbours to different rows
				// whenever their bearings straddle a .5 boundary, so a word's
				// x-height tops jitter up and down by a pixel. Instead the
				// caller snaps the shared BASELINE once (see DrawTextScaled),
				// which keeps every glyph on one crisp line while leaving the
				// small per-glyph top offsets uniform. At scale 1.0 the baked
				// bearings are already integral, so text stays pixel-crisp.
				const float dx = x1 - x0;
				x0 = SnapCoord(x0, true);
				x1 = x0 + dx;
			}

			FontVertex a{ x0, y0, u0, v0, color.r, color.g, color.b, color.a };
			FontVertex b{ x1, y0, u1, v0, color.r, color.g, color.b, color.a };
			FontVertex c{ x1, y1, u1, v1, color.r, color.g, color.b, color.a };
			FontVertex d{ x0, y1, u0, v1, color.r, color.g, color.b, color.a };

			verts.push_back(a);
			verts.push_back(b);
			verts.push_back(c);

			verts.push_back(c);
			verts.push_back(d);
			verts.push_back(a);
		}

		void DrawTextScaled(float x, float y, Vec4 color, float scale, const char* s)
		{
			if (!initialized || !s || scale <= 0.0f)
				return;

			float cx = x;
			float cy = y + GetBaselineOffset(scale);
			// Snap the BASELINE to a pixel once, so every glyph on this line
			// sits on the same integer row (see DrawGlyphQuad for why the
			// per-glyph vertical snap was removed). Re-snapped after each
			// newline so multi-line runs don't accumulate sub-pixel drift.
			if (pixelSnap)
				cy = SnapCoord(cy, true);
			int prevCodepoint = 0;

			for (const unsigned char* p = (const unsigned char*)s; *p;)
			{
				const int codepoint = NextCodepoint(p);

				if (codepoint == '\n')
				{
					cx = x;
					cy += (yDown ? GetLineAdvance(scale) : -GetLineAdvance(scale));
					if (pixelSnap)
						cy = SnapCoord(cy, true);
					prevCodepoint = 0;
					continue;
				}

				const ExtraGlyph* extra = nullptr;
				if (codepoint < kFirst || codepoint >= (kFirst + kCount))
				{
					extra = FindExtra(codepoint);
					if (!extra)
					{
						prevCodepoint = 0;
						continue;
					}
					if (extra->foreign)
						prevCodepoint = 0;   // no kerning between two fonts
				}

				cx += GetKerningAdvance(prevCodepoint, codepoint, scale);

				const stbtt_packedchar& bc = extra ? extra->glyph : packed[codepoint - kFirst];

				// With the pack API the quad extent comes from xoff2/yoff2
				// (logical pixels), NOT from the atlas rect size: oversampled
				// and supersampled glyphs occupy a LARGER atlas region than
				// the on-screen quad. Deriving width from (x1 - x0) here
				// would draw giant glyphs -- the shrink is the entire point.
				float x0 = cx + bc.xoff  * scale;
				float y0 = cy + bc.yoff  * scale;
				float x1 = cx + bc.xoff2 * scale;
				float y1 = cy + bc.yoff2 * scale;

				if (extra && extra->page >= 0)
				{
					// Its picture is on another atlas: queue it there.
					GlyphPage& page = *pages[(size_t)extra->page];
					const float inv = 1.0f / (float)page.size;
					verts.swap(page.verts);
					DrawGlyphQuad(x0, y0, x1, y1, bc.x0 * inv, bc.y0 * inv, bc.x1 * inv, bc.y1 * inv, color);
					verts.swap(page.verts);
				}
				else if (!extra || extra->page == kMainAtlas)
				{
					float u0 = (float)bc.x0 / (float)atlasW;
					float v0 = (float)bc.y0 / (float)atlasH;
					float u1 = (float)bc.x1 / (float)atlasW;
					float v1 = (float)bc.y1 / (float)atlasH;

					DrawGlyphQuad(x0, y0, x1, y1, u0, v0, u1, v1, color);
				}

				cx += bc.xadvance * scale;
				prevCodepoint = extra && extra->foreign ? 0 : codepoint;
			}
		}

		void DrawText(float x, float y, Vec4 color, const char* s)
		{
			DrawTextScaled(x, y, color, drawScale, s);
		}

		void DrawTextVPrintfScaled(float x, float y, Vec4 color, float scale, const char* fmt, va_list va)
		{
			if (!fmt)
				return;

			char buf[4096];
			buf[0] = 0;

#if defined(_MSC_VER)
			_vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, va);
#else
			vsnprintf(buf, sizeof(buf), fmt, va);
#endif

			DrawTextScaled(x, y, color, scale, buf);
		}

		void DrawTextVPrintf(float x, float y, Vec4 color, const char* fmt, va_list va)
		{
			DrawTextVPrintfScaled(x, y, color, drawScale, fmt, va);
		}

		// ---- Measurement -----------------------------------------------------

		float MeasureTextWidthScaled(const char* s, float scale) const
		{
			if (!initialized || !s || scale <= 0.0f)
				return 0.0f;

			float cx = 0.0f;
			float maxWidth = 0.0f;
			int prevCodepoint = 0;

			for (const unsigned char* p = (const unsigned char*)s; *p;)
			{
				const int codepoint = NextCodepoint(p);

				if (codepoint == '\n')
				{
					if (cx > maxWidth)
						maxWidth = cx;
					cx = 0.0f;
					prevCodepoint = 0;
					continue;
				}

				const ExtraGlyph* extra = nullptr;
				if (codepoint < kFirst || codepoint >= (kFirst + kCount))
				{
					extra = FindExtra(codepoint);
					if (!extra)
					{
						prevCodepoint = 0;
						continue;
					}
					if (extra->foreign)
					{
						cx += extra->glyph.xadvance * scale;
						prevCodepoint = 0;
						continue;
					}
				}

				cx += GetKerningAdvance(prevCodepoint, codepoint, scale);
				cx += (extra ? extra->glyph : packed[codepoint - kFirst]).xadvance * scale;
				prevCodepoint = codepoint;
			}

			if (cx > maxWidth)
				maxWidth = cx;

			return maxWidth;
		}

		float MeasureTextWidth(const char* s) const
		{
			return MeasureTextWidthScaled(s, drawScale);
		}

		float MeasureWrappedHeightScaled(const char* s, float wrapWidth, float scale) const
		{
			if (!initialized || !s || scale <= 0.0f)
				return 0.0f;

			float lineAdvance = GetLineAdvance(scale);

			if (wrapWidth <= 0.0f)
				return MeasureTextHeightScaled(s, scale);

			float currentLineWidth = 0.0f;
			float totalHeight = lineAdvance;
			const float spaceWidth = MeasureTextWidthScaled(" ", scale);

			const char* p = s;

			while (*p)
			{
				if (*p == '\n')
				{
					currentLineWidth = 0.0f;
					totalHeight += lineAdvance;
					++p;
					continue;
				}

				if (*p == ' ')
				{
					if (currentLineWidth > 0.0f)
						currentLineWidth += spaceWidth;
					++p;
					continue;
				}

				const char* wordStart = p;
				while (*p && *p != ' ' && *p != '\n')
					++p;

				std::string word(wordStart, (size_t)(p - wordStart));
				float wordWidth = MeasureTextWidthScaled(word.c_str(), scale);

				if (currentLineWidth > 0.0f && (currentLineWidth + wordWidth) > wrapWidth)
				{
					totalHeight += lineAdvance;
					currentLineWidth = wordWidth;
				}
				else
				{
					currentLineWidth += wordWidth;
				}
			}

			return totalHeight;
		}

		// ---- Aligned / wrapped / shadow / outline ---------------------------

		void DrawAlignedScaled(float x, float y, float scale, Vec4 color, Align align, const char* s)
		{
			if (!s)
				return;

			float w = MeasureTextWidthScaled(s, scale);
			float drawX = x;

			if (align == ALIGN_CENTER)
				drawX = x - (w * 0.5f);
			else if (align == ALIGN_RIGHT)
				drawX = x - w;

			DrawTextScaled(drawX, y, color, scale, s);
		}

		void DrawWrappedScaled(float x, float y, float wrapWidth, float scale, Vec4 color, const char* s)
		{
			if (!initialized || !s || scale <= 0.0f)
				return;

			if (wrapWidth <= 0.0f)
			{
				DrawTextScaled(x, y, color, scale, s);
				return;
			}

			float lineAdvance = GetLineAdvance(scale);
			float cx = x;
			float cy = y;
			const float spaceWidth = MeasureTextWidthScaled(" ", scale);

			const char* p = s;
			bool lineHasText = false;

			while (*p)
			{
				if (*p == '\n')
				{
					cx = x;
					cy += (yDown ? lineAdvance : -lineAdvance);
					lineHasText = false;
					++p;
					continue;
				}

				if (*p == ' ')
				{
					if (lineHasText)
						cx += spaceWidth;
					++p;
					continue;
				}

				const char* wordStart = p;
				while (*p && *p != ' ' && *p != '\n')
					++p;

				std::string word(wordStart, (size_t)(p - wordStart));
				float wordWidth = MeasureTextWidthScaled(word.c_str(), scale);

				if (lineHasText && ((cx - x) + wordWidth) > wrapWidth)
				{
					cx = x;
					cy += (yDown ? lineAdvance : -lineAdvance);
					lineHasText = false;
				}

				DrawTextScaled(cx, cy, color, scale, word.c_str());
				cx += wordWidth;
				lineHasText = true;

				if (*p == ' ')
				{
					cx += spaceWidth;
					++p;
				}
			}
		}

		// An outline or shadow is queued and its text comes next. Characters from other
		// atlases are drawn after those of the main one, so without this the outline of
		// an accented letter would cover the letters beside it. Plain text needs nothing.
		void FinishUnderlay()
		{
			for (const auto& page : pages)
				if (!page->verts.empty())
				{
					Flush();
					return;
				}
		}

		void DrawShadowScaled(float x, float y, float scale, Vec4 color, Vec4 shadowColor, float shadowDx, float shadowDy, const char* s)
		{
			DrawTextScaled(x + shadowDx, y + shadowDy, shadowColor, scale, s);
			FinishUnderlay();
			DrawTextScaled(x, y, color, scale, s);
		}

		void DrawOutlineScaled(float x, float y, float scale, Vec4 color, Vec4 outlineColor, float thickness, const char* s)
		{
			DrawTextScaled(x - thickness, y, outlineColor, scale, s);
			DrawTextScaled(x + thickness, y, outlineColor, scale, s);
			DrawTextScaled(x, y - thickness, outlineColor, scale, s);
			DrawTextScaled(x, y + thickness, outlineColor, scale, s);

			DrawTextScaled(x - thickness, y - thickness, outlineColor, scale, s);
			DrawTextScaled(x + thickness, y - thickness, outlineColor, scale, s);
			DrawTextScaled(x - thickness, y + thickness, outlineColor, scale, s);
			DrawTextScaled(x + thickness, y + thickness, outlineColor, scale, s);
			FinishUnderlay();

			DrawTextScaled(x, y, color, scale, s);
		}
	};

	// ---- Fallback fonts -------------------------------------------------------
	// Asked in order for a character the font itself does not have. A file is read
	// when a character first needs it. Add them once at start-up, before text is drawn.
	struct FallbackFont
	{
		std::string path;
		bool tried = false, usable = false;
		std::vector<uint8_t> bytes;
		stbtt_fontinfo info{};

		bool Load()
		{
			if (tried)
				return usable;
			tried = true;
			const int offset = ReadFileBytes(path.c_str(), bytes) && bytes.size() >= 16
				? stbtt_GetFontOffsetForIndex(bytes.data(), 0) : -1;
			usable = offset >= 0 && stbtt_InitFont(&info, bytes.data(), offset) != 0;
			if (usable)
				LOG_INFO("winfont: fallback font %s", path.c_str());
			else
			{
				LOG_ERROR("winfont: fallback font %s cannot be used", path.c_str());
				bytes.clear();
			}
			return usable;
		}
	};

	inline std::vector<std::unique_ptr<FallbackFont>>& FallbackFonts()
	{
		static std::vector<std::unique_ptr<FallbackFont>> fonts;
		return fonts;
	}

	// False when the file does not exist or is already in the list.
	inline bool AddFallbackFont(const char* path)
	{
		if (!path || !path[0] || !std::ifstream(path, std::ios::binary))
			return false;
		for (const auto& font : FallbackFonts())
			if (font->path == path)
				return false;
		FallbackFonts().push_back(std::make_unique<FallbackFont>());
		FallbackFonts().back()->path = path;
		return true;
	}

	// The fonts a Windows or Linux system usually has for Western, Japanese, Chinese,
	// Korean, Thai and symbol characters. Returns how many were found. Japanese comes before
	// Chinese, which decides the look of characters both use; add another font first to
	// change that.
	inline int AddSystemFallbackFonts()
	{
		static const char* const paths[] = {
#ifdef _WIN32
			"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/msgothic.ttc",
			"C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simsun.ttc", "C:/Windows/Fonts/malgun.ttf",
			"C:/Windows/Fonts/LeelawUI.ttf", "C:/Windows/Fonts/seguisym.ttf",
#else
			"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
			"/usr/share/fonts/TTF/DejaVuSans.ttf", "/run/host/fonts/truetype/dejavu/DejaVuSans.ttf",
			"/run/host/fonts/TTF/DejaVuSans.ttf",
			"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
			"/run/host/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/run/host/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf", "/usr/share/fonts/noto/NotoSansSymbols2-Regular.ttf",
			"/run/host/fonts/noto/NotoSansSymbols2-Regular.ttf",
#endif
		};
		int found = 0;
		for (const char* path : paths)
			found += AddFallbackFont(path) ? 1 : 0;
		return found;
	}

	// Rasterises one character onto a page. False when no font has it or no page has room.
	inline bool Font::MakeGlyph(int codepoint, ExtraGlyph& out) const
	{
		if (!fontInfoValid)
			return false;
		const float factor = (float)((supersample < 1) ? 1 : supersample) * EffectiveBakeScale();
		const stbtt_fontinfo* info = &fontInfo;
		const uint8_t* data = ttfBytes.data();
		float size = pixelHeight * factor;
		float logical = bakedFontScale;
		int glyph = stbtt_FindGlyphIndex(info, codepoint);
		out = ExtraGlyph{};
		if (!glyph)
		{
			for (auto& font : FallbackFonts())
			{
				if (!font->Load())
					continue;
				glyph = stbtt_FindGlyphIndex(&font->info, codepoint);
				if (!glyph)
					continue;
				// The same em size as this font, so the two look equally large.
				const float em = bakedFontScale / stbtt_ScaleForMappingEmToPixels(&fontInfo, 1.0f);
				info = &font->info;
				data = font->bytes.data();
				size = STBTT_POINT_SIZE(em * factor);
				logical = stbtt_ScaleForMappingEmToPixels(info, em);
				out.foreign = true;
				break;
			}
			if (!glyph)
				return false;
		}
		if (stbtt_IsGlyphEmpty(info, glyph))
		{
			int advance = 0, bearing = 0;
			stbtt_GetGlyphHMetrics(info, glyph, &advance, &bearing);
			out.glyph.xadvance = (float)advance * logical;
			return true;
		}

		// Large character sets are dense at any size: less prefilter, half the room.
		const int limit = codepoint >= 0x2E80 ? 2 : 8;
		const unsigned osH = (unsigned)ClampInt(oversampleH, 1, limit), osV = (unsigned)ClampInt(oversampleV, 1, limit);
		for (int attempt = 0; attempt < 2; ++attempt)
		{
			if (attempt == 1 || pages.empty())
			{
				if (pages.size() >= kMaxPages)
					return false;
				auto page = std::make_unique<GlyphPage>();
				page->size = pages.empty() ? 512 : pages.size() == 1 ? 1024 : 2048;
				page->pixels.assign((size_t)page->size * (size_t)page->size, 0);
				if (!stbtt_PackBegin(&page->pack, page->pixels.data(), page->size, page->size, 0, 1, nullptr))
					return false;
				page->endPacking = [](stbtt_pack_context* context) { stbtt_PackEnd(context); };
				pages.push_back(std::move(page));
			}
			GlyphPage& page = *pages.back();
			stbtt_PackSetOversampling(&page.pack, osH, osV);
			if (!stbtt_PackFontRange(&page.pack, data, 0, size, codepoint, 1, &out.glyph))
				continue;
			const float inv = 1.0f / factor;
			out.glyph.xoff *= inv;
			out.glyph.yoff *= inv;
			out.glyph.xoff2 *= inv;
			out.glyph.yoff2 *= inv;
			out.glyph.xadvance *= inv;
			out.page = (int)pages.size() - 1;
			page.dirty = true;
			return true;
		}
		return false;
	}

	// Process-wide default backend. Ownership lives here. Set once at startup
	// via winfont::UseGL() / winfont::UseVK(...). Cleared by Shutdown().
	inline std::unique_ptr<IFontBackend>& DefaultBackendSlot()
	{
		static std::unique_ptr<IFontBackend> slot;
		return slot;
	}

	inline IFontBackend* GetDefaultBackend()
	{
		return DefaultBackendSlot().get();
	}

	inline void SetDefaultBackend(IFontBackend* backend)
	{
		DefaultBackendSlot().reset(backend);   // takes ownership
	}

	inline void Shutdown()
	{
		DefaultBackendSlot().reset();
	}

	inline Font g_font;
} // namespace winfont

// -----------------------------------------------------------------------------
// C-style Font_* wrappers around the default font (winfont::g_font) and the
// multi-font FontHandle API. These are renderer-agnostic; they route every
// GPU-touching call through the Font's injected IFontBackend.
// -----------------------------------------------------------------------------

using FontHandle = winfont::Font*;

static inline FontHandle Font_GetDefaultHandle()
{
	// No manual SetBackend here -- Font::GetBackend() resolves to
	// winfont::GetDefaultBackend() on the fly when the local pointer is null.
	// This means changing the default backend (UseGL / UseVK) auto-routes any
	// existing Font handle through the new one without re-binding.
	return &winfont::g_font;
}

static inline FontHandle Font_Create()
{
	// Same as Font_GetDefaultHandle: no manual SetBackend. The new Font's
	// backend pointer stays null and GetBackend() falls back to the current
	// default each time.
	return new winfont::Font();
}

static inline void Font_Destroy(FontHandle font)
{
	if (!font)
		return;

	if (font == &winfont::g_font)
	{
		font->Destroy();
		return;
	}

	font->Destroy();
	delete font;
}

static inline void Font_SetBackend(FontHandle font, winfont::IFontBackend* backend)
{
	if (!font)
		font = &winfont::g_font;
	font->SetBackend(backend);
}

static inline winfont::IFontBackend* Font_GetBackend(FontHandle font)
{
	if (!font)
		font = &winfont::g_font;
	return font->GetBackend();
}

// ---- Single-font API (default g_font) ---------------------------------------

static inline int Font_Init(int sizePixels, const char* ttfPath = nullptr)
{
	return winfont::g_font.InitFromFile((float)sizePixels, ttfPath, 512, 512) ? 1 : 0;
}

static inline int Font_InitEx(int sizePixels, const char* ttfPath, int atlasW, int atlasH)
{
	return winfont::g_font.InitFromFile((float)sizePixels, ttfPath, atlasW, atlasH) ? 1 : 0;
}

static inline void KillFont()
{
	winfont::g_font.Destroy();
}

static inline void Font_SetYDown(bool yDown) { winfont::g_font.yDown = yDown; }
static inline void Font_SetScale(float scale) { if (scale > 0.0f) winfont::g_font.drawScale = scale; }
static inline float Font_GetScale() { return winfont::g_font.drawScale; }
static inline void Font_EnableKerning(bool enable) { winfont::g_font.enableKerning = enable; }
static inline bool Font_IsKerningEnabled() { return winfont::g_font.enableKerning; }
static inline void Font_SetPixelSnap(bool enable) { winfont::g_font.pixelSnap = enable; }
static inline bool Font_GetPixelSnap() { return winfont::g_font.pixelSnap; }

static inline float Font_GetLineAdvance()
{
	return winfont::g_font.GetLineAdvance(winfont::g_font.drawScale);
}

static inline float Font_GetLineAdvanceScaled(float scale)
{
	return winfont::g_font.GetLineAdvance(scale);
}

static inline float Font_MeasureTextWidth(const char* text)
{
	return winfont::g_font.MeasureTextWidth(text);
}

static inline float Font_MeasureTextWidthScaled(const char* text, float scale)
{
	return winfont::g_font.MeasureTextWidthScaled(text, scale);
}

static inline float Font_MeasureWrappedHeight(const char* text, float wrapWidth)
{
	return winfont::g_font.MeasureWrappedHeightScaled(text, wrapWidth, winfont::g_font.drawScale);
}

static inline float Font_MeasureWrappedHeightScaled(const char* text, float wrapWidth, float scale)
{
	return winfont::g_font.MeasureWrappedHeightScaled(text, wrapWidth, scale);
}

static inline void StartTextMode(const aae::math::mat4& mvp) { winfont::g_font.Begin(mvp); }
static inline void EndTextMode() { winfont::g_font.End(); }

static inline void Font_Print(int x, int y, Vec4 color, const char* fmt, ...)
{
	va_list va; va_start(va, fmt);
	winfont::g_font.DrawTextVPrintf((float)x, (float)y, color, fmt, va);
	va_end(va);
}

static inline void Font_Print(int x, int y, const char* fmt, ...)
{
	Vec4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
	va_list va; va_start(va, fmt);
	winfont::g_font.DrawTextVPrintf((float)x, (float)y, white, fmt, va);
	va_end(va);
}

static inline void Font_PrintScaled(int x, int y, float scale, Vec4 color, const char* fmt, ...)
{
	va_list va; va_start(va, fmt);
	winfont::g_font.DrawTextVPrintfScaled((float)x, (float)y, color, scale, fmt, va);
	va_end(va);
}

static inline void Font_PrintScaled(int x, int y, float scale, const char* fmt, ...)
{
	Vec4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
	va_list va; va_start(va, fmt);
	winfont::g_font.DrawTextVPrintfScaled((float)x, (float)y, white, scale, fmt, va);
	va_end(va);
}

#define WINFONT_VSNPRINTF_BUF(buf_, fmt_)                             \
    char buf_[4096];                                                   \
    do {                                                               \
        va_list _va;                                                   \
        va_start(_va, fmt_);                                           \
        _vsnprintf_or_snprintf(buf_, sizeof(buf_), fmt_, _va);         \
        va_end(_va);                                                   \
    } while(0)

// Small shim so the va_list formatting used below doesn't have to repeat
// ifdefs. Inlined and should be trivially optimized away.
static inline void _vsnprintf_or_snprintf(char* buf, size_t cap, const char* fmt, va_list va)
{
#if defined(_MSC_VER)
	_vsnprintf_s(buf, cap, _TRUNCATE, fmt, va);
#else
	vsnprintf(buf, cap, fmt, va);
#endif
}

static inline void Font_PrintCentered(int x, int y, Vec4 color, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawAlignedScaled((float)x, (float)y, winfont::g_font.drawScale, color, winfont::Font::ALIGN_CENTER, buf);
}

static inline void Font_PrintRight(int x, int y, Vec4 color, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawAlignedScaled((float)x, (float)y, winfont::g_font.drawScale, color, winfont::Font::ALIGN_RIGHT, buf);
}

static inline void Font_PrintWrapped(int x, int y, float wrapWidth, Vec4 color, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawWrappedScaled((float)x, (float)y, wrapWidth, winfont::g_font.drawScale, color, buf);
}

static inline void Font_PrintWrappedScaled(int x, int y, float wrapWidth, float scale, Vec4 color, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawWrappedScaled((float)x, (float)y, wrapWidth, scale, color, buf);
}

static inline void Font_PrintShadow(int x, int y, Vec4 color, Vec4 shadowColor, float dx, float dy, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawShadowScaled((float)x, (float)y, winfont::g_font.drawScale, color, shadowColor, dx, dy, buf);
}

static inline void Font_PrintShadowScaled(int x, int y, float scale, Vec4 color, Vec4 shadowColor, float dx, float dy, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawShadowScaled((float)x, (float)y, scale, color, shadowColor, dx, dy, buf);
}

static inline void Font_PrintOutline(int x, int y, Vec4 color, Vec4 outlineColor, float thickness, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawOutlineScaled((float)x, (float)y, winfont::g_font.drawScale, color, outlineColor, thickness, buf);
}

static inline void Font_PrintOutlineScaled(int x, int y, float scale, Vec4 color, Vec4 outlineColor, float thickness, const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::g_font.DrawOutlineScaled((float)x, (float)y, scale, color, outlineColor, thickness, buf);
}

static inline void Font_SetScreenSize(int w, int h) { winfont::g_font.SetScreenSize(w, h); }
static inline void Font_PushClipRect(int x, int y, int w, int h) { winfont::g_font.PushClipRectPixels(x, y, w, h); }
static inline void Font_PopClipRect() { winfont::g_font.PopClipRect(); }
static inline void Font_ClearClipRects() { winfont::g_font.ClearClipRects(); }

static inline float Font_MeasureTextHeight(const char* text)
{
	return winfont::g_font.MeasureTextHeight(text);
}

static inline float Font_MeasureTextHeightScaled(const char* text, float scale)
{
	return winfont::g_font.MeasureTextHeightScaled(text, scale);
}

static inline void Font_PrintInBox(
	int x, int y, int w, int h,
	Vec4 color,
	int align,
	int vAlign,
	const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::Rect r((float)x, (float)y, (float)w, (float)h);
	winfont::g_font.DrawInRectScaled(
		r,
		winfont::g_font.drawScale,
		color,
		(winfont::Font::Align)align,
		(winfont::Font::VAlign)vAlign,
		buf
	);
}

static inline void Font_PrintWrappedInBox(
	int x, int y, int w, int h,
	Vec4 color,
	int align,
	int vAlign,
	const char* fmt, ...)
{
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::Rect r((float)x, (float)y, (float)w, (float)h);
	winfont::g_font.DrawWrappedInRectScaled(
		r,
		winfont::g_font.drawScale,
		color,
		(winfont::Font::Align)align,
		(winfont::Font::VAlign)vAlign,
		buf
	);
}

static constexpr int FONT_ALIGN_LEFT = winfont::Font::ALIGN_LEFT;
static constexpr int FONT_ALIGN_CENTER = winfont::Font::ALIGN_CENTER;
static constexpr int FONT_ALIGN_RIGHT = winfont::Font::ALIGN_RIGHT;

static constexpr int FONT_VALIGN_TOP = winfont::Font::VALIGN_TOP;
static constexpr int FONT_VALIGN_MIDDLE = winfont::Font::VALIGN_MIDDLE;
static constexpr int FONT_VALIGN_BOTTOM = winfont::Font::VALIGN_BOTTOM;

// ---- Multi-font (FontHandle) API --------------------------------------------

static inline int Font_Init(FontHandle font, int sizePixels, const char* ttfPath = nullptr)
{
	if (!font) font = &winfont::g_font;
	return font->InitFromFile((float)sizePixels, ttfPath, 512, 512) ? 1 : 0;
}

static inline int Font_InitEx(FontHandle font, int sizePixels, const char* ttfPath, int atlasW, int atlasH)
{
	if (!font) font = &winfont::g_font;
	return font->InitFromFile((float)sizePixels, ttfPath, atlasW, atlasH) ? 1 : 0;
}

static inline void KillFont(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	font->Destroy();
}

static inline void Font_SetYDown(FontHandle font, bool yDown)
{
	if (!font) font = &winfont::g_font;
	font->yDown = yDown;
}

static inline void Font_SetScale(FontHandle font, float scale)
{
	if (!font) font = &winfont::g_font;
	if (scale > 0.0f) font->drawScale = scale;
}

static inline float Font_GetScale(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	return font->drawScale;
}

static inline void Font_EnableKerning(FontHandle font, bool enable)
{
	if (!font) font = &winfont::g_font;
	font->enableKerning = enable;
}

static inline bool Font_IsKerningEnabled(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	return font->enableKerning;
}

static inline void Font_SetPixelSnap(FontHandle font, bool enable)
{
	if (!font) font = &winfont::g_font;
	font->pixelSnap = enable;
}

static inline bool Font_GetPixelSnap(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	return font->pixelSnap;
}

static inline void Font_SetScreenSize(FontHandle font, int w, int h)
{
	if (!font) font = &winfont::g_font;
	font->SetScreenSize(w, h);
}

static inline float Font_GetLineAdvance(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	return font->GetLineAdvance(font->drawScale);
}

static inline float Font_GetLineAdvanceScaled(FontHandle font, float scale)
{
	if (!font) font = &winfont::g_font;
	return font->GetLineAdvance(scale);
}

static inline float Font_MeasureTextWidth(FontHandle font, const char* text)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureTextWidth(text);
}

static inline float Font_MeasureTextWidthScaled(FontHandle font, const char* text, float scale)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureTextWidthScaled(text, scale);
}

static inline float Font_MeasureTextHeight(FontHandle font, const char* text)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureTextHeight(text);
}

static inline float Font_MeasureTextHeightScaled(FontHandle font, const char* text, float scale)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureTextHeightScaled(text, scale);
}

static inline float Font_MeasureWrappedHeight(FontHandle font, const char* text, float wrapWidth)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureWrappedHeightScaled(text, wrapWidth, font->drawScale);
}

static inline float Font_MeasureWrappedHeightScaled(FontHandle font, const char* text, float wrapWidth, float scale)
{
	if (!font) font = &winfont::g_font;
	return font->MeasureWrappedHeightScaled(text, wrapWidth, scale);
}

static inline void StartTextMode(FontHandle font, const aae::math::mat4& mvp)
{
	if (!font) font = &winfont::g_font;
	font->Begin(mvp);
}

static inline void EndTextMode(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	font->End();
}

static inline void Font_PushClipRect(FontHandle font, int x, int y, int w, int h)
{
	if (!font) font = &winfont::g_font;
	font->PushClipRectPixels(x, y, w, h);
}

static inline void Font_PopClipRect(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	font->PopClipRect();
}

static inline void Font_ClearClipRects(FontHandle font)
{
	if (!font) font = &winfont::g_font;
	font->ClearClipRects();
}

static inline void Font_Print(FontHandle font, int x, int y, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	va_list va; va_start(va, fmt);
	font->DrawTextVPrintf((float)x, (float)y, color, fmt, va);
	va_end(va);
}

static inline void Font_Print(FontHandle font, int x, int y, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	Vec4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
	va_list va; va_start(va, fmt);
	font->DrawTextVPrintf((float)x, (float)y, white, fmt, va);
	va_end(va);
}

static inline void Font_PrintScaled(FontHandle font, int x, int y, float scale, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	va_list va; va_start(va, fmt);
	font->DrawTextVPrintfScaled((float)x, (float)y, color, scale, fmt, va);
	va_end(va);
}

static inline void Font_PrintScaled(FontHandle font, int x, int y, float scale, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	Vec4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
	va_list va; va_start(va, fmt);
	font->DrawTextVPrintfScaled((float)x, (float)y, white, scale, fmt, va);
	va_end(va);
}

static inline void Font_PrintCentered(FontHandle font, int x, int y, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawAlignedScaled((float)x, (float)y, font->drawScale, color, winfont::Font::ALIGN_CENTER, buf);
}

static inline void Font_PrintRight(FontHandle font, int x, int y, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawAlignedScaled((float)x, (float)y, font->drawScale, color, winfont::Font::ALIGN_RIGHT, buf);
}

static inline void Font_PrintWrapped(FontHandle font, int x, int y, float wrapWidth, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawWrappedScaled((float)x, (float)y, wrapWidth, font->drawScale, color, buf);
}

static inline void Font_PrintWrappedScaled(FontHandle font, int x, int y, float wrapWidth, float scale, Vec4 color, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawWrappedScaled((float)x, (float)y, wrapWidth, scale, color, buf);
}

static inline void Font_PrintShadow(FontHandle font, int x, int y, Vec4 color, Vec4 shadowColor, float dx, float dy, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawShadowScaled((float)x, (float)y, font->drawScale, color, shadowColor, dx, dy, buf);
}

static inline void Font_PrintShadowScaled(FontHandle font, int x, int y, float scale, Vec4 color, Vec4 shadowColor, float dx, float dy, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawShadowScaled((float)x, (float)y, scale, color, shadowColor, dx, dy, buf);
}

static inline void Font_PrintOutline(FontHandle font, int x, int y, Vec4 color, Vec4 outlineColor, float thickness, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawOutlineScaled((float)x, (float)y, font->drawScale, color, outlineColor, thickness, buf);
}

static inline void Font_PrintOutlineScaled(FontHandle font, int x, int y, float scale, Vec4 color, Vec4 outlineColor, float thickness, const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	font->DrawOutlineScaled((float)x, (float)y, scale, color, outlineColor, thickness, buf);
}

static inline void Font_PrintInBox(
	FontHandle font,
	int x, int y, int w, int h,
	Vec4 color,
	int align,
	int vAlign,
	const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::Rect r((float)x, (float)y, (float)w, (float)h);
	font->DrawInRectScaled(
		r,
		font->drawScale,
		color,
		(winfont::Font::Align)align,
		(winfont::Font::VAlign)vAlign,
		buf
	);
}

static inline void Font_PrintWrappedInBox(
	FontHandle font,
	int x, int y, int w, int h,
	Vec4 color,
	int align,
	int vAlign,
	const char* fmt, ...)
{
	if (!font) font = &winfont::g_font;
	WINFONT_VSNPRINTF_BUF(buf, fmt);
	winfont::Rect r((float)x, (float)y, (float)w, (float)h);
	font->DrawWrappedInRectScaled(
		r,
		font->drawScale,
		color,
		(winfont::Font::Align)align,
		(winfont::Font::VAlign)vAlign,
		buf
	);
}

// -----------------------------------------------------------------------------
// UIFontSet
// Convenience wrapper for managing multiple game fonts. Every font in the set
// can be given its own backend via Font_SetBackend.
// -----------------------------------------------------------------------------

// How a font set is baked and drawn. The defaults are the look tuned by eye for
// UI text drawn at the screen's own resolution; use them unless you are
// comparing looks. (A bare winfont::Font keeps its own older defaults.)
struct UIFontQuality
{
	int   supersample = 1;     // atlas raster at N x the on-screen size; above 1 softens text drawn 1:1
	int   oversample  = 3;     // prefilter per axis: 1 hard edges, 3 smooth
	bool  pixelSnap   = false; // true: every glyph starts on a whole screen pixel (harder, uneven spacing)
	bool  kerning     = true;
	float scale       = 1.0f;  // real screen pixels per UI pixel, any fraction (monitor scale x UI zoom)
};

struct UIFontSet
{
	FontHandle ui = nullptr;
	FontHandle hud = nullptr;
	FontHandle title = nullptr;
	FontHandle debug = nullptr;

	bool ownsUI = false;
	bool ownsHUD = false;
	bool ownsTitle = false;
	bool ownsDebug = false;

	void Reset()
	{
		ui = nullptr; hud = nullptr; title = nullptr; debug = nullptr;
		ownsUI = false; ownsHUD = false; ownsTitle = false; ownsDebug = false;
	}

	void Destroy()
	{
		if (ownsUI && ui)    Font_Destroy(ui);
		if (ownsHUD && hud)   Font_Destroy(hud);
		if (ownsTitle && title) Font_Destroy(title);
		if (ownsDebug && debug) Font_Destroy(debug);
		Reset();
	}

	bool CreateAll()
	{
		Destroy();

		ui = Font_Create();
		hud = Font_Create();
		title = Font_Create();
		debug = Font_Create();

		if (!ui || !hud || !title || !debug)
		{
			Destroy();
			return false;
		}

		ownsUI = true; ownsHUD = true; ownsTitle = true; ownsDebug = true;
		return true;
	}

	void AssignExternal(FontHandle inUI, FontHandle inHUD, FontHandle inTitle, FontHandle inDebug)
	{
		Destroy();
		ui = inUI; hud = inHUD; title = inTitle; debug = inDebug;
		ownsUI = false; ownsHUD = false; ownsTitle = false; ownsDebug = false;
	}

	// Assign the same backend to every owned font. Call after CreateAll().
	void SetBackendAll(winfont::IFontBackend* backend)
	{
		if (ui)    Font_SetBackend(ui, backend);
		if (hud)   Font_SetBackend(hud, backend);
		if (title) Font_SetBackend(title, backend);
		if (debug) Font_SetBackend(debug, backend);
	}

	bool InitUI(int sizePixels, const char* ttfPath, int atlasW = 512, int atlasH = 512)
	{
		if (!ui) { ui = Font_Create(); ownsUI = true; } return Font_InitEx(ui, sizePixels, ttfPath, atlasW, atlasH) != 0;
	}
	bool InitHUD(int sizePixels, const char* ttfPath, int atlasW = 512, int atlasH = 512)
	{
		if (!hud) { hud = Font_Create(); ownsHUD = true; } return Font_InitEx(hud, sizePixels, ttfPath, atlasW, atlasH) != 0;
	}
	bool InitTitle(int sizePixels, const char* ttfPath, int atlasW = 512, int atlasH = 512)
	{
		if (!title) { title = Font_Create(); ownsTitle = true; } return Font_InitEx(title, sizePixels, ttfPath, atlasW, atlasH) != 0;
	}
	bool InitDebug(int sizePixels, const char* ttfPath, int atlasW = 512, int atlasH = 512)
	{
		if (!debug) { debug = Font_Create(); ownsDebug = true; } return Font_InitEx(debug, sizePixels, ttfPath, atlasW, atlasH) != 0;
	}

	bool InitAll(
		const char* uiPath, int uiSize,
		const char* hudPath, int hudSize,
		const char* titlePath, int titleSize,
		const char* debugPath, int debugSize,
		int atlasW = 512, int atlasH = 512)
	{
		if (!CreateAll())
			return false;

		if (!Font_InitEx(ui, uiSize, uiPath, atlasW, atlasH)) return false;
		if (!Font_InitEx(hud, hudSize, hudPath, atlasW, atlasH)) return false;
		if (!Font_InitEx(title, titleSize, titlePath, atlasW, atlasH)) return false;
		if (!Font_InitEx(debug, debugSize, debugPath, atlasW, atlasH)) return false;

		return true;
	}

	// Set the bake-quality knobs on every font. MUST be called BEFORE the fonts
	// are baked (i.e. between CreateAll() and the Font_InitEx calls) -- the
	// knobs are read once, at bake time. See Font::supersample / oversampleH /
	// oversampleV for what each does. This is the hook InitAllEx uses; call it
	// directly only if you drive CreateAll()/InitUI() by hand.
	void SetBakeQualityAll(int supersample, int oversampleH, int oversampleV)
	{
		FontHandle fonts[4] = { ui, hud, title, debug };
		for (FontHandle f : fonts)
		{
			if (!f) continue;
			f->supersample = supersample;
			f->oversampleH = oversampleH;
			f->oversampleV = oversampleV;
		}
	}

	// Sets everything in q on every font. Call it between CreateAll() and the
	// Init calls; on fonts that are already baked use RebakeAll().
	void SetQualityAll(const UIFontQuality& q)
	{
		SetBakeQualityAll(q.supersample, q.oversample, q.oversample);
		FontHandle fonts[4] = { ui, hud, title, debug };
		for (FontHandle f : fonts)
			if (f) f->bakeScale = q.scale;
		EnableKerningAll(q.kerning);
		SetPixelSnapAll(q.pixelSnap);
	}

	// The same for fonts in use: bakes each one again (see Font::Rebake), for a
	// window that moved to a monitor with another scale or a new UI scale. The
	// handles stay valid. Between frames only. Returns false (after the bake's
	// log line) when a font could not be baked; that font then draws nothing.
	bool RebakeAll(const UIFontQuality& q)
	{
		SetQualityAll(q);
		FontHandle fonts[4] = { ui, hud, title, debug };
		bool ok = true;
		for (FontHandle f : fonts)
			if (f && f->initialized && !f->Rebake())
				ok = false;
		return ok;
	}

	// Same as InitAll, but applies the bake-quality knobs to every font before
	// baking. Use this when you want to tune sharpness/softness/weight for a
	// whole font set from one call site.
	bool InitAllEx(
		const char* uiPath, int uiSize,
		const char* hudPath, int hudSize,
		const char* titlePath, int titleSize,
		const char* debugPath, int debugSize,
		int supersample, int oversampleH, int oversampleV,
		int atlasW = 512, int atlasH = 512)
	{
		if (!CreateAll())
			return false;

		// Knobs must be set on the created-but-unbaked fonts; Font_InitEx bakes.
		SetBakeQualityAll(supersample, oversampleH, oversampleV);

		if (!Font_InitEx(ui, uiSize, uiPath, atlasW, atlasH)) return false;
		if (!Font_InitEx(hud, hudSize, hudPath, atlasW, atlasH)) return false;
		if (!Font_InitEx(title, titleSize, titlePath, atlasW, atlasH)) return false;
		if (!Font_InitEx(debug, debugSize, debugPath, atlasW, atlasH)) return false;

		return true;
	}

	void SetYDownAll(bool yDown)
	{
		if (ui)    Font_SetYDown(ui, yDown);
		if (hud)   Font_SetYDown(hud, yDown);
		if (title) Font_SetYDown(title, yDown);
		if (debug) Font_SetYDown(debug, yDown);
	}

	void SetScreenSizeAll(int w, int h)
	{
		if (ui)    Font_SetScreenSize(ui, w, h);
		if (hud)   Font_SetScreenSize(hud, w, h);
		if (title) Font_SetScreenSize(title, w, h);
		if (debug) Font_SetScreenSize(debug, w, h);
	}

	void EnableKerningAll(bool enable)
	{
		if (ui)    Font_EnableKerning(ui, enable);
		if (hud)   Font_EnableKerning(hud, enable);
		if (title) Font_EnableKerning(title, enable);
		if (debug) Font_EnableKerning(debug, enable);
	}

	void SetPixelSnapAll(bool enable)
	{
		if (ui)    Font_SetPixelSnap(ui, enable);
		if (hud)   Font_SetPixelSnap(hud, enable);
		if (title) Font_SetPixelSnap(title, enable);
		if (debug) Font_SetPixelSnap(debug, enable);
	}

	void SetScaleUI(float scale) { if (ui)    Font_SetScale(ui, scale); }
	void SetScaleHUD(float scale) { if (hud)   Font_SetScale(hud, scale); }
	void SetScaleTitle(float scale) { if (title) Font_SetScale(title, scale); }
	void SetScaleDebug(float scale) { if (debug) Font_SetScale(debug, scale); }
};
