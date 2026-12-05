// Shared look & feel for the KliffLite menu screens (see ui_common.h).
#include "ui_common.h"
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstring>

namespace uic
{
Fonts F{};
float S = 1.f;
float GW = 0.f;

namespace
{
bool  g_tabs = false;
char  g_toast[512] = {};   // menuattack2l: room for translations
float g_toastT = 0;
}

// menuattack2l: Text / TextW / Spaced show the menu language (i18n.h - looked up by the whole English string,
// unknown strings are drawn as they are). TextRaw / TextRawW draw exactly what they get.
float TextRawW(ImFont* f, const char* s) { return f->CalcTextSizeA(f->FontSize, 1e9f, 0.f, s).x; }
void TextRaw(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, bool shadow)
{
    if (shadow) dl->AddText(f, f->FontSize, V(x + 1.2f * S, y + 1.2f * S), Alpha(kShadow, ((col >> 24) & 0xFF) / 255.f), s);
    dl->AddText(f, f->FontSize, V(x, y), col, s);
}
float TextW(ImFont* f, const char* s) { return TextRawW(f, L(s)); }

void Text(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, bool shadow)
{
    s = L(s);
    if (shadow) dl->AddText(f, f->FontSize, V(x + 1.2f * S, y + 1.2f * S), Alpha(kShadow, ((col >> 24) & 0xFF) / 255.f), s);
    dl->AddText(f, f->FontSize, V(x, y), col, s);
}

void TextC(ImDrawList* dl, ImFont* f, float cx, float y, ImU32 col, const char* s)
{
    Text(dl, f, cx - TextW(f, s) * 0.5f, y, col, s);
}

// one UTF-8 character at a time (menuattack2l: was one byte at a time - broke accented / Cyrillic / CJK letters)
static int U8Len(const char* p)
{
    const unsigned char c = (unsigned char)*p;
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    for (int k = 1; k < n; ++k) if (!p[k]) return k;
    return n;
}
float SpacedW(ImFont* f, const char* s, float sp)
{
    s = L(s);
    float w = 0; char b[8];
    for (const char* p = s; *p;) { const int n = U8Len(p); memcpy(b, p, n); b[n] = 0; w += TextRawW(f, b) + sp; p += n; }
    return w - sp;
}

void Spaced(ImDrawList* dl, ImFont* f, float x, float y, ImU32 col, const char* s, float sp)
{
    s = L(s);
    char b[8];
    for (const char* p = s; *p;) { const int n = U8Len(p); memcpy(b, p, n); b[n] = 0; TextRaw(dl, f, x, y, col, b); x += TextRawW(f, b) + sp; p += n; }
}

Rgb FromHsv(float h, float s, float v)
{
    float r, g, b; ImGui::ColorConvertHSVtoRGB(h, s, v, r, g, b);
    return Rgb{(uint8_t)lroundf(r * 255), (uint8_t)lroundf(g * 255), (uint8_t)lroundf(b * 255)};
}

void ToHsv(Rgb c, float* h, float* s, float* v)
{
    ImGui::ColorConvertRGBtoHSV(c.r / 255.f, c.g / 255.f, c.b / 255.f, *h, *s, *v);
}

void Hatch(ImDrawList* dl, ImVec2 a, ImVec2 b, float round)
{
    dl->AddRectFilled(a, b, IM_COL32(30, 28, 25, 220), round);
    dl->PushClipRect(a, b, true);
    const float step = 6.f * S;
    for (float k = -(b.y - a.y); k < (b.x - a.x); k += step)
        dl->AddLine(V(a.x + k, b.y), V(a.x + k + (b.y - a.y), a.y), IM_COL32(210, 225, 250, 26), 1.f * S);
    dl->PopClipRect();
    dl->AddRect(a, b, IM_COL32(210, 225, 250, 50), round, 0, 1.f * S);
}

void Glow(ImDrawList* dl, ImVec2 a, ImVec2 b, float round, ImU32 col, float strength)
{
    for (int k = 1; k <= 5; ++k)
    {
        const float e = k * 2.2f * S;
        dl->AddRect(V(a.x - e, a.y - e), V(b.x + e, b.y + e), Alpha(col, strength * (0.34f - k * 0.058f)), round + e, 0, 2.2f * S);
    }
}

// Draws a controller/key glyph with its left edge at x, vertically centered on
// cy. Returns its width.
float Glyph(ImDrawList* dl, const char* g, float x, float cy, bool draw)
{
    ImFont* f = F.small;
    const float r = 11.f * S;
    auto face = [&](ImU32 bg, const char* l) {
        if (draw)
        {
            dl->AddCircleFilled(V(x + r, cy), r, bg, 24);
            dl->AddCircle(V(x + r, cy), r, IM_COL32(255, 255, 255, 60), 24, 1.f * S);
            float w = TextRawW(F.small, l);
            dl->AddText(f, f->FontSize, V(x + r - w * 0.5f, cy - f->FontSize * 0.5f), IM_COL32(20, 18, 16, 255), l);
        }
        return 2 * r;
    };
    auto pill = [&](const char* l, float round) {
        float w = TextRawW(f, l) + 12.f * S, hh = 20.f * S;
        if (draw)
        {
            dl->AddRectFilled(V(x, cy - hh * 0.5f), V(x + w, cy + hh * 0.5f), IM_COL32(44, 40, 34, 230), round);
            dl->AddRect(V(x, cy - hh * 0.5f), V(x + w, cy + hh * 0.5f), IM_COL32(236, 226, 206, 170), round, 0, 1.2f * S);
            dl->AddText(f, f->FontSize, V(x + 6.f * S, cy - f->FontSize * 0.5f), kText, l);
        }
        return w;
    };
    auto stick = [&](const char* l) {
        if (draw)
        {
            dl->AddCircleFilled(V(x + r, cy), r, IM_COL32(44, 40, 34, 230), 24);
            dl->AddCircle(V(x + r, cy), r, IM_COL32(236, 226, 206, 170), 24, 1.4f * S);
            dl->AddCircle(V(x + r, cy), r * 0.55f, IM_COL32(236, 226, 206, 90), 20, 1.f * S);
            float w = TextRawW(f, l);
            dl->AddText(f, f->FontSize, V(x + r - w * 0.5f, cy - f->FontSize * 0.5f), kText, l);
        }
        return 2 * r;
    };
    if (!strcmp(g, "A")) return face(kPadA, "A");
    if (!strcmp(g, "B")) return face(kPadB, "B");
    if (!strcmp(g, "X")) return face(kPadX, "X");
    if (!strcmp(g, "Y")) return face(kPadY, "Y");
    if (!strcmp(g, "LS")) return stick("L");
    if (!strcmp(g, "RS")) return stick("R");
    if (!strcmp(g, "L3")) return stick("L3");
    if (!strcmp(g, "R3")) return stick("R3");
    if (!strcmp(g, "LB") || !strcmp(g, "RB")) return pill(g, 4.f * S);
    if (!strcmp(g, "LT") || !strcmp(g, "RT")) return pill(g, 8.f * S);
    if (!strcmp(g, "VIEW")) return pill("View", 10.f * S);
    if (!strcmp(g, "MENU")) return pill("Menu", 10.f * S);
    if (!strncmp(g, "DPAD", 4))
    {
        const float a = 9.5f * S, b = 3.6f * S;
        if (draw)
        {
            const ImVec2 c = V(x + a, cy);
            const ImU32 fill = IM_COL32(236, 226, 206, 220), dim = IM_COL32(236, 226, 206, 70);
            const bool ud = !strcmp(g, "DPAD_UD"), lr = !strcmp(g, "DPAD_LR");
            dl->AddRectFilled(V(c.x - b, c.y - a), V(c.x + b, c.y + a), lr ? dim : fill, 1.5f * S);
            dl->AddRectFilled(V(c.x - a, c.y - b), V(c.x + a, c.y + b), ud ? dim : fill, 1.5f * S);
        }
        return 2 * a;
    }
    return pill(g, 3.f * S);   // keyboard key cap
}

// Black mirror: neutral reflected light over a deep obsidian base; no blue tint.
void MirrorPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
{
    const float h=b.y-a.y,w=b.x-a.x,hz=a.y+h*.38f,r=4*S;
    dl->AddRectFilled(a,b,IM_COL32(3,3,3,253),r);
    dl->AddRectFilledMultiColor(V(a.x+1*S,a.y+r),V(b.x-1*S,hz),
        IM_COL32(32,32,32,252),IM_COL32(38,38,38,252),IM_COL32(7,7,7,253),IM_COL32(5,5,5,253));
    dl->AddRectFilledMultiColor(V(a.x+1*S,hz),V(b.x-1*S,b.y-r),
        IM_COL32(16,16,16,253),IM_COL32(19,19,19,253),IM_COL32(2,2,2,254),IM_COL32(2,2,2,254));
    dl->AddLine(V(a.x+2*S,hz),V(b.x-2*S,hz),IM_COL32(160,160,160,32),1*S);
    const ImVec2 sheen[]={V(a.x+w*.14f,a.y+2*S),V(a.x+w*.40f,a.y+2*S),
        V(a.x+w*.40f-h*.18f,hz),V(a.x+w*.14f-h*.18f,hz)};
    dl->PushClipRect(V(a.x+1*S,a.y+1*S),V(b.x-1*S,b.y-1*S),true);
    dl->AddConvexPolyFilled(sheen,4,IM_COL32(220,220,220,10));dl->PopClipRect();
    dl->AddLine(V(a.x+5*S,a.y+1*S),V(b.x-5*S,a.y+1*S),IM_COL32(185,185,185,90),1*S);
    dl->AddLine(V(a.x+5*S,b.y-1*S),V(b.x-5*S,b.y-1*S),IM_COL32(0,0,0,240),1*S);
}

void DrawHintBar(ImDrawList* dl, float W, float H, const Hint* hs, int n)
{
    const float bh = 72.f * S, y0 = H - bh, cy = y0 + bh * 0.5f;
    MirrorPanel(dl, V(0, y0), V(W, H));   // Neutral black mirror finish
    dl->AddLine(V(0, y0), V(W, y0), kGoldFaint, 1.f * S);
    const float gap = 8.f * S, sep = 28.f * S;
    float total = 0;
    for (int i = 0; i < n; ++i)
    {
        float w = Glyph(dl, hs[i].g1, 0, cy, false);
        if (hs[i].g2) w += 4.f * S + Glyph(dl, hs[i].g2, 0, cy, false);
        total += w + gap + TextW(F.small, hs[i].label) + (i + 1 < n ? sep : 0);
    }
    float x = (W - total) * 0.5f;
    for (int i = 0; i < n; ++i)
    {
        x += Glyph(dl, hs[i].g1, x, cy);
        if (hs[i].g2) { x += 4.f * S; x += Glyph(dl, hs[i].g2, x, cy); }
        x += gap;
        Text(dl, F.small, x, cy - F.small->FontSize * 0.5f, kTextDim, hs[i].label, false);
        x += TextW(F.small, hs[i].label) + sep;
    }
}

void DrawWheel(ImDrawList* dl, ImVec2 c, float R, float v)
{
    const int segs = 120, rings = 12;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(segs * rings * 6, segs * rings * 4);
    for (int k = 0; k < rings; ++k)
    {
        const float r0 = (float)k / rings, r1 = (float)(k + 1) / rings;
        for (int j = 0; j < segs; ++j)
        {
            const float h0 = (float)j / segs, h1 = (float)(j + 1) / segs;
            const float a0 = h0 * 6.2831853f, a1 = h1 * 6.2831853f;
            auto vtx = [&](float r, float h, float a) {
                Rgb col = FromHsv(h >= 1 ? h - 1 : h, r, v);
                dl->PrimWriteVtx(V(c.x + cosf(a) * r * R, c.y - sinf(a) * r * R), uv, ColOf(col));
            };
            const ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
            vtx(r0, h0, a0); vtx(r1, h0, a0); vtx(r1, h1, a1); vtx(r0, h1, a1);
            dl->PrimWriteIdx(i0); dl->PrimWriteIdx((ImDrawIdx)(i0 + 1)); dl->PrimWriteIdx((ImDrawIdx)(i0 + 2));
            dl->PrimWriteIdx(i0); dl->PrimWriteIdx((ImDrawIdx)(i0 + 2)); dl->PrimWriteIdx((ImDrawIdx)(i0 + 3));
        }
    }
    dl->AddCircle(c, R, IM_COL32(12, 10, 8, 255), 96, 2.5f * S);
    dl->AddCircle(c, R + 2.5f * S, kGoldFaint, 96, 1.f * S);
}

void DrawBackdrop(ImDrawList* dl, float W, float H)
{
    const ImU32 dark = IM_COL32(0, 0, 0, 140), clear = IM_COL32(0, 0, 0, 0);
    const float side = 470.f * S;
    dl->AddRectFilledMultiColor(V(0, 0), V(side, H), dark, clear, clear, dark);
    dl->AddRectFilledMultiColor(V(W - side, 0), V(W, H), clear, dark, dark, clear);
    dl->AddRectFilledMultiColor(V(0, 0), V(W, 140 * S), IM_COL32(0, 0, 0, 110), IM_COL32(0, 0, 0, 110), clear, clear);
}

void SetTabsEnabled(bool on) { g_tabs = on; }
bool TabsEnabled() { return g_tabs; }

void DrawHeader(ImDrawList* dl, float W, int active, const char* sub, bool keyboard)
{
    const float sp = 7.f * S, y = 34.f * S, ly = y + F.title->FontSize * 0.55f, d = 4.f * S;
    auto diamond = [&](float px, ImU32 c) { dl->AddQuadFilled(V(px, ly - d), V(px + d, ly), V(px, ly + d), V(px - d, ly), c); };
    if (!g_tabs)
    {
        const char* t = active == 1 ? "CHARACTER" : "WARDROBE";
        const float tw = SpacedW(F.title, t, sp), x = (W - tw) * 0.5f;
        Spaced(dl, F.title, x, y, kGold, t, sp);
        dl->AddLine(V(x - 150 * S, ly), V(x - 24 * S, ly), kGoldSoft, 1.f * S);
        dl->AddLine(V(x + tw + 24 * S, ly), V(x + tw + 150 * S, ly), kGoldSoft, 1.f * S);
        diamond(x - 16 * S, kGold); diamond(x + tw + 16 * S, kGold);
    }
    else
    {
        const char* names[2] = {"WARDROBE", "CHARACTER"};
        const float w0 = SpacedW(F.title, names[0], sp), w1 = SpacedW(F.title, names[1], sp), gap = 96.f * S;
        const float total = w0 + gap + w1, x0 = (W - total) * 0.5f, x1 = x0 + w0 + gap;
        Spaced(dl, F.title, x0, y, active == 0 ? kGold : Alpha(kTextFaint, 0.85f), names[0], sp);
        Spaced(dl, F.title, x1, y, active == 1 ? kGold : Alpha(kTextFaint, 0.85f), names[1], sp);
        diamond(x0 + w0 + gap * 0.5f, kGoldSoft);
        const float ax = active == 0 ? x0 : x1, aw = active == 0 ? w0 : w1;
        dl->AddLine(V(ax, y + F.title->FontSize + 3 * S), V(ax + aw, y + F.title->FontSize + 3 * S), kGold, 2.f * S);
        const char* gl = keyboard ? "PgDn" : "LT";
        const char* gr = keyboard ? "PgUp" : "RT";
        const float lw = Glyph(dl, gl, 0, 0, false);
        Glyph(dl, gl, x0 - 36 * S - lw, ly);
        Glyph(dl, gr, x1 + w1 + 36 * S, ly);
    }
    TextC(dl, F.small, W * 0.5f, y + F.title->FontSize + 12 * S, kTextDim, sub);
}

void Toast(const char* fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_toast, sizeof g_toast, L(fmt), ap);
    va_end(ap);
    g_toastT = 2.6f;
}

void DrawToast(ImDrawList* dl, float W, float H, float dt)
{
    (void)H;
    if (g_toastT <= 0) return;
    g_toastT -= dt;
    const float a = g_toastT > 2.3f ? (2.6f - g_toastT) / 0.3f : g_toastT < 0.4f ? g_toastT / 0.4f : 1.f;
    const float tw = TextRawW(F.body, g_toast) + 40 * S, th = F.body->FontSize + 18 * S;
    const float x = (W - tw) * 0.5f, y = 118.f * S;
    dl->AddRectFilled(V(x, y), V(x + tw, y + th), Alpha(IM_COL32(24, 20, 15, 240), a), th * 0.5f);
    dl->AddRect(V(x, y), V(x + tw, y + th), Alpha(kGoldSoft, a), th * 0.5f, 0, 1.f * S);
    TextRaw(dl, F.body, x + 20 * S, y + 9 * S, Alpha(kText, a), g_toast);
}
} // namespace uic
