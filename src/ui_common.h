#pragma once
// Shared look & feel for the KliffLite menu screens (Wardrobe, Character):
// palette, text helpers, controller glyphs, hint bar, color wheel, header tabs,
// toasts. Portable (ImGui draw lists only) so screens can be rendered offline.
#include <imgui.h>
#include <cstdint>
#include "i18n.h"

namespace uic
{
    struct Rgb { uint8_t r, g, b; };
    struct Fonts { ImFont* body; ImFont* small; ImFont* title; ImFont* big; ImFont* caps = nullptr; ImFont* tab = nullptr; };   // 4.3.21: caps = Cinzel labels

    extern Fonts F;
    extern float S;
    extern float GW;   // 4.4.7: game window width (the right-hand menu strip ends here); = menu strip width when there is no room for it

    // rocket13: Winged Kliff banner palette - storm-sky panel, silver lettering, gold trim, lightning-blue highlight
    constexpr ImU32 kPanel      = IM_COL32(10, 10, 10, 220);   // 4.3.21: blue glass
    constexpr ImU32 kPanelHi    = IM_COL32(34, 34, 34, 235);
    constexpr ImU32 kGold       = IM_COL32(201, 164, 92, 255);
    constexpr ImU32 kGoldSoft   = IM_COL32(201, 164, 92, 125);
    constexpr ImU32 kGoldFaint  = IM_COL32(160, 160, 160, 60);   // 4.3.21: thin blue edge
    constexpr ImU32 kText       = IM_COL32(243, 237, 224, 255);
    constexpr ImU32 kTextDim    = IM_COL32(185, 178, 164, 255);
    constexpr ImU32 kTextFaint  = IM_COL32(142, 135, 122, 255);
    constexpr ImU32 kLine       = IM_COL32(160, 160, 160, 45);
    constexpr ImU32 kBolt       = IM_COL32(150, 190, 255, 255);   // lightning blue - focused row glow
    constexpr ImU32 kPanelBack  = IM_COL32(4, 4, 4, 245);      // 4.3.21: see-through blue glass
    constexpr ImU32 kShadow     = IM_COL32(0, 0, 0, 150);
    constexpr ImU32 kPadA = IM_COL32(104, 186, 82, 255), kPadB = IM_COL32(214, 78, 64, 255);
    constexpr ImU32 kPadX = IM_COL32(72, 138, 222, 255), kPadY = IM_COL32(232, 190, 64, 255);

    inline ImU32 Alpha(ImU32 c, float a)
    {
        unsigned al = (unsigned)(((c >> IM_COL32_A_SHIFT) & 0xFF) * (a < 0 ? 0 : a > 1 ? 1 : a));
        return (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
    }
    inline ImU32 ColOf(Rgb c, int a = 255) { return IM_COL32(c.r, c.g, c.b, a); }
    inline ImVec2 V(float x, float y) { return ImVec2(x, y); }
    inline bool Same(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

    float TextW(ImFont* f, const char* s);                 // menuattack2l: in the menu language (i18n)
    float TextRawW(ImFont* f, const char* s);              // as given
    void  TextRaw(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, bool shadow = true);
    void  Text(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, bool shadow = true);
    void  TextC(ImDrawList* dl, ImFont* f, float cx, float y, ImU32 col, const char* s);
    float SpacedW(ImFont* f, const char* s, float sp);
    void  Spaced(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, float sp);

    Rgb  FromHsv(float h, float s, float v);
    void ToHsv(Rgb c, float* h, float* s, float* v);

    void  Hatch(ImDrawList* dl, ImVec2 a, ImVec2 b, float round);
    void  Glow(ImDrawList* dl, ImVec2 a, ImVec2 b, float round, ImU32 col, float strength);
    float Glyph(ImDrawList* dl, const char* g, float x, float cy, bool draw = true);

    struct Hint { const char* g1; const char* g2; const char* label; };
    void DrawHintBar(ImDrawList* dl, float W, float H, const Hint* hs, int n);
    void MirrorPanel(ImDrawList* dl, ImVec2 a, ImVec2 b);   // 4.4.8: solid blue, polished mirror finish
    void DrawWheel(ImDrawList* dl, ImVec2 c, float R, float v);
    void DrawBackdrop(ImDrawList* dl, float W, float H);

    // Title with the screen tabs (0 = Wardrobe, 1 = Character).
    void SetTabsEnabled(bool on);
    bool TabsEnabled();
    void DrawHeader(ImDrawList* dl, float W, int active, const char* sub, bool keyboard);

    void Toast(const char* fmt, ...);
    void DrawToast(ImDrawList* dl, float W, float H, float dt);
}
