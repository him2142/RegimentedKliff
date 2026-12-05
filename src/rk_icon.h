#pragma once
// Item icon helpers: BC3 (DXT5) decode of the game's itemicon_*.dds and a scaled blit into the raster canvas.
#include "raster.h"
#include <cstdint>
#include <cstring>
#include <vector>
#include <cmath>
#include <algorithm>

namespace rkicon {

// Decodes a DXT5 DDS (128-byte header, top mip) into straight RGBA8. False if it isn't one.
inline bool DecodeDds(const uint8_t* d, size_t n, std::vector<uint8_t>& rgba, int& w, int& h) {
    if (n < 128 || memcmp(d, "DDS ", 4) || memcmp(d + 84, "DXT5", 4)) return false;
    memcpy(&h, d + 12, 4); memcpy(&w, d + 16, 4);
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return false;
    const size_t need = 128 + (size_t)((w + 3) / 4) * ((h + 3) / 4) * 16;
    if (n < need) return false;
    rgba.assign((size_t)w * h * 4, 0);
    const uint8_t* p = d + 128;
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4, p += 16) {
            uint8_t a[8] = {p[0], p[1]};
            if (a[0] > a[1]) for (int i = 1; i < 7; ++i) a[i + 1] = (uint8_t)(((7 - i) * a[0] + i * a[1]) / 7);
            else { for (int i = 1; i < 5; ++i) a[i + 1] = (uint8_t)(((5 - i) * a[0] + i * a[1]) / 5); a[6] = 0; a[7] = 255; }
            uint64_t ab = 0; for (int i = 0; i < 6; ++i) ab |= (uint64_t)p[2 + i] << (8 * i);
            uint16_t c0 = (uint16_t)(p[8] | p[9] << 8), c1 = (uint16_t)(p[10] | p[11] << 8);
            uint32_t bits = p[12] | p[13] << 8 | p[14] << 16 | (uint32_t)p[15] << 24;
            uint8_t c[4][3];
            auto col = [](uint16_t v, uint8_t* o) { int r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31; o[0] = (uint8_t)(r << 3 | r >> 2); o[1] = (uint8_t)(g << 2 | g >> 4); o[2] = (uint8_t)(b << 3 | b >> 2); };
            col(c0, c[0]); col(c1, c[1]);
            for (int k = 0; k < 3; ++k) { c[2][k] = (uint8_t)((2 * c[0][k] + c[1][k]) / 3); c[3][k] = (uint8_t)((c[0][k] + 2 * c[1][k]) / 3); }
            for (int py = 0; py < 4; ++py)
                for (int px = 0; px < 4; ++px) {
                    int x = bx + px, y = by + py; if (x >= w || y >= h) continue;
                    int i = py * 4 + px; uint8_t* o = &rgba[((size_t)y * w + x) * 4];
                    const uint8_t* cc = c[bits >> (2 * i) & 3];
                    o[0] = cc[0]; o[1] = cc[1]; o[2] = cc[2]; o[3] = a[ab >> (3 * i) & 7];
                }
        }
    return true;
}

// Draws straight-alpha RGBA scaled into (x,y,w,h) over the canvas (premultiplied float RGBA), bilinear.
inline void Blit(raster::Canvas& c, float x, float y, float w, float h, const uint8_t* rgba, int iw, int ih) {
    if (!rgba || iw <= 0 || ih <= 0 || w < 1 || h < 1) return;
    const int x0 = std::max(0, (int)std::floor(x)), y0 = std::max(0, (int)std::floor(y));
    const int x1 = std::min(c.w - 1, (int)std::ceil(x + w) - 1), y1 = std::min(c.h - 1, (int)std::ceil(y + h) - 1);
    if (x0 > x1 || y0 > y1) return;
    for (int py = y0; py <= y1; ++py) {
        float v = ((py + .5f - y) / h) * ih - .5f; v = std::max(0.f, std::min((float)ih - 1, v));
        int vy = (int)v, vy1 = std::min(ih - 1, vy + 1); float fy = v - vy;
        for (int px = x0; px <= x1; ++px) {
            float u = ((px + .5f - x) / w) * iw - .5f; u = std::max(0.f, std::min((float)iw - 1, u));
            int ux = (int)u, ux1 = std::min(iw - 1, ux + 1); float fx = u - ux;
            float s[4];
            for (int k = 0; k < 4; ++k) {
                float a = rgba[((size_t)vy * iw + ux) * 4 + k], b = rgba[((size_t)vy * iw + ux1) * 4 + k];
                float cc = rgba[((size_t)vy1 * iw + ux) * 4 + k], d = rgba[((size_t)vy1 * iw + ux1) * 4 + k];
                s[k] = ((a * (1 - fx) + b * fx) * (1 - fy) + (cc * (1 - fx) + d * fx) * fy) / 255.f;
            }
            float* o = &c.px[((size_t)py * c.w + px) * 4];
            const float sa = s[3], ia = 1 - sa;
            o[0] = s[0] * sa + o[0] * ia; o[1] = s[1] * sa + o[1] * ia; o[2] = s[2] * sa + o[2] * ia; o[3] = sa + o[3] * ia;
        }
    }
    for (int py = y0; py <= y1; ++py) c.Mark(py, x0, x1);
}

} // namespace rkicon
