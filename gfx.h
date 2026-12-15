#pragma once
// Renderer software ala Blitz2D: buffer 0x00RRGGBB, gambar bertopeng, DrawImage/DrawBlock/Rect/Line/Text/CopyRect.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "glyphs.h"

struct Img {
    int w = 0, h = 0, frames = 1, hx = 0, hy = 0;
    uint32_t mask = 0;  // warna topeng 0xRRGGBB (default hitam, seperti Blitz2D)
    std::vector<uint32_t> px;  // frames * w * h
    uint32_t* frame(int f) { if (f < 0 || f >= frames) f = 0; return px.data() + (size_t)f * w * h; }
};

struct Surface {
    int w = 0, h = 0;
    std::vector<uint32_t> px;
    void init(int W, int H) { w = W; h = H; px.assign((size_t)W * H, 0); }
};

class Gfx {
public:
    int W = 640, H = 480;
    Surface back, front;
    int cur = 1;  // buffer aktif: 1 = back, 2 = front, >=100 = gambar
    uint32_t color = 0xFFFFFF;
    int vx = 0, vy = 0, vw = 640, vh = 480;
    bool autoMid = false;
    std::vector<Img> imgs;  // handle = indeks + 100
    static const int IMG_BASE = 100;

    void setMode(int w, int h) { W = w; H = h; back.init(w, h); front.init(w, h); vx = vy = 0; vw = w; vh = h; }

    Img* image(uint32_t h) { return (h >= (uint32_t)IMG_BASE && h - IMG_BASE < imgs.size() && imgs[h - IMG_BASE].w) ? &imgs[h - IMG_BASE] : nullptr; }

    uint32_t addImage(Img&& i) {
        if (autoMid) { i.hx = i.w / 2; i.hy = i.h / 2; }
        imgs.push_back(std::move(i));
        return (uint32_t)(imgs.size() - 1 + IMG_BASE);
    }
    void freeImage(uint32_t h) { if (Img* i = image(h)) { i->px.clear(); i->px.shrink_to_fit(); i->w = i->h = 0; } }

    // permukaan tujuan
    bool target(int handle, uint32_t*& p, int& w, int& h) {
        if (handle == 1) { p = back.px.data(); w = back.w; h = back.h; return true; }
        if (handle == 2) { p = front.px.data(); w = front.w; h = front.h; return true; }
        if (Img* i = image((uint32_t)handle)) { p = i->frame(0); w = i->w; h = i->h; return true; }
        return false;
    }

    // ---- BMP 24/32-bit (bawah-ke-atas) ----
    static bool loadBMP(const std::string& path, Img& out) {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        std::vector<uint8_t> d;
        uint8_t buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
        fclose(f);
        if (d.size() < 54 || d[0] != 'B' || d[1] != 'M') return false;
        auto r32 = [&](size_t o) { uint32_t v; memcpy(&v, &d[o], 4); return v; };
        uint32_t off = r32(10);
        int32_t w = (int32_t)r32(18), h = (int32_t)r32(22);
        uint16_t bpp = (uint16_t)(d[28] | (d[29] << 8));
        if ((bpp != 24 && bpp != 32) || w <= 0 || h == 0) return false;
        bool flip = h > 0;
        if (h < 0) h = -h;
        size_t row = ((size_t)w * (bpp / 8) + 3) & ~(size_t)3;
        if (off + row * (size_t)h > d.size()) return false;
        out.w = w; out.h = h; out.frames = 1; out.px.assign((size_t)w * h, 0);
        for (int y = 0; y < h; y++) {
            const uint8_t* s = &d[off + row * (size_t)(flip ? h - 1 - y : y)];
            for (int x = 0; x < w; x++) {
                int k = x * (bpp / 8);
                out.px[(size_t)y * w + x] = (uint32_t)(s[k + 2] << 16 | s[k + 1] << 8 | s[k]);
            }
        }
        return true;
    }

    // potong lembar animasi: frame disusun kiri-ke-kanan, atas-ke-bawah
    static bool sliceFrames(const Img& sheet, int fw, int fh, int first, int count, Img& out) {
        if (fw <= 0 || fh <= 0 || count <= 0) return false;
        int per = sheet.w / fw;
        if (per <= 0) return false;
        out.w = fw; out.h = fh; out.frames = count; out.px.assign((size_t)fw * fh * count, 0);
        for (int f = 0; f < count; f++) {
            int idx = first + f, sx = (idx % per) * fw, sy = (idx / per) * fh;
            for (int y = 0; y < fh; y++)
                for (int x = 0; x < fw; x++) {
                    int xx = sx + x, yy = sy + y;
                    if (xx < sheet.w && yy < sheet.h) out.px[(size_t)f * fw * fh + (size_t)y * fw + x] = sheet.px[(size_t)yy * sheet.w + xx];
                }
        }
        return true;
    }

    // ---- primitif ----
    void plot(int x, int y, uint32_t c) {
        uint32_t* p; int w, h;
        if (!target(cur, p, w, h)) return;
        if (x < vx || y < vy || x >= vx + vw || y >= vy + vh || x < 0 || y < 0 || x >= w || y >= h) return;
        p[(size_t)y * w + x] = c & 0xFFFFFF;
    }
    void rect(int x, int y, int rw, int rh, bool solid) {
        if (solid) {
            uint32_t* p; int w, h;
            if (!target(cur, p, w, h)) return;
            int x0 = std::max({x, vx, 0}), y0 = std::max({y, vy, 0});
            int x1 = std::min({x + rw, vx + vw, w}), y1 = std::min({y + rh, vy + vh, h});
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) p[(size_t)yy * w + xx] = color;
        } else {
            line(x, y, x + rw - 1, y); line(x, y + rh - 1, x + rw - 1, y + rh - 1);
            line(x, y, x, y + rh - 1); line(x + rw - 1, y, x + rw - 1, y + rh - 1);
        }
    }
    void line(int x0, int y0, int x1, int y1) {
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
        for (int guard = 0; guard < 20000; guard++) {
            plot(x0, y0, color);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    void text(int x, int y, const std::string& s, bool cx, bool cy) {
        const int sc = 1, gw = 6 * sc, gh = 8 * sc;
        if (cx) x -= (int)s.size() * gw / 2;
        if (cy) y -= gh / 2;
        const int n = (int)(sizeof(kGlyphs) / sizeof(kGlyphs[0]));
        for (size_t i = 0; i < s.size(); i++) {
            char c = (char)toupper((unsigned char)s[i]);
            const GlyphDef* g = nullptr;
            for (int k = 0; k < n; k++) if (kGlyphs[k].c == c) { g = &kGlyphs[k]; break; }
            if (!g) continue;
            for (int yy = 0; yy < 7; yy++)
                for (int xx = 0; xx < 5; xx++)
                    if (g->r[yy][xx] == '#') plot(x + (int)i * gw + xx, y + yy, color);
        }
    }

    // ---- gambar ----
    void drawImage(uint32_t hnd, int x, int y, int frame, bool masked) {
        Img* im = image(hnd);
        uint32_t* p; int w, h;
        if (!im || !target(cur, p, w, h)) return;
        const uint32_t* src = im->frame(frame);
        int dx = x - im->hx, dy = y - im->hy;
        int x0 = std::max({dx, vx, 0}), y0 = std::max({dy, vy, 0});
        int x1 = std::min({dx + im->w, vx + vw, w}), y1 = std::min({dy + im->h, vy + vh, h});
        for (int yy = y0; yy < y1; yy++) {
            const uint32_t* s = src + (size_t)(yy - dy) * im->w - dx;
            uint32_t* d = p + (size_t)yy * w;
            if (masked) { for (int xx = x0; xx < x1; xx++) { uint32_t c = s[xx]; if (c != im->mask) d[xx] = c; } }
            else memcpy(d + x0, s + x0, (size_t)(x1 - x0) * 4);
        }
    }
    bool collide(uint32_t h1, int x1, int y1, int f1, uint32_t h2, int x2, int y2, int f2) {
        Img *a = image(h1), *b = image(h2);
        if (!a || !b) return false;
        int ax = x1 - a->hx, ay = y1 - a->hy, bx = x2 - b->hx, by = y2 - b->hy;
        int l = std::max(ax, bx), t = std::max(ay, by), r = std::min(ax + a->w, bx + b->w), btm = std::min(ay + a->h, by + b->h);
        if (l >= r || t >= btm) return false;
        const uint32_t *pa = a->frame(f1), *pb = b->frame(f2);
        for (int y = t; y < btm; y++)
            for (int x = l; x < r; x++)
                if (pa[(size_t)(y - ay) * a->w + (x - ax)] != a->mask && pb[(size_t)(y - by) * b->w + (x - bx)] != b->mask) return true;
        return false;
    }
    void copyRect(int sx, int sy, int rw, int rh, int dx, int dy, int srcH, int dstH) {
        uint32_t *sp, *dp; int sw, sh, dw, dh;
        if (!target(srcH, sp, sw, sh) || !target(dstH, dp, dw, dh)) return;
        std::vector<uint32_t> tmp((size_t)std::max(0, rw) * std::max(0, rh), 0);
        for (int y = 0; y < rh; y++)
            for (int x = 0; x < rw; x++) {
                int xx = sx + x, yy = sy + y;
                tmp[(size_t)y * rw + x] = (xx >= 0 && yy >= 0 && xx < sw && yy < sh) ? sp[(size_t)yy * sw + xx] : 0;
            }
        for (int y = 0; y < rh; y++)
            for (int x = 0; x < rw; x++) {
                int xx = dx + x, yy = dy + y;
                if (xx >= 0 && yy >= 0 && xx < dw && yy < dh) dp[(size_t)yy * dw + xx] = tmp[(size_t)y * rw + x];
            }
    }
    void flip() { front.px = back.px; }
};
