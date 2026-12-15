#pragma once
// Emulator x86 kecil untuk program Blitz yang dikompilasi (49 jenis instruksi + x87 dasar).
// Tidak berisi materi game: kode yang dijalankan dibaca dari platypus.exe milik pengguna.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "loader.h"

enum : uint8_t {
    O_NOP = 0, O_MOV, O_ADD, O_SUB, O_AND, O_OR, O_CMP, O_SHL, O_SAR, O_SHR, O_IMUL2, O_IMUL3, O_NEG, O_IDIV, O_CDQ,
    O_LEA, O_MOVZX, O_SETCC, O_JCC, O_JMP, O_CALL, O_RET, O_PUSH, O_POP, O_FLD, O_FILD, O_FISTP, O_FSTP, O_FADDP,
    O_FSUBP, O_FSUBRP, O_FMULP, O_FDIVP, O_FCHS, O_FUCOMPP, O_FNSTSW, O_SAHF
};

enum { EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7 };

struct Opd {
    uint8_t k = 0;      // 0 kosong, 1 reg32, 2 imm, 3 mem, 4 reg8
    uint8_t r = 0;
    uint8_t base = 0xff;
    int32_t d = 0;      // displacement (sudah + alamat simbol) atau imm
    int32_t raw = 0;    // nilai mentah field (untuk disassembly)
    uint8_t mod = 0;
};

struct Insn {
    uint8_t op = 0, len = 0, cc = 0;
    Opd d, s;
    int32_t imm = 0;
    uint32_t target = 0;
    int16_t imp = -1;
    uint16_t retn = 0;
};

struct Decoder {
    const Program& P;
    const std::unordered_map<std::string, int>& impId;
    std::string err;

    Decoder(const Program& p, const std::unordered_map<std::string, int>& ids) : P(p), impId(ids) {}

    bool decode(uint32_t a, Insn& I) {
        const uint8_t* p = P.blob.data() + a;
        int i = 0;
        I = Insn();
        bool bad = false;
        auto rel = [&](uint32_t loc) -> const std::string* {
            auto it = P.relocAt.find(loc);
            return it == P.relocAt.end() ? nullptr : &it->second;
        };
        auto r32 = [&](int off) { int32_t v; memcpy(&v, p + off, 4); return v; };
        auto symaddr = [&](const std::string& n) -> uint32_t {
            auto it = P.defs.find(n);
            if (it == P.defs.end()) { bad = true; err = "simbol tak dikenal: " + n; return 0; }
            return it->second;
        };
        auto modrm = [&](Opd& rm, uint8_t& regf, bool byteReg) {
            uint8_t m = p[i++];
            int mod = m >> 6, r = m & 7;
            regf = (m >> 3) & 7;
            rm.mod = (uint8_t)mod;
            if (mod == 3) { rm.k = byteReg ? 4 : 1; rm.r = (uint8_t)r; return; }
            rm.k = 3; rm.base = 0xff; rm.d = 0;
            bool disp32 = false;
            if (r == 4) {
                uint8_t sib = p[i++];
                int idx = (sib >> 3) & 7, bs = sib & 7;
                if (idx != 4) { bad = true; err = "SIB dengan indeks tidak didukung"; }
                if (bs == 5 && mod == 0) disp32 = true; else rm.base = (uint8_t)bs;
            } else if (r == 5 && mod == 0) {
                disp32 = true;
            } else {
                rm.base = (uint8_t)r;
            }
            if (mod == 1) { rm.d = (int8_t)p[i++]; rm.raw = rm.d; }
            else if (mod == 2) { rm.raw = r32(i); rm.d = rm.raw; i += 4; }
            else if (disp32) {
                uint32_t loc = a + i;
                rm.raw = r32(i); rm.d = rm.raw; i += 4;
                if (const std::string* n = rel(loc)) rm.d += (int32_t)symaddr(*n);
            }
        };
        auto imm32 = [&](Opd& o) {
            uint32_t loc = a + i;
            o.k = 2; o.raw = r32(i); o.d = o.raw; i += 4;
            if (const std::string* n = rel(loc)) o.d += (int32_t)symaddr(*n);
        };
        auto imm8 = [&](Opd& o) { o.k = 2; o.raw = (int8_t)p[i]; o.d = o.raw; i++; };
        auto reg = [&](Opd& o, uint8_t r) { o.k = 1; o.r = r; };
        auto branch = [&](bool is32) {
            uint32_t loc = a + i;
            int32_t disp = is32 ? r32(i) : (int8_t)p[i];
            i += is32 ? 4 : 1;
            if (const std::string* n = rel(loc)) I.target = symaddr(*n);
            else I.target = a + i + disp;
        };
        uint8_t b = p[i++], f = 0;
        static const uint8_t aluBase[] = {0x01, 0x09, 0x21, 0x29, 0x39};
        static const uint8_t aluOp[] = {O_ADD, O_OR, O_AND, O_SUB, O_CMP};
        bool done = false;
        for (int k = 0; k < 5 && !done; k++) {
            if (b == aluBase[k]) { I.op = aluOp[k]; modrm(I.d, f, false); reg(I.s, f); done = true; }
            else if (b == aluBase[k] + 2) { I.op = aluOp[k]; modrm(I.s, f, false); reg(I.d, f); done = true; }
            else if (b == aluBase[k] + 4) { I.op = aluOp[k]; reg(I.d, EAX); imm32(I.s); done = true; }
        }
        if (!done) {
            done = true;
            if (b == 0x90) I.op = O_NOP;
            else if (b >= 0x50 && b <= 0x57) { I.op = O_PUSH; reg(I.s, b - 0x50); }
            else if (b >= 0x58 && b <= 0x5f) { I.op = O_POP; reg(I.d, b - 0x58); }
            else if (b >= 0xb8 && b <= 0xbf) { I.op = O_MOV; reg(I.d, b - 0xb8); imm32(I.s); }
            else if (b == 0x89) { I.op = O_MOV; modrm(I.d, f, false); reg(I.s, f); }
            else if (b == 0x8b) { I.op = O_MOV; modrm(I.s, f, false); reg(I.d, f); }
            else if (b == 0xc7) { I.op = O_MOV; modrm(I.d, f, false); if (f != 0) bad = true; imm32(I.s); }
            else if (b == 0x8d) { I.op = O_LEA; modrm(I.s, f, false); reg(I.d, f); }
            else if (b == 0x81 || b == 0x83) {
                modrm(I.d, f, false);
                static const int8_t m81[8] = {O_ADD, O_OR, -1, -1, O_AND, O_SUB, -1, O_CMP};
                if (m81[f] < 0) bad = true; else I.op = (uint8_t)m81[f];
                if (b == 0x81) imm32(I.s); else imm8(I.s);
            }
            else if (b == 0xc1 || b == 0xd1) {
                modrm(I.d, f, false);
                if (f == 4) I.op = O_SHL; else if (f == 5) I.op = O_SHR; else if (f == 7) I.op = O_SAR; else bad = true;
                if (b == 0xc1) imm8(I.s); else { I.s.k = 2; I.s.d = I.s.raw = 1; }
            }
            else if (b == 0x69 || b == 0x6b) {
                I.op = O_IMUL3; modrm(I.s, f, false); reg(I.d, f);
                if (b == 0x69) { Opd t; imm32(t); I.imm = t.d; } else { Opd t; imm8(t); I.imm = t.d; }
            }
            else if (b == 0xf7) {
                modrm(I.d, f, false);
                if (f == 3) I.op = O_NEG; else if (f == 7) I.op = O_IDIV; else bad = true;
            }
            else if (b == 0x99) I.op = O_CDQ;
            else if (b == 0x9e) I.op = O_SAHF;
            else if (b >= 0x70 && b <= 0x7f) { I.op = O_JCC; I.cc = b & 15; branch(false); }
            else if (b == 0xe9) { I.op = O_JMP; branch(true); }
            else if (b == 0xeb) { I.op = O_JMP; branch(false); }
            else if (b == 0xe8) {
                I.op = O_CALL;
                uint32_t loc = a + i;
                int32_t disp = r32(i); i += 4;
                if (const std::string* n = rel(loc)) {
                    auto it = impId.find(*n);
                    if (it != impId.end()) I.imp = (int16_t)it->second;
                    else I.target = symaddr(*n);
                } else I.target = a + i + disp;
            }
            else if (b == 0xc3) { I.op = O_RET; }
            else if (b == 0xc2) { I.op = O_RET; I.retn = (uint16_t)(p[i] | (p[i + 1] << 8)); i += 2; }
            else if (b == 0x0f) {
                uint8_t c = p[i++];
                if (c == 0xaf) { I.op = O_IMUL2; modrm(I.s, f, false); reg(I.d, f); }
                else if (c == 0xb6) {
                    I.op = O_MOVZX; modrm(I.s, f, true); reg(I.d, f);
                    if (I.s.k != 4) { bad = true; err = "movzx memori tidak didukung"; }
                }
                else if (c >= 0x90 && c <= 0x9f) {
                    I.op = O_SETCC; I.cc = c & 15; modrm(I.d, f, true);
                    if (I.d.k != 4) bad = true;
                }
                else if (c >= 0x80 && c <= 0x8f) { I.op = O_JCC; I.cc = c & 15; branch(true); }
                else bad = true;
            }
            else if (b == 0xd9) {
                if (p[i] == 0xe0) { I.op = O_FCHS; i++; }
                else { modrm(I.s, f, false); if (f == 0 && I.s.k == 3) I.op = O_FLD; else if (f == 3 && I.s.k == 3) { I.op = O_FSTP; I.d = I.s; } else bad = true; }
            }
            else if (b == 0xdb) {
                modrm(I.s, f, false);
                if (f == 0 && I.s.k == 3) I.op = O_FILD; else if (f == 3 && I.s.k == 3) { I.op = O_FISTP; I.d = I.s; } else bad = true;
            }
            else if (b == 0xde) {
                uint8_t m = p[i++];
                if (m == 0xc1) I.op = O_FADDP; else if (m == 0xc9) I.op = O_FMULP; else if (m == 0xe9) I.op = O_FSUBP;
                else if (m == 0xe1) I.op = O_FSUBRP; else if (m == 0xf9) I.op = O_FDIVP; else bad = true;
            }
            else if (b == 0xda) { if (p[i] == 0xe9) { I.op = O_FUCOMPP; i++; } else bad = true; }
            else if (b == 0xdf) { if (p[i] == 0xe0) { I.op = O_FNSTSW; i++; } else bad = true; }
            else bad = true;
        }
        I.len = (uint8_t)i;
        if (bad && err.empty()) err = "opcode tak dikenal";
        return !bad;
    }
};

static const char* kReg32[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
static const char* kReg8[] = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
static const char* kCC[] = {"o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g"};

inline std::string opdText(const Opd& o) {
    char b[64];
    switch (o.k) {
        case 1: return kReg32[o.r];
        case 4: return kReg8[o.r];
        case 2: snprintf(b, sizeof b, "0x%x", (uint32_t)o.raw); return b;
        case 3:
            if (o.base == 0xff) { snprintf(b, sizeof b, "DWORD PTR ds:0x%x", (uint32_t)o.raw); return b; }
            if (o.mod == 0 || o.raw == 0) snprintf(b, sizeof b, "DWORD PTR [%s]", kReg32[o.base]);
            else snprintf(b, sizeof b, "DWORD PTR [%s%s0x%x]", kReg32[o.base], o.raw < 0 ? "-" : "+", (unsigned)(o.raw < 0 ? -(int64_t)o.raw : o.raw));
            return b;
    }
    return "";
}

// Teks mirip objdump (-M intel) untuk validasi dekoder.
inline std::string insnText(const Insn& I) {
    static const char* nm[] = {"nop", "mov", "add", "sub", "and", "or", "cmp", "shl", "sar", "shr", "imul", "imul", "neg", "idiv",
                               "cdq", "lea", "movzx", "set", "j", "jmp", "call", "ret", "push", "pop", "fld", "fild", "fistp",
                               "fstp", "faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fchs", "fucompp", "fnstsw", "sahf"};
    std::string m = nm[I.op];
    if (I.op == O_SETCC) m = std::string("set") + kCC[I.cc];
    if (I.op == O_JCC) m = std::string("j") + kCC[I.cc];
    std::string o;
    switch (I.op) {
        case O_PUSH: o = opdText(I.s); break;
        case O_POP: o = opdText(I.d); break;
        case O_FLD: case O_FILD: o = opdText(I.s); break;
        case O_FSTP: case O_FISTP: o = opdText(I.d); break;
        case O_NEG: case O_IDIV: o = opdText(I.d); break;
        case O_SETCC: o = opdText(I.d); break;
        case O_FADDP: case O_FSUBP: case O_FSUBRP: case O_FMULP: case O_FDIVP: o = "st(1),st"; break;
        case O_FNSTSW: o = "ax"; break;
        case O_IMUL3: { char b[32]; snprintf(b, sizeof b, ",0x%x", (uint32_t)I.imm); o = opdText(I.d) + "," + opdText(I.s) + b; break; }
        case O_LEA: {
            char b[64];
            snprintf(b, sizeof b, "[%s%s0x%x]", kReg32[I.s.base], I.s.raw < 0 ? "-" : "+", (unsigned)(I.s.raw < 0 ? -(int64_t)I.s.raw : I.s.raw));
            o = opdText(I.d) + "," + (I.s.raw == 0 ? std::string("[") + kReg32[I.s.base] + "]" : std::string(b));
            break;
        }
        case O_RET: { char b[16]; if (I.retn) snprintf(b, sizeof b, "0x%x", I.retn); else b[0] = 0; o = b; break; }
        case O_JCC: case O_JMP: case O_CALL: o = ""; break;
        default:
            if (I.d.k) { o = opdText(I.d); if (I.s.k) o += "," + opdText(I.s); }
            else if (I.s.k) o = opdText(I.s);
    }
    return m + " " + o;
}

struct VM {
    uint8_t* M = nullptr;
    uint32_t MASK = 0;
    uint32_t R[8] = {0};
    bool CF = false, ZF = false, SF = false, OF = false;
    double fs[8] = {0};
    int ft = 0;
    uint32_t fsw = 0;
    std::vector<Insn> code;
    std::vector<int32_t> at;  // alamat -> indeks instruksi
    std::function<uint32_t(VM&, int, uint32_t)> onImport;
    std::vector<int> impN;
    uint64_t steps = 0;
    std::string fault;

    uint32_t ld(uint32_t a) const { uint32_t v; memcpy(&v, M + (a & MASK), 4); return v; }
    void st(uint32_t a, uint32_t v) { memcpy(M + (a & MASK), &v, 4); }
    void fpush(double v) { ft = (ft - 1) & 7; fs[ft] = v; }
    double fpop() { double v = fs[ft]; ft = (ft + 1) & 7; return v; }

    uint32_t ea(const Opd& o) const { return (o.base == 0xff ? 0u : R[o.base]) + (uint32_t)o.d; }
    uint32_t get(const Opd& o) const {
        switch (o.k) {
            case 1: return R[o.r];
            case 2: return (uint32_t)o.d;
            case 3: return ld(ea(o));
            case 4: return o.r < 4 ? (R[o.r] & 0xff) : ((R[o.r - 4] >> 8) & 0xff);
        }
        return 0;
    }
    void put(const Opd& o, uint32_t v) {
        if (o.k == 1) R[o.r] = v;
        else if (o.k == 3) st(ea(o), v);
        else if (o.k == 4) {
            if (o.r < 4) R[o.r] = (R[o.r] & ~0xffu) | (v & 0xff);
            else R[o.r - 4] = (R[o.r - 4] & ~0xff00u) | ((v & 0xff) << 8);
        }
    }
    bool cond(int cc) const {
        switch (cc) {
            case 0: return OF; case 1: return !OF; case 2: return CF; case 3: return !CF; case 4: return ZF; case 5: return !ZF;
            case 6: return CF || ZF; case 7: return !CF && !ZF; case 8: return SF; case 9: return !SF;
            case 12: return SF != OF; case 13: return SF == OF; case 14: return ZF || SF != OF; case 15: return !ZF && SF == OF;
        }
        return false;
    }
    static double f32(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
    static uint32_t bits(double d) { float f = (float)d; uint32_t b; memcpy(&b, &f, 4); return b; }
    static uint32_t f2i(double x) {
        double r = std::nearbyint(x);
        if (!(r >= -2147483648.0 && r <= 2147483647.0)) return 0x80000000u;
        return (uint32_t)(int32_t)r;
    }
    void flagsSub(uint32_t a, uint32_t b, uint32_t r) { CF = a < b; ZF = r == 0; SF = (int32_t)r < 0; OF = (((a ^ b) & (a ^ r)) >> 31) & 1; }
    void flagsAdd(uint32_t a, uint32_t b, uint32_t r) { CF = r < a; ZF = r == 0; SF = (int32_t)r < 0; OF = ((~(a ^ b) & (a ^ r)) >> 31) & 1; }
    void flagsLogic(uint32_t r) { CF = OF = false; ZF = r == 0; SF = (int32_t)r < 0; }

    // Jalankan dari 'entry' sampai ret ke sentinel. true = selesai normal.
    bool run(uint32_t entry, uint64_t maxSteps) {
        const uint32_t SENT = 0xFFFFFFF0u;
        R[ESP] -= 4;
        st(R[ESP], SENT);
        uint32_t pc = entry;
        for (uint64_t n = 0; n < maxSteps; n++, steps++) {
            if (pc >= at.size() || at[pc] < 0) { fault = "pc tidak valid"; pcFault = pc; return false; }
            const Insn& I = code[at[pc]];
            uint32_t next = pc + I.len;
            switch (I.op) {
                case O_NOP: break;
                case O_MOV: put(I.d, get(I.s)); break;
                case O_ADD: { uint32_t a = get(I.d), b = get(I.s), r = a + b; flagsAdd(a, b, r); put(I.d, r); break; }
                case O_SUB: { uint32_t a = get(I.d), b = get(I.s), r = a - b; flagsSub(a, b, r); put(I.d, r); break; }
                case O_CMP: { uint32_t a = get(I.d), b = get(I.s), r = a - b; flagsSub(a, b, r); break; }
                case O_AND: { uint32_t r = get(I.d) & get(I.s); flagsLogic(r); put(I.d, r); break; }
                case O_OR: { uint32_t r = get(I.d) | get(I.s); flagsLogic(r); put(I.d, r); break; }
                case O_SHL: put(I.d, get(I.d) << (get(I.s) & 31)); break;
                case O_SHR: put(I.d, get(I.d) >> (get(I.s) & 31)); break;
                case O_SAR: put(I.d, (uint32_t)((int32_t)get(I.d) >> (get(I.s) & 31))); break;
                case O_IMUL2: put(I.d, (uint32_t)((int32_t)get(I.d) * (int32_t)get(I.s))); break;
                case O_IMUL3: put(I.d, (uint32_t)((int32_t)get(I.s) * I.imm)); break;
                case O_NEG: { uint32_t a = get(I.d), r = (uint32_t)-(int32_t)a; CF = a != 0; ZF = r == 0; SF = (int32_t)r < 0; OF = a == 0x80000000u; put(I.d, r); break; }
                case O_CDQ: R[EDX] = (int32_t)R[EAX] < 0 ? 0xffffffffu : 0; break;
                case O_IDIV: {
                    int64_t nn = ((int64_t)(int32_t)R[EDX] << 32) | (uint32_t)R[EAX];
                    int32_t d = (int32_t)get(I.d);
                    if (d == 0) { R[EAX] = 0x80000000u; R[EDX] = 0; }
                    else { R[EAX] = (uint32_t)(int32_t)(nn / d); R[EDX] = (uint32_t)(int32_t)(nn % d); }
                    break;
                }
                case O_LEA: R[I.d.r] = ea(I.s); break;
                case O_MOVZX: put(I.d, get(I.s)); break;
                case O_SETCC: put(I.d, cond(I.cc) ? 1u : 0u); break;
                case O_JCC: if (cond(I.cc)) next = I.target; break;
                case O_JMP: next = I.target; break;
                case O_CALL:
                    if (I.imp >= 0) {
                        R[ESP] -= 4;
                        R[EAX] = onImport(*this, I.imp, R[ESP] + 4);
                        R[ESP] += 4 + (uint32_t)impN[I.imp];
                        if (halted) return true;
                    } else {
                        R[ESP] -= 4;
                        st(R[ESP], next);
                        next = I.target;
                    }
                    break;
                case O_RET: {
                    uint32_t ra = ld(R[ESP]);
                    R[ESP] += 4 + I.retn;
                    if (ra == SENT) return true;
                    next = ra;
                    break;
                }
                case O_PUSH: { uint32_t v = get(I.s); R[ESP] -= 4; st(R[ESP], v); break; }
                case O_POP: { uint32_t v = ld(R[ESP]); R[ESP] += 4; put(I.d, v); break; }
                case O_FLD: fpush(f32(get(I.s))); break;
                case O_FILD: fpush((double)(int32_t)get(I.s)); break;
                case O_FISTP: put(I.d, f2i(fpop())); break;
                case O_FSTP: put(I.d, bits(fpop())); break;
                case O_FADDP: { double t = fpop(); fs[ft] = fs[ft] + t; break; }
                case O_FSUBP: { double t = fpop(); fs[ft] = fs[ft] - t; break; }
                case O_FSUBRP: { double t = fpop(); fs[ft] = t - fs[ft]; break; }
                case O_FMULP: { double t = fpop(); fs[ft] = fs[ft] * t; break; }
                case O_FDIVP: { double t = fpop(); fs[ft] = fs[ft] / t; break; }
                case O_FCHS: fs[ft] = -fs[ft]; break;
                case O_FUCOMPP: {
                    double x = fs[ft], y = fs[(ft + 1) & 7];
                    fpop(); fpop();
                    fsw = (x != x || y != y) ? 0x4500 : (x > y ? 0 : (x < y ? 0x100 : 0x4000));
                    break;
                }
                case O_FNSTSW: R[EAX] = (R[EAX] & ~0xffffu) | fsw; break;
                case O_SAHF: { uint32_t h = (R[EAX] >> 8) & 0xff; CF = h & 1; ZF = (h >> 6) & 1; SF = (h >> 7) & 1; break; }
            }
            pc = next;
        }
        fault = "batas langkah";
        pcFault = pc;
        return false;
    }
    bool halted = false;
    uint32_t pcFault = 0;
};

// Dekode seluruh area kode. Berhenti setelah 'ret' pada fungsi user terakhir.
inline bool decodeAll(const Program& P, const std::unordered_map<std::string, int>& impId, VM& vm, std::string& err) {
    Decoder D(P, impId);
    uint32_t lastFn = 0;
    for (auto& d : P.defs)
        if (d.first.size() > 2 && d.first[0] == '_' && d.first[1] == 'f' && d.second > lastFn && P.blob[d.second] == 0x53) lastFn = d.second;
    vm.code.clear();
    vm.at.assign(P.imageEnd + 16, -1);
    uint32_t a = P.codeStart;
    while (a < P.imageEnd) {
        Insn I;
        if (!D.decode(a, I)) { char b[160]; snprintf(b, sizeof b, "dekode gagal di 0x%x (%s)", a, D.err.c_str()); err = b; return false; }
        vm.at[a] = (int32_t)vm.code.size();
        vm.code.push_back(I);
        a += I.len;
        if (a > lastFn && I.op == O_RET) break;
    }
    return true;
}
