// Platypus Android - tahap 1 (kerangka engine).
// Membaca file game ASLI milik pengguna dari folder di penyimpanan HP.
// Belum ada gameplay: tahap ini memverifikasi loader aset, audio, kontrol, dan settings.

#include <SDL.h>
#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "audio.h"
#include "bbplat.h"
#include "font.h"
#include "levels.h"
#include "settings.h"

// Resolusi virtual game. ASUMSI 800x600 (dari data level); ubah di sini jika terbukti lain.
static const int VW = 800, VH = 600;

// ---------------------------------------------------------------- global
enum State { S_MAIN, S_SETTINGS, S_VIEWER, S_SOUND, S_TOUCH, S_LEVELS, S_GAME };
static State gState = S_MAIN;

static SDL_Window* gWin = nullptr;
static SDL_Renderer* gRen = nullptr;
static SDL_Texture* gFrame = nullptr;
static Settings cfg;
static Audio audio;
static Font font;
static std::string gRoot, gPref, gSettingsPath;
static bool gGameOk = false, gQuit = false;
static std::vector<std::string> gTried;
static int gOW = VW, gOH = VH;
static int gCurVW = VW, gCurVH = VH;  // ukuran virtual aktif (menu 800x600, game 640x480)
static SDL_Rect gDst = {0, 0, VW, VH};
static std::string gToast;
static Uint32 gToastUntil = 0;

struct Input {
    bool up = false, down = false, left = false, right = false, ok = false, back = false, pause = false;
    bool tap = false;
    float tapX = 0, tapY = 0;
    float ax = 0, ay = 0, dx = 0, dy = 0;
    bool fire = false;
};
static Input gPend;  // akumulasi event selama polling

// ---------------------------------------------------------------- util
static std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static bool endsWith(const std::string& s, const std::string& e) {
    return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}
static bool isDir(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
static std::vector<std::string> listFiles(const std::string& dir, const std::string& ext) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (endsWith(lower(n), ext)) out.push_back(n);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return out;
}
static void toast(const std::string& s) {
    gToast = s;
    gToastUntil = SDL_GetTicks() + 3500;
}

// ---------------------------------------------------------------- tekstur game
// mode: 0 = color key (warna sudut kiri atas), 1 = additive (latar hitam), 2 = opaque
struct Tex {
    SDL_Texture* t = nullptr;
    int w = 0, h = 0, mode = 2;
    void release() {
        if (t) SDL_DestroyTexture(t);
        t = nullptr;
        w = h = 0;
    }
};

static bool loadTex(Tex& out, const std::string& path, int force = -1) {
    out.release();
    SDL_Surface* raw = SDL_LoadBMP(path.c_str());
    if (!raw) {
        SDL_Log("BMP gagal: %s (%s)", path.c_str(), SDL_GetError());
        return false;
    }
    SDL_Surface* s = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    if (!s) return false;
    Uint8* base = (Uint8*)s->pixels;
    Uint8 kr = base[0], kg = base[1], kb = base[2];
    bool white = kr >= 240 && kg >= 240 && kb >= 240;
    bool black = kr <= 8 && kg <= 8 && kb <= 8;
    int mode = force >= 0 ? force : (white ? 0 : (black ? 1 : 2));
    if (mode == 0) {
        for (int y = 0; y < s->h; y++) {
            Uint8* p = base + (size_t)y * s->pitch;
            for (int x = 0; x < s->w; x++, p += 4)
                if (p[0] == kr && p[1] == kg && p[2] == kb) p[3] = 0;
        }
    }
    out.t = SDL_CreateTextureFromSurface(gRen, s);
    out.w = s->w;
    out.h = s->h;
    out.mode = mode;
    SDL_FreeSurface(s);
    if (!out.t) return false;
    SDL_SetTextureBlendMode(out.t, mode == 0 ? SDL_BLENDMODE_BLEND : (mode == 1 ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_NONE));
    return true;
}

// ---------------------------------------------------------------- gambar dasar
static void rectFill(int x, int y, int w, int h, Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255) {
    SDL_SetRenderDrawBlendMode(gRen, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gRen, r, g, b, a);
    SDL_Rect q = {x, y, w, h};
    SDL_RenderFillRect(gRen, &q);
}
static void text(int x, int y, const std::string& s, int sc, Uint8 r = 255, Uint8 g = 255, Uint8 b = 255) {
    font.draw(gRen, x, y, s, sc, r, g, b, 255);
}
static void textC(int y, const std::string& s, int sc, Uint8 r = 255, Uint8 g = 255, Uint8 b = 255) {
    text((VW - font.width(s, sc)) / 2, y, s, sc, r, g, b);
}
static void fillCircle(int cx, int cy, int rad, Uint8 R, Uint8 G, Uint8 B, Uint8 A) {
    SDL_SetRenderDrawBlendMode(gRen, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gRen, R, G, B, A);
    for (int dy = -rad; dy <= rad; dy++) {
        int dx = (int)sqrtf((float)(rad * rad - dy * dy));
        SDL_RenderDrawLine(gRen, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

// ---------------------------------------------------------------- layar & koordinat
static void updateDst() {
    SDL_GetRendererOutputSize(gRen, &gOW, &gOH);
    if (cfg.scaleMode == 2) {
        gDst = {0, 0, gOW, gOH};
        return;
    }
    float s = std::min(gOW / (float)gCurVW, gOH / (float)gCurVH);
    if (cfg.scaleMode == 1 && s >= 1.0f) s = floorf(s);
    gDst.w = (int)(gCurVW * s);
    gDst.h = (int)(gCurVH * s);
    gDst.x = (gOW - gDst.w) / 2;
    gDst.y = (gOH - gDst.h) / 2;
}
static void toVirtual(float px, float py, float& vx, float& vy) {
    vx = (px - gDst.x) * gCurVW / (float)gDst.w;
    vy = (py - gDst.y) * gCurVH / (float)gDst.h;
}
static void makeFrame() {
    if (gFrame) SDL_DestroyTexture(gFrame);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, cfg.smooth ? "1" : "0");
    gFrame = SDL_CreateTexture(gRen, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, VW, VH);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
}

// ---------------------------------------------------------------- kontrol sentuh
struct TouchLayout {
    int fcx, fcy, fr;  // tombol tembak
    int jcx, jcy, jr;  // joystick default
    SDL_Rect pause;
};
static TouchLayout tl;
static void calcTouchLayout() {
    float m = (float)std::min(gOW, gOH) * cfg.touchSize / 100.0f;
    tl.fr = (int)(m * 0.13f);
    tl.fcx = gOW - (int)(tl.fr * 1.9f);
    tl.fcy = gOH - (int)(tl.fr * 1.9f);
    tl.jr = (int)(m * 0.18f);
    tl.jcx = (int)(tl.jr * 1.5f);
    tl.jcy = gOH - (int)(tl.jr * 1.5f);
    int ps = (int)(m * 0.10f);
    tl.pause = {gOW - ps - (int)(ps * 0.3f), (int)(ps * 0.3f), ps, ps};
}

struct Finger {
    SDL_FingerID id;
    int role;  // 1 = joystick, 2 = tembak, 3 = drag
    float ox, oy, x, y;
    Uint32 t0;
};
static std::vector<Finger> gFingers;
static float gDragX = 0, gDragY = 0;

static bool inRect(const SDL_Rect& r, float x, float y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void fingerDown(const SDL_TouchFingerEvent& e) {
    float x = e.x * gOW, y = e.y * gOH;
    calcTouchLayout();
    if (gState != S_TOUCH && gState != S_GAME) {
        float vx, vy;
        toVirtual(x, y, vx, vy);
        gPend.tap = true;
        gPend.tapX = vx;
        gPend.tapY = vy;
        return;
    }
    if (inRect(tl.pause, x, y)) {
        gPend.pause = true;
        return;
    }
    Finger f{e.fingerId, 0, x, y, x, y, SDL_GetTicks()};
    float dx = x - tl.fcx, dy = y - tl.fcy;
    if (dx * dx + dy * dy <= tl.fr * tl.fr * 2.0f) f.role = 2;
    else if (cfg.ctrlStyle == 1) { if (x < gOW * 0.5f) f.role = 1; }
    else f.role = 3;
    if (f.role) gFingers.push_back(f);
}
static void fingerMove(const SDL_TouchFingerEvent& e) {
    float x = e.x * gOW, y = e.y * gOH;
    for (auto& f : gFingers) {
        if (f.id != e.fingerId) continue;
        if (f.role == 3) {
            float k = gCurVW / (float)gDst.w * cfg.dragSens / 100.0f;
            gDragX += (x - f.x) * k;
            gDragY += (y - f.y) * k;
        }
        f.x = x;
        f.y = y;
    }
}
static int gClickFrames = 0;
static void fingerUp(const SDL_TouchFingerEvent& e) {
    for (size_t i = 0; i < gFingers.size(); i++)
        if (gFingers[i].id == e.fingerId) {
            const Finger& f = gFingers[i];
            // ketukan singkat saat game berjalan = klik kiri mouse
            if (gState == S_GAME && f.role == 3 && SDL_GetTicks() - f.t0 < 250 &&
                fabsf(e.x * gOW - f.ox) + fabsf(e.y * gOH - f.oy) < 30.0f)
                gClickFrames = 4;
            gFingers.erase(gFingers.begin() + (long)i);
            break;
        }
}

static std::vector<SDL_GameController*> gPads;

static void gather(Input& in) {
    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    float ax = 0, ay = 0;
    bool fire = false;
    if (ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_A]) ax -= 1;
    if (ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_D]) ax += 1;
    if (ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_W]) ay -= 1;
    if (ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_S]) ay += 1;
    if (ks[SDL_SCANCODE_SPACE] || ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL]) fire = true;
    for (SDL_GameController* p : gPads) {
        float lx = SDL_GameControllerGetAxis(p, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
        float ly = SDL_GameControllerGetAxis(p, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
        if (fabsf(lx) > 0.25f) ax += lx;
        if (fabsf(ly) > 0.25f) ay += ly;
        if (SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) ax -= 1;
        if (SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) ax += 1;
        if (SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_DPAD_UP)) ay -= 1;
        if (SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) ay += 1;
        if (SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_A) || SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_X) ||
            SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) ||
            SDL_GameControllerGetButton(p, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) ||
            SDL_GameControllerGetAxis(p, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000)
            fire = true;
    }
    for (const Finger& f : gFingers) {
        if (f.role == 2) fire = true;
        if (f.role == 1) {
            float jx = (f.x - f.ox) / (float)tl.jr, jy = (f.y - f.oy) / (float)tl.jr;
            float m = sqrtf(jx * jx + jy * jy);
            if (m > 1.0f) { jx /= m; jy /= m; }
            if (m > 0.12f) { ax += jx; ay += jy; }
        }
    }
    ax = std::max(-1.0f, std::min(1.0f, ax));
    ay = std::max(-1.0f, std::min(1.0f, ay));
    if (cfg.autoFire) fire = true;
    in.ax = ax;
    in.ay = ay;
    in.fire = fire;
    in.dx = gDragX;
    in.dy = gDragY;
    gDragX = gDragY = 0;
}

static void onKey(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: case SDLK_w: gPend.up = true; break;
        case SDLK_DOWN: case SDLK_s: gPend.down = true; break;
        case SDLK_LEFT: case SDLK_a: gPend.left = true; break;
        case SDLK_RIGHT: case SDLK_d: gPend.right = true; break;
        case SDLK_RETURN: case SDLK_KP_ENTER: gPend.ok = true; break;
        case SDLK_ESCAPE: case SDLK_AC_BACK: gPend.back = true; break;
        case SDLK_p: gPend.pause = true; break;
        default: break;
    }
}
static void onPad(Uint8 b) {
    switch (b) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: gPend.up = true; break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: gPend.down = true; break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: gPend.left = true; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: gPend.right = true; break;
        case SDL_CONTROLLER_BUTTON_A: gPend.ok = true; break;
        case SDL_CONTROLLER_BUTTON_B: gPend.back = true; break;
        case SDL_CONTROLLER_BUTTON_START: gPend.pause = true; break;
        default: break;
    }
}

// ---------------------------------------------------------------- menu
struct MenuItem {
    std::string label;
    std::function<std::string()> val;
    std::function<void(int)> act;
};
struct Menu {
    std::string title;
    std::vector<MenuItem> items;
    int sel = 0, top = 100, step = 50, boxH = 42, boxW = 560, scale = 3;

    SDL_Rect rect(int i) const { return {(VW - boxW) / 2, top + i * step, boxW, boxH}; }

    void draw() const {
        for (size_t i = 0; i < items.size(); i++) {
            SDL_Rect r = rect((int)i);
            bool s = (int)i == sel;
            rectFill(r.x, r.y, r.w, r.h, s ? 40 : 20, s ? 80 : 24, s ? 160 : 36, 215);
            int ty = r.y + (r.h - 7 * scale) / 2;
            text(r.x + 14, ty, items[i].label, scale, 255, 255, 255);
            if (items[i].val) {
                std::string v = items[i].val();
                text(r.x + r.w - 14 - font.width(v, scale), ty, v, scale, 255, 220, 90);
            }
        }
    }
    void update(const Input& in) {
        int n = (int)items.size();
        if (n == 0) return;
        if (in.up) sel = (sel + n - 1) % n;
        if (in.down) sel = (sel + 1) % n;
        if (in.left) items[sel].act(-1);
        if (in.right || in.ok) items[sel].act(+1);
        if (in.tap) {
            for (int i = 0; i < n; i++) {
                SDL_Rect r = rect(i);
                if (in.tapX >= r.x && in.tapX < r.x + r.w && in.tapY >= r.y && in.tapY < r.y + r.h) {
                    sel = i;
                    items[i].act(+1);
                    break;
                }
            }
        }
    }
};

// ---------------------------------------------------------------- bar tombol
static const int BAR_Y = VH - 60, BAR_H = 48, BAR_W = 140, BAR_GAP = 10;
static SDL_Rect barRect(int i, int n) {
    int total = n * BAR_W + (n - 1) * BAR_GAP;
    return {(VW - total) / 2 + i * (BAR_W + BAR_GAP), BAR_Y, BAR_W, BAR_H};
}
static void drawBar(const char* const* labels, int n) {
    for (int i = 0; i < n; i++) {
        SDL_Rect r = barRect(i, n);
        rectFill(r.x, r.y, r.w, r.h, 30, 60, 120, 230);
        std::string l = labels[i];
        text(r.x + (r.w - font.width(l, 2)) / 2, r.y + (r.h - 14) / 2, l, 2);
    }
}
static int barHit(const Input& in, int n) {
    if (!in.tap) return -1;
    for (int i = 0; i < n; i++) {
        SDL_Rect r = barRect(i, n);
        if (in.tapX >= r.x && in.tapX < r.x + r.w && in.tapY >= r.y && in.tapY < r.y + r.h) return i;
    }
    return -1;
}

// ---------------------------------------------------------------- state: aset
static std::map<std::string, Pcm> gSfx;
static Pcm gMusic;

static const Pcm* getSfx(const std::string& rel) {
    auto it = gSfx.find(rel);
    if (it == gSfx.end()) {
        Pcm p;
        audio.load(gRoot + rel, p);  // jika gagal, tersimpan kosong -> nullptr
        it = gSfx.emplace(rel, std::move(p)).first;
    }
    return it->second.s.empty() ? nullptr : &it->second;
}

static Menu mMain, mSet;
static Tex gTitle, gShips;

static void setState(State s) {
    gState = s;
    gFingers.clear();
    gDragX = gDragY = 0;
}

// viewer
static std::vector<std::string> vFiles;
static int vIdx = 0, vForce = -1, vBg = 0;
static Tex vTex;
static void viewerLoad() {
    vTex.release();
    if (!vFiles.empty()) loadTex(vTex, gRoot + vFiles[vIdx], vForce);
}
static void viewerEnter() {
    vFiles.clear();
    for (auto& f : listFiles(gRoot + "gfx", ".bmp")) vFiles.push_back("gfx/" + f);
    for (auto& f : listFiles(gRoot + "font", ".bmp")) vFiles.push_back("font/" + f);
    vIdx = 0;
    viewerLoad();
    setState(S_VIEWER);
}
static void viewerStep(int d) {
    if (vFiles.empty()) return;
    int n = (int)vFiles.size();
    vIdx = ((vIdx + d) % n + n) % n;
    viewerLoad();
}
static void viewerUpdate(const Input& in) {
    const char* labels[] = {"<", "BG", "MODE", ">", "BACK"};
    int hit = barHit(in, 5);
    if (in.left || hit == 0) viewerStep(-1);
    if (in.right || hit == 3) viewerStep(+1);
    if (in.up) viewerStep(+10);
    if (in.down) viewerStep(-10);
    if (hit == 1) vBg = (vBg + 1) % 3;
    if (hit == 2 || in.ok) {
        vForce = vForce == 2 ? -1 : vForce + 1;
        viewerLoad();
    }
    if (hit == 4 || in.back) setState(S_MAIN);
    (void)labels;
}
static void viewerDraw() {
    static const Uint8 bg[3][3] = {{60, 60, 60}, {0, 0, 0}, {255, 0, 255}};
    rectFill(0, 0, VW, VH, bg[vBg][0], bg[vBg][1], bg[vBg][2]);
    if (vFiles.empty()) {
        textC(260, "TIDAK ADA FILE GFX", 3, 255, 100, 100);
    } else if (vTex.t) {
        float s = std::min(760.0f / vTex.w, 400.0f / vTex.h);
        if (s > 1.0f) s = floorf(s);
        int w = (int)(vTex.w * s), h = (int)(vTex.h * s);
        SDL_Rect d = {(VW - w) / 2, 50 + (400 - h) / 2, w, h};
        SDL_RenderCopy(gRen, vTex.t, nullptr, &d);
        static const char* modes[] = {"KEY", "ADD", "OPAQUE"};
        char buf[128];
        snprintf(buf, sizeof buf, "%d/%d  %dx%d  %s", vIdx + 1, (int)vFiles.size(), vTex.w, vTex.h, modes[vTex.mode]);
        textC(480, buf, 2);
    }
    if (!vFiles.empty()) textC(14, vFiles[vIdx], 2, 255, 255, 120);
    const char* labels[] = {"<", "BG", "MODE", ">", "BACK"};
    drawBar(labels, 5);
}

// level viewer (hasil bongkar skrip level dari platypus.exe)
static std::vector<Level> gLevels;
static int lvIdx = 0, lvScroll = 0;
static const int LV_ROWS = 15;
static void levelsEnter() {
    if (!loadLevels(gRoot + "Data/level data.dat", gLevels)) {
        toast("DATA/LEVEL DATA.DAT TIDAK DITEMUKAN");
        return;
    }
    lvIdx = 0;
    lvScroll = 0;
    setState(S_LEVELS);
}
static void levelsClamp() {
    int n = (int)gLevels[lvIdx].ev.size();
    lvScroll = std::max(0, std::min(lvScroll, std::max(0, n - LV_ROWS)));
}
static void levelsUpdate(const Input& in) {
    int hit = barHit(in, 5);
    int n = (int)gLevels.size();
    if (in.left || hit == 0) { lvIdx = (lvIdx + n - 1) % n; lvScroll = 0; }
    if (in.right || hit == 3) { lvIdx = (lvIdx + 1) % n; lvScroll = 0; }
    if (in.up) lvScroll -= 1;
    if (in.down) lvScroll += 1;
    if (hit == 1) lvScroll -= LV_ROWS;
    if (hit == 2) lvScroll += LV_ROWS;
    levelsClamp();
    if (hit == 4 || in.back) setState(S_MAIN);
}
static void levelsDraw() {
    rectFill(0, 0, VW, VH, 16, 22, 40);
    textC(10, "LEVEL VIEWER", 3);
    const Level& L = gLevels[lvIdx];
    char buf[160];
    snprintf(buf, sizeof buf, "LEVEL %d/%d  EVENT %d  %d FRAME  %s", lvIdx + 1, (int)gLevels.size(), (int)L.ev.size(),
             L.totalFrames, L.endKind ? "AKHIR AREA" : "BIASA");
    textC(48, buf, 2, 255, 255, 120);
    if (L.exact) textC(72, "PARSE OK (PAS SAMPAI PENANDA)", 2, 120, 255, 120);
    else textC(72, "PARSE TIDAK PAS", 2, 255, 100, 100);
    for (int r = 0; r < LV_ROWS; r++) {
        int i = lvScroll + r;
        if (i >= (int)L.ev.size()) break;
        const LevelEvent& e = L.ev[i];
        const OpInfo* oi = findOp(e.op);
        std::string a;
        for (int k = 0; k < e.nargs; k++) a += (k ? " " : "") + std::to_string(e.args[k]);
        snprintf(buf, sizeof buf, "%6d OP%-3d %-9s %s", e.t, e.op, oi ? oi->label : "?", a.c_str());
        std::string line = buf;
        if (line.size() > 64) line.resize(64);
        if (r % 2 == 0) rectFill(20, 100 + r * 22, VW - 40, 22, 255, 255, 255, 14);
        text(24, 104 + r * 22, line, 2);
    }
    const char* labels[] = {"<", "UP", "DOWN", ">", "BACK"};
    drawBar(labels, 5);
}

// tes suara
static std::vector<std::string> sFiles;
static int sIdx = 0;
static void soundEnter() {
    sFiles.clear();
    for (auto& f : listFiles(gRoot + "music", ".ogg")) sFiles.push_back("music/" + f);
    for (auto& f : listFiles(gRoot + "sound", ".ogg")) sFiles.push_back("sound/" + f);
    sIdx = 0;
    setState(S_SOUND);
}
static void soundPlay() {
    if (sFiles.empty()) return;
    const std::string& f = sFiles[sIdx];
    if (f.rfind("music/", 0) == 0) {
        audio.stopMusic();
        if (audio.load(gRoot + f, gMusic)) audio.playMusic(&gMusic, true);
        else toast("GAGAL DECODE OGG");
    } else {
        const Pcm* p = getSfx(f);
        if (p) audio.playSfx(p); else toast("GAGAL DECODE OGG");
    }
}
static void soundUpdate(const Input& in) {
    int hit = barHit(in, 5);
    int n = (int)sFiles.size();
    if (n && (in.left || hit == 0)) sIdx = (sIdx + n - 1) % n;
    if (n && (in.right || hit == 3)) sIdx = (sIdx + 1) % n;
    if (in.ok || hit == 1) soundPlay();
    if (hit == 2) audio.stopAll();
    if (hit == 4 || in.back) {
        audio.stopAll();
        setState(S_MAIN);
    }
}
static void soundDraw() {
    rectFill(0, 0, VW, VH, 20, 20, 30);
    textC(30, "SOUND TEST", 4);
    if (sFiles.empty()) {
        textC(260, "TIDAK ADA FILE OGG", 3, 255, 100, 100);
    } else {
        char buf[64];
        snprintf(buf, sizeof buf, "%d/%d", sIdx + 1, (int)sFiles.size());
        textC(200, buf, 3);
        textC(260, sFiles[sIdx], 3, 255, 255, 120);
    }
    const char* labels[] = {"<", "PLAY", "STOP", ">", "BACK"};
    drawBar(labels, 5);
}

// tes kontrol
struct Bullet { float x, y; };
static float px = VW / 2.0f, py = VH * 0.8f;
static std::vector<Bullet> bullets;
static int fireCd = 0, firedCount = 0;
static void touchEnter() {
    px = VW / 2.0f;
    py = VH * 0.8f;
    bullets.clear();
    firedCount = 0;
    if (!gShips.t) loadTex(gShips, gRoot + "gfx/ships.bmp");
    setState(S_TOUCH);
}
static void touchUpdate(const Input& in, float dt) {
    if (in.back || in.pause) {
        setState(S_MAIN);
        return;
    }
    px += in.ax * 360.0f * dt + in.dx;
    py += in.ay * 360.0f * dt + in.dy;
    px = std::max(20.0f, std::min((float)VW - 20.0f, px));
    py = std::max(20.0f, std::min((float)VH - 20.0f, py));
    if (fireCd > 0) fireCd--;
    if (in.fire && fireCd == 0) {
        bullets.push_back({px, py - 20});
        fireCd = 7;
        firedCount++;
        const Pcm* p = getSfx("sound/laser small.ogg");
        if (p) audio.playSfx(p);
    }
    for (auto& b : bullets) b.y -= 700.0f * dt;
    bullets.erase(std::remove_if(bullets.begin(), bullets.end(), [](const Bullet& b) { return b.y < -20; }), bullets.end());
}
static void touchDrawWorld() {
    rectFill(0, 0, VW, VH, 12, 18, 40);
    for (const Bullet& b : bullets) rectFill((int)b.x - 2, (int)b.y - 8, 4, 16, 255, 230, 80);
    if (gShips.t) {
        // ASUMSI: ships.bmp (300x49) = 6 frame lebar 50. Belum diverifikasi.
        SDL_Rect src = {0, 0, 50, gShips.h};
        SDL_Rect dst = {(int)px - 25, (int)py - gShips.h / 2, 50, gShips.h};
        SDL_RenderCopy(gRen, gShips.t, &src, &dst);
    } else {
        rectFill((int)px - 14, (int)py - 14, 28, 28, 120, 220, 120);
    }
    char buf[64];
    snprintf(buf, sizeof buf, "TEMBAKAN: %d", firedCount);
    text(10, 10, buf, 2);
    text(10, VH - 24, "TEKAN BACK / II UNTUK KELUAR", 2, 160, 160, 160);
}
static void touchDrawOverlay() {
    if (cfg.touchOpacity <= 0) return;
    Uint8 a = (Uint8)(cfg.touchOpacity * 255 / 100);
    fillCircle(tl.fcx, tl.fcy, tl.fr, 255, 80, 80, a);
    SDL_Rect pr = tl.pause;
    SDL_SetRenderDrawBlendMode(gRen, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gRen, 220, 220, 220, a);
    SDL_RenderFillRect(gRen, &pr);
    SDL_SetRenderDrawColor(gRen, 20, 20, 20, a);
    SDL_Rect b1 = {pr.x + pr.w / 4, pr.y + pr.h / 5, pr.w / 6 + 1, pr.h * 3 / 5};
    SDL_Rect b2 = {pr.x + pr.w * 5 / 9, pr.y + pr.h / 5, pr.w / 6 + 1, pr.h * 3 / 5};
    SDL_RenderFillRect(gRen, &b1);
    SDL_RenderFillRect(gRen, &b2);
    if (cfg.ctrlStyle == 1) {
        int cx = tl.jcx, cy = tl.jcy, kx = cx, ky = cy;
        for (const Finger& f : gFingers)
            if (f.role == 1) {
                cx = (int)f.ox;
                cy = (int)f.oy;
                float dx = f.x - f.ox, dy = f.y - f.oy, m = sqrtf(dx * dx + dy * dy);
                if (m > tl.jr) { dx = dx / m * tl.jr; dy = dy / m * tl.jr; }
                kx = cx + (int)dx;
                ky = cy + (int)dy;
            }
        fillCircle(cx, cy, tl.jr, 255, 255, 255, a / 3);
        fillCircle(kx, ky, tl.jr / 2, 255, 255, 255, a);
    }
}


// ---------------------------------------------------------------- GAME: menjalankan program Blitz asli dari platypus.exe
struct GameSound : SoundBackend {
    Audio& a;
    explicit GameSound(Audio& x) : a(x) {}
    uint32_t load(const std::string& p) override { return a.gLoad(p); }
    void freeSound(uint32_t h) override { a.gFree(h); }
    void setVolume(uint32_t h, float v) override { a.gSetVolume(h, v); }
    void setLoop(uint32_t h) override { a.gSetLoop(h); }
    uint32_t play(uint32_t h) override { return a.gPlay(h); }
    void chVolume(uint32_t c, float v) override { a.gChVolume(c, v); }
    void chPitch(uint32_t c, int hz) override { a.gChPitch(c, hz); }
    void stop(uint32_t c) override { a.gStop(c); }
};

// SDL scancode -> kode tombol DirectInput yang dipakai Blitz
static int sdlToDik(SDL_Scancode sc) {
    static const int letters[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
    int s = (int)sc;
    if (s >= 4 && s <= 29) return letters[s - 4];
    if (s >= 30 && s <= 38) return 2 + (s - 30);   // 1..9
    if (s == 39) return 11;                          // 0
    switch (s) {
        case SDL_SCANCODE_UP: return 200;
        case SDL_SCANCODE_DOWN: return 208;
        case SDL_SCANCODE_LEFT: return 203;
        case SDL_SCANCODE_RIGHT: return 205;
        case SDL_SCANCODE_SPACE: return 57;
        case SDL_SCANCODE_LCTRL: return 29;
        case SDL_SCANCODE_RCTRL: return 157;
        case SDL_SCANCODE_RETURN: return 28;
        case SDL_SCANCODE_ESCAPE: return 1;
    }
    return 0;
}

static SDL_Texture* gGameTex = nullptr;
static int gGameTexW = 0, gGameTexH = 0, gEscFrames = 0;

static void makeGameTex(int w, int h) {
    if (gGameTex) SDL_DestroyTexture(gGameTex);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, cfg.smooth ? "1" : "0");
    gGameTex = SDL_CreateTexture(gRen, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, w, h);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    gGameTexW = w;
    gGameTexH = h;
}

// Dipanggil program Blitz tiap Flip: proses input, tampilkan frame.
static void gameFlip(BBPlat& pl, VM& vm) {
    gPend = Input();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT: gQuit = true; vm.halted = true; break;
            case SDL_KEYDOWN: {
                if (e.key.repeat) break;
                SDL_Keycode k = e.key.keysym.sym;
                if (k == SDLK_AC_BACK) { gPend.back = true; break; }
                int d = sdlToDik(e.key.keysym.scancode);
                if (d) pl.in.press(d);
                break;
            }
            case SDL_KEYUP: { int d = sdlToDik(e.key.keysym.scancode); if (d) pl.in.release(d); break; }
            case SDL_CONTROLLERDEVICEADDED: { SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which); if (c) gPads.push_back(c); break; }
            case SDL_CONTROLLERDEVICEREMOVED: {
                SDL_GameController* c = SDL_GameControllerFromInstanceID(e.cdevice.which);
                if (c) { gPads.erase(std::remove(gPads.begin(), gPads.end(), c), gPads.end()); SDL_GameControllerClose(c); }
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN:
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START || e.cbutton.button == SDL_CONTROLLER_BUTTON_B) gPend.back = true;
                break;
            case SDL_FINGERDOWN: fingerDown(e.tfinger); break;
            case SDL_FINGERMOTION: fingerMove(e.tfinger); break;
            case SDL_FINGERUP: fingerUp(e.tfinger); break;
            case SDL_APP_WILLENTERBACKGROUND: {
                audio.pause(true);
                SDL_Event w;
                while (SDL_WaitEvent(&w)) {
                    if (w.type == SDL_APP_DIDENTERFOREGROUND) break;
                    if (w.type == SDL_QUIT) { gQuit = true; vm.halted = true; break; }
                }
                audio.pause(false);
                break;
            }
            case SDL_RENDER_TARGETS_RESET:
            case SDL_RENDER_DEVICE_RESET: gGameTexW = 0; makeFrame(); break;
            default: break;
        }
    }
    updateDst();
    calcTouchLayout();
    Input in;
    int af = cfg.autoFire;
    cfg.autoFire = 0;
    gather(in);
    cfg.autoFire = af;

    // mouse relatif: game membaca selisih dari titik tengah yang ia set lewat MoveMouse
    float stick = 12.0f * cfg.dragSens / 100.0f;
    pl.in.mx = pl.in.cx + (int)lroundf(in.dx + in.ax * stick);
    pl.in.my = pl.in.cy + (int)lroundf(in.dy + in.ay * stick);
    if (gClickFrames > 0) gClickFrames--;
    pl.in.mouse[1] = in.fire || gClickFrames > 0;
    if (gPend.back || gPend.pause) gEscFrames = 3;
    if (gEscFrames > 0) { pl.in.press(1); if (--gEscFrames == 0) pl.in.release(1); }

    if (gGameTexW != pl.gfx.W || gGameTexH != pl.gfx.H || !gGameTex) {
        gCurVW = pl.gfx.W;
        gCurVH = pl.gfx.H;
        makeGameTex(pl.gfx.W, pl.gfx.H);
        updateDst();
    }
    SDL_UpdateTexture(gGameTex, nullptr, pl.gfx.front.px.data(), pl.gfx.W * 4);
    SDL_SetRenderTarget(gRen, nullptr);
    SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
    SDL_RenderClear(gRen);
    SDL_RenderCopy(gRen, gGameTex, nullptr, &gDst);
    touchDrawOverlay();
    static Uint32 gfT = 0;
    static int gfN = 0, gfShow = 0;
    gfN++;
    if (SDL_GetTicks() - gfT >= 500) { gfShow = gfN * 1000 / (int)std::max<Uint32>(1, SDL_GetTicks() - gfT); gfN = 0; gfT = SDL_GetTicks(); }
    if (cfg.showFps) font.draw(gRen, 8, 8, "FPS " + std::to_string(gfShow), 2, 120, 255, 120, 255);
    SDL_RenderPresent(gRen);
}

static bool readAll(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[65536];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

static void startGame() {
    if (!gGameOk) { toast("FOLDER GAME BELUM LENGKAP"); return; }
    std::string exeName;
    for (auto& f : listFiles(gRoot, ".exe"))
        if (lower(f).find("platypus") != std::string::npos) { exeName = f; break; }
    if (exeName.empty()) { toast("SALIN PLATYPUS.EXE KE FOLDER GAME"); return; }
    std::vector<uint8_t> exe;
    if (!readAll(gRoot + exeName, exe)) { toast("GAGAL MEMBACA EXE"); return; }
    Program P;
    std::string err;
    if (!loadProgram(exe, P, err)) { toast("EXE DITOLAK: " + err); return; }
    exe.clear();
    std::unordered_map<std::string, int> ids;
    for (int i = 0; i < kNumImports; i++) ids[kImports[i].name] = i;
    VM vm;
    if (!decodeAll(P, ids, vm, err)) { toast("DEKODE GAGAL: " + err); return; }
    const uint32_t MSZ = 64u << 20;
    std::vector<uint8_t> mem(MSZ, 0);
    vm.M = mem.data();
    vm.MASK = MSZ - 1;
    BBRuntime rt;
    rt.init(&vm, &P);
    rt.loadImage();
    rt.gameRoot = gRoot;
    BBPlat pl(rt);
    pl.install();
    GameSound gsnd(audio);
    pl.snd = &gsnd;
    pl.onFlip = [&]() { gameFlip(pl, vm); };
    pl.onDelay = [](int ms) { SDL_Delay((Uint32)std::min(ms, 100)); };
    pl.onIdle = []() { SDL_Delay(1); };
    pl.onError = [](const std::string& m) { toast("ERROR GAME: " + m); };
    rt.onMissing = [](const char* n, uint32_t, VM&) { SDL_Log("impor belum ada: %s", n); };

    setState(S_GAME);
    gCurVW = 640; gCurVH = 480;
    gGameTexW = 0;
    gEscFrames = 0; gClickFrames = 0;
    SDL_RenderSetVSync(gRen, 0);   // kecepatan frame diatur oleh game sendiri
    vm.R[ESP] = 32u << 20;
    bool ok = vm.run(4, ~0ULL >> 1);
    if (!ok && !vm.halted) toast("GAME BERHENTI: " + vm.fault);
    SDL_RenderSetVSync(gRen, 1);
    audio.stopAll();
    audio.gReset();
    if (gGameTex) { SDL_DestroyTexture(gGameTex); gGameTex = nullptr; }
    gCurVW = VW; gCurVH = VH;
    setState(S_MAIN);
}

// ---------------------------------------------------------------- menu builder
static std::string onOff(int v) { return v ? "ON" : "OFF"; }
static void stepInt(int& v, int d, int step, int lo, int hi) {
    v += d * step;
    if (v < lo) v = hi;
    if (v > hi) v = lo;
}
static void applySettings() { audio.setVolumes(cfg.musicVol, cfg.sfxVol); }

static void buildMenus() {
    mMain.top = 205;
    mMain.step = 40;
    mMain.boxH = 34;
    mMain.items = {
        {"GAME", nullptr, [](int d) { if (d > 0) startGame(); }},
        {"TOUCH TEST", nullptr, [](int d) { if (d > 0) touchEnter(); }},
        {"ASSET VIEWER", nullptr, [](int d) { if (d > 0) viewerEnter(); }},
        {"SOUND TEST", nullptr, [](int d) { if (d > 0) soundEnter(); }},
        {"LEVEL VIEWER", nullptr, [](int d) { if (d > 0) levelsEnter(); }},
        {"SETTINGS", nullptr, [](int d) { if (d > 0) setState(S_SETTINGS); }},
        {"EXIT", nullptr, [](int d) { if (d > 0) gQuit = true; }},
    };

    mSet.top = 62;
    mSet.step = 40;
    mSet.boxH = 34;
    mSet.scale = 2;
    mSet.items = {
        {"SCALE", []() { static const char* n[] = {"FIT", "INTEGER", "STRETCH"}; return std::string(n[cfg.scaleMode]); },
         [](int d) { stepInt(cfg.scaleMode, d, 1, 0, 2); }},
        {"FILTER", []() { return std::string(cfg.smooth ? "SMOOTH" : "NEAREST"); },
         [](int) { cfg.smooth = !cfg.smooth; makeFrame(); }},
        {"MUSIC VOLUME", []() { return std::to_string(cfg.musicVol) + "%"; },
         [](int d) { stepInt(cfg.musicVol, d, 10, 0, 100); applySettings(); }},
        {"SFX VOLUME", []() { return std::to_string(cfg.sfxVol) + "%"; },
         [](int d) { stepInt(cfg.sfxVol, d, 10, 0, 100); applySettings(); }},
        {"TOUCH STYLE", []() { return std::string(cfg.ctrlStyle ? "JOYSTICK" : "DRAG"); },
         [](int) { cfg.ctrlStyle = !cfg.ctrlStyle; }},
        {"TOUCH OPACITY", []() { return std::to_string(cfg.touchOpacity) + "%"; },
         [](int d) { stepInt(cfg.touchOpacity, d, 10, 0, 100); }},
        {"TOUCH SIZE", []() { return std::to_string(cfg.touchSize) + "%"; },
         [](int d) { stepInt(cfg.touchSize, d, 10, 60, 160); }},
        {"DRAG SENSITIVITY", []() { return std::to_string(cfg.dragSens) + "%"; },
         [](int d) { stepInt(cfg.dragSens, d, 10, 50, 200); }},
        {"AUTO FIRE", []() { return onOff(cfg.autoFire); }, [](int) { cfg.autoFire = !cfg.autoFire; }},
        {"SHOW FPS", []() { return onOff(cfg.showFps); }, [](int) { cfg.showFps = !cfg.showFps; }},
        {"FPS CAP", []() { return std::to_string(cfg.fpsCap); }, [](int) { cfg.fpsCap = cfg.fpsCap == 60 ? 30 : 60; }},
        {"BACK", nullptr, [](int d) { if (d > 0) { saveSettings(cfg, gSettingsPath); setState(S_MAIN); } }},
    };
}

// ---------------------------------------------------------------- main
int main(int argc, char** argv) {
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
        SDL_Log("SDL_Init gagal: %s", SDL_GetError());
        return 1;
    }

    std::vector<std::string> cand;
#ifdef __ANDROID__
    const char* ext = SDL_AndroidGetExternalStoragePath();
    std::string appDir = std::string(ext ? ext : "/sdcard") + "/Platypus/";
    cand = {"/storage/emulated/0/Platypus/", appDir, "/storage/emulated/0/Download/Platypus/"};
    gRoot = appDir;  // default (dibuat otomatis agar muncul di File Manager)
    (void)argc; (void)argv;
#else
    gRoot = argc > 1 ? argv[1] : "./Platypus";
    if (gRoot.back() != '/') gRoot += '/';
    cand = {gRoot};
#endif
    mkdir(gRoot.c_str(), 0775);
    gTried = cand;
    gGameOk = false;
    for (const std::string& c : cand)
        if (isDir(c + "gfx")) { gRoot = c; gGameOk = true; break; }

    char* pp = SDL_GetPrefPath("platypus", "port");
    gPref = pp ? pp : "";
    if (pp) SDL_free(pp);
    gSettingsPath = gPref + "settings.ini";
    loadSettings(cfg, gSettingsPath);

    gWin = SDL_CreateWindow("Platypus", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1280, 720,
                            SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN);
    if (!gWin) { SDL_Log("Window gagal: %s", SDL_GetError()); return 1; }
    gRen = SDL_CreateRenderer(gWin, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    if (!gRen) { SDL_Log("Renderer gagal: %s", SDL_GetError()); return 1; }

    font.init(gRen);
    audio.init();
    applySettings();
    makeFrame();
    buildMenus();
    if (gGameOk) loadTex(gTitle, gRoot + "gfx/platypus title.bmp");

    Uint32 last = SDL_GetTicks(), fpsT = last;
    int fpsN = 0, fpsShow = 0;

    while (!gQuit) {
        Uint32 t0 = SDL_GetTicks();
        float dt = std::min(0.05f, (t0 - last) / 1000.0f);
        last = t0;
        updateDst();
        calcTouchLayout();

        gPend = Input();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_QUIT: gQuit = true; break;
                case SDL_KEYDOWN: onKey(e.key.keysym.sym); break;
                case SDL_CONTROLLERDEVICEADDED: {
                    SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which);
                    if (c) gPads.push_back(c);
                    break;
                }
                case SDL_CONTROLLERDEVICEREMOVED: {
                    SDL_GameController* c = SDL_GameControllerFromInstanceID(e.cdevice.which);
                    if (c) {
                        gPads.erase(std::remove(gPads.begin(), gPads.end(), c), gPads.end());
                        SDL_GameControllerClose(c);
                    }
                    break;
                }
                case SDL_CONTROLLERBUTTONDOWN: onPad(e.cbutton.button); break;
                case SDL_FINGERDOWN: fingerDown(e.tfinger); break;
                case SDL_FINGERMOTION: fingerMove(e.tfinger); break;
                case SDL_FINGERUP: fingerUp(e.tfinger); break;
                default: break;
            }
        }
        Input in = gPend;
        gather(in);

        switch (gState) {
            case S_MAIN:
                mMain.update(in);
                if (in.back) gQuit = true;
                break;
            case S_SETTINGS:
                mSet.update(in);
                if (in.back) { saveSettings(cfg, gSettingsPath); setState(S_MAIN); }
                break;
            case S_VIEWER: viewerUpdate(in); break;
            case S_SOUND: soundUpdate(in); break;
            case S_TOUCH: touchUpdate(in, dt); break;
            case S_LEVELS: levelsUpdate(in); break;
            case S_GAME: break;
        }

        // ---- render ke frame virtual
        SDL_SetRenderTarget(gRen, gFrame);
        SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
        SDL_RenderClear(gRen);
        switch (gState) {
            case S_MAIN:
                rectFill(0, 0, VW, VH, 14, 20, 44);
                if (gTitle.t) {
                    SDL_Rect d = {(VW - gTitle.w) / 2, 24, gTitle.w, gTitle.h};
                    SDL_RenderCopy(gRen, gTitle.t, nullptr, &d);
                } else {
                    textC(80, "PLATYPUS", 8);
                }
                mMain.draw();
                if (!gGameOk) {
                    textC(492, "FILE GAME TIDAK DITEMUKAN. SALIN ISI FOLDER GAME KE SALAH SATU:", 1, 255, 100, 100);
                    for (size_t i = 0; i < gTried.size(); i++)
                        textC(508 + (int)i * 14, std::to_string(i + 1) + ". " + gTried[i], 1, 255, 220, 120);
                    textC(558, "LOKASI 1 DAN 3 BUTUH IZIN STORAGE: PENGATURAN > APLIKASI > PLATYPUS > IZIN", 1, 160, 170, 190);
                } else {
                    textC(VH - 24, gRoot, 1, 120, 140, 170);
                }
                break;
            case S_SETTINGS:
                rectFill(0, 0, VW, VH, 14, 20, 44);
                textC(16, "SETTINGS", 4);
                mSet.draw();
                break;
            case S_VIEWER: viewerDraw(); break;
            case S_SOUND: soundDraw(); break;
            case S_TOUCH: touchDrawWorld(); break;
            case S_LEVELS: levelsDraw(); break;
            case S_GAME: break;
        }
        if (SDL_GetTicks() < gToastUntil) {
            int w = font.width(gToast, 2) + 24;
            rectFill((VW - w) / 2, 200, w, 40, 0, 0, 0, 220);
            textC(214, gToast, 2, 255, 220, 120);
        }

        // ---- tampilkan ke layar
        SDL_SetRenderTarget(gRen, nullptr);
        SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
        SDL_RenderClear(gRen);
        SDL_RenderCopy(gRen, gFrame, nullptr, &gDst);
        if (gState == S_TOUCH) touchDrawOverlay();

        fpsN++;
        if (SDL_GetTicks() - fpsT >= 500) {
            fpsShow = fpsN * 1000 / (int)(SDL_GetTicks() - fpsT);
            fpsN = 0;
            fpsT = SDL_GetTicks();
        }
        if (cfg.showFps) {
            font.draw(gRen, 8, 8, "FPS " + std::to_string(fpsShow), 2, 120, 255, 120, 255);
        }
        SDL_RenderPresent(gRen);

        if (cfg.fpsCap == 30) {
            Uint32 used = SDL_GetTicks() - t0;
            if (used < 33) SDL_Delay(33 - used);
        }
    }

    saveSettings(cfg, gSettingsPath);
    audio.shutdown();
    for (SDL_GameController* c : gPads) SDL_GameControllerClose(c);
    SDL_DestroyRenderer(gRen);
    SDL_DestroyWindow(gWin);
    SDL_Quit();
    return 0;
}
