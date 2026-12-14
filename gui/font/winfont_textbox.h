// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// winfont_textbox.h
// Higher-level text UI helpers built on top of winfont.h:
//
//   - GameFontSlot / GameTextContext / ScopedGameTextPass: multi-font pass
//     management with automatic Begin/End on font switch.
//   - TextStyle / GameTextStyles: shadow/outline/alignment/wrapping presets.
//   - GameStyledTextPass: batched theme-aware text pass with a persistent
//     clip-rect stack across font switches.
//   - GameTextClipScope: RAII push/pop for clip rects.
//   - GameTextPanel: padded title/body/footer layout container.
//   - ScrollTextBox: wrapped-text scroll region with mouse/keyboard input.
//   - DialogButton / DialogBox: simple modal dialog built on panel + scroll.
//   - PanelCursor / PanelRowCursor: flow layout and two-column row helpers.
//
// This header is renderer-agnostic. It only depends on winfont.h (which
// talks to a caller-injected IFontBackend).
// -----------------------------------------------------------------------------

#include "winfont.h"

// -----------------------------------------------------------------------------
// Game font slots + pass management
// -----------------------------------------------------------------------------

enum GameFontSlot
{
    GAME_FONT_UI = 0,
    GAME_FONT_HUD,
    GAME_FONT_TITLE,
    GAME_FONT_DEBUG
};

static inline FontHandle GameTextGetFont(const UIFontSet& fonts, GameFontSlot slot)
{
    switch (slot)
    {
    case GAME_FONT_UI:    return fonts.ui;
    case GAME_FONT_HUD:   return fonts.hud;
    case GAME_FONT_TITLE: return fonts.title;
    case GAME_FONT_DEBUG: return fonts.debug;
    default:              return nullptr;
    }
}

struct GameTextContext
{
    const UIFontSet* fonts = nullptr;
    const aae::math::mat4* mvp = nullptr;
    FontHandle current = nullptr;
    bool active = false;

    void Reset()
    {
        fonts = nullptr;
        mvp = nullptr;
        current = nullptr;
        active = false;
    }
};

static inline void GameTextBegin(GameTextContext& ctx, const UIFontSet& fonts, const aae::math::mat4& mvp, GameFontSlot slot = GAME_FONT_UI)
{
    ctx.fonts = &fonts;
    ctx.mvp = &mvp;
    ctx.current = GameTextGetFont(fonts, slot);
    ctx.active = false;

    if (ctx.current)
    {
        StartTextMode(ctx.current, mvp);
        ctx.active = true;
    }
}

static inline void GameTextSwitch(GameTextContext& ctx, GameFontSlot slot)
{
    if (!ctx.fonts || !ctx.mvp)
        return;

    FontHandle next = GameTextGetFont(*ctx.fonts, slot);
    if (next == ctx.current)
        return;

    if (ctx.active && ctx.current)
        EndTextMode(ctx.current);

    ctx.current = next;
    ctx.active = false;

    if (ctx.current)
    {
        StartTextMode(ctx.current, *ctx.mvp);
        ctx.active = true;
    }
}

static inline void GameTextEnd(GameTextContext& ctx)
{
    if (ctx.active && ctx.current)
        EndTextMode(ctx.current);

    ctx.Reset();
}

struct ScopedGameTextPass
{
    GameTextContext ctx;

    ScopedGameTextPass(const UIFontSet& fonts, const aae::math::mat4& mvp, GameFontSlot slot = GAME_FONT_UI)
    {
        GameTextBegin(ctx, fonts, mvp, slot);
    }

    ~ScopedGameTextPass()
    {
        GameTextEnd(ctx);
    }

    void Switch(GameFontSlot slot)
    {
        GameTextSwitch(ctx, slot);
    }

    FontHandle CurrentFont() const
    {
        return ctx.current;
    }
};

static inline FontHandle GameUIFont   (const UIFontSet& fonts) { return fonts.ui; }
static inline FontHandle GameHUDFont  (const UIFontSet& fonts) { return fonts.hud; }
static inline FontHandle GameTitleFont(const UIFontSet& fonts) { return fonts.title; }
static inline FontHandle GameDebugFont(const UIFontSet& fonts) { return fonts.debug; }

// -----------------------------------------------------------------------------
// TextStyle
// -----------------------------------------------------------------------------

struct TextStyle
{
    Vec4 color = Vec4{ 1.0f, 1.0f, 1.0f, 1.0f };

    bool useShadow = false;
    Vec4 shadowColor = Vec4{ 0.0f, 0.0f, 0.0f, 0.75f };
    float shadowDx = 1.0f;
    float shadowDy = 1.0f;

    bool useOutline = false;
    Vec4 outlineColor = Vec4{ 0.0f, 0.0f, 0.0f, 1.0f };
    float outlineThickness = 1.0f;

    int align = FONT_ALIGN_LEFT;
    int vAlign = FONT_VALIGN_TOP;

    float wrapWidth = 0.0f;

    bool useScaleOverride = false;
    float scale = 1.0f;
};

static inline float TextStyle_GetEffectiveScale(FontHandle font, const TextStyle& style)
{
    if (!font)
        font = &winfont::g_font;

    return style.useScaleOverride ? style.scale : font->drawScale;
}

static inline void Font_DrawStyledText(FontHandle font, float x, float y, const TextStyle& style, const char* text)
{
    if (!font)
        font = &winfont::g_font;

    if (!text)
        return;

    const float scale = TextStyle_GetEffectiveScale(font, style);

    if (style.useOutline)
    {
        font->DrawOutlineScaled(
            x, y,
            scale,
            style.color,
            style.outlineColor,
            style.outlineThickness,
            text
        );
        return;
    }

    if (style.useShadow)
    {
        font->DrawShadowScaled(
            x, y,
            scale,
            style.color,
            style.shadowColor,
            style.shadowDx,
            style.shadowDy,
            text
        );
        return;
    }

    font->DrawTextScaled(x, y, style.color, scale, text);
}

static inline void Font_DrawStyledAlignedText(FontHandle font, float x, float y, const TextStyle& style, const char* text)
{
    if (!font)
        font = &winfont::g_font;

    if (!text)
        return;

    const float scale = TextStyle_GetEffectiveScale(font, style);

    float drawX = x;
    float drawY = y;

    float w = font->MeasureTextWidthScaled(text, scale);
    float h = font->MeasureTextHeightScaled(text, scale);

    if (style.align == FONT_ALIGN_CENTER)
        drawX = x - w * 0.5f;
    else if (style.align == FONT_ALIGN_RIGHT)
        drawX = x - w;

    if (style.vAlign == FONT_VALIGN_MIDDLE)
        drawY = y - h * 0.5f;
    else if (style.vAlign == FONT_VALIGN_BOTTOM)
        drawY = y - h;

    Font_DrawStyledText(font, drawX, drawY, style, text);
}

static inline void Font_DrawStyledInBox(FontHandle font, int x, int y, int w, int h, const TextStyle& style, const char* text)
{
    if (!font)
        font = &winfont::g_font;

    if (!text)
        return;

    const float scale = TextStyle_GetEffectiveScale(font, style);
    winfont::Rect r((float)x, (float)y, (float)w, (float)h);

    if (style.wrapWidth > 0.0f)
    {
        if (style.useOutline || style.useShadow)
        {
            float textH = font->MeasureWrappedHeightScaled(text, (float)w, scale);
            float drawY = (float)y;

            if (style.vAlign == FONT_VALIGN_MIDDLE)
                drawY = (float)y + ((float)h - textH) * 0.5f;
            else if (style.vAlign == FONT_VALIGN_BOTTOM)
                drawY = (float)y + (float)h - textH;

            float lineAdvance = font->GetLineAdvance(scale);
            std::vector<std::string> lines;
            const float spaceWidth = font->MeasureTextWidthScaled(" ", scale);

            std::string current;
            float currentWidth = 0.0f;
            const char* p = text;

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
                float wordWidth = font->MeasureTextWidthScaled(word.c_str(), scale);

                if (!current.empty() && (currentWidth + wordWidth) > (float)w)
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

            float py = drawY;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                float lineW = font->MeasureTextWidthScaled(lines[i].c_str(), scale);
                float px = (float)x;

                if (style.align == FONT_ALIGN_CENTER)
                    px = (float)x + ((float)w - lineW) * 0.5f;
                else if (style.align == FONT_ALIGN_RIGHT)
                    px = (float)x + (float)w - lineW;

                Font_DrawStyledText(font, px, py, style, lines[i].c_str());
                py += (font->yDown ? lineAdvance : -lineAdvance);
            }
            return;
        }

        font->DrawWrappedInRectScaled(
            r,
            scale,
            style.color,
            (winfont::Font::Align)style.align,
            (winfont::Font::VAlign)style.vAlign,
            text
        );
        return;
    }

    if (style.useOutline || style.useShadow)
    {
        float textW = font->MeasureTextWidthScaled(text, scale);
        float textH = font->MeasureTextHeightScaled(text, scale);

        float drawX = (float)x;
        float drawY = (float)y;

        if (style.align == FONT_ALIGN_CENTER)
            drawX = (float)x + ((float)w - textW) * 0.5f;
        else if (style.align == FONT_ALIGN_RIGHT)
            drawX = (float)x + (float)w - textW;

        if (style.vAlign == FONT_VALIGN_MIDDLE)
            drawY = (float)y + ((float)h - textH) * 0.5f;
        else if (style.vAlign == FONT_VALIGN_BOTTOM)
            drawY = (float)y + (float)h - textH;

        Font_DrawStyledText(font, drawX, drawY, style, text);
        return;
    }

    font->DrawInRectScaled(
        r,
        scale,
        style.color,
        (winfont::Font::Align)style.align,
        (winfont::Font::VAlign)style.vAlign,
        text
    );
}

static inline void Font_PrintStyled(FontHandle font, int x, int y, const TextStyle& style, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    Font_DrawStyledText(font, (float)x, (float)y, style, buf);
}

static inline void Font_PrintStyledAligned(FontHandle font, int x, int y, const TextStyle& style, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    Font_DrawStyledAlignedText(font, (float)x, (float)y, style, buf);
}

static inline void Font_PrintStyledInBox(FontHandle font, int x, int y, int w, int h, const TextStyle& style, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    Font_DrawStyledInBox(font, x, y, w, h, style, buf);
}

static inline TextStyle MakeNormalTextStyle(Vec4 color = Vec4{ 1.0f, 1.0f, 1.0f, 1.0f })
{
    TextStyle s;
    s.color = color;
    return s;
}

static inline TextStyle MakeShadowTextStyle(
    Vec4 color,
    Vec4 shadowColor = Vec4{ 0.0f, 0.0f, 0.0f, 0.75f },
    float dx = 1.0f,
    float dy = 1.0f)
{
    TextStyle s;
    s.color = color;
    s.useShadow = true;
    s.shadowColor = shadowColor;
    s.shadowDx = dx;
    s.shadowDy = dy;
    return s;
}

static inline TextStyle MakeOutlineTextStyle(
    Vec4 color,
    Vec4 outlineColor = Vec4{ 0.0f, 0.0f, 0.0f, 1.0f },
    float thickness = 1.0f)
{
    TextStyle s;
    s.color = color;
    s.useOutline = true;
    s.outlineColor = outlineColor;
    s.outlineThickness = thickness;
    return s;
}

static inline TextStyle MakeWrappedTextStyle(Vec4 color, float wrapWidth)
{
    TextStyle s;
    s.color = color;
    s.wrapWidth = wrapWidth;
    return s;
}

// -----------------------------------------------------------------------------
// GameTextStyles
// -----------------------------------------------------------------------------

struct GameTextStyles
{
    TextStyle hud;
    TextStyle title;
    TextStyle menu;
    TextStyle menuSelected;
    TextStyle body;
    TextStyle tooltip;
    TextStyle debug;

    void ResetDefaults()
    {
        hud = MakeShadowTextStyle(
            Vec4{ 1.0f, 1.0f, 1.0f, 1.0f },
            Vec4{ 0.0f, 0.0f, 0.0f, 0.80f },
            2.0f, 2.0f
        );
        hud.align = FONT_ALIGN_LEFT;
        hud.vAlign = FONT_VALIGN_TOP;

        title = MakeOutlineTextStyle(
            Vec4{ 1.0f, 0.95f, 0.25f, 1.0f },
            Vec4{ 0.0f, 0.0f, 0.0f, 1.0f },
            2.0f
        );
        title.align = FONT_ALIGN_CENTER;
        title.vAlign = FONT_VALIGN_TOP;

        menu = MakeShadowTextStyle(
            Vec4{ 1.0f, 1.0f, 1.0f, 1.0f },
            Vec4{ 0.0f, 0.0f, 0.0f, 0.70f },
            1.0f, 1.0f
        );
        menu.align = FONT_ALIGN_CENTER;
        menu.vAlign = FONT_VALIGN_MIDDLE;

        menuSelected = MakeOutlineTextStyle(
            Vec4{ 1.0f, 0.92f, 0.35f, 1.0f },
            Vec4{ 0.0f, 0.0f, 0.0f, 1.0f },
            1.0f
        );
        menuSelected.align = FONT_ALIGN_CENTER;
        menuSelected.vAlign = FONT_VALIGN_MIDDLE;

        body = MakeNormalTextStyle(Vec4{ 0.95f, 0.95f, 0.95f, 1.0f });
        body.align = FONT_ALIGN_LEFT;
        body.vAlign = FONT_VALIGN_TOP;

        tooltip = MakeShadowTextStyle(
            Vec4{ 1.0f, 1.0f, 0.90f, 1.0f },
            Vec4{ 0.0f, 0.0f, 0.0f, 0.85f },
            1.0f, 1.0f
        );
        tooltip.align = FONT_ALIGN_LEFT;
        tooltip.vAlign = FONT_VALIGN_TOP;
        tooltip.wrapWidth = 260.0f;

        debug = MakeNormalTextStyle(Vec4{ 0.25f, 1.0f, 0.25f, 1.0f });
        debug.align = FONT_ALIGN_LEFT;
        debug.vAlign = FONT_VALIGN_TOP;
    }

    void SetWrapWidth(float wrapWidth)
    {
        body.wrapWidth = wrapWidth;
        tooltip.wrapWidth = wrapWidth;
    }

    void SetBodyWrapWidth(float wrapWidth)    { body.wrapWidth = wrapWidth; }
    void SetTooltipWrapWidth(float wrapWidth) { tooltip.wrapWidth = wrapWidth; }

    void SetShadowOffsets(float dx, float dy)
    {
        hud.shadowDx = dx;     hud.shadowDy = dy;
        menu.shadowDx = dx;    menu.shadowDy = dy;
        tooltip.shadowDx = dx; tooltip.shadowDy = dy;
    }

    void SetOutlineThickness(float thickness)
    {
        title.outlineThickness = thickness;
        menuSelected.outlineThickness = thickness;
    }

    void SetAlpha(float alpha)
    {
        hud.color.a = alpha;
        title.color.a = alpha;
        menu.color.a = alpha;
        menuSelected.color.a = alpha;
        body.color.a = alpha;
        tooltip.color.a = alpha;
        debug.color.a = alpha;
    }
};

static inline GameTextStyles MakeDefaultGameTextStyles()
{
    GameTextStyles s;
    s.ResetDefaults();
    return s;
}

static inline void GameTextPrintHUD(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    StartTextMode(fonts.hud, mvp);
    Font_DrawStyledText(fonts.hud, (float)x, (float)y, styles.hud, buf);
    EndTextMode(fonts.hud);
}

static inline void GameTextPrintTitle(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    StartTextMode(fonts.title, mvp);
    Font_DrawStyledAlignedText(fonts.title, (float)x, (float)y, styles.title, buf);
    EndTextMode(fonts.title);
}

static inline void GameTextPrintMenuInBox(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, int w, int h, bool selected, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    const TextStyle& style = selected ? styles.menuSelected : styles.menu;
    StartTextMode(fonts.ui, mvp);
    Font_DrawStyledInBox(fonts.ui, x, y, w, h, style, buf);
    EndTextMode(fonts.ui);
}

static inline void GameTextPrintBodyInBox(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, int w, int h, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    StartTextMode(fonts.ui, mvp);
    Font_DrawStyledInBox(fonts.ui, x, y, w, h, styles.body, buf);
    EndTextMode(fonts.ui);
}

static inline void GameTextPrintTooltipInBox(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, int w, int h, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    StartTextMode(fonts.ui, mvp);
    Font_DrawStyledInBox(fonts.ui, x, y, w, h, styles.tooltip, buf);
    EndTextMode(fonts.ui);
}

static inline void GameTextPrintDebug(const UIFontSet& fonts, const GameTextStyles& styles, const aae::math::mat4& mvp, int x, int y, const char* fmt, ...)
{
    WINFONT_VSNPRINTF_BUF(buf, fmt);
    StartTextMode(fonts.debug, mvp);
    Font_DrawStyledText(fonts.debug, (float)x, (float)y, styles.debug, buf);
    EndTextMode(fonts.debug);
}

// -----------------------------------------------------------------------------
// GameStyledTextPass
// Batched theme-aware text pass with persistent clip rects across font switches.
// -----------------------------------------------------------------------------

struct GameStyledTextPass
{
    ScopedGameTextPass pass;
    const GameTextStyles* styles = nullptr;
    std::vector<winfont::ClipRect> clipRects;

    GameStyledTextPass(
        const UIFontSet& fonts,
        const GameTextStyles& inStyles,
        const aae::math::mat4& mvp,
        GameFontSlot startSlot = GAME_FONT_UI)
        : pass(fonts, mvp, startSlot)
        , styles(&inStyles)
    {
    }

    ~GameStyledTextPass()
    {
        ClearClipRects();
    }

    FontHandle CurrentFont() const
    {
        return pass.CurrentFont();
    }

    void ReapplyClipRects()
    {
        FontHandle font = CurrentFont();
        if (!font)
            return;

        Font_ClearClipRects(font);

        for (size_t i = 0; i < clipRects.size(); ++i)
        {
            Font_PushClipRect(
                font,
                clipRects[i].x,
                clipRects[i].y,
                clipRects[i].w,
                clipRects[i].h
            );
        }
    }

    void Use(GameFontSlot slot)
    {
        FontHandle before = CurrentFont();
        pass.Switch(slot);
        FontHandle after = CurrentFont();

        if (after && after != before && !clipRects.empty())
            ReapplyClipRects();
    }

    void UI()         { Use(GAME_FONT_UI); }
    void HUD()        { Use(GAME_FONT_HUD); }
    void TitleFont()  { Use(GAME_FONT_TITLE); }
    void DebugFont()  { Use(GAME_FONT_DEBUG); }

    void PrintStyle(FontHandle font, const TextStyle& style, int x, int y, const char* fmt, va_list va)
    {
        char buf[4096];
#if defined(_MSC_VER)
        _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, va);
#else
        vsnprintf(buf, sizeof(buf), fmt, va);
#endif
        Font_DrawStyledText(font, (float)x, (float)y, style, buf);
    }

    void PrintStyleAligned(FontHandle font, const TextStyle& style, int x, int y, const char* fmt, va_list va)
    {
        char buf[4096];
#if defined(_MSC_VER)
        _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, va);
#else
        vsnprintf(buf, sizeof(buf), fmt, va);
#endif
        Font_DrawStyledAlignedText(font, (float)x, (float)y, style, buf);
    }

    void PrintStyleInBox(FontHandle font, const TextStyle& style, int x, int y, int w, int h, const char* fmt, va_list va)
    {
        char buf[4096];
#if defined(_MSC_VER)
        _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, va);
#else
        vsnprintf(buf, sizeof(buf), fmt, va);
#endif
        Font_DrawStyledInBox(font, x, y, w, h, style, buf);
    }

    void HUD(int x, int y, const char* fmt, ...)
    {
        Use(GAME_FONT_HUD);
        va_list va; va_start(va, fmt);
        PrintStyle(CurrentFont(), styles->hud, x, y, fmt, va);
        va_end(va);
    }

    void Title(int x, int y, const char* fmt, ...)
    {
        Use(GAME_FONT_TITLE);
        va_list va; va_start(va, fmt);
        PrintStyleAligned(CurrentFont(), styles->title, x, y, fmt, va);
        va_end(va);
    }

    void Menu(int x, int y, int w, int h, const char* fmt, ...)
    {
        Use(GAME_FONT_UI);
        va_list va; va_start(va, fmt);
        PrintStyleInBox(CurrentFont(), styles->menu, x, y, w, h, fmt, va);
        va_end(va);
    }

    void MenuSelected(int x, int y, int w, int h, const char* fmt, ...)
    {
        Use(GAME_FONT_UI);
        va_list va; va_start(va, fmt);
        PrintStyleInBox(CurrentFont(), styles->menuSelected, x, y, w, h, fmt, va);
        va_end(va);
    }

    void Body(int x, int y, const char* fmt, ...)
    {
        Use(GAME_FONT_UI);
        va_list va; va_start(va, fmt);
        PrintStyle(CurrentFont(), styles->body, x, y, fmt, va);
        va_end(va);
    }

    void BodyBox(int x, int y, int w, int h, const char* fmt, ...)
    {
        Use(GAME_FONT_UI);
        va_list va; va_start(va, fmt);
        PrintStyleInBox(CurrentFont(), styles->body, x, y, w, h, fmt, va);
        va_end(va);
    }

    void Tooltip(int x, int y, int w, int h, const char* fmt, ...)
    {
        Use(GAME_FONT_UI);
        va_list va; va_start(va, fmt);
        PrintStyleInBox(CurrentFont(), styles->tooltip, x, y, w, h, fmt, va);
        va_end(va);
    }

    void Debug(int x, int y, const char* fmt, ...)
    {
        Use(GAME_FONT_DEBUG);
        va_list va; va_start(va, fmt);
        PrintStyle(CurrentFont(), styles->debug, x, y, fmt, va);
        va_end(va);
    }

    void Styled(const TextStyle& style, int x, int y, const char* fmt, ...)
    {
        va_list va; va_start(va, fmt);
        PrintStyle(CurrentFont(), style, x, y, fmt, va);
        va_end(va);
    }

    void StyledAligned(const TextStyle& style, int x, int y, const char* fmt, ...)
    {
        va_list va; va_start(va, fmt);
        PrintStyleAligned(CurrentFont(), style, x, y, fmt, va);
        va_end(va);
    }

    void StyledBox(const TextStyle& style, int x, int y, int w, int h, const char* fmt, ...)
    {
        va_list va; va_start(va, fmt);
        PrintStyleInBox(CurrentFont(), style, x, y, w, h, fmt, va);
        va_end(va);
    }

    void PushClipRect(int x, int y, int w, int h)
    {
        winfont::ClipRect r(x, y, w, h);
        clipRects.push_back(r);

        FontHandle font = CurrentFont();
        if (font)
            Font_PushClipRect(font, x, y, w, h);
    }

    void PopClipRect()
    {
        if (clipRects.empty())
            return;

        clipRects.pop_back();

        FontHandle font = CurrentFont();
        if (!font)
            return;

        Font_ClearClipRects(font);

        for (size_t i = 0; i < clipRects.size(); ++i)
        {
            Font_PushClipRect(
                font,
                clipRects[i].x,
                clipRects[i].y,
                clipRects[i].w,
                clipRects[i].h
            );
        }
    }

    void ClearClipRects()
    {
        FontHandle font = CurrentFont();
        if (font)
            Font_ClearClipRects(font);

        clipRects.clear();
    }
};

// -----------------------------------------------------------------------------
// GameTextClipScope
// -----------------------------------------------------------------------------

struct GameTextClipScope
{
    GameStyledTextPass* text = nullptr;
    bool active = false;

    GameTextClipScope(GameStyledTextPass& inText, int x, int y, int w, int h)
        : text(&inText)
        , active(true)
    {
        text->PushClipRect(x, y, w, h);
    }

    ~GameTextClipScope()
    {
        if (active && text)
            text->PopClipRect();
    }

    GameTextClipScope(const GameTextClipScope&) = delete;
    GameTextClipScope& operator=(const GameTextClipScope&) = delete;

    GameTextClipScope(GameTextClipScope&& other) noexcept
        : text(other.text)
        , active(other.active)
    {
        other.text = nullptr;
        other.active = false;
    }

    GameTextClipScope& operator=(GameTextClipScope&& other) noexcept
    {
        if (this != &other)
        {
            if (active && text)
                text->PopClipRect();

            text = other.text;
            active = other.active;

            other.text = nullptr;
            other.active = false;
        }
        return *this;
    }

    void Release()
    {
        active = false;
        text = nullptr;
    }
};

// -----------------------------------------------------------------------------
// GameTextPanel
// -----------------------------------------------------------------------------

struct GameTextPanel
{
    GameStyledTextPass* text = nullptr;

    int x = 0, y = 0, w = 0, h = 0;

    int padLeft = 12;
    int padRight = 12;
    int padTop = 12;
    int padBottom = 12;

    int titleHeight = 0;
    int footerHeight = 0;
    int itemSpacing = 6;

    GameTextClipScope clipScope;
    bool useClip = true;

    GameTextPanel(GameStyledTextPass& inText, int inX, int inY, int inW, int inH, bool clipToPanel = true)
        : text(&inText)
        , x(inX), y(inY), w(inW), h(inH)
        , clipScope(inText, inX, inY, inW, inH)
        , useClip(clipToPanel)
    {
        if (!useClip)
            clipScope.Release();
    }

    void SetPadding(int all)
    {
        padLeft = all; padRight = all; padTop = all; padBottom = all;
    }

    void SetPadding(int horizontal, int vertical)
    {
        padLeft = horizontal; padRight = horizontal;
        padTop = vertical;    padBottom = vertical;
    }

    void SetPadding(int left, int top, int right, int bottom)
    {
        padLeft = left; padTop = top; padRight = right; padBottom = bottom;
    }

    void SetTitleHeight(int value)  { titleHeight = value; }
    void SetFooterHeight(int value) { footerHeight = value; }
    void SetItemSpacing(int value)  { itemSpacing = value; }

    int InnerX() const { return x + padLeft; }
    int InnerY() const { return y + padTop; }
    int InnerW() const { int v = w - padLeft - padRight; return (v > 0) ? v : 0; }
    int InnerH() const { int v = h - padTop - padBottom; return (v > 0) ? v : 0; }

    int TitleX() const { return InnerX(); }
    int TitleY() const { return InnerY(); }
    int TitleW() const { return InnerW(); }
    int TitleH() const { return titleHeight; }

    int BodyX() const { return InnerX(); }
    int BodyY() const { return InnerY() + titleHeight + ((titleHeight > 0) ? itemSpacing : 0); }
    int BodyW() const { return InnerW(); }

    int BodyH() const
    {
        int usedTop = titleHeight + ((titleHeight > 0) ? itemSpacing : 0);
        int usedBottom = footerHeight + ((footerHeight > 0) ? itemSpacing : 0);
        int v = InnerH() - usedTop - usedBottom;
        return (v > 0) ? v : 0;
    }

    int FooterX() const { return InnerX(); }
    int FooterY() const { return y + h - padBottom - footerHeight; }
    int FooterW() const { return InnerW(); }
    int FooterH() const { return footerHeight; }

    winfont::Rect OuterRect()  const { return winfont::Rect((float)x, (float)y, (float)w, (float)h); }
    winfont::Rect InnerRect()  const { return winfont::Rect((float)InnerX(),  (float)InnerY(),  (float)InnerW(),  (float)InnerH());  }
    winfont::Rect TitleRect()  const { return winfont::Rect((float)TitleX(),  (float)TitleY(),  (float)TitleW(),  (float)TitleH());  }
    winfont::Rect BodyRect()   const { return winfont::Rect((float)BodyX(),   (float)BodyY(),   (float)BodyW(),   (float)BodyH());   }
    winfont::Rect FooterRect() const { return winfont::Rect((float)FooterX(), (float)FooterY(), (float)FooterW(), (float)FooterH()); }

    void PushInnerClip()  { if (text) text->PushClipRect(InnerX(),  InnerY(),  InnerW(),  InnerH());  }
    void PushTitleClip()  { if (text) text->PushClipRect(TitleX(),  TitleY(),  TitleW(),  TitleH());  }
    void PushBodyClip()   { if (text) text->PushClipRect(BodyX(),   BodyY(),   BodyW(),   BodyH());   }
    void PushFooterClip() { if (text) text->PushClipRect(FooterX(), FooterY(), FooterW(), FooterH()); }
    void PopClip()        { if (text) text->PopClipRect(); }

    void Title(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_TITLE);
        Font_DrawStyledInBox(
            text->CurrentFont(),
            TitleX(), TitleY(), TitleW(), TitleH(),
            text->styles->title,
            buf
        );
    }

    void HUD(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_HUD);
        Font_DrawStyledText(
            text->CurrentFont(),
            (float)InnerX(),
            (float)InnerY(),
            text->styles->hud,
            buf
        );
    }

    void Debug(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_DEBUG);
        Font_DrawStyledText(
            text->CurrentFont(),
            (float)InnerX(),
            (float)InnerY(),
            text->styles->debug,
            buf
        );
    }

    void Body(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_UI);
        Font_DrawStyledInBox(
            text->CurrentFont(),
            BodyX(), BodyY(), BodyW(), BodyH(),
            text->styles->body,
            buf
        );
    }

    void Tooltip(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_UI);
        Font_DrawStyledInBox(
            text->CurrentFont(),
            BodyX(), BodyY(), BodyW(), BodyH(),
            text->styles->tooltip,
            buf
        );
    }

    void Footer(const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        text->Use(GAME_FONT_UI);
        Font_DrawStyledInBox(
            text->CurrentFont(),
            FooterX(), FooterY(), FooterW(), FooterH(),
            text->styles->menu,
            buf
        );
    }

    void MenuItem(int localY, int itemH, bool selected, const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        const TextStyle& style = selected ? text->styles->menuSelected : text->styles->menu;

        text->Use(GAME_FONT_UI);
        Font_DrawStyledInBox(
            text->CurrentFont(),
            BodyX(),
            BodyY() + localY,
            BodyW(),
            itemH,
            style,
            buf
        );
    }

    void StyledInBody(const TextStyle& style, const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        Font_DrawStyledInBox(
            text->CurrentFont(),
            BodyX(), BodyY(), BodyW(), BodyH(),
            style,
            buf
        );
    }

    void StyledInFooter(const TextStyle& style, const char* fmt, ...)
    {
        if (!text) return;
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        Font_DrawStyledInBox(
            text->CurrentFont(),
            FooterX(), FooterY(), FooterW(), FooterH(),
            style,
            buf
        );
    }
};

// -----------------------------------------------------------------------------
// ScrollTextBox
// -----------------------------------------------------------------------------

struct ScrollTextBox
{
    Rect2D rect;
    int padding = 8;
    std::string text;
    float scrollY = 0.0f;
    float scrollSpeed = 24.0f;
    bool showScrollbar = true;
    int scrollbarWidth = 10;

    bool  isDragging = false;
    float dragStartMouseY = 0.0f;
    float dragStartScrollY = 0.0f;

    void SetRect(float x, float y, float w, float h)
    {
        rect = Rect2D(x, y, w, h);
    }

    void SetText(const std::string& s)
    {
        text = s;
    }

    Rect2D ContentRect() const
    {
        float w = rect.width - (float)(padding * 2);
        float h = rect.height - (float)(padding * 2);
        if (showScrollbar)
            w -= (float)(scrollbarWidth + 4);
        if (w < 0.0f) w = 0.0f;
        if (h < 0.0f) h = 0.0f;
        return Rect2D(
            rect.x + (float)padding,
            rect.y + (float)padding,
            w,
            h
        );
    }

    float GetContentHeight(FontHandle font, const TextStyle& style) const
    {
        if (!font)
            return 0.0f;
        Rect2D cr = ContentRect();
        float scale = style.useScaleOverride ? style.scale : font->drawScale;
        float wrapWidth = (style.wrapWidth > 0.0f) ? style.wrapWidth : cr.width;
        return Font_MeasureWrappedHeightScaled(font, text.c_str(), wrapWidth, scale);
    }

    float GetMaxScroll(FontHandle font, const TextStyle& style) const
    {
        Rect2D cr = ContentRect();
        float contentHeight = GetContentHeight(font, style);
        float maxScroll = contentHeight - cr.height;
        return (maxScroll > 0.0f) ? maxScroll : 0.0f;
    }

    void ClampScroll(FontHandle font, const TextStyle& style)
    {
        float maxScroll = GetMaxScroll(font, style);
        if (scrollY < 0.0f) scrollY = 0.0f;
        if (scrollY > maxScroll) scrollY = maxScroll;
    }

    void Draw(GameStyledTextPass& textPass, FontHandle font, const TextStyle& style)
    {
        if (!font)
            return;
        Rect2D cr = ContentRect();
        GameTextClipScope clip(
            textPass,
            (int)cr.x,
            (int)cr.y,
            (int)cr.width,
            (int)cr.height
        );
        TextStyle drawStyle = style;
        if (drawStyle.wrapWidth <= 0.0f)
            drawStyle.wrapWidth = cr.width;
        Font_DrawStyledInBox(
            font,
            (int)cr.x,
            (int)(cr.y - scrollY),
            (int)cr.width,
            (int)(GetContentHeight(font, drawStyle) + 8.0f),
            drawStyle,
            text.c_str()
        );
    }

    Rect2D GetScrollbarTrackRect() const
    {
        return Rect2D(
            rect.x + rect.width - (float)scrollbarWidth - 2.0f,
            rect.y + (float)padding,
            (float)scrollbarWidth,
            rect.height - (float)(padding * 2)
        );
    }

    Rect2D GetScrollbarThumbRect(FontHandle font, const TextStyle& style) const
    {
        Rect2D track = GetScrollbarTrackRect();
        float contentHeight = GetContentHeight(font, style);
        Rect2D cr = ContentRect();
        if (contentHeight <= 0.0f || contentHeight <= cr.height)
            return Rect2D(track.x, track.y, track.width, track.height);
        float ratio = cr.height / contentHeight;
        float thumbH = track.height * ratio;
        if (thumbH < 16.0f) thumbH = 16.0f;
        if (thumbH > track.height) thumbH = track.height;
        float maxScroll = GetMaxScroll(font, style);
        float t = (maxScroll > 0.0f) ? (scrollY / maxScroll) : 0.0f;
        float thumbY = track.y + (track.height - thumbH) * t;
        return Rect2D(track.x, thumbY, track.width, thumbH);
    }
};

// -----------------------------------------------------------------------------
// PanelCursor
// Flow layout helper for GameTextPanel.
// -----------------------------------------------------------------------------

struct PanelCursor
{
    GameTextPanel* panel = nullptr;

    int cursorX = 0;
    int cursorY = 0;
    int contentW = 0;

    int lineGap = 6;
    int itemGap = 8;

    PanelCursor() = default;

    explicit PanelCursor(GameTextPanel& p)
    {
        Reset(p);
    }

    void Reset(GameTextPanel& p)
    {
        panel = &p;
        cursorX = p.BodyX();
        cursorY = p.BodyY();
        contentW = p.BodyW();
    }

    int X() const { return cursorX; }
    int Y() const { return cursorY; }
    int W() const { return contentW; }

    void SetX(int x)          { cursorX = x; }
    void SetY(int y)          { cursorY = y; }
    void SetWidth(int w)      { contentW = w; }
    void SetLineGap(int v)    { lineGap = v; }
    void SetItemGap(int v)    { itemGap = v; }

    void Advance(int amount)  { cursorY += amount; }
    void Gap()                { cursorY += itemGap; }
    void LineBreak(int lineH) { cursorY += lineH + lineGap; }

    Rect2D MakeRect(int h) const
    {
        return Rect2D((float)cursorX, (float)cursorY, (float)contentW, (float)h);
    }

    Rect2D MakeRect(int w, int h) const
    {
        return Rect2D((float)cursorX, (float)cursorY, (float)w, (float)h);
    }

    Rect2D Reserve(int h)
    {
        Rect2D r((float)cursorX, (float)cursorY, (float)contentW, (float)h);
        cursorY += h + itemGap;
        return r;
    }

    Rect2D Reserve(int w, int h)
    {
        Rect2D r((float)cursorX, (float)cursorY, (float)w, (float)h);
        cursorY += h + itemGap;
        return r;
    }

    Rect2D ReserveCentered(int w, int h)
    {
        int px = cursorX + (contentW - w) / 2;
        Rect2D r((float)px, (float)cursorY, (float)w, (float)h);
        cursorY += h + itemGap;
        return r;
    }

    Rect2D ReserveRight(int w, int h)
    {
        int px = cursorX + contentW - w;
        Rect2D r((float)px, (float)cursorY, (float)w, (float)h);
        cursorY += h + itemGap;
        return r;
    }

    Rect2D Spacer(int h)
    {
        return Reserve(h);
    }
};

// -----------------------------------------------------------------------------
// PanelRowCursor
// Row / two-column layout helper for GameTextPanel.
// -----------------------------------------------------------------------------

struct PanelRowCursor
{
    GameTextPanel* panel = nullptr;

    int x = 0;
    int y = 0;
    int w = 0;
    int rowH = 32;
    int rowGap = 8;
    int columnGap = 12;

    float leftFraction = 0.5f;

    PanelRowCursor() = default;

    explicit PanelRowCursor(GameTextPanel& p)
    {
        Reset(p);
    }

    void Reset(GameTextPanel& p)
    {
        panel = &p;
        x = p.BodyX();
        y = p.BodyY();
        w = p.BodyW();
        rowH = 32;
        rowGap = 8;
        columnGap = 12;
        leftFraction = 0.5f;
    }

    void SetPosition(int px, int py) { x = px; y = py; }
    void SetWidth(int pw)            { w = pw; }
    void SetRowHeight(int h)         { rowH = h; }
    void SetRowGap(int g)            { rowGap = g; }
    void SetColumnGap(int g)         { columnGap = g; }

    void SetLeftFraction(float f)
    {
        if (f < 0.1f) f = 0.1f;
        if (f > 0.9f) f = 0.9f;
        leftFraction = f;
    }

    void Advance()          { y += rowH + rowGap; }
    void Advance(int amount){ y += amount; }

    int LeftWidth() const
    {
        int lw = (int)((float)w * leftFraction) - (columnGap / 2);
        return (lw > 0) ? lw : 0;
    }

    int RightWidth() const
    {
        int rw = w - LeftWidth() - columnGap;
        return (rw > 0) ? rw : 0;
    }

    Rect2D FullRect() const
    {
        return Rect2D((float)x, (float)y, (float)w, (float)rowH);
    }

    Rect2D LeftRect() const
    {
        return Rect2D((float)x, (float)y, (float)LeftWidth(), (float)rowH);
    }

    Rect2D RightRect() const
    {
        return Rect2D(
            (float)(x + LeftWidth() + columnGap),
            (float)y,
            (float)RightWidth(),
            (float)rowH
        );
    }

    Rect2D ReserveFull()
    {
        Rect2D r = FullRect();
        Advance();
        return r;
    }

    void DrawLeft(GameStyledTextPass& textPass, const TextStyle& style, const char* fmt, ...)
    {
        WINFONT_VSNPRINTF_BUF(buf, fmt);
        Rect2D r = LeftRect();
        Font_DrawStyledInBox(
            textPass.CurrentFont(),
            (int)r.x, (int)r.y, (int)r.width, (int)r.height,
            style,
            buf
        );
    }

    void DrawRight(GameStyledTextPass& textPass, const TextStyle& style, const char* fmt, ...)
    {
        WINFONT_VSNPRINTF_BUF(buf, fmt);
        Rect2D r = RightRect();
        Font_DrawStyledInBox(
            textPass.CurrentFont(),
            (int)r.x, (int)r.y, (int)r.width, (int)r.height,
            style,
            buf
        );
    }

    void DrawRow(
        GameStyledTextPass& textPass,
        const TextStyle& leftStyle,
        const TextStyle& rightStyle,
        const char* leftText,
        const char* rightText)
    {
        if (leftText)
        {
            Rect2D lr = LeftRect();
            Font_DrawStyledInBox(
                textPass.CurrentFont(),
                (int)lr.x, (int)lr.y, (int)lr.width, (int)lr.height,
                leftStyle,
                leftText
            );
        }

        if (rightText)
        {
            Rect2D rr = RightRect();
            Font_DrawStyledInBox(
                textPass.CurrentFont(),
                (int)rr.x, (int)rr.y, (int)rr.width, (int)rr.height,
                rightStyle,
                rightText
            );
        }

        Advance();
    }

    void DrawLabelValue(
        GameStyledTextPass& textPass,
        const TextStyle& labelStyle,
        const TextStyle& valueStyle,
        const char* label,
        const char* value)
    {
        DrawRow(textPass, labelStyle, valueStyle, label, value);
    }

    void DrawMenuValueRow(
        GameStyledTextPass& textPass,
        const TextStyle& leftStyle,
        const TextStyle& rightStyle,
        const char* leftText,
        const char* rightText)
    {
        DrawRow(textPass, leftStyle, rightStyle, leftText, rightText);
    }

    Rect2D DrawCenteredButton(
        GameStyledTextPass& textPass,
        const TextStyle& style,
        int buttonW,
        const char* fmt, ...)
    {
        WINFONT_VSNPRINTF_BUF(buf, fmt);

        int px = x + (w - buttonW) / 2;
        Rect2D r((float)px, (float)y, (float)buttonW, (float)rowH);

        Font_DrawStyledInBox(
            textPass.CurrentFont(),
            (int)r.x, (int)r.y, (int)r.width, (int)r.height,
            style,
            buf
        );

        Advance();
        return r;
    }

    void DrawDualButtons(
        GameStyledTextPass& textPass,
        const TextStyle& leftStyle,
        const TextStyle& rightStyle,
        int buttonW,
        const char* leftText,
        const char* rightText,
        Rect2D* outLeftRect = nullptr,
        Rect2D* outRightRect = nullptr)
    {
        int totalW = buttonW * 2 + columnGap;
        int startX = x + (w - totalW) / 2;

        Rect2D leftR ((float)startX,                           (float)y, (float)buttonW, (float)rowH);
        Rect2D rightR((float)(startX + buttonW + columnGap),   (float)y, (float)buttonW, (float)rowH);

        if (leftText)
        {
            Font_DrawStyledInBox(
                textPass.CurrentFont(),
                (int)leftR.x, (int)leftR.y, (int)leftR.width, (int)leftR.height,
                leftStyle,
                leftText
            );
        }

        if (rightText)
        {
            Font_DrawStyledInBox(
                textPass.CurrentFont(),
                (int)rightR.x, (int)rightR.y, (int)rightR.width, (int)rightR.height,
                rightStyle,
                rightText
            );
        }

        if (outLeftRect)  *outLeftRect  = leftR;
        if (outRightRect) *outRightRect = rightR;

        Advance();
    }
};
