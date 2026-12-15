#pragma once
#include <SDL.h>
#include <cctype>
#include <string>
#include "glyphs.h"

// Font 5x7 kecil untuk menu/pengaturan. Hanya huruf besar, angka, dan tanda baca dasar.
class Font {
public:
    Font() {
        for (int i = 0; i < 256; i++) idx_[i] = -1;
    }

    bool init(SDL_Renderer* r) {
        const int n = (int)(sizeof(kGlyphs) / sizeof(kGlyphs[0]));
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, n * 6, 7, 32, SDL_PIXELFORMAT_RGBA32);
        if (!s) return false;
        SDL_FillRect(s, nullptr, 0);
        Uint32 white = SDL_MapRGBA(s->format, 255, 255, 255, 255);
        for (int g = 0; g < n; g++) {
            for (int y = 0; y < 7; y++)
                for (int x = 0; x < 5; x++)
                    if (kGlyphs[g].r[y][x] == '#') {
                        SDL_Rect p = {g * 6 + x, y, 1, 1};
                        SDL_FillRect(s, &p, white);
                    }
            idx_[(unsigned char)kGlyphs[g].c] = (short)g;
        }
        tex_ = SDL_CreateTextureFromSurface(r, s);
        SDL_FreeSurface(s);
        if (!tex_) return false;
        SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
        return true;
    }

    int width(const std::string& t, int scale) const { return (int)t.size() * 6 * scale; }

    void draw(SDL_Renderer* r, int x, int y, const std::string& t, int scale,
              Uint8 R = 255, Uint8 G = 255, Uint8 B = 255, Uint8 A = 255) const {
        if (!tex_) return;
        SDL_SetTextureColorMod(tex_, R, G, B);
        SDL_SetTextureAlphaMod(tex_, A);
        for (size_t i = 0; i < t.size(); i++) {
            unsigned char c = (unsigned char)toupper((unsigned char)t[i]);
            short g = idx_[c];
            if (g < 0) g = idx_[(unsigned char)'?'];
            SDL_Rect src = {g * 6, 0, 5, 7};
            SDL_Rect dst = {x + (int)i * 6 * scale, y, 5 * scale, 7 * scale};
            SDL_RenderCopy(r, tex_, &src, &dst);
        }
    }

private:
    SDL_Texture* tex_ = nullptr;
    short idx_[256];
};
