#pragma once
// Runtime Blitz inti (tanpa grafis/suara): heap, string bernilai-salin, objek Type, array, Data/Read.
// Semantik mengikuti runtime Blitz3D: argumen string dikonsumsi (dilepas) oleh pemakainya.
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "blitz_imports.h"
#include "x86vm.h"

class BBRuntime {
public:
    using Handler = std::function<uint32_t(uint32_t)>;

    VM* vm = nullptr;
    Program* prog = nullptr;

    // ---------- heap sederhana di dalam memori VM ----------
    uint32_t heapTop = 0x400000, heapLimit = 0x1800000;
    std::map<uint32_t, std::vector<uint32_t>> freeLists;
    uint32_t alloc(uint32_t n) {
        n = (n + 15) & ~15u;
        auto& fl = freeLists[n];
        uint32_t a;
        if (!fl.empty()) { a = fl.back(); fl.pop_back(); }
        else {
            if (heapTop + n + 16 > heapLimit) { vm->fault = "heap habis"; return 0; }
            a = heapTop + 16;
            heapTop += n + 16;
        }
        vm->st(a - 8, n);
        memset(vm->M + a, 0, n);
        return a;
    }
    void release(uint32_t a) {
        if (!a) return;
        freeLists[vm->ld(a - 8)].push_back(a);
    }

    // ---------- string ----------
    static const uint32_t STR_BASE = 0x70000000u;
    std::vector<std::string> strs;
    std::vector<uint32_t> strFree;
    uint32_t newStr(const std::string& s) {
        uint32_t i;
        if (!strFree.empty()) { i = strFree.back(); strFree.pop_back(); strs[i] = s; }
        else { i = (uint32_t)strs.size(); strs.push_back(s); }
        return STR_BASE + i;
    }
    std::string& str(uint32_t h) {
        static std::string empty;
        empty.clear();
        if (h < STR_BASE || h - STR_BASE >= strs.size()) return empty;
        return strs[h - STR_BASE];
    }
    std::string take(uint32_t h) {  // ambil isi lalu lepas
        std::string s = str(h);
        relStr(h);
        return s;
    }
    void relStr(uint32_t h) {
        if (h >= STR_BASE && h - STR_BASE < strs.size()) { strs[h - STR_BASE].clear(); strFree.push_back(h - STR_BASE); }
    }
    std::string cstr(uint32_t addr) {
        std::string s;
        for (uint32_t a = addr; a < vm->MASK; a++) { char c = (char)vm->M[a]; if (!c) break; s += c; }
        return s;
    }

    // ---------- Data/Read ----------
    uint32_t dataPtr = 0;

    // ---------- objek ----------
    // BBObj = [fields, next, prev, type, ref]; tipe: +0 jenis, +4 sentinel "used"(BBObj), +0x18 "free", +0x2c jumlah field
    uint32_t usedOf(uint32_t type) { return type + 4; }
    uint32_t objNew(uint32_t type) {
        uint32_t cnt = vm->ld(type + 0x2c);
        uint32_t o = alloc(20), f = alloc(cnt * 4 + 4);
        vm->st(o + 0, f);
        vm->st(o + 12, type);
        vm->st(o + 16, 0);
        uint32_t used = usedOf(type), last = vm->ld(used + 8);  // used.prev
        vm->st(o + 4, used);
        vm->st(o + 8, last);
        vm->st(last + 4, o);
        vm->st(used + 8, o);
        return o;
    }
    void objFree(uint32_t o) { release(o); }
    void objDelete(uint32_t o) {
        if (!o || !vm->ld(o)) return;
        uint32_t n = vm->ld(o + 4), p = vm->ld(o + 8);
        vm->st(p + 4, n);
        vm->st(n + 8, p);
        release(vm->ld(o));
        vm->st(o, 0);
        if ((int32_t)vm->ld(o + 16) <= 0) objFree(o);
    }
    void objRelease(uint32_t o) {
        if (!o) return;
        int32_t r = (int32_t)vm->ld(o + 16) - 1;
        vm->st(o + 16, (uint32_t)r);
        if (r <= 0 && !vm->ld(o)) objFree(o);
    }
    void objStore(uint32_t var, uint32_t o) {
        uint32_t old = vm->ld(var);
        if (old) objRelease(old);
        vm->st(var, o);
        if (o) vm->st(o + 16, vm->ld(o + 16) + 1);
    }
    uint32_t objNextOf(uint32_t o) {
        uint32_t type = vm->ld(o + 12), used = usedOf(type), n = vm->ld(o + 4);
        return n == used ? 0 : n;
    }
    uint32_t objPrevOf(uint32_t o) {
        uint32_t type = vm->ld(o + 12), used = usedOf(type), p = vm->ld(o + 8);
        return p == used ? 0 : p;
    }

    // ---------- RNG ----------
    uint32_t rngState = 0x2545F491u;
    uint32_t rnd32() {
        rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
        return rngState;
    }

    // ---------- tabel impor ----------
    std::vector<Handler> table;
    std::unordered_map<std::string, int> ids;
    std::vector<uint8_t> traced;
    std::function<void(const char*, uint32_t, VM&)> onMissing;

    uint32_t arg(uint32_t a, int i) { return vm->ld(a + 4 * i); }
    float argf(uint32_t a, int i) { uint32_t b = vm->ld(a + 4 * i); float f; memcpy(&f, &b, 4); return f; }
    static uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

    void reg(const char* name, Handler h) {
        auto it = ids.find(name);
        if (it != ids.end()) table[it->second] = std::move(h);
    }

    void init(VM* v, Program* p) {
        vm = v; prog = p;
        table.assign(kNumImports, Handler());
        for (int i = 0; i < kNumImports; i++) ids[kImports[i].name] = i;
        vm->impN.clear();
        for (int i = 0; i < kNumImports; i++) vm->impN.push_back(kImports[i].argBytes);
        vm->onImport = [this](VM&, int id, uint32_t a) -> uint32_t {
            if (table[id]) return table[id](a);
            if (onMissing) onMissing(kImports[id].name, a, *vm);
            return 0;
        };
        registerCore();
        registerFiles();
    }

    void registerCore() {
        // --- sistem ---
        reg("__bbLoadLibs", [this](uint32_t) { return 0u; });
        reg("__bbRestore", [this](uint32_t a) { dataPtr = arg(a, 0); return 0u; });
        reg("__bbReadInt", [this](uint32_t) {
            uint32_t k = vm->ld(dataPtr), v = vm->ld(dataPtr + 4); dataPtr += 8;
            if (k == 2) { float f; memcpy(&f, &v, 4); return (uint32_t)(int32_t)f; }
            if (k == 4) return (uint32_t)atoi(cstr(v).c_str());
            return v;
        });
        reg("__bbReadFloat", [this](uint32_t) {
            uint32_t k = vm->ld(dataPtr), v = vm->ld(dataPtr + 4); dataPtr += 8;
            if (k == 1) return fbits((float)(int32_t)v);
            if (k == 4) return fbits((float)atof(cstr(v).c_str()));
            return v;
        });
        reg("__bbReadStr", [this](uint32_t) {
            uint32_t k = vm->ld(dataPtr), v = vm->ld(dataPtr + 4); dataPtr += 8;
            if (k == 1) return newStr(std::to_string((int32_t)v));
            if (k == 2) { float f; memcpy(&f, &v, 4); return newStr(std::to_string(f)); }
            return newStr(cstr(v));
        });
        // --- string ---
        reg("__bbStrConst", [this](uint32_t a) { return newStr(cstr(arg(a, 0))); });
        reg("__bbStrLoad", [this](uint32_t a) { uint32_t h = vm->ld(arg(a, 0)); return newStr(h ? str(h) : std::string()); });
        reg("__bbStrStore", [this](uint32_t a) {
            uint32_t var = arg(a, 0), s = arg(a, 1), old = vm->ld(var);
            if (old) relStr(old);
            vm->st(var, s);
            return 0u;
        });
        reg("__bbStrConcat", [this](uint32_t a) {
            uint32_t x = arg(a, 0), y = arg(a, 1);
            std::string t = str(y);
            strs[x - STR_BASE] += t;
            relStr(y);
            return x;
        });
        reg("__bbStrCompare", [this](uint32_t a) {
            uint32_t x = arg(a, 0), y = arg(a, 1);
            int c = str(x).compare(str(y));
            relStr(x); relStr(y);
            return (uint32_t)(c < 0 ? -1 : (c > 0 ? 1 : 0));
        });
        reg("__bbStrFromInt", [this](uint32_t a) { return newStr(std::to_string((int32_t)arg(a, 0))); });
        reg("__bbStrRelease", [this](uint32_t a) { relStr(arg(a, 0)); return 0u; });
        reg("_flen", [this](uint32_t a) { return (uint32_t)take(arg(a, 0)).size(); });
        reg("_fasc", [this](uint32_t a) { std::string s = take(arg(a, 0)); return (uint32_t)(s.empty() ? 0 : (unsigned char)s[0]); });
        reg("_fchr", [this](uint32_t a) { return newStr(std::string(1, (char)arg(a, 0))); });
        reg("_fleft", [this](uint32_t a) { std::string s = take(arg(a, 0)); int n = (int)arg(a, 1); if (n < 0) n = 0; return newStr(s.substr(0, (size_t)n)); });
        reg("_fright", [this](uint32_t a) {
            std::string s = take(arg(a, 0)); int n = (int)arg(a, 1); if (n < 0) n = 0;
            return newStr(n >= (int)s.size() ? s : s.substr(s.size() - (size_t)n));
        });
        reg("_fmid", [this](uint32_t a) {
            std::string s = take(arg(a, 0)); int st = (int)arg(a, 1), n = (int)arg(a, 2);
            if (st < 1) st = 1;
            if (st - 1 >= (int)s.size() || n < 0) return newStr("");
            return newStr(s.substr((size_t)st - 1, (size_t)n));
        });
        reg("_fupper", [this](uint32_t a) { std::string s = take(arg(a, 0)); for (auto& c : s) c = (char)toupper((unsigned char)c); return newStr(s); });
        // --- objek ---
        reg("__bbObjNew", [this](uint32_t a) { return objNew(arg(a, 0)); });
        reg("__bbObjDelete", [this](uint32_t a) { objDelete(arg(a, 0)); return 0u; });
        reg("__bbObjRelease", [this](uint32_t a) { objRelease(arg(a, 0)); return 0u; });
        reg("__bbObjStore", [this](uint32_t a) { objStore(arg(a, 0), arg(a, 1)); return 0u; });
        reg("__bbObjCompare", [this](uint32_t a) { return arg(a, 0) == arg(a, 1) ? 0u : 1u; });
        reg("__bbObjFirst", [this](uint32_t a) { uint32_t u = usedOf(arg(a, 0)), n = vm->ld(u + 4); return n == u ? 0u : n; });
        reg("__bbObjLast", [this](uint32_t a) { uint32_t u = usedOf(arg(a, 0)), p = vm->ld(u + 8); return p == u ? 0u : p; });
        reg("__bbObjNext", [this](uint32_t a) { uint32_t o = arg(a, 0); return o ? objNextOf(o) : 0u; });
        reg("__bbObjPrev", [this](uint32_t a) { uint32_t o = arg(a, 0); return o ? objPrevOf(o) : 0u; });
        reg("__bbObjEachFirst", [this](uint32_t a) {
            uint32_t var = arg(a, 0), u = usedOf(arg(a, 1)), n = vm->ld(u + 4);
            n = n == u ? 0 : n;
            objStore(var, n);
            return n;
        });
        reg("__bbObjEachNext", [this](uint32_t a) {
            uint32_t var = arg(a, 0), cur = vm->ld(var);
            uint32_t n = cur ? objNextOf(cur) : 0;
            objStore(var, n);
            return n;
        });
        reg("__bbObjDeleteEach", [this](uint32_t a) {
            uint32_t u = usedOf(arg(a, 0));
            while (true) { uint32_t n = vm->ld(u + 4); if (n == u) break; objDelete(n); }
            return 0u;
        });
        // --- array: [data, tipe, dimensi, ukuran...] ---
        reg("__bbDimArray", [this](uint32_t a) {
            uint32_t d = arg(a, 0), dims = vm->ld(d + 8), total = 1;
            for (uint32_t i = 0; i < dims; i++) total *= vm->ld(d + 12 + 4 * i);
            vm->st(d, alloc(total * 4 + 4));
            return 0u;
        });
        reg("__bbUndimArray", [this](uint32_t a) {
            uint32_t d = arg(a, 0), p = vm->ld(d);
            if (p) release(p);
            vm->st(d, 0);
            return 0u;
        });
        // --- matematika ---
        reg("__bbMod", [this](uint32_t a) { int32_t y = (int32_t)arg(a, 1); return y ? (uint32_t)((int32_t)arg(a, 0) % y) : 0u; });
        reg("__bbFMod", [this](uint32_t a) { return fbits(fmodf(argf(a, 0), argf(a, 1))); });
        reg("__bbAbs", [this](uint32_t a) { int32_t v = (int32_t)arg(a, 0); return (uint32_t)(v < 0 ? -v : v); });
        reg("_fsin", [this](uint32_t a) { return fbits(sinf(argf(a, 0) * 0.01745329252f)); });
        reg("_fcos", [this](uint32_t a) { return fbits(cosf(argf(a, 0) * 0.01745329252f)); });
        reg("_fatan", [this](uint32_t a) { return fbits(atanf(argf(a, 0)) * 57.29577951f); });
        reg("_fsqr", [this](uint32_t a) { return fbits(sqrtf(argf(a, 0))); });
        reg("_fseedrnd", [this](uint32_t a) { rngState = arg(a, 0) | 1u; return 0u; });
        reg("_frand", [this](uint32_t a) {
            int32_t lo = (int32_t)arg(a, 0), hi = (int32_t)arg(a, 1);
            if (hi < lo) std::swap(lo, hi);
            return (uint32_t)(lo + (int32_t)(rnd32() % (uint32_t)(hi - lo + 1)));
        });
        reg("_frnd", [this](uint32_t a) {
            float lo = argf(a, 0), hi = argf(a, 1);
            return fbits(lo + (hi - lo) * (float)(rnd32() & 0xffffff) / 16777216.0f);
        });
    }


    // ---------- file (relatif ke folder game) ----------
    std::string gameRoot;
    std::vector<FILE*> files{nullptr};
    // Cocokkan path tanpa peduli huruf besar/kecil (game memakai "data\\..." sedangkan foldernya "Data").
    std::string resolve(std::string p) {
        for (auto& c : p) if (c == '\\') c = '/';
        std::string cur = gameRoot;
        size_t i = 0;
        while (i < p.size()) {
            size_t j = p.find('/', i);
            std::string comp = p.substr(i, j == std::string::npos ? std::string::npos : j - i);
            i = j == std::string::npos ? p.size() : j + 1;
            if (comp.empty() || comp == ".") continue;
            std::string exact = cur + comp;
            struct stat sb;
            if (stat(exact.c_str(), &sb) == 0) { cur = exact; }
            else {
                std::string found;
                if (DIR* d = opendir(cur.c_str())) {
                    std::string lc = comp;
                    for (auto& c : lc) c = (char)tolower((unsigned char)c);
                    while (dirent* e = readdir(d)) {
                        std::string n = e->d_name, ln = n;
                        for (auto& c : ln) c = (char)tolower((unsigned char)c);
                        if (ln == lc) { found = n; break; }
                    }
                    closedir(d);
                }
                cur += found.empty() ? comp : found;
            }
            if (i < p.size()) cur += "/";
        }
        return cur;
    }
    uint32_t addFile(FILE* f) { if (!f) return 0; files.push_back(f); return (uint32_t)files.size() - 1; }
    FILE* fileOf(uint32_t h) { return h && h < files.size() ? files[h] : nullptr; }
    void registerFiles() {
        reg("_freadfile", [this](uint32_t a) { return addFile(fopen(resolve(take(arg(a, 0))).c_str(), "rb")); });
        reg("_fwritefile", [this](uint32_t a) { return addFile(fopen(resolve(take(arg(a, 0))).c_str(), "wb")); });
        reg("_fclosefile", [this](uint32_t a) { uint32_t h = arg(a, 0); if (FILE* f = fileOf(h)) { fclose(f); files[h] = nullptr; } return 0u; });
        reg("_freadbyte", [this](uint32_t a) { FILE* f = fileOf(arg(a, 0)); int c = f ? fgetc(f) : -1; return (uint32_t)(c < 0 ? 0 : c); });
        reg("_freadint", [this](uint32_t a) { FILE* f = fileOf(arg(a, 0)); int32_t v = 0; if (!f || fread(&v, 4, 1, f) != 1) v = 0; return (uint32_t)v; });
        reg("_freadstring", [this](uint32_t a) {
            FILE* f = fileOf(arg(a, 0)); int32_t n = 0; std::string s;
            if (f && fread(&n, 4, 1, f) == 1 && n > 0 && n < (1 << 20)) { s.resize((size_t)n); if (fread(&s[0], 1, (size_t)n, f) != (size_t)n) s.clear(); }
            return newStr(s);
        });
        reg("_freadline", [this](uint32_t a) {
            FILE* f = fileOf(arg(a, 0)); std::string s; int c;
            while (f && (c = fgetc(f)) != EOF && c != '\n') if (c != '\r') s += (char)c;
            return newStr(s);
        });
        reg("_fwriteint", [this](uint32_t a) { FILE* f = fileOf(arg(a, 0)); int32_t v = (int32_t)arg(a, 1); if (f) fwrite(&v, 4, 1, f); return 0u; });
        reg("_fwritebyte", [this](uint32_t a) { FILE* f = fileOf(arg(a, 0)); if (f) fputc((int)arg(a, 1) & 0xff, f); return 0u; });
        reg("_fwritestring", [this](uint32_t a) {
            FILE* f = fileOf(arg(a, 0)); std::string s = take(arg(a, 1)); int32_t n = (int32_t)s.size();
            if (f) { fwrite(&n, 4, 1, f); fwrite(s.data(), 1, s.size(), f); }
            return 0u;
        });
        reg("_fexecfile", [this](uint32_t a) { relStr(arg(a, 0)); return 0u; });
    }

    // Terapkan relokasi data dan salin image ke memori VM.
    void loadImage() {
        memcpy(vm->M, prog->blob.data(), prog->imageEnd);
        for (auto& r : prog->dataRelocs) {
            auto it = prog->defs.find(r.second);
            uint32_t add = 0;
            if (it != prog->defs.end()) add = it->second;
            else if (r.second == "__bbIntType") add = 1;      // penanda tipe elemen/field (tidak dideref)
            else if (r.second == "__bbFltType") add = 2;
            else if (r.second == "__bbStrType") add = 3;
            vm->st(r.first, vm->ld(r.first) + add);
        }
    }
};
