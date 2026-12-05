#pragma once
// Software renderer for ImGui draw data (the Wings panel is small, so the CPU
// draws it - no graphics hooks into the game). Output is premultiplied BGRA,
// ready for UpdateLayeredWindow.
#include <cstdint>
#include <algorithm>
#include <vector>

struct ImDrawData;

namespace raster
{
    struct Canvas
    {
        int w = 0, h = 0;
        std::vector<float> px;   // premultiplied RGBA, row-major
        int dx0 = 1 << 30, dy0 = 1 << 30, dx1 = -1, dy1 = -1;   // drawn this frame (bounding box)
        int px0 = 1 << 30, py0 = 1 << 30, px1 = -1, py1 = -1;   // drawn last frame
        // RK 3.0.1: per-row spans, so Clear / ToBGRA touch only painted pixels (not the whole bounding box)
        std::vector<int> rx0, rx1, qx0, qx1;   // this frame / last frame
        bool full = true;                       // next ToBGRA writes every pixel
        void Resize(int W, int H)
        {
            w = W; h = H; px.assign((size_t)W * H * 4, 0.f); full = true;
            rx0.assign(H, 1 << 30); rx1.assign(H, -1); qx0.assign(H, 1 << 30); qx1.assign(H, -1);
        }
        void Mark(int y, int x0, int x1)
        {
            if (x0 < rx0[y]) rx0[y] = x0;
            if (x1 > rx1[y]) rx1[y] = x1;
            if (y < dy0) dy0 = y;
            if (y > dy1) dy1 = y;
            if (x0 < dx0) dx0 = x0;
            if (x1 > dx1) dx1 = x1;
        }
        void Clear()   // clears what the last frame drew; remembers it for ToBGRA
        {
            for (int y = std::max(0, dy0); y <= std::min(h - 1, dy1); ++y)
                if (rx1[y] >= rx0[y]) std::fill(px.begin() + ((size_t)y * w + rx0[y]) * 4, px.begin() + ((size_t)y * w + rx1[y] + 1) * 4, 0.f);
            qx0.swap(rx0); qx1.swap(rx1);
            std::fill(rx0.begin(), rx0.end(), 1 << 30); std::fill(rx1.begin(), rx1.end(), -1);
            dx0 = dy0 = 1 << 30; dx1 = dy1 = -1;
        }
    };

    // atlas: RGBA32 font atlas from ImFontAtlas::GetTexDataAsRGBA32
    void Draw(Canvas& c, const ImDrawData* dd, const unsigned char* atlas, int aw, int ah, float ox = 0.f, float oy = 0.f);
    // premultiplied BGRA8 (top-down rows) for a 32-bit DIB
    void ToBGRA(Canvas& c, uint32_t* out);   // updates the canvas's dirty bookkeeping
}
