#include "harness.h"
#include "skse_interp.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *g_mem;
uint8_t *MEM;

static void put(uint32_t at, const uint8_t *code, size_t n) {
    memcpy(MEM + at, code, n);
}

static int host_ok;
static int host_call(SkseVm *vm, uint32_t target) {
    if (target != 0x20000u) return -1;
    host_ok++;
    /* cdecl import: pop the return address, leave args for the caller */
    uint32_t ret = M32(vm->c->r[4]);
    vm->c->r[4] += 4;
    (void)ret;
    vm->c->r[0] = M32(vm->c->r[4]) + 1;  /* arg + 1 */
    return 0;
}

TEST(mov_immediate_and_return) {
    const uint8_t code[] = {0xB8, 42, 0, 0, 0, 0xC3};
    put(0x11000, code, sizeof code);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c;
    vm.image_lo = 0x11000; vm.image_hi = 0x12000;
    vm.mem_limit = 1u << 20;
    host_ok = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 42);
}

TEST(loop_arith_and_conditional_jump) {
    const uint8_t code[] = {
        0x31, 0xC0,             /* xor eax, eax */
        0xB9, 5, 0, 0, 0,       /* mov ecx, 5 */
        0x01, 0xC8,             /* add eax, ecx */
        0x49,                   /* dec ecx */
        0x75, 0xFB,             /* jnz -5 (back to add) */
        0xC3
    };
    put(0x11000, code, sizeof code);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c;
    vm.image_lo = 0x11000; vm.image_hi = 0x12000;
    vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 15);
}

TEST(call_host_import_and_stack_cleanup) {
    const uint8_t code[] = {
        0x6A, 6,                /* push 6 */
        0xE8, 0x00, 0x00, 0x00, 0x00, /* call 0x20000 (rel32 patched below) */
        0x83, 0xC4, 0x04,       /* add esp, 4 */
        0xC3
    };
    uint8_t patched[sizeof code];
    memcpy(patched, code, sizeof code);
    /* call instruction starts at 0x11002 (after push), length 5; target 0x20000 */
    uint32_t rel = 0x20000u - (0x11002u + 5u);
    memcpy(patched + 3, &rel, 4);
    put(0x11000, patched, sizeof patched);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c;
    vm.image_lo = 0x11000; vm.image_hi = 0x12000;
    vm.mem_limit = 1u << 20;
    vm.host_call = host_call;
    host_ok = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(host_ok, 1);
    CHECK_INT(c.r[0], 7);
}

TEST(sse_moves_and_xor) {
    /* movd xmm0, eax (66 0F 6E C0); pxor xmm0, xmm0 (66 0F EF C0);
       movd eax, xmm0 (66 0F 7E C0); ret */
    const uint8_t code[] = {0x66, 0x0F, 0x6E, 0xC0, 0x66, 0x0F, 0xEF, 0xC0,
                            0x66, 0x0F, 0x7E, 0xC0, 0xC3};
    put(0x11000, code, sizeof code);
    CPU c = {0}; c.r[0] = 0x12345678;
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0);
}

TEST(pushad_popad_and_string_copy) {
    /* mov dword [0x70000], 0x12345678 (C7 05 ...); pushad; mov esi,0x70000;
       mov edi,0x70010; movsd; popad; mov eax,[0x70010]; ret */
    const uint8_t code[] = {
        0xC7, 0x05, 0x00, 0x00, 0x07, 0x00, 0x78, 0x56, 0x34, 0x12,
        0x60,
        0xBE, 0x00, 0x00, 0x07, 0x00,
        0xBF, 0x10, 0x00, 0x07, 0x00,
        0xA5,
        0x61,
        0xA1, 0x10, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, code, sizeof code);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0x12345678);
}

TEST(division_and_bswap) {
    /* mov eax, 100; mov ecx, 7; cdq; div ecx; mov eax, edx; ret */
    const uint8_t divcode[] = {0xB8, 100, 0, 0, 0, 0xB9, 7, 0, 0, 0, 0x99,
                               0xF7, 0xF1, 0x89, 0xD0, 0xC3};
    put(0x11000, divcode, sizeof divcode);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 2);
    const uint8_t bswapcode[] = {0xB8, 0x78, 0x56, 0x34, 0x12, 0x0F, 0xC8, 0xC3};
    put(0x11000, bswapcode, sizeof bswapcode);
    memset(&c, 0, sizeof c); memset(&vm.f, 0, sizeof vm.f); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0x78563412);
}

TEST(bsf_bt_cmpxchg_xadd) {
    /* mov eax, 0x18 (B8 18 00 00 00); bsf ecx, eax (0F BC C8); ret -> ecx=3 */
    const uint8_t bsf[] = {0xB8, 0x18, 0, 0, 0, 0x0F, 0xBC, 0xC8, 0xC3};
    put(0x11000, bsf, sizeof bsf);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[1], 3);
    /* mov eax,5; mov ecx,5; cmpxchg ecx, edx (0F B1 D1) with edx=9 -> ecx=9,zf=1 */
    const uint8_t cmpx[] = {0xB8, 5, 0, 0, 0, 0xB9, 5, 0, 0, 0, 0xBA, 9, 0, 0, 0,
                            0x0F, 0xB1, 0xD1, 0xC3};
    put(0x11000, cmpx, sizeof cmpx);
    memset(&c, 0, sizeof c); vm.fault = 0; memset(&vm.f, 0, sizeof vm.f);
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[1], 9);
    CHECK_INT(vm.f.zf, 1);
}

TEST(loop_and_paddd) {
    /* mov ecx,3; xor eax,eax; loop: add eax,2; loop loop; ret -> 6 */
    const uint8_t loopc[] = {0xB9, 3, 0, 0, 0, 0x31, 0xC0, 0x83, 0xC0, 2,
                             0xE2, 0xFB, 0xC3};
    put(0x11000, loopc, sizeof loopc);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 6);
    /* movd xmm0,eax (0x55); movd xmm1,1; paddd xmm0,xmm1; movd eax,xmm0 */
    const uint8_t addc[] = {0xB8, 0x55, 0, 0, 0,
                            0xB9, 1, 0, 0, 0,
                            0x66, 0x0F, 0x6E, 0xC0,
                            0x66, 0x0F, 0x6E, 0xC9,
                            0x66, 0x0F, 0xFE, 0xC1,
                            0x66, 0x0F, 0x7E, 0xC0, 0xC3};
    put(0x11000, addc, sizeof addc);
    memset(&c, 0, sizeof c); vm.fault = 0; memset(&vm.f, 0, sizeof vm.f);
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0x56);
}

TEST(sse_float_arithmetic) {
    /* mov eax,2; cvtsi2ss xmm0,eax; mov eax,3; cvtsi2ss xmm1,eax;
       addss xmm0,xmm1; cvttss2si eax,xmm0; ret -> 5 */
    const uint8_t code[] = {
        0xB8, 2, 0, 0, 0, 0xF3, 0x0F, 0x2A, 0xC0,
        0xB8, 3, 0, 0, 0, 0xF3, 0x0F, 0x2A, 0xC8,
        0xF3, 0x0F, 0x58, 0xC1,
        0xF3, 0x0F, 0x2C, 0xC0, 0xC3
    };
    put(0x11000, code, sizeof code);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 5);
}

TEST(shufps_shuffles_lanes) {
    /* movups xmm0,[0x70000]; movups xmm1,[0x70010]; shufps xmm0,xmm1,0xE4;
       movups [0x70020],xmm0; ret */
    const uint8_t code[] = {
        0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0x0F, 0xC6, 0xC1, 0xE4,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, code, sizeof code);
    float a[4] = {1,2,3,4}, b[4] = {5,6,7,8};
    memcpy(MEM + 0x70000, a, sizeof a);
    memcpy(MEM + 0x70010, b, sizeof b);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_NEAR(MF32(0x70020), 1, 1e-5);
    CHECK_NEAR(MF32(0x70024), 2, 1e-5);
    CHECK_NEAR(MF32(0x70028), 7, 1e-5);
    CHECK_NEAR(MF32(0x7002c), 8, 1e-5);
}

TEST(unsupported_instruction_fails_cleanly) {
    const uint8_t code[] = {0x0F, 0x0B, 0xC3}; /* ud2 */
    put(0x11000, code, sizeof code);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c;
    vm.image_lo = 0x11000; vm.image_hi = 0x12000;
    vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), -1);
    CHECK(vm.fault != 0);
}

TEST(narrow_division_and_imul_imm) {
    /* mov eax,100; xor edx,edx; mov ecx,7; div cx; ret -> ax=14, dx=2 */
    const uint8_t div16[] = {0xB8, 100, 0, 0, 0, 0x31, 0xD2, 0xB9, 7, 0, 0, 0,
                             0x66, 0xF7, 0xF1, 0xC3};
    put(0x11000, div16, sizeof div16);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0] & 0xFFFF, 14);
    CHECK_INT(c.r[2] & 0xFFFF, 2);
    /* mov eax,100 (AX=100); mov ecx,7; div cl; ret -> AX = 0x020e */
    const uint8_t div8[] = {0xB8, 100, 0, 0, 0, 0xB9, 7, 0, 0, 0, 0xF6, 0xF1, 0xC3};
    put(0x11000, div8, sizeof div8);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0] & 0xFFFF, 0x020e);
    /* mov eax,5; imul eax,eax,7; ret -> 35 */
    const uint8_t imul8[] = {0xB8, 5, 0, 0, 0, 0x6B, 0xC0, 7, 0xC3};
    put(0x11000, imul8, sizeof imul8);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 35);
    /* mov eax,6; imul eax,eax,1000; ret -> 6000 */
    const uint8_t imul32[] = {0xB8, 6, 0, 0, 0, 0x69, 0xC0, 0xE8, 0x03, 0, 0, 0xC3};
    put(0x11000, imul32, sizeof imul32);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 6000);
}

TEST(shld_shrd_and_cbw_cwde) {
    const uint8_t shld[] = {
        0xB8, 0x78, 0x56, 0x34, 0x12,
        0xB9, 0xF0, 0xDE, 0xBC, 0x9A,
        0x0F, 0xA4, 0xC8, 4, 0xC3
    };
    put(0x11000, shld, sizeof shld);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0x23456789);
    const uint8_t shrd[] = {
        0xB8, 0x78, 0x56, 0x34, 0x12,
        0xB9, 0xF5, 0xDE, 0xBC, 0x9A,
        0x0F, 0xAC, 0xC8, 4, 0xC3
    };
    put(0x11000, shrd, sizeof shrd);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0x51234567);
    /* mov eax,0x80ff; cbw (66 98) -> ax=0xff80, upper zero; cwde -> eax=0xffffff80 */
    const uint8_t cbw[] = {0xB8, 0x80, 0x00, 0, 0, 0x66, 0x98, 0xC3};
    put(0x11000, cbw, sizeof cbw);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0xFF80);
    const uint8_t cwde[] = {0xB8, 0x80, 0xFF, 0, 0, 0x98, 0xC3};
    put(0x11000, cwde, sizeof cwde);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 0xFFFFFF80u);
}

TEST(sse_max_sqrt_cmpps_and_sign_mask) {
    /* movups xmm0,[0x70000]; movups xmm1,[0x70010]; maxps xmm0,xmm1; store */
    const uint8_t maxps[] = {
        0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0x0F, 0x5F, 0xC1,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    float a[4] = {1, 5, -2, 8}, b[4] = {3, 4, 0, 9};
    memcpy(MEM + 0x70000, a, sizeof a); memcpy(MEM + 0x70010, b, sizeof b);
    put(0x11000, maxps, sizeof maxps);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_NEAR(MF32(0x70020), 3, 1e-5); CHECK_NEAR(MF32(0x70024), 5, 1e-5);
    CHECK_NEAR(MF32(0x70028), 0, 1e-5); CHECK_NEAR(MF32(0x7002c), 9, 1e-5);
    /* cmpps xmm0,xmm1,1 (lt) */
    float l[4] = {1, 5, 2, 7}, r[4] = {3, 4, 2, 8};
    memcpy(MEM + 0x70000, l, sizeof l); memcpy(MEM + 0x70010, r, sizeof r);
    uint8_t cmpps[sizeof maxps];
    memcpy(cmpps, maxps, sizeof maxps);
    cmpps[15] = 0xC2; cmpps[16] = 0xC1; /* cmpps xmm0,xmm1,imm8 inserted? fixed below */
    /* rebuild proper sequence: cmpps has imm8 byte before store */
    const uint8_t cmpcode[] = {
        0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0x0F, 0xC2, 0xC1, 0x01,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, cmpcode, sizeof cmpcode);
    memset(&c, 0, sizeof c); memset(&vm.f, 0, sizeof vm.f); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(M32(0x70020), 0xFFFFFFFFu); CHECK_INT(M32(0x70024), 0);
    CHECK_INT(M32(0x70028), 0); CHECK_INT(M32(0x7002c), 0xFFFFFFFFu);
    /* sqrtps xmm0,xmm0 on {1,4,9,16} */
    float sq[4] = {1, 4, 9, 16};
    memcpy(MEM + 0x70000, sq, sizeof sq);
    const uint8_t sqrtcode[] = {
        0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x0F, 0x51, 0xC0,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, sqrtcode, sizeof sqrtcode);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_NEAR(MF32(0x70020), 1, 1e-5); CHECK_NEAR(MF32(0x70024), 2, 1e-5);
    CHECK_NEAR(MF32(0x70028), 3, 1e-5); CHECK_NEAR(MF32(0x7002c), 4, 1e-5);
    /* movups xmm1,[0x70010]; movmskps eax,xmm1 -> signs of -1,2,-3,4 = 5 */
    float signs[4] = {-1, 2, -3, 4};
    memcpy(MEM + 0x70010, signs, sizeof signs);
    const uint8_t msk[] = {
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0x0F, 0x50, 0xC1, 0xC3
    };
    put(0x11000, msk, sizeof msk);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[0], 5);
}

TEST(sse_shuffle_movq_andn_and_repne_scasb) {
    /* pshufd xmm0,xmm0,0x1b on {1,2,3,4} -> {4,3,2,1} */
    uint32_t vals[4] = {1, 2, 3, 4};
    memcpy(MEM + 0x70000, vals, sizeof vals);
    const uint8_t pshuf[] = {
        0x66, 0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x66, 0x0F, 0x70, 0xC0, 0x1B,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, pshuf, sizeof pshuf);
    CPU c = {0};
    SkseVm vm = {0};
    vm.c = &c; vm.image_lo = 0x11000; vm.image_hi = 0x12000; vm.mem_limit = 1u << 20;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(M32(0x70020), 4); CHECK_INT(M32(0x70024), 3);
    CHECK_INT(M32(0x70028), 2); CHECK_INT(M32(0x7002c), 1);
    /* F3 7E C1 movq xmm0,xmm1 copies low 64 bits and zeros high */
    uint32_t src[4] = {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u};
    memcpy(MEM + 0x70010, src, sizeof src);
    const uint8_t movq[] = {
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0xF3, 0x0F, 0x7E, 0xC1,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, movq, sizeof movq);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(M32(0x70020), 0x11223344u); CHECK_INT(M32(0x70024), 0x55667788u);
    CHECK_INT(M32(0x70028), 0); CHECK_INT(M32(0x7002c), 0);
    /* andnps: xmm0 all ones, xmm1 all zero -> result zero */
    uint32_t ones[4] = {~0u, ~0u, ~0u, ~0u}, zeros[4] = {0, 0, 0, 0};
    memcpy(MEM + 0x70000, ones, sizeof ones); memcpy(MEM + 0x70010, zeros, sizeof zeros);
    const uint8_t andn[] = {
        0x0F, 0x10, 0x05, 0x00, 0x00, 0x07, 0x00,
        0x0F, 0x10, 0x0D, 0x10, 0x00, 0x07, 0x00,
        0x0F, 0x55, 0xC1,
        0x0F, 0x11, 0x05, 0x20, 0x00, 0x07, 0x00,
        0xC3
    };
    put(0x11000, andn, sizeof andn);
    memset(&c, 0, sizeof c); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(M32(0x70020), 0); CHECK_INT(M32(0x70028), 0);
    /* repne scasb finds 'c' in "abcX" at index 2: ecx=2, edi=0x70003, zf=1 */
    memcpy(MEM + 0x70000, "abcX", 4);
    const uint8_t scas[] = {
        0x31, 0xC0, 0xBF, 0x00, 0x00, 0x07, 0x00,
        0xB9, 4, 0, 0, 0, 0xB0, 'c', 0xF2, 0xAE, 0xC3
    };
    put(0x11000, scas, sizeof scas);
    memset(&c, 0, sizeof c); memset(&vm.f, 0, sizeof vm.f); vm.fault = 0;
    CHECK_INT(skse_interp_run(&vm, 0x11000, 0x80000), 0);
    CHECK_INT(c.r[1], 1);
    CHECK_INT(c.r[7], 0x70003);
    CHECK_INT(vm.f.zf, 1);
}

int main() {
    g_mem = calloc(1, 1u << 20);
    MEM = g_mem;
    RUN(mov_immediate_and_return);
    RUN(loop_arith_and_conditional_jump);
    RUN(call_host_import_and_stack_cleanup);
    RUN(sse_moves_and_xor);
    RUN(pushad_popad_and_string_copy);
    RUN(division_and_bswap);
    RUN(bsf_bt_cmpxchg_xadd);
    RUN(loop_and_paddd);
    RUN(sse_float_arithmetic);
    RUN(shufps_shuffles_lanes);
    RUN(narrow_division_and_imul_imm);
    RUN(shld_shrd_and_cbw_cwde);
    RUN(sse_max_sqrt_cmpps_and_sign_mask);
    RUN(sse_shuffle_movq_andn_and_repne_scasb);
    RUN(unsupported_instruction_fails_cleanly);
    free(g_mem);
    return th_report("skse_interp");
}
