#pragma once
#include <SDL.h>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>

// Dari stb_vorbis.c (dikompilasi sebagai C, diunduh oleh workflow).
extern "C" int stb_vorbis_decode_filename(const char* filename, int* channels, int* sample_rate, short** output);

// PCM stereo 16-bit 44100 Hz.
struct Pcm {
    std::vector<int16_t> s;
    size_t frames() const { return s.size() / 2; }
};

class Audio {
public:
    static const int RATE = 44100;

    bool init() {
        SDL_AudioSpec want;
        SDL_zero(want);
        want.freq = RATE;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = &Audio::callback;
        want.userdata = this;
        SDL_AudioSpec have;
        dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (!dev_) {
            SDL_Log("Audio gagal dibuka: %s", SDL_GetError());
            return false;
        }
        SDL_PauseAudioDevice(dev_, 0);
        return true;
    }

    void shutdown() {
        if (dev_) SDL_CloseAudioDevice(dev_);
        dev_ = 0;
    }

    // Decode file OGG ke PCM stereo 44100 Hz.
    bool load(const std::string& path, Pcm& out, int* origRate = nullptr) {
        short* data = nullptr;
        int ch = 0, rate = 0;
        int n = stb_vorbis_decode_filename(path.c_str(), &ch, &rate, &data);
        if (n <= 0 || !data || ch < 1 || rate < 1) {
            SDL_Log("OGG gagal: %s", path.c_str());
            if (data) free(data);
            return false;
        }
        size_t outFrames = (size_t)((double)n * RATE / rate);
        out.s.assign(outFrames * 2, 0);
        for (size_t i = 0; i < outFrames; i++) {
            size_t si = (size_t)((double)i * rate / RATE);
            if (si >= (size_t)n) si = (size_t)n - 1;
            short l = data[si * ch];
            short r = ch > 1 ? data[si * ch + 1] : l;
            out.s[i * 2] = l;
            out.s[i * 2 + 1] = r;
        }
        free(data);
        if (origRate) *origRate = rate;
        return true;
    }

    // Pointer Pcm harus tetap valid selama diputar.
    void playSfx(const Pcm* p) {
        if (!dev_ || !p || p->s.empty()) return;
        SDL_LockAudioDevice(dev_);
        int slot = 0;
        for (int i = 0; i < 16; i++) {
            if (!v_[i].p) { slot = i; break; }
            if (v_[i].pos > v_[slot].pos) slot = i;  // ganti suara yang paling lama
        }
        v_[slot].p = p;
        v_[slot].pos = 0;
        SDL_UnlockAudioDevice(dev_);
    }

    void playMusic(const Pcm* p, bool loop) {
        if (!dev_) return;
        SDL_LockAudioDevice(dev_);
        mus_.p = p;
        mus_.pos = 0;
        loop_ = loop;
        SDL_UnlockAudioDevice(dev_);
    }

    void stopMusic() {
        if (!dev_) return;
        SDL_LockAudioDevice(dev_);
        mus_.p = nullptr;
        SDL_UnlockAudioDevice(dev_);
    }

    void stopAll() {
        if (!dev_) return;
        SDL_LockAudioDevice(dev_);
        mus_.p = nullptr;
        for (auto& x : v_) x.p = nullptr;
        SDL_UnlockAudioDevice(dev_);
    }


    // ---- API suara bergaya Blitz (LoadSound/PlaySound/ChannelVolume/...) untuk game ----
    uint32_t gLoad(const std::string& path) {
        GSound s;
        s.path = path;
        std::string l = path;
        for (auto& c : l) c = (char)tolower((unsigned char)c);
        s.music = l.find("music") != std::string::npos;
        gs_.push_back(std::move(s));
        return (uint32_t)gs_.size();
    }
    void gFree(uint32_t h) { (void)h; }  // dibiarkan (ringan); PCM dilepas saat keluar
    void gSetVolume(uint32_t h, float v) { if (h && h <= gs_.size()) gs_[h - 1].vol = v; }
    void gSetLoop(uint32_t h) { if (h && h <= gs_.size()) gs_[h - 1].loop = true; }
    uint32_t gPlay(uint32_t h) {
        if (!dev_ || !h || h > gs_.size()) return 0;
        GSound& s = gs_[h - 1];
        if (!s.loaded) {
            if (!load(s.path, s.pcm, &s.rate)) { s.loaded = true; s.pcm.s.clear(); return 0; }
            s.loaded = true;
        }
        if (s.pcm.s.empty()) return 0;
        SDL_LockAudioDevice(dev_);
        int slot = -1;
        for (int i = 0; i < 32; i++) if (!ch_[i].p) { slot = i; break; }
        if (slot < 0) slot = (nextSteal_++) % 32;
        Chan& c = ch_[slot];
        c.p = &s.pcm; c.pos = 0; c.rate = 1.0; c.vol = s.vol; c.loop = s.loop; c.music = s.music; c.baseRate = s.rate > 0 ? s.rate : 44100;
        SDL_UnlockAudioDevice(dev_);
        return (uint32_t)slot + 1;
    }
    void gChVolume(uint32_t c, float v) { if (dev_ && c && c <= 32) { SDL_LockAudioDevice(dev_); ch_[c - 1].vol = v; SDL_UnlockAudioDevice(dev_); } }
    void gChPitch(uint32_t c, int hz) {
        if (dev_ && c && c <= 32 && hz > 0) { SDL_LockAudioDevice(dev_); ch_[c - 1].rate = (double)hz / ch_[c - 1].baseRate; SDL_UnlockAudioDevice(dev_); }
    }
    void gStop(uint32_t c) { if (dev_ && c && c <= 32) { SDL_LockAudioDevice(dev_); ch_[c - 1].p = nullptr; SDL_UnlockAudioDevice(dev_); } }
    void gReset() {
        if (!dev_) return;
        SDL_LockAudioDevice(dev_);
        for (auto& c : ch_) c.p = nullptr;
        SDL_UnlockAudioDevice(dev_);
        gs_.clear();
    }
    void pause(bool p) { if (dev_) SDL_PauseAudioDevice(dev_, p ? 1 : 0); }

    void setVolumes(int music, int sfx) {
        if (dev_) SDL_LockAudioDevice(dev_);
        mv_ = music / 100.0f;
        sv_ = sfx / 100.0f;
        if (dev_) SDL_UnlockAudioDevice(dev_);
    }

private:
    struct Voice {
        const Pcm* p = nullptr;
        size_t pos = 0;
    };

    static void callback(void* u, Uint8* stream, int len) {
        static_cast<Audio*>(u)->mix(reinterpret_cast<int16_t*>(stream), len / 4);
    }

    void mix(int16_t* out, int frames) {
        for (int i = 0; i < frames; i++) {
            int l = 0, r = 0;
            if (mus_.p) {
                if (mus_.pos >= mus_.p->frames()) {
                    if (loop_) mus_.pos = 0; else mus_.p = nullptr;
                }
                if (mus_.p) {
                    l += (int)(mus_.p->s[mus_.pos * 2] * mv_);
                    r += (int)(mus_.p->s[mus_.pos * 2 + 1] * mv_);
                    mus_.pos++;
                }
            }
            for (auto& x : v_) {
                if (!x.p) continue;
                if (x.pos >= x.p->frames()) { x.p = nullptr; continue; }
                l += (int)(x.p->s[x.pos * 2] * sv_);
                r += (int)(x.p->s[x.pos * 2 + 1] * sv_);
                x.pos++;
            }
            for (auto& c : ch_) {
                if (!c.p) continue;
                size_t idx = (size_t)c.pos;
                if (idx >= c.p->frames()) {
                    if (c.loop) { c.pos = 0; idx = 0; } else { c.p = nullptr; continue; }
                }
                float g = c.vol * (c.music ? mv_ : sv_);
                l += (int)(c.p->s[idx * 2] * g);
                r += (int)(c.p->s[idx * 2 + 1] * g);
                c.pos += c.rate;
            }
            if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
            if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
            out[i * 2] = (int16_t)l;
            out[i * 2 + 1] = (int16_t)r;
        }
    }

    struct GSound {
        std::string path;
        Pcm pcm;
        bool loaded = false, loop = false, music = false;
        float vol = 1.0f;
        int rate = 44100;
    };
    struct Chan {
        const Pcm* p = nullptr;
        double pos = 0, rate = 1.0, baseRate = 44100;
        float vol = 1.0f;
        bool loop = false, music = false;
    };
    std::deque<GSound> gs_;
    Chan ch_[32];
    int nextSteal_ = 0;
    SDL_AudioDeviceID dev_ = 0;
    Voice v_[16];
    Voice mus_;
    bool loop_ = true;
    float mv_ = 0.7f, sv_ = 1.0f;
};
