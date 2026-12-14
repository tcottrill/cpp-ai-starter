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

	AtlasId CreateAtlas(const uint8_t*, int, int) override { ++created; lastCreated = ++next; return lastCreated; }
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

	std::printf(failures ? "%d FAILURE(S)\n" : "all font backend tests passed\n", failures);
	return failures ? 1 : 0;
}
