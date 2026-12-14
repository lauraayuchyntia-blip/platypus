#pragma once
// Memuat program Blitz dari platypus.exe MILIK PENGGUNA (tidak ada materi game di repo ini).
// Struktur (hasil analisis): RCDATA id 1111 di .rsrc berisi blob:
//   u32 ukuran_image, lalu image (kode x86 mulai offset 4, lalu string/data),
//   lalu tabel simbol: [definisi: nama\0 u32]... diakhiri "_vzzz_im",
//   u32 jumlah, [reloc kode: nama\0 u32]..., u32 jumlah, [reloc data/variabel: nama\0 u32]...
// Alamat definisi = nilai + 4; lokasi reloc = nilai + 4. Alamat VM = offset blob (identitas).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

struct RelInfo {
    std::string name;
};

struct Program {
    std::vector<uint8_t> blob;
    uint32_t codeStart = 4;
    uint32_t codeEnd = 0;     // akhir kode (awal data), diisi dari fungsi user terakhir
    uint32_t imageEnd = 0;    // akhir image (kode + data)
    std::unordered_map<std::string, uint32_t> defs;
    std::unordered_map<uint32_t, std::string> relocAt;  // lokasi field -> nama simbol
    std::vector<std::pair<uint32_t, std::string>> dataRelocs;  // reloc di area data
};

static inline uint32_t rd32(const std::vector<uint8_t>& v, size_t o) {
    uint32_t x = 0;
    if (o + 4 <= v.size()) memcpy(&x, v.data() + o, 4);
    return x;
}

// Ambil blob RCDATA #1111 dari exe. Mengembalikan false bila tidak ditemukan.
inline bool extractBlob(const std::vector<uint8_t>& exe, std::vector<uint8_t>& out, std::string& err) {
    if (exe.size() < 0x200 || exe[0] != 'M' || exe[1] != 'Z') { err = "bukan file exe"; return false; }
    uint32_t pe = rd32(exe, 0x3c);
    if (rd32(exe, pe) != 0x4550) { err = "header PE tidak valid"; return false; }
    uint16_t nsec = (uint16_t)(exe[pe + 6] | (exe[pe + 7] << 8));
    uint16_t optsz = (uint16_t)(exe[pe + 20] | (exe[pe + 21] << 8));
    uint32_t rsrcRva = 0, rsrcRaw = 0;
    for (int i = 0; i < nsec; i++) {
        size_t o = pe + 24 + optsz + (size_t)i * 40;
        if (memcmp(&exe[o], ".rsrc", 5) == 0) {
            rsrcRva = rd32(exe, o + 12);
            rsrcRaw = rd32(exe, o + 20);
        }
    }
    if (!rsrcRaw) { err = "section .rsrc tidak ada"; return false; }
    auto dirEntries = [&](uint32_t off, std::vector<std::pair<uint32_t, uint32_t>>& e) {
        uint16_t nn = (uint16_t)(exe[rsrcRaw + off + 12] | (exe[rsrcRaw + off + 13] << 8));
        uint16_t ni = (uint16_t)(exe[rsrcRaw + off + 14] | (exe[rsrcRaw + off + 15] << 8));
        for (int i = 0; i < nn + ni; i++)
            e.push_back({rd32(exe, rsrcRaw + off + 16 + i * 8), rd32(exe, rsrcRaw + off + 20 + i * 8)});
    };
    std::vector<std::pair<uint32_t, uint32_t>> t1;
    dirEntries(0, t1);
    for (auto& a : t1) {
        if (a.first != 10) continue;  // RT_RCDATA
        std::vector<std::pair<uint32_t, uint32_t>> t2;
        dirEntries(a.second & 0x7fffffff, t2);
        for (auto& b : t2) {
            if (b.first != 1111) continue;
            std::vector<std::pair<uint32_t, uint32_t>> t3;
            dirEntries(b.second & 0x7fffffff, t3);
            if (t3.empty()) continue;
            uint32_t de = rsrcRaw + (t3[0].second & 0x7fffffff);
            uint32_t rva = rd32(exe, de), size = rd32(exe, de + 4);
            size_t raw = rva - rsrcRva + rsrcRaw;
            if (raw + size > exe.size()) { err = "resource terpotong"; return false; }
            out.assign(exe.begin() + raw, exe.begin() + raw + size);
            return true;
        }
    }
    err = "program Blitz (RCDATA 1111) tidak ditemukan; exe ini bukan Platypus v1.13d?";
    return false;
}

inline bool loadProgram(const std::vector<uint8_t>& exe, Program& P, std::string& err) {
    if (!extractBlob(exe, P.blob, err)) return false;
    const std::vector<uint8_t>& b = P.blob;
    P.imageEnd = rd32(b, 0) + 4;
    size_t pos = P.imageEnd + 4;
    auto readName = [&](std::string& nm, uint32_t& v) {
        size_t e = pos;
        while (e < b.size() && b[e] != 0) e++;
        if (e + 5 > b.size()) return false;
        nm.assign((const char*)&b[pos], e - pos);
        v = rd32(b, e + 1);
        pos = e + 5;
        return true;
    };
    std::string nm;
    uint32_t v;
    while (readName(nm, v)) {
        P.defs[nm] = v + 4;
        if (nm == "_vzzz_im") break;
    }
    if (P.defs.empty() || !P.defs.count("_vzzz_im")) { err = "tabel simbol tidak dikenali (versi exe berbeda?)"; return false; }
    for (int sec = 0; sec < 2; sec++) {
        uint32_t cnt = rd32(b, pos);
        pos += 4;
        for (uint32_t i = 0; i < cnt; i++) {
            if (!readName(nm, v)) { err = "tabel reloc terpotong"; return false; }
            P.relocAt[v + 4] = nm;
            if (v + 4 >= 0x5faa7 - 0 && v + 4 < P.imageEnd) P.dataRelocs.push_back({v + 4, nm});
        }
    }
    // akhir kode = alamat fungsi user terakhir + panjangnya; diambil dari data: ret terakhir sebelum area string
    P.codeEnd = 0;
    for (auto& d : P.defs)
        if (d.first.size() > 2 && d.first[0] == '_' && d.first[1] == 'f' && d.second > P.codeEnd) P.codeEnd = d.second;
    return true;
}
