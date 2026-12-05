// Software renderer for ImGui draw data - see raster.h.
#include "raster.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace raster
{
namespace
{
inline float Edge(float ax, float ay, float bx, float by, float px, float py) { return (bx - ax) * (py - ay) - (by - ay) * (px - ax); }

void Tri(Canvas& c, const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& d, const ImVec4& clip,
         const unsigned char* atlas, int aw, int ah)
{
    const float area = Edge(a.pos.x, a.pos.y, b.pos.x, b.pos.y, d.pos.x, d.pos.y);
    if (std::fabs(area) < 1e-6f) return;
    // all three vertices fully transparent: nothing to draw
    if (((a.col | b.col | d.col) >> IM_COL32_A_SHIFT & 0xFF) == 0) return;
    const float minx = std::max(clip.x, std::min({a.pos.x, b.pos.x, d.pos.x}));
    const float maxx = std::min(clip.z, std::max({a.pos.x, b.pos.x, d.pos.x}));
    const float miny = std::max(clip.y, std::min({a.pos.y, b.pos.y, d.pos.y}));
    const float maxy = std::min(clip.w, std::max({a.pos.y, b.pos.y, d.pos.y}));
    const int x0 = std::max(0, (int)std::floor(minx)), x1 = std::min(c.w - 1, (int)std::ceil(maxx) - 1);
    const int y0 = std::max(0, (int)std::floor(miny)), y1 = std::min(c.h - 1, (int)std::ceil(maxy) - 1);
    if (x0 > x1 || y0 > y1) return;

    const float inv = 1.f / area;
    float ca[4], cb[4], cd[4];
    for (int k = 0; k < 4; ++k)
    {
        ca[k] = ((a.col >> (8 * k)) & 0xFF) / 255.f;
        cb[k] = ((b.col >> (8 * k)) & 0xFF) / 255.f;
        cd[k] = ((d.col >> (8 * k)) & 0xFF) / 255.f;
    }
    const bool flat = a.col == b.col && b.col == d.col;
    // a single texel (white pixel) under the whole triangle: skip the per-pixel lookup
    const bool solidUv = a.uv.x == b.uv.x && b.uv.x == d.uv.x && a.uv.y == b.uv.y && b.uv.y == d.uv.y;
    float solidT[4] = {1, 1, 1, 1};
    if (solidUv)
    {
        const int tx = std::min(aw - 1, std::max(0, (int)(a.uv.x * aw))), ty = std::min(ah - 1, std::max(0, (int)(a.uv.y * ah)));
        const unsigned char* t = atlas + ((size_t)ty * aw + tx) * 4;
        for (int k = 0; k < 4; ++k) solidT[k] = t[k] / 255.f;
    }

    // per row: the span of pixels inside all three edges, then only those pixels
    const float px0 = x0 + 0.5f, py0 = y0 + 0.5f;
    const float s0 = -(d.pos.y - b.pos.y) * inv, s1 = -(a.pos.y - d.pos.y) * inv, s2 = -(s0 + s1);
    const float t0 = (d.pos.x - b.pos.x) * inv, t1 = (a.pos.x - d.pos.x) * inv;   // per-row steps
    float c0 = Edge(b.pos.x, b.pos.y, d.pos.x, d.pos.y, px0, py0) * inv;
    float c1 = Edge(d.pos.x, d.pos.y, a.pos.x, a.pos.y, px0, py0) * inv;
    const int span = x1 - x0;
    const float eps = 1e-4f;
    for (int y = y0; y <= y1; ++y, c0 += t0, c1 += t1)
    {
        const float c2 = 1.f - c0 - c1;
        float lo = 0.f, hi = (float)span;
        const float cs[3] = {c0, c1, c2}, ss[3] = {s0, s1, s2};
        bool empty = false;
        for (int e = 0; e < 3 && !empty; ++e)
        {
            if (ss[e] > 1e-12f) lo = std::max(lo, (-eps - cs[e]) / ss[e]);
            else if (ss[e] < -1e-12f) hi = std::min(hi, (-eps - cs[e]) / ss[e]);
            else if (cs[e] < -eps) empty = true;
        }
        if (empty || lo > hi) continue;
        const int tl = (int)std::ceil(lo), tr = (int)std::floor(hi);
        if (tl > tr) continue;
        c.Mark(y, x0 + tl, x0 + tr);
        float* o = &c.px[((size_t)y * c.w + x0 + tl) * 4];
        if (flat && solidUv)
        {   // RK 3.0.1: constant colour (panel fills, lines) - no per-pixel interpolation
            const float sa = ca[3] * solidT[3];
            if (sa <= 0.f) continue;
            const float r = ca[0] * solidT[0] * sa, g = ca[1] * solidT[1] * sa, bl = ca[2] * solidT[2] * sa, k1 = 1.f - sa;
            if (k1 <= 0.f) for (int t = tl; t <= tr; ++t, o += 4) { o[0] = r; o[1] = g; o[2] = bl; o[3] = 1.f; }
            else for (int t = tl; t <= tr; ++t, o += 4) { o[0] = r + o[0] * k1; o[1] = g + o[1] * k1; o[2] = bl + o[2] * k1; o[3] = sa + o[3] * k1; }
            continue;
        }
        for (int t = tl; t <= tr; ++t, o += 4)
        {
            const float w0 = c0 + s0 * t, w1 = c1 + s1 * t, w2 = 1.f - w0 - w1;
            float col[4];
            if (flat) { col[0] = ca[0]; col[1] = ca[1]; col[2] = ca[2]; col[3] = ca[3]; }
            else for (int k = 0; k < 4; ++k) col[k] = w0 * ca[k] + w1 * cb[k] + w2 * cd[k];
            if (solidUv) { for (int k = 0; k < 4; ++k) col[k] *= solidT[k]; }
            else
            {
                const float u = w0 * a.uv.x + w1 * b.uv.x + w2 * d.uv.x, v = w0 * a.uv.y + w1 * b.uv.y + w2 * d.uv.y;
                const int tx = std::min(aw - 1, std::max(0, (int)(u * aw))), ty = std::min(ah - 1, std::max(0, (int)(v * ah)));
                const unsigned char* tp = atlas + ((size_t)ty * aw + tx) * 4;
                for (int k = 0; k < 4; ++k) col[k] *= tp[k] * (1.f / 255.f);
            }
            const float sa = col[3];
            if (sa <= 0.f) continue;
            const float k1 = 1.f - sa;
            o[0] = col[0] * sa + o[0] * k1;
            o[1] = col[1] * sa + o[1] * k1;
            o[2] = col[2] * sa + o[2] * k1;
            o[3] = sa + o[3] * k1;
        }
    }
}
} // namespace

void Draw(Canvas& c, const ImDrawData* dd, const unsigned char* atlas, int aw, int ah, float ox, float oy)
{
    if (!dd || !atlas) return;
    for (int n = 0; n < dd->CmdListsCount; ++n)
    {
        const ImDrawList* dl = dd->CmdLists[n];
        const ImDrawVert* vb = dl->VtxBuffer.Data;
        const ImDrawIdx* ib = dl->IdxBuffer.Data;
        for (const ImDrawCmd& cmd : dl->CmdBuffer)
        {
            if (cmd.UserCallback) continue;
            for (unsigned t = 0; t + 2 < cmd.ElemCount; t += 3)
            {
                const ImDrawVert& a = vb[ib[cmd.IdxOffset + t] + cmd.VtxOffset];
                const ImDrawVert& b = vb[ib[cmd.IdxOffset + t + 1] + cmd.VtxOffset];
                const ImDrawVert& d = vb[ib[cmd.IdxOffset + t + 2] + cmd.VtxOffset];
                if (ox == 0.f && oy == 0.f) { Tri(c, a, b, d, cmd.ClipRect, atlas, aw, ah); continue; }
                // 4.4.7: right-hand strip - the same frame moved left by ox; 4.4.9: travel window - also up by oy
                if (cmd.ClipRect.z <= ox) continue;
                if (std::max({a.pos.x, b.pos.x, d.pos.x}) <= ox) continue;
                if (oy > 0.f && std::max({a.pos.y, b.pos.y, d.pos.y}) < oy) continue;
                ImDrawVert a2 = a, b2 = b, d2 = d; a2.pos.x -= ox; b2.pos.x -= ox; d2.pos.x -= ox;
                a2.pos.y -= oy; b2.pos.y -= oy; d2.pos.y -= oy;
                const ImVec4 cl(cmd.ClipRect.x - ox, cmd.ClipRect.y, cmd.ClipRect.z - ox, cmd.ClipRect.w);
                Tri(c, a2, b2, d2, cl, atlas, aw, ah);
            }
        }
    }
}

void ToBGRA(Canvas& c, uint32_t* out)
{
    // RK 3.0.1: per row, convert only the span this frame or the last one painted (the rest stays transparent)
    auto conv = [&](int y, int x0, int x1) {
        const float* p = &c.px[((size_t)y * c.w + x0) * 4];
        uint32_t* o = out + (size_t)y * c.w + x0;
        for (int x = x0; x <= x1; ++x, p += 4)
        {
            auto q = [](float v) { int i = (int)(v * 255.f + 0.5f); return (uint32_t)(i < 0 ? 0 : i > 255 ? 255 : i); };
            *o++ = (q(p[3]) << 24) | (q(p[0]) << 16) | (q(p[1]) << 8) | q(p[2]);
        }
    };
    if (c.full)
    {
        for (int y = 0; y < c.h; ++y) conv(y, 0, c.w - 1);
        c.full = false;
    }
    else
        for (int y = 0; y < c.h; ++y)
        {
            const int x0 = std::max(0, std::min(c.rx0[y], c.qx0[y])), x1 = std::min(c.w - 1, std::max(c.rx1[y], c.qx1[y]));
            if (x1 >= x0) conv(y, x0, x1);
        }
    c.px0 = c.dx0; c.px1 = c.dx1; c.py0 = c.dy0; c.py1 = c.dy1;
}
} // namespace raster
