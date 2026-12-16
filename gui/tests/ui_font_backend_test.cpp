// SPDX-License-Identifier: MIT
// A backend bound to a font (Font::SetBackend, UIFontSet::SetBackendAll) must survive
// baking. Uses a fake backend that counts atlas creations and destructions.
// Argument 1: path of a TrueType file.
#define WINFONT_IMPLEMENTATION
#include "winfont.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

class CountingBackend : public winfont::IFontBackend
{
public:
	int created = 0;
	int destroyed = 0;
	AtlasId lastCreated = 0;
	AtlasId lastDestroyed = 0;
	AtlasId next = 100;
	bool refuse = false;   // CreateAtlas returns 0 (no atlas), as a failed texture upload would

	AtlasId CreateAtlas(const uint8_t*, int, int) override
	{
		if (refuse) return 0;
		++created; lastCreated = ++next; return lastCreated;
	}
	void DestroyAtlas(AtlasId id) override { ++destroyed; lastDestroyed = id; }
	void BindAtlas(AtlasId) override {}
	AtlasId bound = 0;
	std::vector<std::pair<AtlasId, size_t>> draws;   // atlas and quads of each batch
	void BeginPass(const winfont::Mat4&, AtlasId id) override { bound = id; }
	void DrawGeometry(const winfont::FontVertex*, size_t n) override { draws.push_back({ bound, n / 6 }); }
	void EndPass() override {}
	void SetScissor(int, int, int, int) override {}
	void DisableScissor() override {}
};

static int failures = 0;
static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++failures;
}

int main(int argc, char** argv)
{
	if (argc != 2) return 2;
	std::setvbuf(stdout, nullptr, _IONBF, 0);   // keep every line even if a case crashes
	const char* path = argv[1];

	// Nothing is installed as the default backend in the first cases.
	winfont::Shutdown();
	Check(winfont::GetDefaultBackend() == nullptr, "no default backend at the start");

	// ---- A bound backend, no default: InitFromFile works and keeps the binding ----
	{
		CountingBackend a;
		winfont::Font font;
		font.SetBackend(&a);
		const bool ok = font.InitFromFile(18.0f, path);
		Check(ok, "a font with a bound backend and no default initialises");
		Check(a.created == 1, "the bound backend created one atlas");
		Check(font.GetBackend() == &a, "the font still reports the bound backend after baking");
		Check(font.initialized, "the font is initialised");

		// Re-initialise at another size: still bound, the first atlas is destroyed once.
		const winfont::IFontBackend::AtlasId first = a.lastCreated;
		const bool again = font.InitFromFile(24.0f, path);
		Check(again, "re-initialising the font at another size works");
		Check(font.GetBackend() == &a, "re-initialising keeps the bound backend");
		Check(a.created == 2, "re-initialising created a second atlas on the bound backend");
		Check(a.destroyed == 1 && a.lastDestroyed == first,
			"re-initialising destroyed the first atlas on the bound backend exactly once");

		// Destroy() on its own still clears the binding (documented behaviour).
		font.Destroy();
		Check(a.destroyed == 2, "Destroy() destroyed the second atlas on the bound backend");
		Check(font.backend == nullptr, "Destroy() clears the bound backend pointer");
		Check(font.GetBackend() == nullptr, "after Destroy() with no default installed GetBackend() is null");
	}

	// ---- InitFromTTF with the file's bytes behaves the same ----
	{
		CountingBackend a;
		std::vector<uint8_t> bytes;
		Check(winfont::ReadFileBytes(path, bytes), "the font file can be read");
		winfont::Font font;
		font.SetBackend(&a);
		Check(font.InitFromTTF(bytes.data(), bytes.size(), 20.0f), "InitFromTTF with a bound backend and no default works");
		Check(font.GetBackend() == &a && a.created == 1, "InitFromTTF keeps the bound backend");
		font.Destroy();
	}

	// ---- The same through UIFontSet ----
	{
		CountingBackend a;
		UIFontSet set;
		Check(set.CreateAll(), "UIFontSet::CreateAll works");
		set.SetBackendAll(&a);
		Check(set.InitUI(16, path), "InitUI with a bound backend and no default works");
		Check(set.InitHUD(18, path), "InitHUD with a bound backend and no default works");
		Check(set.InitTitle(32, path), "InitTitle with a bound backend and no default works");
		Check(set.InitDebug(12, path), "InitDebug with a bound backend and no default works");
		Check(a.created == 4, "the set created four atlases on the bound backend");
		Check(Font_GetBackend(set.ui) == &a && Font_GetBackend(set.hud) == &a &&
			Font_GetBackend(set.title) == &a && Font_GetBackend(set.debug) == &a,
			"every font in the set still reports the bound backend");
		set.Destroy();
	}

	// ---- No bound backend and no default: init fails without crashing ----
	{
		winfont::Font font;
		Check(!font.InitFromFile(18.0f, path), "with no bound and no default backend init returns false");
		Check(!font.initialized, "the font stays uninitialised");
	}

	// ---- No bound backend, a default installed: atlas goes to the default ----
	{
		CountingBackend* d = new CountingBackend();
		winfont::SetDefaultBackend(d);   // takes ownership
		winfont::Font font;
		Check(font.InitFromFile(18.0f, path), "a font with no bound backend initialises on the default");
		Check(d->created == 1, "the default backend created the atlas");
		Check(font.backend == nullptr && font.GetBackend() == d, "the font resolves to the default backend");

		// A bound backend wins over the default.
		CountingBackend b;
		winfont::Font own;
		own.SetBackend(&b);
		Check(own.InitFromFile(18.0f, path), "a bound backend initialises while a default is installed");
		Check(b.created == 1 && d->created == 1, "the atlas went to the bound backend, not the default");
		Check(own.GetBackend() == &b, "the bound backend wins over the default");

		// Destroy() with a default installed resolves back to the default.
		own.Destroy();
		Check(own.GetBackend() == d, "after Destroy() the font resolves to the default backend");
		font.Destroy();
		winfont::Shutdown();
	}

	// ---- A bake that fails keeps the bound backend; a retry on it succeeds ----
	{
		std::vector<uint8_t> good;
		Check(winfont::ReadFileBytes(path, good), "the font file can be read for the failure cases");

		// Failure path 1: stb_truetype rejects the font. The bytes start with a TrueType
		// signature but hold no tables (bytes with no signature are the next block).
		{
			CountingBackend a;
			winfont::Font font;
			font.SetBackend(&a);
			std::vector<uint8_t> notAFont(256, 0);
			notAFont[1] = 1;   // version 0x00010000, zero tables
			Check(!font.InitFromTTF(notAFont.data(), notAFont.size(), 18.0f),
				"baking bytes that are not a font returns false");
			Check(font.GetBackend() == &a, "after a not-a-font failure the bound backend is still bound");
			Check(font.InitFromTTF(good.data(), good.size(), 18.0f),
				"a retry with good data after a not-a-font failure succeeds");
			Check(font.GetBackend() == &a && a.created == 1,
				"the retry used the bound backend");
			font.Destroy();
		}

		// Failure path 2: the glyphs cannot be packed (a size far beyond a 4096 x 4096 atlas).
		{
			CountingBackend a;
			winfont::Font font;
			font.SetBackend(&a);
			Check(!font.InitFromTTF(good.data(), good.size(), 6000.0f),
				"baking at an impossible size returns false");
			Check(font.GetBackend() == &a, "after a pack failure the bound backend is still bound");
			Check(a.created == 0, "the failed pack created no atlas");
			Check(font.InitFromTTF(good.data(), good.size(), 18.0f),
				"a retry with a sane size after a pack failure succeeds");
			Check(font.GetBackend() == &a && a.created == 1,
				"the retry used the bound backend");
			font.Destroy();
		}

		// Failure path 3: the backend refuses to create the atlas.
		{
			CountingBackend a;
			a.refuse = true;
			winfont::Font font;
			font.SetBackend(&a);
			Check(!font.InitFromTTF(good.data(), good.size(), 18.0f),
				"baking returns false when the backend refuses the atlas");
			Check(font.GetBackend() == &a, "after a refused atlas the bound backend is still bound");
			a.refuse = false;
			Check(font.InitFromTTF(good.data(), good.size(), 18.0f),
				"a retry after the backend stops refusing succeeds");
			Check(font.GetBackend() == &a && font.initialized && a.created == 1,
				"the retry used the bound backend");
			font.Destroy();
		}
	}

	// ---- Baking for the screen's scale: more texels, the same layout ----
	{
		const UIFontQuality tuned;
		Check(tuned.supersample == 1 && tuned.oversample == 3 && !tuned.pixelSnap && tuned.kerning && tuned.scale == 1.0f,
			"UIFontQuality defaults are the tuned look");

		CountingBackend a;
		UIFontSet set;
		set.CreateAll();
		set.SetBackendAll(&a);
		set.SetQualityAll(tuned);
		Check(set.InitUI(18, path) && set.InitHUD(16, path) && set.InitTitle(30, path) && set.InitDebug(14, path),
			"a set with the tuned quality bakes");
		const char* const text = "AVATAR To. quality";
		const float width = Font_MeasureTextWidthScaled(set.ui, text, 1.0f);
		const float line = Font_GetLineAdvanceScaled(set.ui, 1.0f);
		const stbtt_packedchar before = set.ui->packed['M' - winfont::Font::kFirst];
		Font_SetScale(set.ui, 1.25f);
		const FontHandle handle = set.ui;

		UIFontQuality q;
		q.scale = 1.37f;   // any fraction, not only whole multiples
		Check(set.RebakeAll(q), "RebakeAll at 137% works");
		Check(a.created == 8 && a.destroyed == 4, "RebakeAll replaced the four atlases once each");
		Check(set.ui == handle && Font_GetBackend(set.ui) == &a && set.ui->drawScale == 1.25f,
			"RebakeAll keeps the handle, the bound backend and the draw scale");
		const stbtt_packedchar after = set.ui->packed['M' - winfont::Font::kFirst];
		const float texels = (float)(after.x1 - after.x0) / (float)(before.x1 - before.x0);
		Check(texels > 1.25f && texels < 1.49f, "a glyph baked for 137% has about 1.37 times the texels");
		Check(std::fabs(Font_MeasureTextWidthScaled(set.ui, text, 1.0f) - width) < 0.01f &&
			std::fabs(Font_GetLineAdvanceScaled(set.ui, 1.0f) - line) < 0.001f,
			"text measures the same after the bake for 137%");
		Check(std::fabs(set.ui->SnapCoord(10.3f, true) * 1.37f - 14.0f) < 0.001f,
			"pixel snap lands on a real screen pixel at 137%");
		set.ui->bakeScale = -3.0f;
		Check(set.ui->EffectiveBakeScale() == 1.0f, "a bake scale that is not positive counts as 1");
		winfont::Font unbaked;
		Check(!unbaked.Rebake(), "Rebake on a font that was never baked returns false");
		set.Destroy();
	}

	// ---- Characters outside plain ASCII ----
	{
		CountingBackend a;
		winfont::Font font;
		font.SetBackend(&a);
		Check(font.InitFromFile(20.0f, path) && a.created == 1, "a font bakes one atlas at start");
		const auto width = [&](const char* s) { return font.MeasureTextWidthScaled(s, 1.0f); };
		Check(width("fran\xC3\xA7" "ais") > width("franais") + 4.0f, "an accented letter has its width");
		Check(width("\xD0\x96") > 6.0f && width("\xCE\xA9") > 6.0f, "Cyrillic and Greek letters have a width");
		Check(width("a\xE2\x80\x8B" "b") == width("ab"), "a zero width space has none");
		Check(width("a\xFF" "b") > width("ab"), "a byte that is not UTF-8 shows a replacement");
		Check(width("abc\xC3") > width("abc"), "a cut off character at the end is safe");
		Check(width("\xF3\xB0\x80\x80") > 0.0f, "a character no font has shows a replacement");
		Check(a.created == 1, "measuring sends nothing to the backend");

		font.SetScreenSize(800, 600);
		const winfont::IFontBackend::AtlasId main = a.lastCreated;
		const Vec4 white(1.0f, 1.0f, 1.0f, 1.0f);
		winfont::Mat4 m{};
		font.Begin(m);
		font.DrawTextScaled(0, 0, white, 1.0f, "abc");
		font.End();
		Check(a.draws.size() == 1 && a.draws[0].first == main && a.draws[0].second == 3 && a.created == 1,
			"plain text is drawn from the main atlas alone, as before");
		a.draws.clear();
		font.Begin(m);
		font.DrawTextScaled(0, 0, white, 1.0f, "a\xC3\xA9\xC3\xA8 b");
		font.End();
		Check(a.created == 2 && a.draws.size() == 2 && a.draws[0].first == main && a.draws[0].second == 3 &&
			a.draws[1].first == a.lastCreated && a.draws[1].second == 2, "accented letters come from a second atlas, made once");
		Check(a.bound == main, "the pass goes back to the main atlas");
		font.Begin(m); font.DrawTextScaled(0, 0, white, 1.0f, "\xC3\xA9"); font.End();
		Check(a.created == 2, "a known character needs no new atlas");
		font.Begin(m); font.DrawTextScaled(0, 0, white, 1.0f, "\xC3\xB6"); font.End();
		Check(a.created == 3 && a.destroyed == 1, "a new character replaces the second atlas");

		a.draws.clear();
		font.Begin(m);
		font.DrawOutlineScaled(0, 0, 1.0f, white, Vec4(0, 0, 0, 1), 2.0f, "a\xC3\xA9" "b");
		font.End();
		Check(a.draws.size() == 4 && a.draws[0].second == 16 && a.draws[1].second == 8 && a.draws[2].second == 2 &&
			a.draws[3].second == 1 && a.draws[0].first == main && a.draws[2].first == main,
			"every outline, accented letters included, is drawn before any letter");
		a.draws.clear();
		font.Begin(m); font.DrawOutlineScaled(0, 0, 1.0f, white, Vec4(0, 0, 0, 1), 2.0f, "ab"); font.End();
		Check(a.draws.size() == 1 && a.draws[0].second == 18, "outlined plain text is still one batch");

		const float before = width("\xC3\xA9");
		font.bakeScale = 1.5f;
		Check(font.Rebake() && std::fabs(width("\xC3\xA9") - before) < 0.01f, "a bake for another scale keeps the widths");
		Check(a.destroyed == 3, "and releases both atlases");

#ifdef _WIN32
		const bool japanese = winfont::AddFallbackFont("C:/Windows/Fonts/msgothic.ttc") || winfont::AddFallbackFont("C:/Windows/Fonts/YuGothM.ttc");
		if (japanese)
		{
			winfont::Font other;
			other.SetBackend(&a);
			other.InitFromFile(20.0f, path);
			const float kanji = other.MeasureTextWidthScaled("\xE6\x97\xA5\xE6\x9C\xAC", 1.0f);
			Check(kanji > 24.0f && kanji < 48.0f, "Japanese comes from a fallback font at the same size");
			bool room = true;
			for (int c = 0x4E00; c < 0x4E00 + 900; ++c)
				room = room && other.FindExtra(c) != nullptr;
			Check(room && other.pages.size() > 1, "many characters take further atlases");
			other.Destroy();
		}
		else std::printf("SKIP: no Japanese font on this machine\n");
#endif
		Check(!winfont::AddFallbackFont("no-such-font.ttf"), "a fallback font that does not exist is not added");
		font.Destroy();
	}

	// ---- Bytes that are not a font at all: init returns false and does not crash ----
	// stb_truetype reads the signature without a length check, so InitFromTTF must
	// refuse data with no TrueType / OpenType signature, and data too short to hold
	// one, before it reaches stb_truetype. Each buffer is exactly sized (a heap
	// vector), so a read past its end is a real out-of-bounds read.
	{
		std::vector<uint8_t> good;
		Check(winfont::ReadFileBytes(path, good), "the font file can be read for the not-a-font cases");

		const char* const prose = "This is a plain text file, not a font. It has no tables.\n";
		struct NotAFont { const char* name; std::vector<uint8_t> bytes; };
		const NotAFont cases[] = {
			{ "64 bytes of 0x55", std::vector<uint8_t>(64, 0x55) },
			{ "64 zero bytes", std::vector<uint8_t>(64, 0x00) },
			{ "a 3-byte buffer", std::vector<uint8_t>(3, 0x55) },
			{ "a 15-byte buffer", std::vector<uint8_t>(15, 0x55) },
			{ "a text file", std::vector<uint8_t>(prose, prose + std::strlen(prose)) },
		};

		for (const NotAFont& c : cases)
		{
			char name[160];

			// The route with a backend bound to the font.
			{
				CountingBackend a;
				winfont::Font font;
				font.SetBackend(&a);
				const bool ok = font.InitFromTTF(c.bytes.data(), c.bytes.size(), 18.0f);
				std::snprintf(name, sizeof(name), "%s: init returns false (bound backend)", c.name);
				Check(!ok, name);
				std::snprintf(name, sizeof(name), "%s: the bound backend is still bound", c.name);
				Check(font.GetBackend() == &a && a.created == 0 && !font.initialized, name);
				std::snprintf(name, sizeof(name), "%s: a real font then initialises (bound backend)", c.name);
				Check(font.InitFromTTF(good.data(), good.size(), 18.0f) && font.GetBackend() == &a && a.created == 1, name);
				font.Destroy();
			}

			// The route through the default backend.
			{
				CountingBackend* d = new CountingBackend();
				winfont::SetDefaultBackend(d);   // takes ownership
				winfont::Font font;
				const bool ok = font.InitFromTTF(c.bytes.data(), c.bytes.size(), 18.0f);
				std::snprintf(name, sizeof(name), "%s: init returns false (default backend)", c.name);
				Check(!ok, name);
				std::snprintf(name, sizeof(name), "%s: the default backend is still the default", c.name);
				Check(font.GetBackend() == d && d->created == 0 && !font.initialized, name);
				std::snprintf(name, sizeof(name), "%s: a real font then initialises (default backend)", c.name);
				Check(font.InitFromTTF(good.data(), good.size(), 18.0f) && d->created == 1, name);
				font.Destroy();
				winfont::Shutdown();
			}
		}
	}

	std::printf(failures ? "%d FAILURE(S)\n" : "all font backend tests passed\n", failures);
	return failures ? 1 : 0;
}
