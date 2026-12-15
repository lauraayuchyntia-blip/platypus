#pragma once
// Fungsi runtime Blitz yang menyentuh grafis/input/suara, dipasang ke BBRuntime.
// Penampil (SDL) tinggal mengisi KeyState, menyediakan SoundBackend, dan menampilkan gfx.front/back pada onFlip.
#include <chrono>
#include <deque>
#include <functional>
#include <string>

#include "bbrt.h"
#include "gfx.h"

struct KeyState {
    bool down[256] = {};
    int hits[256] = {};
    std::deque<int> chars;
    int mx = 320, my = 240;
    int cx = 320, cy = 240;  // titik tengah terakhir yang diminta program lewat MoveMouse (mouse relatif)
    bool mouse[4] = {};
    int joyX = 0, joyY = 0;
    bool joyBtn[32] = {};
    void press(int dik) { if (dik > 0 && dik < 256) { if (!down[dik]) hits[dik]++; down[dik] = true; } }
    void release(int dik) { if (dik > 0 && dik < 256) down[dik] = false; }
};

struct SoundBackend {
    virtual ~SoundBackend() {}
    virtual uint32_t load(const std::string&) { return 0; }
    virtual void freeSound(uint32_t) {}
    virtual void setVolume(uint32_t, float) {}
    virtual void setLoop(uint32_t) {}
    virtual uint32_t play(uint32_t) { return 0; }
    virtual void chVolume(uint32_t, float) {}
    virtual void chPitch(uint32_t, int) {}
    virtual void stop(uint32_t) {}
};

class BBPlat {
public:
    BBRuntime& rt;
    Gfx gfx;
    KeyState in;
    SoundBackend* snd = nullptr;
    std::function<void()> onFlip;
    std::function<void(int)> onDelay;
    std::function<void(int, int)> onGraphics;
    std::function<void()> onIdle;
    int msCalls = 0;
    std::function<void(const std::string&)> onError;
    std::string lastError;

    explicit BBPlat(BBRuntime& r) : rt(r) { gfx.setMode(640, 480); }

    static uint32_t msNow() {
        using namespace std::chrono;
        static const auto t0 = steady_clock::now();
        return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count();
    }

    void install() {
        BBRuntime& R = rt;
        auto A = [&R](uint32_t a, int i) { return R.arg(a, i); };
        auto F = [&R](uint32_t a, int i) { return R.argf(a, i); };

        R.reg("_fapptitle", [&R, A](uint32_t a) { R.relStr(A(a, 0)); R.relStr(A(a, 1)); return 0u; });
        R.reg("_fgraphics", [this, A](uint32_t a) {
            gfx.setMode((int)A(a, 0), (int)A(a, 1));
            if (onGraphics) onGraphics(gfx.W, gfx.H);
            return 0u;
        });
        R.reg("_fendgraphics", [](uint32_t) { return 0u; });
        R.reg("_fbackbuffer", [](uint32_t) { return 1u; });
        R.reg("_ffrontbuffer", [](uint32_t) { return 2u; });
        R.reg("_fsetbuffer", [this, A](uint32_t a) { gfx.cur = (int)A(a, 0); return 0u; });
        R.reg("_fautomidhandle", [this, A](uint32_t a) { gfx.autoMid = A(a, 0) != 0; return 0u; });
        R.reg("_favailvidmem", [](uint32_t) { return 64u << 20; });
        R.reg("_fhidepointer", [](uint32_t) { return 0u; });

        R.reg("_floadimage", [this, &R, A](uint32_t a) {
            Img im;
            std::string path = R.resolve(R.take(A(a, 0)));
            if (!Gfx::loadBMP(path, im)) return 0u;
            return gfx.addImage(std::move(im));
        });
        R.reg("_floadanimimage", [this, &R, A](uint32_t a) {
            Img sheet, out;
            std::string path = R.resolve(R.take(A(a, 0)));
            if (!Gfx::loadBMP(path, sheet)) return 0u;
            if (!Gfx::sliceFrames(sheet, (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), (int)A(a, 4), out)) return 0u;
            return gfx.addImage(std::move(out));
        });
        R.reg("_fcreateimage", [this, A](uint32_t a) {
            Img im;
            im.w = (int)A(a, 0); im.h = (int)A(a, 1); im.frames = std::max(1, (int)A(a, 2));
            if (im.w <= 0 || im.h <= 0) return 0u;
            im.px.assign((size_t)im.w * im.h * im.frames, 0);
            return gfx.addImage(std::move(im));
        });
        R.reg("_ffreeimage", [this, A](uint32_t a) { gfx.freeImage(A(a, 0)); return 0u; });
        R.reg("_fmaskimage", [this, A](uint32_t a) {
            if (Img* i = gfx.image(A(a, 0))) i->mask = ((A(a, 1) & 255) << 16) | ((A(a, 2) & 255) << 8) | (A(a, 3) & 255);
            return 0u;
        });
        R.reg("_fmidhandle", [this, A](uint32_t a) { if (Img* i = gfx.image(A(a, 0))) { i->hx = i->w / 2; i->hy = i->h / 2; } return 0u; });
        R.reg("_fhandleimage", [this, A](uint32_t a) { if (Img* i = gfx.image(A(a, 0))) { i->hx = (int)A(a, 1); i->hy = (int)A(a, 2); } return 0u; });
        R.reg("_fimagewidth", [this, A](uint32_t a) { Img* i = gfx.image(A(a, 0)); return (uint32_t)(i ? i->w : 0); });
        R.reg("_fimageheight", [this, A](uint32_t a) { Img* i = gfx.image(A(a, 0)); return (uint32_t)(i ? i->h : 0); });
        R.reg("_fdrawimage", [this, A](uint32_t a) { gfx.drawImage(A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), true); return 0u; });
        R.reg("_fdrawblock", [this, A](uint32_t a) { gfx.drawImage(A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), false); return 0u; });
        R.reg("_fimagescollide", [this, A](uint32_t a) {
            return gfx.collide(A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), A(a, 4), (int)A(a, 5), (int)A(a, 6), (int)A(a, 7)) ? 1u : 0u;
        });

        R.reg("_fcolor", [this, A](uint32_t a) { gfx.color = ((A(a, 0) & 255) << 16) | ((A(a, 1) & 255) << 8) | (A(a, 2) & 255); return 0u; });
        R.reg("_frect", [this, A](uint32_t a) { gfx.rect((int)A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), A(a, 4) != 0); return 0u; });
        R.reg("_fline", [this, A](uint32_t a) { gfx.line((int)A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3)); return 0u; });
        R.reg("_fplot", [this, A](uint32_t a) { gfx.plot((int)A(a, 0), (int)A(a, 1), gfx.color); return 0u; });
        R.reg("_ftext", [this, &R, A](uint32_t a) { gfx.text((int)A(a, 0), (int)A(a, 1), R.take(A(a, 2)), A(a, 3) != 0, A(a, 4) != 0); return 0u; });
        R.reg("_fviewport", [this, A](uint32_t a) { gfx.vx = (int)A(a, 0); gfx.vy = (int)A(a, 1); gfx.vw = (int)A(a, 2); gfx.vh = (int)A(a, 3); return 0u; });
        R.reg("_fcopyrect", [this, A](uint32_t a) {
            gfx.copyRect((int)A(a, 0), (int)A(a, 1), (int)A(a, 2), (int)A(a, 3), (int)A(a, 4), (int)A(a, 5), (int)A(a, 6), (int)A(a, 7));
            return 0u;
        });
        R.reg("_flockbuffer", [](uint32_t) { return 0u; });
        R.reg("_funlockbuffer", [](uint32_t) { return 0u; });
        R.reg("_freadpixelfast", [this, A](uint32_t a) {
            uint32_t* p; int w, h;
            int x = (int)A(a, 0), y = (int)A(a, 1);
            if (!gfx.target((int)A(a, 2), p, w, h) || x < 0 || y < 0 || x >= w || y >= h) return 0u;
            return 0xFF000000u | p[(size_t)y * w + x];
        });
        R.reg("_fwritepixelfast", [this, A](uint32_t a) {
            uint32_t* p; int w, h;
            int x = (int)A(a, 0), y = (int)A(a, 1);
            if (!gfx.target((int)A(a, 3), p, w, h) || x < 0 || y < 0 || x >= w || y >= h) return 0u;
            p[(size_t)y * w + x] = A(a, 2) & 0xFFFFFF;
            return 0u;
        });
        R.reg("_fflip", [this](uint32_t) { gfx.flip(); msCalls = 0; if (onFlip) onFlip(); return 0u; });
        R.reg("_fdelay", [this, A](uint32_t a) { if (onDelay) onDelay((int)A(a, 0)); return 0u; });
        R.reg("_fmillisecs", [this](uint32_t) {
            if (++msCalls > 40 && onIdle) onIdle();  // program sedang menunggu waktu: jangan bakar CPU
            return msNow();
        });

        // ---- input ----
        R.reg("_fkeydown", [this, A](uint32_t a) { uint32_t k = A(a, 0); return (k < 256 && in.down[k]) ? 1u : 0u; });
        R.reg("_fkeyhit", [this, A](uint32_t a) { uint32_t k = A(a, 0); if (k >= 256) return 0u; int n = in.hits[k]; in.hits[k] = 0; return (uint32_t)n; });
        R.reg("_fflushkeys", [this](uint32_t) { memset(in.hits, 0, sizeof in.hits); in.chars.clear(); return 0u; });
        R.reg("_fgetkey", [this](uint32_t) { if (in.chars.empty()) return 0u; int c = in.chars.front(); in.chars.pop_front(); return (uint32_t)c; });
        R.reg("_fmousex", [this](uint32_t) { return (uint32_t)in.mx; });
        R.reg("_fmousey", [this](uint32_t) { return (uint32_t)in.my; });
        R.reg("_fmousedown", [this, A](uint32_t a) { uint32_t b = A(a, 0); return (b < 4 && in.mouse[b]) ? 1u : 0u; });
        R.reg("_fmovemouse", [this, A](uint32_t a) { in.mx = in.cx = (int)A(a, 0); in.my = in.cy = (int)A(a, 1); return 0u; });
        R.reg("_fjoydown", [this, A](uint32_t a) { uint32_t b = A(a, 0); return (b < 32 && in.joyBtn[b]) ? 1u : 0u; });
        R.reg("_fjoyxdir", [this](uint32_t) { return (uint32_t)in.joyX; });
        R.reg("_fjoyydir", [this](uint32_t) { return (uint32_t)in.joyY; });

        // ---- suara ----
        R.reg("_floadsound", [this, &R, A](uint32_t a) {
            std::string p = R.resolve(R.take(A(a, 0)));
            return snd ? snd->load(p) : 0u;
        });
        R.reg("_ffreesound", [this, A](uint32_t a) { if (snd) snd->freeSound(A(a, 0)); return 0u; });
        R.reg("_fsoundvolume", [this, F, A](uint32_t a) { if (snd) snd->setVolume(A(a, 0), F(a, 1)); return 0u; });
        R.reg("_floopsound", [this, A](uint32_t a) { if (snd) snd->setLoop(A(a, 0)); return 0u; });
        R.reg("_fplaysound", [this, A](uint32_t a) { return snd ? snd->play(A(a, 0)) : 0u; });
        R.reg("_fchannelvolume", [this, F, A](uint32_t a) { if (snd) snd->chVolume(A(a, 0), F(a, 1)); return 0u; });
        R.reg("_fchannelpitch", [this, A](uint32_t a) { if (snd) snd->chPitch(A(a, 0), (int)A(a, 1)); return 0u; });
        R.reg("_fstopchannel", [this, A](uint32_t a) { if (snd) snd->stop(A(a, 0)); return 0u; });

        // ---- kontrol program ----
        R.reg("_fend", [&R](uint32_t) { R.vm->halted = true; return 0u; });
        R.reg("_fruntimeerror", [this, &R, A](uint32_t a) {
            lastError = R.take(A(a, 0));
            if (onError) onError(lastError);
            R.vm->halted = true;
            return 0u;
        });
    }
};
