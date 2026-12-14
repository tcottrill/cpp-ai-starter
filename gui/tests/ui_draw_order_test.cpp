// SPDX-License-Identifier: MIT
// Render-order contract for UIDrawList: layer / zOrder sorting, stacking
// scopes, and clip scopes surviving the reorder.
#include "ui_draw_order.h"

#include <cstdio>
#include <vector>

static int failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++failures;
}

struct Drawn
{
	size_t     index;
	bool       clipped;
	UIClipRect clip;
};

// Walks the order exactly like UIRendererGL/VK: nested pushes intersect.
static std::vector<Drawn> Replay(const UIDrawList& list, const UIDrawOrder& order)
{
	std::vector<Drawn> out;
	std::vector<UIClipRect> stack;
	const UIDrawCommand* base = list.Commands().data();
	for (size_t i = 0; i < order.Size(); ++i)
	{
		const UIDrawCommand& c = order.At(list, i);
		if (c.type == UIDrawCommandType::ClipPush)
		{
			UIClipRect r = c.clipPush.clipRect;
			if (!stack.empty())
			{
				const UIClipRect& t = stack.back();
				const int x0 = r.x > t.x ? r.x : t.x, y0 = r.y > t.y ? r.y : t.y;
				const int x1 = (r.x + r.w) < (t.x + t.w) ? (r.x + r.w) : (t.x + t.w);
				const int y1 = (r.y + r.h) < (t.y + t.h) ? (r.y + r.h) : (t.y + t.h);
				r = UIClipRect(x0, y0, x1 - x0 < 0 ? 0 : x1 - x0, y1 - y0 < 0 ? 0 : y1 - y0);
			}
			stack.push_back(r);
			continue;
		}
		if (c.type == UIDrawCommandType::ClipPop)
		{
			if (!stack.empty()) stack.pop_back();
			continue;
		}
		Drawn d{ (size_t)(&c - base), !stack.empty(), stack.empty() ? UIClipRect() : stack.back() };
		out.push_back(d);
	}
	return out;
}

static std::vector<size_t> Indices(const std::vector<Drawn>& drawn)
{
	std::vector<size_t> v;
	for (const Drawn& d : drawn) v.push_back(d.index);
	return v;
}

static bool SameClip(const UIClipRect& a, const UIClipRect& b)
{
	return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static const Rect2D kBox(10.0f, 10.0f, 100.0f, 40.0f);
static const Vec4   kWhite(1.0f, 1.0f, 1.0f, 1.0f);

int main()
{
	UIDrawOrder order;

	{
		UIDrawList list;
		list.AddRect(kBox, kWhite, UIDrawLayer::PanelBack);
		list.PushClip(0, 0, 50, 50);
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);
		list.PopClip();
		list.AddText(kBox, "t", UITextStyle{}, UIDrawLayer::ContentFront);
		order.Build(list);
		bool identity = order.Size() == list.Size();
		for (size_t i = 0; identity && i < order.Size(); ++i)
			identity = &order.At(list, i) == &list.Commands()[i];
		Check(!order.Reordered() && identity, "already-ordered list renders exactly as emitted");
	}

	{
		UIDrawList list;
		list.AddText(kBox, "label", UITextStyle{}, UIDrawLayer::ContentFront);  // 0
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);                       // 1
		list.AddRect(kBox, kWhite, UIDrawLayer::PanelBack);                     // 2
		order.Build(list);
		Check(Indices(Replay(list, order)) == std::vector<size_t>{ 2, 1, 0 },
			"layers order rendering regardless of emission order");
	}

	{
		UIDrawList list;
		list.AddRect(kBox, kWhite, UIDrawLayer::Content, 5);   // 0
		list.AddRect(kBox, kWhite, UIDrawLayer::Content, -1);  // 1
		list.AddRect(kBox, kWhite, UIDrawLayer::Content, 5);   // 2
		list.AddRect(kBox, kWhite, UIDrawLayer::Content, 0);   // 3
		order.Build(list);
		Check(Indices(Replay(list, order)) == std::vector<size_t>{ 1, 3, 0, 2 },
			"zOrder orders within a layer; ties keep emission order");
	}

	{
		UIDrawList list;
		list.PushClip(0, 0, 50, 50);                                            // 0
		list.AddText(kBox, "clipped", UITextStyle{}, UIDrawLayer::ContentFront); // 1
		list.PopClip();                                                         // 2
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);                       // 3
		order.Build(list);
		const std::vector<Drawn> d = Replay(list, order);
		Check(d.size() == 2 && d[0].index == 3 && !d[0].clipped &&
			d[1].index == 1 && d[1].clipped && SameClip(d[1].clip, UIClipRect(0, 0, 50, 50)),
			"reordered command keeps its clip; unclipped command stays unclipped");
	}

	{
		UIDrawList list;
		list.PushClip(0, 0, 100, 100);                                          // 0
		list.PushClip(50, 20, 100, 100);                                        // 1
		list.AddText(kBox, "nested", UITextStyle{}, UIDrawLayer::ContentFront); // 2
		list.PopClip();                                                         // 3
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);                       // 4
		list.PopClip();                                                         // 5
		list.AddRect(kBox, kWhite, UIDrawLayer::Background);                    // 6
		order.Build(list);
		const std::vector<Drawn> d = Replay(list, order);
		Check(Indices(d) == std::vector<size_t>{ 6, 4, 2 } && !d[0].clipped &&
			SameClip(d[1].clip, UIClipRect(0, 0, 100, 100)) &&
			SameClip(d[2].clip, UIClipRect(50, 20, 50, 80)),
			"nested clips resolve to their emission-time intersection");
	}

	{
		UIDrawList list;
		list.PushClip(0, 0, 10, 10);
		list.PopClip();
		list.PopClip();  // unbalanced: ignored, like the renderers
		list.AddText(kBox, "t", UITextStyle{}, UIDrawLayer::ContentFront);
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);
		list.PushClip(0, 0, 5, 5);  // never popped
		order.Build(list);
		const std::vector<Drawn> d = Replay(list, order);
		Check(d.size() == 2 && !d[0].clipped && !d[1].clipped,
			"unbalanced clip commands do not leak a clip onto other draws");
	}

	{
		UIDrawList list;
		list.AddText(kBox, "screen label", UITextStyle{}, UIDrawLayer::ContentFront);  // 0
		{
			UIDrawStackScope modal(list, UIDrawLayer::Overlay);
			list.AddRect(kBox, kWhite, UIDrawLayer::Content);                          // 1
			list.AddText(kBox, "prompt", UITextStyle{}, UIDrawLayer::ContentFront);   // 2
		}
		list.AddRect(kBox, kWhite, UIDrawLayer::Tooltip);                              // 3 (base scope)
		order.Build(list);
		Check(Indices(Replay(list, order)) == std::vector<size_t>{ 0, 3, 1, 2 },
			"a stacking scope paints above the whole base scope");
	}

	{
		UIDrawList list;
		{
			UIDrawStackScope first(list, UIDrawLayer::Overlay);
			list.AddText(kBox, "first", UITextStyle{}, UIDrawLayer::ContentFront);    // 0
		}
		{
			UIDrawStackScope second(list, UIDrawLayer::Overlay);
			list.AddRect(kBox, kWhite, UIDrawLayer::Background);                      // 1
		}
		{
			UIDrawStackScope tip(list, UIDrawLayer::Tooltip);
			list.AddRect(kBox, kWhite, UIDrawLayer::Background);                      // 2
			UIDrawStackScope lower(list, UIDrawLayer::Background);                    // clamps up
			list.AddRect(kBox, kWhite, UIDrawLayer::Background);                      // 3
		}
		{
			UIDrawStackScope later(list, UIDrawLayer::Overlay);
			list.AddRect(kBox, kWhite, UIDrawLayer::Debug);                           // 4
		}
		order.Build(list);
		Check(Indices(Replay(list, order)) == std::vector<size_t>{ 0, 1, 4, 2, 3 },
			"later scope of a level stacks above earlier; higher level above all; nested never below parent");
	}

	{
		UIDrawList list;
		{
			UIDrawStackScope open(list, UIDrawLayer::Overlay);
			list.AddRect(kBox, kWhite);
			list.Clear();
		}
		list.AddRect(kBox, kWhite);
		Check(list.Commands()[0].stackLevel == UIDrawLayer::Background && list.Commands()[0].stackSeq == 0,
			"Clear resets stacking scopes");
	}

	{
		std::vector<std::pair<size_t, size_t>> inv;
		UIDrawList list;
		list.AddText(kBox, "label", UITextStyle{}, UIDrawLayer::ContentFront);          // 0
		list.AddRect(Rect2D(500, 500, 10, 10), kWhite, UIDrawLayer::Content);          // 1 elsewhere
		list.AddRect(kBox, kWhite, UIDrawLayer::Content);                               // 2 under 0
		order.Build(list);
		UIDrawOrder_FindOverlapInversions(list, order, inv);
		Check(inv.size() == 1 && inv[0].first == 0 && inv[0].second == 2,
			"audit reports only overlapping draws whose stacking flipped");

		UIDrawList clipped;
		clipped.PushClip(0, 0, 5, 5);
		clipped.AddText(kBox, "label", UITextStyle{}, UIDrawLayer::ContentFront);
		clipped.PopClip();
		clipped.AddRect(kBox, kWhite, UIDrawLayer::Content);
		order.Build(clipped);
		UIDrawOrder_FindOverlapInversions(clipped, order, inv);
		Check(inv.empty(), "audit ignores flips hidden by the clip");

		Check(UIDrawScope_Describe(UIDrawLayer::Background, 0) == "Background base" &&
			UIDrawScope_Describe(UIDrawLayer::Content, kUIDrawWindowRankBase + 5) == "Content window rank 5" &&
			UIDrawScope_Describe(UIDrawLayer::Overlay, 12) == "Overlay #12",
			"scope descriptions name the level and decode window ranks");

		UIDrawList framed;
		framed.AddBorder(Rect2D(0, 0, 100, 100), kWhite, 2.0f, UIDrawLayer::ContentFront);  // 0
		framed.AddRect(Rect2D(10, 10, 80, 80), kWhite, UIDrawLayer::Content);             // 1 inset
		framed.AddRect(Rect2D(0, 40, 20, 20), kWhite, UIDrawLayer::Content);              // 2 under ring
		order.Build(framed);
		UIDrawOrder_FindOverlapInversions(framed, order, inv);
		Check(inv.size() == 1 && inv[0].first == 0 && inv[0].second == 2,
			"audit treats a border as its ring, not its whole rect");
	}

	std::printf("UI draw order tests: %d failure(s)\n", failures);
	return failures == 0 ? 0 : 1;
}
