#pragma once
// Parser skrip level Platypus (Data/level data.dat).
// Format (dibongkar dari platypus.exe): aliran int32 little-endian. Satu "record" = satu level,
// diakhiri penanda 0x9E051FB8 (level biasa) / 0x23A15D71 (akhir area) / 0x2A6FE0EF (akhir file).
// Isi record: urutan event [delay][op][argumen...]; delay = frame sejak event sebelumnya.
// Jumlah argumen tiap op ada di tabel kOps (diverifikasi: 20/20 level terbaca tepat sampai penanda).
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct OpInfo {
    int op;
    int argc;
    const char* label;
};

static const OpInfo kOps[] = {
    {354354365, 0, "SPECIAL"},
    {597777777, 0, "SPECIAL"},
    {1, 2, "ENEMY"},
    {2, 2, ""},
    {3, 2, ""},
    {4, 3, "ENEMY T4"},
    {5, 2, "ENEMY T2"},
    {6, 2, "ENEMY T3"},
    {7, 0, "TEXT"},
    {8, 0, "TEXT"},
    {9, 0, ""},
    {10, 4, "ENEMY T6"},
    {11, 4, "ENEMY T7"},
    {12, 1, ""},
    {13, 2, ""},
    {15, 1, ""},
    {16, 0, "TEXT"},
    {17, 0, "TEXT"},
    {18, 0, "TEXT"},
    {20, 0, "TEXT"},
    {21, 0, "SOUND"},
    {22, 0, "COUNTER"},
    {23, 1, ""},
    {24, 1, ""},
    {25, 0, ""},
    {26, 0, "TEXT"},
    {27, 0, ""},
    {28, 1, ""},
    {29, 1, ""},
    {30, 3, "ENEMY"},
    {33, 1, "OBJECT"},
    {34, 1, "OBJECT"},
    {35, 0, "OBJECT"},
    {36, 1, "OBJECT"},
    {37, 1, "ENEMY T8"},
    {38, 4, "ENEMY T9"},
    {39, 1, "ENEMY T10"},
    {40, 4, "ENEMY T11"},
    {41, 0, "ENEMY T12"},
    {42, 1, ""},
    {43, 2, "OBJECT"},
    {44, 0, ""},
    {45, 1, ""},
    {46, 3, "BALLOON"},
    {47, 6, "OBJECT"},
    {48, 2, "ENEMY T13"},
    {49, 3, "ENEMY T14"},
    {50, 0, ""},
    {51, 1, ""},
    {52, 2, "ENEMY T15"},
    {53, 1, ""},
    {54, 1, ""},
    {55, 1, ""},
    {56, 1, "TURRET"},
    {57, 0, ""},
    {58, 0, ""},
    {60, 0, "TEXT"},
    {61, 0, "TEXT"},
    {62, 0, "STARBURST"},
    {63, 7, "ENEMY T18"},
    {64, 4, "ENEMY T12"},
    {65, 1, ""},
    {66, 1, ""},
    {67, 1, "OBJECT"},
    {68, 1, "OBJECT"},
    {69, 1, "ENEMY T19"},
    {70, 5, "OBJECT"},
    {71, 1, "ENEMY T20"},
    {72, 0, "ENEMY T21"},
    {73, 0, "OBJECT"},
    {74, 0, "ENEMY T26"},
    {75, 1, "OBJECT"},
    {76, 1, "ENEMY T27"},
    {78, 0, "ENEMY T28"},
    {79, 0, "ENEMY T29"},
    {80, 1, "OBJECT"},
    {81, 4, "ENEMY T30"},
    {82, 0, "ENEMY T31"},
    {83, 4, "ENEMY T32"},
    {84, 0, "ENEMY T33"},
    {85, 0, "TEXT"},
    {86, 0, ""},
    {87, 0, ""},
    {88, 0, "COUNTER"},
    {89, 0, "TEXT"},
    {90, 0, "TEXT"},
    {91, 0, ""},
    {92, 3, "TEXT"},
    {93, 0, "VOLUME"},
    {94, 1, "LOAD SND"},
    {100, 0, ""},
};

inline const OpInfo* findOp(int op) {
    for (const OpInfo& o : kOps)
        if (o.op == op) return &o;
    return nullptr;
}

struct LevelEvent {
    int t;      // waktu absolut (frame) = jumlah delay sampai event ini
    int delay;  // delay relatif
    int op;
    int nargs;
    int args[8];
};

struct Level {
    std::vector<LevelEvent> ev;
    int endKind = 0;       // 0 = level biasa, 1 = akhir area
    bool exact = false;    // true bila seluruh record terbaca pas sampai penanda
    int totalFrames = 0;
};

inline bool loadLevels(const std::string& path, std::vector<Level>& out) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<int32_t> v;
    int32_t x;
    while (fread(&x, 4, 1, f) == 1) v.push_back(x);
    fclose(f);

    const int32_t T_END = (int32_t)0x9E051FB8u, T_END2 = 0x23A15D71, T_EOF = 0x2A6FE0EF;
    std::vector<int32_t> cur;
    for (int32_t s : v) {
        if (s != T_END && s != T_END2 && s != T_EOF) {
            cur.push_back(s);
            continue;
        }
        Level L;
        L.endKind = (s == T_END2) ? 1 : 0;
        int n = (int)cur.size(), pos = 0, t = 0;
        bool bad = false;
        while (pos < n - 1) {
            const OpInfo* oi = findOp(cur[pos + 1]);
            if (!oi || pos + 2 + oi->argc > n - 1 || oi->argc > 8) { bad = true; break; }
            LevelEvent e;
            e.delay = cur[pos];
            t += e.delay;
            e.t = t;
            e.op = cur[pos + 1];
            e.nargs = oi->argc;
            for (int i = 0; i < 8; i++) e.args[i] = i < oi->argc ? cur[pos + 2 + i] : 0;
            L.ev.push_back(e);
            pos += 2 + oi->argc;
        }
        L.exact = !bad && pos == n - 1;
        L.totalFrames = t + (n > 0 ? cur[n - 1] : 0);
        out.push_back(L);
        cur.clear();
        if (s == T_EOF) break;
    }
    return !out.empty();
}
