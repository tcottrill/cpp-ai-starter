// SPDX-License-Identifier: MIT
// A backend bound to a font (Font::SetBackend, UIFontSet::SetBackendAll) must survive
// baking. Uses a fake backend that counts atlas creations and destructions.
// Argument 1: path of a TrueType file.
#define WINFONT_IMPLEMENTATION
#include "winfont.h"
#include <cstdio>
#include <cstdlib>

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
	void BeginPass(const winfont::Mat4&, AtlasId) override {}
	void DrawGeometry(const winfont::FontVertex*, size_t) override {}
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
		// signature but hold no tables (bytes that do not start with one are not used:
		// InitFromTTF passes stb_truetype the offset -1 for them and that is not safe).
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

	std::printf(failures ? "%d FAILURE(S)\n" : "all font backend tests passed\n", failures);
	return failures ? 1 : 0;
}
