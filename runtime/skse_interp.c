/* Compact 32-bit x86 integer interpreter for SKSE plugins. */
#include "skse_interp.h"
#include <string.h>
#include <time.h>

static const char *g_err = "none";
const char *skse_interp_error(void) { return g_err; }

static uint64_t interp_rdtsc(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static void interp_cpuid(CPU *c) {
    uint32_t leaf = c->r[0];
    if (leaf == 0) {
        c->r[0] = 1; c->r[3] = 0x756E6547u; c->r[2] = 0x6C65746Eu; c->r[1] = 0x49656E69u;
    } else if (leaf == 1) {
        c->r[0] = 0x00000F29u; c->r[3] = 0; c->r[1] = 0;
        c->r[2] = (1u << 0) | (1u << 4) | (1u << 15) | (1u << 23) | (1u << 25) | (1u << 26);
    } else {
        c->r[0] = c->r[1] = c->r[2] = c->r[3] = 0;
    }
}

static int fault(SkseVm *vm, const char *why) {
    if (!vm->fault) { vm->fault = 1; g_err = why; }
    return -1;
}

static int in_mem(SkseVm *vm, uint32_t a, uint32_t n) {
    return a >= 0x10000u && (uint64_t)a + n <= vm->mem_limit;
}
static uint32_t rd32(SkseVm *vm, uint32_t a) {
    if (!in_mem(vm, a, 4)) { fault(vm, "read out of guest memory"); return 0; }
    return M32(a);
}
static void wr32(SkseVm *vm, uint32_t a, uint32_t v) {
    if (!in_mem(vm, a, 4)) { fault(vm, "write out of guest memory"); return; }
    M32(a) = v;
}
static uint32_t rd16(SkseVm *vm, uint32_t a) {
    if (!in_mem(vm, a, 2)) { fault(vm, "read out of guest memory"); return 0; }
    return M16(a);
}
static void wr16(SkseVm *vm, uint32_t a, uint16_t v) {
    if (!in_mem(vm, a, 2)) { fault(vm, "write out of guest memory"); return; }
    M16(a) = v;
}
static uint8_t rd8(SkseVm *vm, uint32_t a) {
    if (!in_mem(vm, a, 1)) { fault(vm, "read out of guest memory"); return 0; }
    return M8(a);
}
static void wr8(SkseVm *vm, uint32_t a, uint8_t v) {
    if (!in_mem(vm, a, 1)) { fault(vm, "write out of guest memory"); return; }
    M8(a) = v;
}

static void rd128(SkseVm *vm, uint32_t a, uint32_t out[4]) {
    if (!in_mem(vm, a, 16)) { fault(vm, "vector read out of guest memory"); memset(out, 0, 16); return; }
    for (int i = 0; i < 4; i++) out[i] = M32(a + 4 * i);
}
static void wr128(SkseVm *vm, uint32_t a, const uint32_t in[4]) {
    if (!in_mem(vm, a, 16)) { fault(vm, "vector write out of guest memory"); return; }
    for (int i = 0; i < 4; i++) M32(a + 4 * i) = in[i];
}

static uint32_t reg_get(CPU *c, int r) { return c->r[r & 7]; }
static void reg_set(CPU *c, int r, uint32_t v) { c->r[r & 7] = v; }

static uint32_t get_opnd(SkseVm *vm, int size, int idx) {
    CPU *c = vm->c;
    if (size == 1) {
        uint32_t r = c->r[idx & 3];
        return (idx & 4) ? ((r >> 8) & 0xFF) : (r & 0xFF);
    }
    if (size == 2) return c->r[idx & 7] & 0xFFFF;
    return reg_get(c, idx);
}
static void set_opnd(SkseVm *vm, int size, int idx, uint32_t v) {
    CPU *c = vm->c;
    if (size == 1) {
        int lo = idx & 3;
        if (idx & 4) c->r[lo] = (c->r[lo] & ~0xFF00u) | ((v & 0xFF) << 8);
        else c->r[lo] = (c->r[lo] & ~0xFFu) | (v & 0xFF);
        return;
    }
    if (size == 2) { c->r[idx & 7] = (c->r[idx & 7] & ~0xFFFFu) | (v & 0xFFFF); return; }
    reg_set(c, idx, v);
}

static uint32_t mem_r(SkseVm *vm, int size, uint32_t a) {
    if (size == 1) return rd8(vm, a);
    if (size == 2) return rd16(vm, a);
    return rd32(vm, a);
}
static void mem_w(SkseVm *vm, int size, uint32_t a, uint32_t v) {
    if (size == 1) wr8(vm, a, (uint8_t)v);
    else if (size == 2) wr16(vm, a, (uint16_t)v);
    else wr32(vm, a, v);
}

/* Decodes ModRM at `ip`; writes effective address or register index. */
static int decode_modrm(SkseVm *vm, uint32_t *ip, int *reg, int *is_mem, uint32_t *addr) {
    uint8_t b = rd8(vm, (*ip)++);
    int mod = b >> 6, r = (b >> 3) & 7, rm = b & 7;
    *reg = r;
    if (mod == 3) { *is_mem = 0; *addr = (uint32_t)rm; return 0; }
    uint32_t a = 0;
    if (rm == 4) {
        uint8_t sib = rd8(vm, (*ip)++);
        int scale = sib >> 6, idx = (sib >> 3) & 7, base = sib & 7;
        uint32_t val = 0;
        if (base == 5 && mod == 0) val = rd32(vm, *ip);
        else val = reg_get(vm->c, base);
        if (idx != 4) val += reg_get(vm->c, idx) << scale;
        a = val;
    } else if (mod == 0 && rm == 5) {
        a = rd32(vm, *ip); *ip += 4;
    } else {
        a = reg_get(vm->c, rm);
    }
    if (mod == 1) { int8_t d = (int8_t)rd8(vm, (*ip)++); a += (uint32_t)(int32_t)d; }
    else if (mod == 2) { a += rd32(vm, *ip); *ip += 4; }
    *is_mem = 1;
    *addr = a;
    return 0;
}

static uint32_t rm_read(SkseVm *vm, int size, int is_mem, uint32_t a) {
    return is_mem ? mem_r(vm, size, a) : get_opnd(vm, size, (int)a);
}
static void rm_write(SkseVm *vm, int size, int is_mem, uint32_t a, uint32_t v) {
    if (is_mem) mem_w(vm, size, a, v); else set_opnd(vm, size, (int)a, v);
}

static int cond(SkseVm *vm, int cc) {
    Flags *f = &vm->f;
    switch (cc & 15) {
    case 0: return f->of;
    case 1: return !f->of;
    case 2: return f->cf;
    case 3: return !f->cf;
    case 4: return f->zf;
    case 5: return !f->zf;
    case 6: return f->cf || f->zf;
    case 7: return !f->cf && !f->zf;
    case 8: return f->sf;
    case 9: return !f->sf;
    case 10: return f->pf;
    case 11: return !f->pf;
    case 12: return f->sf != f->of;
    case 13: return f->sf == f->of;
    case 14: return f->zf || (f->sf != f->of);
    default: return !f->zf && (f->sf == f->of);
    }
}

static uint32_t do_alu(SkseVm *vm, int op, int size, uint32_t a, uint32_t b) {
    Flags *f = &vm->f;
    uint8_t opsize = (uint8_t)size;
    uint32_t r = 0;
    if (size == 1) {
        a &= 0xFF; b &= 0xFF;
        switch (op) {
        case 0: r = add8((uint8_t)a, (uint8_t)b, f); break;
        case 1: r = logic8((uint8_t)(a | b), f); break;
        case 2: r = adc8((uint8_t)a, (uint8_t)b, f); break;
        case 3: r = sbb8((uint8_t)a, (uint8_t)b, f); break;
        case 4: r = logic8((uint8_t)(a & b), f); break;
        case 5: r = sub8((uint8_t)a, (uint8_t)b, f); break;
        case 6: r = logic8((uint8_t)(a ^ b), f); break;
        default: sub8((uint8_t)a, (uint8_t)b, f); r = a; break;
        }
        return r & 0xFF;
    }
    if (size == 2) {
        a &= 0xFFFF; b &= 0xFFFF;
        switch (op) {
        case 0: r = add16((uint16_t)a, (uint16_t)b, f); break;
        case 1: r = logic16((uint16_t)(a | b), f); break;
        case 2: r = adc16((uint16_t)a, (uint16_t)b, f); break;
        case 3: r = sbb16((uint16_t)a, (uint16_t)b, f); break;
        case 4: r = logic16((uint16_t)(a & b), f); break;
        case 5: r = sub16((uint16_t)a, (uint16_t)b, f); break;
        case 6: r = logic16((uint16_t)(a ^ b), f); break;
        default: sub16((uint16_t)a, (uint16_t)b, f); r = a; break;
        }
        return r & 0xFFFF;
    }
    switch (op) {
    case 0: r = add32(a, b, f); break;
    case 1: r = logic32(a | b, f); break;
    case 2: r = adc32(a, b, f); break;
    case 3: r = sbb32(a, b, f); break;
    case 4: r = logic32(a & b, f); break;
    case 5: r = sub32(a, b, f); break;
    case 6: r = logic32(a ^ b, f); break;
    default: sub32(a, b, f); r = a; break;
    }
    (void)opsize;
    return r;
}

static int step(SkseVm *vm, uint32_t *next) {
    CPU *c = vm->c;
    uint32_t ip = *next;
    uint8_t p66 = 0, pfs = 0, pf2 = 0, pf3 = 0;
    (void)pf2;
    for (;;) {
        uint8_t b = rd8(vm, ip);
        if (vm->fault) return -1;
        if (b == 0x66) { p66 = 1; ip++; continue; }
        if (b == 0x64) { pfs = 1; ip++; continue; }
        if (b == 0xF0) { ip++; continue; }
        if (b == 0xF2) { pf2 = 1; ip++; continue; }
        if (b == 0xF3) { pf3 = 1; ip++; continue; }
        if (b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x65) { ip++; continue; }
        break;
    }
    uint8_t op = rd8(vm, ip++);
    int osz = p66 ? 2 : 4;
    uint32_t imm_at = ip;

    /* Segment override: FS-relative accesses get the TEB base. */
    #define FIX_ADDR(a) do { if (pfs) (a) += c->fs_base; } while (0)

    if (op >= 0x40 && op <= 0x47) {
        int r = op - 0x40;
        uint32_t v = get_opnd(vm, osz, r);
        uint32_t res = osz == 2 ? inc16((uint16_t)v, &vm->f) : inc32(v, &vm->f);
        set_opnd(vm, osz, r, res);
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op >= 0x48 && op <= 0x4F) {
        int r = op - 0x48;
        uint32_t v = get_opnd(vm, osz, r);
        uint32_t res = osz == 2 ? dec16((uint16_t)v, &vm->f) : dec32(v, &vm->f);
        set_opnd(vm, osz, r, res);
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op >= 0x50 && op <= 0x57) { uint32_t v = get_opnd(vm, osz, op - 0x50); c->r[4] -= osz; mem_w(vm, osz, c->r[4], v); *next = ip; return vm->fault ? -1 : 0; }
    if (op >= 0x58 && op <= 0x5F) { uint32_t v = mem_r(vm, osz, c->r[4]); c->r[4] += osz; set_opnd(vm, osz, op - 0x58, v); *next = ip; return vm->fault ? -1 : 0; }
    if (op == 0x90) { *next = ip; return 0; }
    if (op == 0x60) { /* pushad */
        uint32_t sp0 = c->r[4];
        for (int r = 0; r < 8; r++) {
            uint32_t v = r == 4 ? sp0 : c->r[r];
            c->r[4] -= 4; wr32(vm, c->r[4], v);
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0x61) { /* popad */
        for (int r = 7; r >= 0; r--) {
            uint32_t v = rd32(vm, c->r[4]); c->r[4] += 4;
            if (r != 4) c->r[r] = v;
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0x9C) { /* pushfd */
        uint32_t efl = (vm->f.cf ? 1u : 0) | (vm->f.zf ? 0x40u : 0) |
                       (vm->f.sf ? 0x80u : 0) | (vm->f.of ? 0x800u : 0) |
                       (vm->f.pf ? 4u : 0) | 0x202u;
        c->r[4] -= 4; wr32(vm, c->r[4], efl);
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0x9D) { /* popfd */
        uint32_t efl = rd32(vm, c->r[4]); c->r[4] += 4;
        vm->f.cf = efl & 1; vm->f.pf = (efl >> 2) & 1; vm->f.zf = (efl >> 6) & 1;
        vm->f.sf = (efl >> 7) & 1; vm->f.of = (efl >> 11) & 1;
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op >= 0xA0 && op <= 0xA3) { /* mov al/eAX, moffs or moffs, al/eAX */
        uint32_t addr = rd32(vm, ip); ip += 4;
        if (pfs) addr += c->fs_base;
        if (op == 0xA0) c->r[0] = (c->r[0] & ~0xFFu) | rd8(vm, addr);
        else if (op == 0xA1) { if (osz == 2) c->r[0] = (c->r[0] & ~0xFFFFu) | rd16(vm, addr); else c->r[0] = rd32(vm, addr); }
        else if (op == 0xA2) wr8(vm, addr, (uint8_t)c->r[0]);
        else { if (osz == 2) wr16(vm, addr, (uint16_t)c->r[0]); else wr32(vm, addr, c->r[0]); }
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0xA5 || op == 0xAB || op == 0xAD) { /* movsd / stosd / lodsd */
        uint32_t count = pf3 ? c->r[1] : 1;
        int32_t step = c->df ? -4 : 4;
        uint32_t si = c->r[6], di = c->r[7];
        while (count--) {
            if (op == 0xA5 || op == 0xAD) {
                uint32_t v = rd32(vm, si);
                if (op == 0xA5) wr32(vm, di, v); else c->r[0] = v;
                si += (uint32_t)step; di += (uint32_t)step;
            } else {
                wr32(vm, di, c->r[0]);
                di += (uint32_t)step;
            }
        }
        c->r[6] = si; c->r[7] = di;
        if (pf3) c->r[1] = 0;
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0xA4 || op == 0xAA || op == 0xAC) { /* movsb / stosb / lodsb */
        uint32_t count = pf3 ? c->r[1] : 1;
        int32_t step = c->df ? -1 : 1;
        uint32_t si = c->r[6], di = c->r[7];
        while (count--) {
            if (op == 0xA4 || op == 0xAC) {
                uint8_t v = rd8(vm, si);
                if (op == 0xA4) wr8(vm, di, v); else c->r[0] = (c->r[0] & ~0xFFu) | v;
                si += (uint32_t)step; di += (uint32_t)step;
            } else {
                wr8(vm, di, (uint8_t)c->r[0]);
                di += (uint32_t)step;
            }
        }
        c->r[6] = si; c->r[7] = di;
        if (pf3) c->r[1] = 0;
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op == 0xA6 || op == 0xA7 || op == 0xAE || op == 0xAF) { /* cmps/scas */
        int size = (op == 0xA6 || op == 0xAE) ? 1 : 4;
        uint32_t count = pf3 || pf2 ? c->r[1] : 1;
        int32_t step = c->df ? -size : size;
        uint32_t si = c->r[6], di = c->r[7];
        while (count) {
            uint32_t a, b;
            if (op == 0xA6 || op == 0xA7) {
                a = mem_r(vm, size, si); b = mem_r(vm, size, di);
                si += (uint32_t)step; di += (uint32_t)step;
            } else {
                a = get_opnd(vm, size, 0); b = mem_r(vm, size, di);
                di += (uint32_t)step;
            }
            do_alu(vm, 7, size, a, b);
            if (vm->fault) return -1;
            count--;
            if (pf2) { if (vm->f.zf) break; }        /* repne: while != */
            else if (pf3) { if (!vm->f.zf) break; }  /* repe: while == */
        }
        c->r[1] = count; c->r[6] = si; c->r[7] = di;
        *next = ip; return 0;
    }
    if (op == 0x98) {
        if (osz == 2) c->r[0] = (c->r[0] & ~0xFFFFu) | (uint16_t)(int16_t)(int8_t)c->r[0];
        else c->r[0] = (uint32_t)(int32_t)(int16_t)c->r[0];
        *next = ip; return 0;
    }
    if (op == 0x9E) { /* sahf */
        uint8_t ah = (uint8_t)(c->r[0] >> 8);
        vm->f.cf = ah & 1; vm->f.pf = (ah >> 2) & 1; vm->f.zf = (ah >> 6) & 1;
        vm->f.sf = (ah >> 7) & 1;
        *next = ip; return 0;
    }
    if (op == 0x9F) { /* lahf */
        uint8_t ah = (uint8_t)((vm->f.cf ? 1 : 0) | (vm->f.pf ? 4 : 0) |
                               (vm->f.zf ? 0x40 : 0) | (vm->f.sf ? 0x80 : 0) | 2);
        c->r[0] = (c->r[0] & ~0xFF00u) | ((uint32_t)ah << 8);
        *next = ip; return 0;
    }
    if (op == 0x99) { int32_t v = (int32_t)c->r[0]; c->r[2] = v < 0 ? 0xFFFFFFFFu : 0; *next = ip; return 0; }
    if (op == 0xC9) { c->r[4] = c->r[5]; uint32_t v = mem_r(vm, 4, c->r[4]); c->r[4] += 4; c->r[5] = v; *next = ip; return vm->fault ? -1 : 0; }
    if (op == 0xF8) { vm->f.cf = 0; *next = ip; return 0; }
    if (op == 0xF9) { vm->f.cf = 1; *next = ip; return 0; }
    if (op == 0xFC || op == 0xFD) { c->df = op == 0xFD; *next = ip; return 0; }
    if (op == 0xFA || op == 0xFB) { *next = ip; return 0; }
    if (op == 0xCC) return fault(vm, "int3");

    /* MOV reg, imm (B0-BF) */
    if (op >= 0xB0 && op <= 0xB7) {
        uint8_t v = rd8(vm, ip++);
        set_opnd(vm, 1, op - 0xB0, v);
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op >= 0xB8 && op <= 0xBF) {
        uint32_t v = osz == 2 ? rd16(vm, imm_at) : rd32(vm, imm_at);
        ip = imm_at + osz;
        set_opnd(vm, osz, op - 0xB8, v);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* ALU r/m forms (opcodes 00..3D with low bits 0..3) */
    if ((op & 0x07) <= 3 && op < 0x40) {
        int dir = (op & 2) ? 1 : 0;  /* 0: r/m op reg; 1: reg op r/m */
        int alu = (op >> 3) & 7;
        int size = (op & 1) ? osz : 1;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t vrm = rm_read(vm, size, is_mem, a);
        uint32_t vr = get_opnd(vm, size, reg);
        uint32_t lhs = dir ? vr : vrm, rhs = dir ? vrm : vr;
        uint32_t r = do_alu(vm, alu, size, lhs, rhs);
        if (alu != 7) {
            if (dir) set_opnd(vm, size, reg, r);
            else rm_write(vm, size, is_mem, a, r);
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* ALU AL/eAX, imm */
    if ((op & 0xC7) == 0x04) {
        int alu = (op >> 3) & 7;
        int size = (op & 1) ? osz : 1;
        uint32_t imm = size == 1 ? rd8(vm, ip) : size == 2 ? rd16(vm, ip) : rd32(vm, ip);
        ip = imm_at + size;
        uint32_t a = get_opnd(vm, size, 0);
        uint32_t r = do_alu(vm, alu, size, a, imm);
        if (alu != 7) set_opnd(vm, size, 0, r);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* TEST r/m, reg (84/85) and TEST AL/eAX, imm (A8/A9) */
    if (op == 0x84 || op == 0x85 || op == 0xA8 || op == 0xA9) {
        if (op == 0x84 || op == 0x85) {
            int size = op == 0x84 ? 1 : osz;
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t v = rm_read(vm, size, is_mem, a), w = get_opnd(vm, size, reg);
            do_alu(vm, 4, size, v, w); /* AND sets flags */
        } else {
            int size = op == 0xA8 ? 1 : osz;
            uint32_t imm = size == 1 ? rd8(vm, ip) : size == 2 ? rd16(vm, ip) : rd32(vm, ip);
            ip = imm_at + size;
            do_alu(vm, 4, size, get_opnd(vm, size, 0), imm);
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* IMUL r, r/m, imm32/imm8 (69/6B) */
    if (op == 0x69 || op == 0x6B) {
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        int32_t imm;
        if (op == 0x69) { imm = (int32_t)rd32(vm, ip); ip += 4; }
        else { imm = (int8_t)rd8(vm, ip++); }
        if (osz == 2) {
            int32_t x = (int16_t)rm_read(vm, 2, is_mem, a);
            int32_t p32 = x * imm;
            set_opnd(vm, 2, reg, (uint32_t)p32);
            vm->f.zf = (uint16_t)p32 == 0; vm->f.sf = (int16_t)p32 < 0;
            vm->f.cf = vm->f.of = p32 != (int32_t)(int16_t)p32;
        } else {
            int32_t x = (int32_t)rm_read(vm, 4, is_mem, a);
            int64_t p64 = (int64_t)x * imm;
            set_opnd(vm, 4, reg, (uint32_t)p64);
            vm->f.zf = (uint32_t)p64 == 0; vm->f.sf = (int32_t)p64 < 0;
            vm->f.cf = vm->f.of = p64 != (int64_t)(int32_t)p64;
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* Group 1 immediate (80/81/83) */
    if (op == 0x80 || op == 0x81 || op == 0x83) {
        int size = op == 0x80 ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        int32_t imm;
        if (size == 1) imm = (int8_t)rd8(vm, ip++);
        else if (op == 0x83) { imm = (int8_t)rd8(vm, ip++); }
        else if (size == 2) { imm = (int16_t)rd16(vm, ip); ip += 2; }
        else { imm = (int32_t)rd32(vm, ip); ip += 4; }
        uint32_t v = rm_read(vm, size, is_mem, a);
        uint32_t r = do_alu(vm, reg, size, v, (uint32_t)imm);
        if (reg != 7) rm_write(vm, size, is_mem, a, r);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* MOV r/m, reg and reg, r/m (88-8B), LEA 8D */
    if (op == 0x88 || op == 0x89 || op == 0x8A || op == 0x8B || op == 0x8D) {
        int size = (op == 0x88 || op == 0x8A) ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        if (op == 0x8D) {
            set_opnd(vm, osz, reg, a);
        } else if (op == 0x88 || op == 0x89) {
            rm_write(vm, size, is_mem, a, get_opnd(vm, size, reg));
        } else {
            set_opnd(vm, size, reg, rm_read(vm, size, is_mem, a));
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* MOV r/m, imm (C6/C7) */
    if (op == 0xC6 || op == 0xC7) {
        int size = op == 0xC6 ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t imm = size == 1 ? rd8(vm, ip) : size == 2 ? rd16(vm, ip) : rd32(vm, ip);
        ip += (uint32_t)size;
        rm_write(vm, size, is_mem, a, imm);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* XCHG 86/87 and 91-97 */
    if (op == 0x86 || op == 0x87) {
        int size = op == 0x86 ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t x = rm_read(vm, size, is_mem, a), y = get_opnd(vm, size, reg);
        rm_write(vm, size, is_mem, a, y); set_opnd(vm, size, reg, x);
        *next = ip; return vm->fault ? -1 : 0;
    }
    if (op >= 0x91 && op <= 0x97) {
        int r = op - 0x90;
        uint32_t x = c->r[0], y = get_opnd(vm, osz, r);
        set_opnd(vm, osz, 0, y); set_opnd(vm, osz, r, x);
        *next = ip; return 0;
    }
    /* Group 3: F6/F7 */
    if (op == 0xF6 || op == 0xF7) {
        int size = op == 0xF6 ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t v = rm_read(vm, size, is_mem, a);
        if (reg == 0 || reg == 1) {
            uint32_t imm = size == 1 ? rd8(vm, ip) : size == 2 ? rd16(vm, ip) : rd32(vm, ip);
            ip += (uint32_t)size;
            do_alu(vm, 4, size, v, imm);
        } else if (reg == 2) {
            rm_write(vm, size, is_mem, a, ~v);
        } else if (reg == 3) {
            uint32_t r;
            if (size == 1) r = neg8((uint8_t)v, &vm->f);
            else if (size == 2) r = neg16((uint16_t)v, &vm->f);
            else r = neg32(v, &vm->f);
            rm_write(vm, size, is_mem, a, r);
        } else if (reg == 4 || reg == 5) {
            if (size == 4) {
                uint64_t res = (uint64_t)c->r[0] * (uint64_t)v;
                c->r[0] = (uint32_t)res; c->r[2] = (uint32_t)(res >> 32);
            } else if (size == 2) {
                uint32_t res = (uint32_t)(c->r[0] & 0xFFFF) * (uint32_t)(v & 0xFFFF);
                c->r[0] = (c->r[0] & ~0xFFFFu) | (res & 0xFFFF);
                c->r[2] = (c->r[2] & ~0xFFFFu) | ((res >> 16) & 0xFFFF);
            } else {
                uint32_t res = (uint32_t)(c->r[0] & 0xFF) * (uint32_t)(v & 0xFF);
                c->r[0] = (c->r[0] & ~0xFFFFu) | (res & 0xFFFF);
            }
        } else if (reg == 6 || reg == 7) {
            if (v == 0) return fault(vm, "division by zero");
            if (size == 4) {
                uint64_t num = ((uint64_t)c->r[2] << 32) | c->r[0];
                if (reg == 6) {
                    if ((uint64_t)(num / v) > 0xFFFFFFFFull) return fault(vm, "division overflow");
                    c->r[0] = (uint32_t)(num / v); c->r[2] = (uint32_t)(num % v);
                } else {
                    int64_t sn = (int64_t)num, sv = (int32_t)v;
                    int64_t q = sn / sv, r = sn % sv;
                    if (q < -2147483647LL - 1 || q > 2147483647LL) return fault(vm, "division overflow");
                    c->r[0] = (uint32_t)q; c->r[2] = (uint32_t)r;
                }
            } else if (size == 2) {
                uint32_t num = ((c->r[2] & 0xFFFFu) << 16) | (c->r[0] & 0xFFFFu);
                uint32_t d16 = v & 0xFFFFu;
                if (!d16) return fault(vm, "division by zero");
                if (reg == 6) {
                    uint32_t q = num / d16;
                    if (q > 0xFFFFu) return fault(vm, "division overflow");
                    c->r[0] = (c->r[0] & ~0xFFFFu) | (q & 0xFFFFu);
                    c->r[2] = (c->r[2] & ~0xFFFFu) | ((num % d16) & 0xFFFFu);
                } else {
                    int32_t sn = (int32_t)(int16_t)num, sd = (int32_t)(int16_t)d16;
                    int32_t q = sn / sd, r = sn % sd;
                    if (q < -32768 || q > 32767) return fault(vm, "division overflow");
                    c->r[0] = (c->r[0] & ~0xFFFFu) | ((uint32_t)q & 0xFFFFu);
                    c->r[2] = (c->r[2] & ~0xFFFFu) | ((uint32_t)r & 0xFFFFu);
                }
            } else if (size == 1) {
                uint32_t num = c->r[0] & 0xFFFFu;
                uint32_t d8 = v & 0xFFu;
                if (!d8) return fault(vm, "division by zero");
                uint32_t q, r;
                if (reg == 6) {
                    q = num / d8; if (q > 0xFFu) return fault(vm, "division overflow");
                    r = num % d8;
                } else {
                    int32_t sn = (int32_t)(int16_t)num, sd = (int32_t)(int8_t)d8;
                    int32_t sq = sn / sd, sr = sn % sd;
                    if (sq < -128 || sq > 127) return fault(vm, "division overflow");
                    q = (uint32_t)sq & 0xFFu; r = (uint32_t)sr & 0xFFu;
                }
                c->r[0] = (c->r[0] & ~0xFFFFu) | ((r & 0xFFu) << 8) | (q & 0xFFu);
            } else {
                return fault(vm, "division unsupported");
            }
        } else {
            return fault(vm, "division unsupported");
        }
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* INC/DEC group FE/FF */
    if (op == 0xFE || op == 0xFF) {
        int size = op == 0xFE ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        if (reg == 0 || reg == 1) {
            uint32_t v = rm_read(vm, size, is_mem, a);
            uint32_t r = reg == 0
                    ? (size == 1 ? inc8((uint8_t)v, &vm->f) : size == 2 ? inc16((uint16_t)v, &vm->f) : inc32(v, &vm->f))
                    : (size == 1 ? dec8((uint8_t)v, &vm->f) : size == 2 ? dec16((uint16_t)v, &vm->f) : dec32(v, &vm->f));
            rm_write(vm, size, is_mem, a, r);
        } else if (reg == 2 || reg == 4) { // call/jmp
            if (is_mem) return fault(vm, "indirect call/jmp through memory unsupported");
            uint32_t target = get_opnd(vm, osz, (int)a);
            if (reg == 2) {
                c->r[4] -= 4; wr32(vm, c->r[4], ip);
                if (target >= vm->image_lo && target < vm->image_hi) *next = target;
                else {
                    if (!vm->host_call || vm->host_call(vm, target)) return fault(vm, "host call failed");
                    *next = ip;
                }
            } else {
                if (target >= vm->image_lo && target < vm->image_hi) *next = target;
                else if (vm->host_call && !vm->host_call(vm, target)) *next = ip;
                else return fault(vm, "jmp target outside image");
            }
            return vm->fault ? -1 : 0;
        } else if (reg == 6) { // push r/m
            uint32_t v = rm_read(vm, osz, is_mem, a);
            c->r[4] -= osz; mem_w(vm, osz, c->r[4], v);
        } else return fault(vm, "FF group opcode unsupported");
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* PUSH/POP r/m via 8F */
    if (op == 0x8F) {
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t v = mem_r(vm, osz, c->r[4]); c->r[4] += osz;
        rm_write(vm, osz, is_mem, a, v);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* PUSH imm 68/6A */
    if (op == 0x68 || op == 0x6A) {
        uint32_t v = op == 0x6A ? (uint32_t)(int32_t)(int8_t)rd8(vm, ip++) : rd32(vm, ip);
        if (op == 0x68) ip += 4;
        c->r[4] -= osz; mem_w(vm, osz, c->r[4], v);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* LOOP / LOOPE / LOOPNE / JECXZ rel8 */
    if (op == 0xE0 || op == 0xE1 || op == 0xE2 || op == 0xE3) {
        int8_t rel = (int8_t)rd8(vm, ip++);
        int take = 0;
        if (op == 0xE3) take = c->r[1] == 0;
        else {
            c->r[1]--;
            take = c->r[1] != 0;
            if (op == 0xE1) take = take && vm->f.zf;
            else if (op == 0xE0) take = take && !vm->f.zf;
        }
        *next = take ? ip + (int32_t)rel : ip;
        return 0;
    }
    /* CALL rel32, JMP rel32, JMP rel8, Jcc rel8 */
    if (op == 0xE8) {
        int32_t rel = (int32_t)rd32(vm, ip); ip += 4;
        c->r[4] -= 4; wr32(vm, c->r[4], ip);
        uint32_t target = ip + (uint32_t)rel;
        if (target >= vm->image_lo && target < vm->image_hi) *next = target;
        else {
            if (!vm->host_call || vm->host_call(vm, target)) return fault(vm, "host call failed");
            *next = ip;
        }
        return vm->fault ? -1 : 0;
    }
    if (op == 0xE9) { int32_t rel = (int32_t)rd32(vm, ip); ip += 4; *next = ip + (uint32_t)rel; return 0; }
    if (op == 0xEB) { int8_t rel = (int8_t)rd8(vm, ip++); *next = ip + (int32_t)rel; return 0; }
    if (op >= 0x70 && op <= 0x7F) {
        int8_t rel = (int8_t)rd8(vm, ip++);
        if (cond(vm, op & 15)) *next = ip + (int32_t)rel; else *next = ip;
        return 0;
    }
    if (op == 0xC3) {
        uint32_t ret = rd32(vm, c->r[4]); c->r[4] += 4;
        if (vm->fault) return -1;
        if (ret == 0) { vm->result = c->r[0]; *next = 0; return 0; }
        *next = ret; return 0;
    }
    if (op == 0xC2) {
        uint16_t n = (uint16_t)rd16(vm, ip); ip += 2;
        uint32_t ret = rd32(vm, c->r[4]); c->r[4] += 4 + n;
        if (ret == 0) { vm->result = c->r[0]; *next = 0; return 0; }
        *next = ret; return vm->fault ? -1 : 0;
    }
    /* shifts group 2: C0/C1 imm, D0/D1 1, D2/D3 cl */
    if (op == 0xC0 || op == 0xC1 || op == 0xD0 || op == 0xD1 || op == 0xD2 || op == 0xD3) {
        int size = (op == 0xC0 || op == 0xD0 || op == 0xD2) ? 1 : osz;
        int reg, is_mem; uint32_t a;
        decode_modrm(vm, &ip, &reg, &is_mem, &a);
        if (is_mem) FIX_ADDR(a);
        uint32_t cnt;
        if (op == 0xC0 || op == 0xC1) cnt = rd8(vm, ip++);
        else if (op == 0xD0 || op == 0xD1) cnt = 1;
        else cnt = c->r[1] & 0xFF;
        uint32_t v = rm_read(vm, size, is_mem, a);
        uint32_t r = v;
        if (size == 1) {
            uint8_t b = (uint8_t)v;
            if (reg == 0) b = rol8(b, cnt, &vm->f);
            else if (reg == 1) b = ror8(b, cnt, &vm->f);
            else if (reg == 4) b = shl8(b, cnt, &vm->f);
            else if (reg == 5) b = shr8(b, cnt, &vm->f);
            else if (reg == 7) b = sar8((int8_t)b, cnt, &vm->f);
            else return fault(vm, "shift opcode unsupported");
            r = b;
        } else if (size == 2) {
            uint16_t w = (uint16_t)v;
            if (reg == 0) w = rol16(w, cnt, &vm->f);
            else if (reg == 1) w = ror16(w, cnt, &vm->f);
            else if (reg == 4) w = shl16(w, cnt, &vm->f);
            else if (reg == 5) w = shr16(w, cnt, &vm->f);
            else if (reg == 7) w = sar16((int16_t)w, cnt, &vm->f);
            else return fault(vm, "shift opcode unsupported");
            r = w;
        } else {
            if (reg == 0) r = rol32(v, cnt, &vm->f);
            else if (reg == 1) r = ror32(v, cnt, &vm->f);
            else if (reg == 4) r = shl32(v, cnt, &vm->f);
            else if (reg == 5) r = shr32(v, cnt, &vm->f);
            else if (reg == 7) r = sar32((int32_t)v, cnt, &vm->f);
            else return fault(vm, "shift opcode unsupported");
        }
        rm_write(vm, size, is_mem, a, r);
        *next = ip; return vm->fault ? -1 : 0;
    }
    /* 0F extended opcodes */
    if (op == 0x0F) {
        uint8_t op2 = rd8(vm, ip++);
        if (op2 == 0xA4 || op2 == 0xA5 || op2 == 0xAC || op2 == 0xAD) { /* shld/shrd */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int left = (op2 == 0xA4 || op2 == 0xA5);
            uint32_t cnt = (op2 == 0xA4 || op2 == 0xAC) ? rd8(vm, ip++) : (c->r[1] & 0x1Fu);
            int size = osz == 2 ? 2 : 4;
            int bits = size * 8;
            cnt &= (uint32_t)(bits - 1);
            if (cnt) {
                uint32_t dst = rm_read(vm, size, is_mem, a);
                uint32_t src = get_opnd(vm, size, reg);
                uint32_t mask = bits == 32 ? 0xFFFFFFFFu : 0xFFFFu;
                dst &= mask; src &= mask;
                uint32_t res, cf;
                if (left) {
                    res = ((dst << cnt) | (src >> (bits - cnt))) & mask;
                    cf = (dst >> (bits - cnt)) & 1u;
                } else {
                    res = ((dst >> cnt) | (src << (bits - cnt))) & mask;
                    cf = (dst >> (cnt - 1)) & 1u;
                }
                rm_write(vm, size, is_mem, a, res);
                vm->f.cf = cf; vm->f.zf = res == 0;
                vm->f.sf = size == 2 ? (int16_t)res < 0 : (int32_t)res < 0;
                vm->f.pf = !__builtin_parity(res & 0xFFu);
                vm->f.of = (bits == 32 ? ((res >> 31) ^ (dst >> 31)) : ((res >> 15) ^ (dst >> 15))) & 1;
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x12 || op2 == 0x16) { /* movhlps/movlhps or movlps/movhps load */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t lo, hi;
            if (is_mem) {
                lo = rd32(vm, a); hi = rd32(vm, a + 4);
                if (vm->fault) return -1;
                if (op2 == 0x12) { c->xmm[reg].u[0] = lo; c->xmm[reg].u[1] = hi; }
                else { c->xmm[reg].u[2] = lo; c->xmm[reg].u[3] = hi; }
            } else {
                lo = c->xmm[(int)a].u[0]; hi = c->xmm[(int)a].u[1];
                if (op2 == 0x12) { c->xmm[reg].u[0] = lo; c->xmm[reg].u[1] = hi; }
                else { c->xmm[reg].u[2] = lo; c->xmm[reg].u[3] = hi; }
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x14 || op2 == 0x15) { /* unpcklps/unpckhps */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t src[4], out[4];
            if (is_mem) { rd128(vm, a, src); if (vm->fault) return -1; }
            else for (int i = 0; i < 4; i++) src[i] = c->xmm[(int)a].u[i];
            int base = op2 == 0x14 ? 0 : 2;
            out[0] = c->xmm[reg].u[base]; out[1] = src[base];
            out[2] = c->xmm[reg].u[base + 1]; out[3] = src[base + 1];
            for (int i = 0; i < 4; i++) c->xmm[reg].u[i] = out[i];
            *next = ip; return 0;
        }
        if (op2 == 0x50) { /* movmskps / movmskpd */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t src[4];
            if (is_mem) { rd128(vm, a, src); if (vm->fault) return -1; }
            else for (int i = 0; i < 4; i++) src[i] = c->xmm[(int)a].u[i];
            uint32_t mask = 0;
            int lanes = p66 ? 2 : 4;
            for (int i = 0; i < lanes; i++) if (src[i] & 0x80000000u) mask |= 1u << i;
            set_opnd(vm, 4, reg, mask);
            *next = ip; return 0;
        }
        if (op2 == 0x51 || op2 == 0x52 || op2 == 0x53 || op2 == 0x5D || op2 == 0x5F) {
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int scalar = pf3 || pf2;
            int lanes = scalar ? 1 : 4;
            for (int i = 0; i < lanes; i++) {
                float x = scalar ? c->xmm[reg].f[0] : c->xmm[reg].f[i];
                float y = is_mem ? MF32(a + 4 * i) : c->xmm[(int)a].f[i];
                if (vm->fault) return -1;
                float r = 0.0f;
                switch (op2) {
                case 0x51: r = sqrtf(y); break;
                case 0x52: r = y > 0.0f ? 1.0f / sqrtf(y) : 0.0f; break;
                case 0x53: r = y != 0.0f ? 1.0f / y : 0.0f; break;
                case 0x5D: r = x < y ? x : y; break;
                default:   r = x > y ? x : y; break;
                }
                if (scalar) c->xmm[reg].f[0] = r; else c->xmm[reg].f[i] = r;
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xC2) { /* cmpps/cmpps family with imm predicate */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint8_t imm = rd8(vm, ip++);
            int scalar = pf3 || pf2;
            int lanes = scalar ? 1 : 4;
            for (int i = 0; i < lanes; i++) {
                float x = scalar ? c->xmm[reg].f[0] : c->xmm[reg].f[i];
                float y = is_mem ? MF32(a + 4 * i) : c->xmm[(int)a].f[i];
                if (vm->fault) return -1;
                int r = 0;
                switch (imm & 7) {
                case 0: r = x == y; break;
                case 1: r = x < y; break;
                case 2: r = x <= y; break;
                case 3: r = (x != x) || (y != y); break;
                case 4: r = x != y; break;
                case 5: r = !(x < y); break;
                case 6: r = !(x <= y); break;
                default: r = !((x != x) || (y != y)); break;
                }
                uint32_t m = r ? 0xFFFFFFFFu : 0u;
                if (scalar) c->xmm[reg].u[0] = m; else c->xmm[reg].u[i] = m;
            }
            *next = ip; return 0;
        }
        if (op2 == 0x70) { /* pshufd / pshuflw / pshufhw */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint8_t imm = rd8(vm, ip++);
            uint32_t src[4], dst[4];
            if (is_mem) { rd128(vm, a, src); if (vm->fault) return -1; }
            else for (int i = 0; i < 4; i++) src[i] = c->xmm[(int)a].u[i];
            for (int i = 0; i < 4; i++) dst[i] = c->xmm[reg].u[i];
            if (!pf2 && !pf3) {
                for (int i = 0; i < 4; i++) dst[i] = src[(imm >> (2 * i)) & 3];
            } else {
                uint16_t sw[8], dw[8], out[8];
                memcpy(sw, src, sizeof sw); memcpy(dw, dst, sizeof dw); memcpy(out, dst, sizeof out);
                if (pf2) {
                    for (int i = 0; i < 4; i++) out[i] = sw[(imm >> (2 * i)) & 3];
                } else {
                    for (int i = 0; i < 4; i++) out[4 + i] = sw[4 + ((imm >> (2 * i)) & 3)];
                }
                memcpy(dst, out, sizeof dst);
            }
            for (int i = 0; i < 4; i++) c->xmm[reg].u[i] = dst[i];
            *next = ip; return 0;
        }
        if (op2 >= 0x80 && op2 <= 0x8F) {
            int32_t rel = (int32_t)rd32(vm, ip); ip += 4;
            if (cond(vm, op2 & 15)) *next = ip + (uint32_t)rel; else *next = ip;
            return 0;
        }
        if (op2 >= 0x90 && op2 <= 0x9F) {
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            rm_write(vm, 1, is_mem, a, cond(vm, op2 & 15) ? 1 : 0);
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 >= 0x40 && op2 <= 0x4F) {
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            if (cond(vm, op2 & 15)) set_opnd(vm, osz, reg, rm_read(vm, osz, is_mem, a));
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBE || op2 == 0xBF) {
            int srcsize = (op2 == 0xB6 || op2 == 0xBE) ? 1 : 2;
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t v = rm_read(vm, srcsize, is_mem, a);
            if (op2 == 0xBE) v = srcsize == 1 ? (uint32_t)(int32_t)(int8_t)v : (uint32_t)(int32_t)(int16_t)v;
            if (op2 == 0xBF) v = (uint32_t)(int32_t)(int16_t)v;
            set_opnd(vm, osz, reg, v);
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x1F || op2 == 0x0D || op2 == 0x18) { /* multi-byte nop / prefetch */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            *next = ip; return 0;
        }
        if (op2 >= 0xC8 && op2 <= 0xCF) { /* bswap r32 */
            int r = op2 - 0xC8;
            uint32_t v = c->r[r];
            c->r[r] = (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
            *next = ip; return 0;
        }
        if (op2 == 0x10 || op2 == 0x28 || op2 == 0x6F) { /* movss/movsd/movups/movaps/movdq* load */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int words = 4;
            if (op2 == 0x10 && pf3) words = 1;      /* movss */
            else if (op2 == 0x10 && pf2) words = 2; /* movsd */
            for (int i = 0; i < words; i++) {
                uint32_t v = is_mem ? rd32(vm, a + 4 * i) : c->xmm[(int)a].u[i];
                c->xmm[reg].u[i] = v;
            }
            if (words < 4) for (int i = words; i < 4; i++) c->xmm[reg].u[i] = 0;
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x11 || op2 == 0x29 || op2 == 0x7F) { /* movss/movsd/movups/movaps/movdq* store */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int words = 4;
            if (op2 == 0x11 && pf3) words = 1;
            else if (op2 == 0x11 && pf2) words = 2;
            for (int i = 0; i < words; i++) {
                uint32_t v = c->xmm[reg].u[i];
                if (is_mem) wr32(vm, a + 4 * i, v); else c->xmm[(int)a].u[i] = v;
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x58 || op2 == 0x59 || op2 == 0x5C || op2 == 0x5E) { /* add/mul/sub/div ss/ps */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            if (pf3) {
                float x = c->xmm[reg].f[0];
                float y = is_mem ? MF32(a) : c->xmm[(int)a].f[0];
                if (vm->fault) return -1;
                c->xmm[reg].f[0] = op2 == 0x58 ? x + y : op2 == 0x59 ? x * y :
                                   op2 == 0x5C ? x - y : (y != 0 ? x / y : x);
            } else {
                for (int i = 0; i < 4; i++) {
                    float x = c->xmm[reg].f[i];
                    float y = is_mem ? MF32(a + 4 * i) : c->xmm[(int)a].f[i];
                    if (vm->fault) return -1;
                    c->xmm[reg].f[i] = op2 == 0x58 ? x + y : op2 == 0x59 ? x * y :
                                       op2 == 0x5C ? x - y : (y != 0 ? x / y : x);
                }
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x74 || op2 == 0x75 || op2 == 0x76 ||
            op2 == 0x64 || op2 == 0x65 || op2 == 0x66) { /* pcmpeq/pcmpgt d/b/w */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t src[4];
            if (is_mem) { rd128(vm, a, src); if (vm->fault) return -1; }
            else for (int i = 0; i < 4; i++) src[i] = c->xmm[(int)a].u[i];
            int eq = (op2 >= 0x74);
            if (op2 == 0x74 || op2 == 0x64) {
                for (int i = 0; i < 4; i++)
                    c->xmm[reg].u[i] = eq ? (c->xmm[reg].u[i] == src[i] ? 0xFFFFFFFFu : 0u)
                                          : ((int32_t)c->xmm[reg].u[i] > (int32_t)src[i] ? 0xFFFFFFFFu : 0u);
            } else {
                int words = (op2 == 0x75 || op2 == 0x65) ? 8 : 16;
                int wsize = (op2 == 0x75 || op2 == 0x65) ? 2 : 1;
                uint8_t *d = (uint8_t *)&c->xmm[reg], *sp = (uint8_t *)src;
                for (int i = 0; i < words; i++) {
                    int off = i * wsize;
                    int r;
                    if (wsize == 2) {
                        uint16_t x, y; memcpy(&x, d + off, 2); memcpy(&y, sp + off, 2);
                        r = eq ? (x == y) : ((int16_t)x > (int16_t)y);
                    } else {
                        r = eq ? (d[off] == sp[off]) : ((int8_t)d[off] > (int8_t)sp[off]);
                    }
                    if (wsize == 2) { uint16_t m = r ? 0xFFFFu : 0u; memcpy(d + off, &m, 2); }
                    else d[off] = r ? 0xFF : 0;
                }
            }
            *next = ip; return 0;
        }
        if (op2 == 0xC6) { /* shufps xmm, xmm/m128, imm8 */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint8_t imm = rd8(vm, ip++);
            uint32_t dst[4], src[4], out[4];
            for (int i = 0; i < 4; i++) dst[i] = c->xmm[reg].u[i];
            if (is_mem) rd128(vm, a, src);
            else for (int i = 0; i < 4; i++) src[i] = c->xmm[(int)a].u[i];
            out[0] = dst[imm & 3];
            out[1] = dst[(imm >> 2) & 3];
            out[2] = src[(imm >> 4) & 3];
            out[3] = src[(imm >> 6) & 3];
            for (int i = 0; i < 4; i++) c->xmm[reg].u[i] = out[i];
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x2A && pf3) { /* cvtsi2ss xmm, r/m32 */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int32_t v = (int32_t)rm_read(vm, 4, is_mem, a);
            c->xmm[reg].f[0] = (float)v; c->xmm[reg].u[1] = c->xmm[reg].u[2] = c->xmm[reg].u[3] = 0;
            *next = ip; return vm->fault ? -1 : 0;
        }
        if ((op2 == 0x2C || op2 == 0x2D) && pf3) { /* cvttss2si / cvtss2si r32, xmm/m32 */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            float f = is_mem ? MF32(a) : c->xmm[(int)a].f[0];
            if (vm->fault) return -1;
            int32_t v = op2 == 0x2C ? (int32_t)f : (int32_t)lrintf(f);
            set_opnd(vm, 4, reg, (uint32_t)v);
            *next = ip; return 0;
        }
        if (op2 == 0x2E || op2 == 0x2F) { /* ucomiss / comiss */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            float x = c->xmm[reg].f[0], y = is_mem ? MF32(a) : c->xmm[(int)a].f[0];
            if (vm->fault) return -1;
            vm->f.zf = x == y; vm->f.pf = x != x || y != y;
            vm->f.cf = x < y || x != x || y != y; vm->f.of = 0; vm->f.sf = 0;
            *next = ip; return 0;
        }
        if (op2 == 0x6E || op2 == 0x7E) { /* movd/movq xmm, r/m32/64 or back */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            if (op2 == 0x7E && pf3) { /* movq xmm, xmm/m64: low 64 loaded, high zeroed */
                uint32_t lo, hi;
                if (is_mem) { lo = rd32(vm, a); hi = rd32(vm, a + 4); if (vm->fault) return -1; }
                else { lo = c->xmm[(int)a].u[0]; hi = c->xmm[(int)a].u[1]; }
                c->xmm[reg].u[0] = lo; c->xmm[reg].u[1] = hi;
                c->xmm[reg].u[2] = 0; c->xmm[reg].u[3] = 0;
            } else if (op2 == 0x6E) {
                uint32_t v = rm_read(vm, 4, is_mem, a);
                c->xmm[reg].u[0] = v; c->xmm[reg].u[1] = 0;
                c->xmm[reg].u[2] = 0; c->xmm[reg].u[3] = 0;
            } else {
                rm_write(vm, 4, is_mem, a, c->xmm[reg].u[0]);
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x55 || op2 == 0xDF) { /* andnps / pandn */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t v[4];
            if (is_mem) { rd128(vm, a, v); if (vm->fault) return -1; }
            else for (int i = 0; i < 4; i++) v[i] = c->xmm[(int)a].u[i];
            for (int i = 0; i < 4; i++) c->xmm[reg].u[i] = (~c->xmm[reg].u[i]) & v[i];
            *next = ip; return 0;
        }
        if (op2 == 0xEF || op2 == 0x57 || op2 == 0x54 ||
            op2 == 0x56 || op2 == 0xDB || op2 == 0xEB ||
            op2 == 0xFE || op2 == 0xFA) { /* bitwise / add / sub between xmm regs */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t v[4];
            if (is_mem) rd128(vm, a, v);
            else for (int i = 0; i < 4; i++) v[i] = c->xmm[(int)a].u[i];
            for (int i = 0; i < 4; i++) {
                uint32_t x = c->xmm[reg].u[i];
                switch (op2) {
                case 0xEF: case 0x57: case 0xDB: c->xmm[reg].u[i] = x ^ v[i]; break;
                case 0x54: case 0xDF: c->xmm[reg].u[i] = x & v[i]; break;
                case 0xEB: c->xmm[reg].u[i] = x | v[i]; break;
                case 0xFE: c->xmm[reg].u[i] = x + v[i]; break;
                case 0xFA: c->xmm[reg].u[i] = x - v[i]; break;
                default: c->xmm[reg].u[i] = x | v[i]; break;
                }
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xA3 || op2 == 0xAB || op2 == 0xB3 || op2 == 0xBB) {
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int size = osz;
            uint32_t v = rm_read(vm, size, is_mem, a);
            uint32_t bit = reg_get(c, reg) & (size == 2 ? 15 : 31);
            uint32_t mask = 1u << bit;
            vm->f.cf = (v & mask) ? 1 : 0;
            if (op2 == 0xAB) v |= mask;
            else if (op2 == 0xB3) v &= ~mask;
            else if (op2 == 0xBB) v ^= mask;
            if (op2 != 0xA3) rm_write(vm, size, is_mem, a, v);
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xBC || op2 == 0xBD) { /* bsf / bsr r32, r/m32 */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t v = rm_read(vm, 4, is_mem, a);
            if (v == 0) {
                vm->f.zf = 1;
                set_opnd(vm, 4, reg, 0);
            } else {
                vm->f.zf = 0;
                int idx = 0;
                if (op2 == 0xBC) {
                    while (!(v & 1u)) { v >>= 1; idx++; }
                } else {
                    idx = 31;
                    while (!(v & 0x80000000u)) { v <<= 1; idx--; }
                }
                set_opnd(vm, 4, reg, (uint32_t)idx);
            }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xB0 || op2 == 0xB1) { /* cmpxchg r/m, reg */
            int size = op2 == 0xB0 ? 1 : osz;
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t dst = rm_read(vm, size, is_mem, a);
            uint32_t acc = get_opnd(vm, size, 0), src = get_opnd(vm, size, reg);
            uint32_t cmp = do_alu(vm, 7, size, acc, dst);
            (void)cmp;
            if (acc == dst) { vm->f.zf = 1; rm_write(vm, size, is_mem, a, src); }
            else { vm->f.zf = 0; set_opnd(vm, size, 0, dst); }
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0xC0 || op2 == 0xC1) { /* xadd r/m, reg */
            int size = op2 == 0xC0 ? 1 : osz;
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            uint32_t dst = rm_read(vm, size, is_mem, a), src = get_opnd(vm, size, reg);
            uint32_t sum = do_alu(vm, 0, size, dst, src);
            rm_write(vm, size, is_mem, a, sum);
            set_opnd(vm, size, reg, dst);
            *next = ip; return vm->fault ? -1 : 0;
        }
        if (op2 == 0x31) { /* rdtsc */
            uint64_t t = interp_rdtsc();
            c->r[0] = (uint32_t)t; c->r[2] = (uint32_t)(t >> 32);
            *next = ip; return 0;
        }
        if (op2 == 0xA2) { /* cpuid */
            interp_cpuid(c);
            *next = ip; return 0;
        }
        if (op2 == 0xAF) { /* imul r32, r/m32 */
            int reg, is_mem; uint32_t a;
            decode_modrm(vm, &ip, &reg, &is_mem, &a);
            if (is_mem) FIX_ADDR(a);
            int32_t x = (int32_t)c->r[reg], y = (int32_t)rm_read(vm, 4, is_mem, a);
            int64_t p64 = (int64_t)x * y;
            c->r[reg] = (uint32_t)p64;
            vm->f.zf = c->r[reg] == 0; vm->f.sf = (int32_t)c->r[reg] < 0;
            vm->f.cf = vm->f.of = p64 != (int64_t)(int32_t)p64;
            *next = ip; return vm->fault ? -1 : 0;
        }
        return fault(vm, "unsupported 0F opcode");
    }
    return fault(vm, "unsupported opcode");
}

int skse_interp_run(SkseVm *vm, uint32_t entry, uint32_t stack_top) {
    CPU *c = vm->c;
    vm->fault = 0;
    vm->steps = 0;
    vm->eip = entry;
    c->r[4] = stack_top - 4;
    wr32(vm, c->r[4], 0);  /* return sentinel */
    if (vm->fault) return -1;
    uint32_t next = entry;
    while (next && !vm->fault) {
        if (++vm->steps > 2000000) return fault(vm, "instruction limit");
        vm->eip = next;
        if (step(vm, &next) != 0) return -1;
    }
    return vm->fault ? -1 : 0;
}
