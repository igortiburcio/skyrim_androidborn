#include "harness.h"
#include "gles_shader.h"
#include <cstring>
#include <string>

static uint32_t ptoken(int type, int num, uint32_t extra = 0) {
    return (((uint32_t)type & 7u) << 28) | (((uint32_t)type & 0x18u) << 8) |
           (uint32_t)num | extra;
}

TEST(translates_vertex_mov_and_end) {
    uint32_t tok[] = {
        0xFFFE0300u,                              // vs_3_0
        (2u << 24) | 1u,                          // mov length ignored
        ptoken(0, 0, 0xF0000),                    // r0 (dest mask)
        ptoken(2, 0, 0xE40000),                   // c0
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], false, &glsl));
    CHECK(strstr(glsl.c_str(), "#version 300 es") != nullptr);
    CHECK(strstr(glsl.c_str(), "uniform vec4 c[256]") != nullptr);
    CHECK(strstr(glsl.c_str(), "r[0] = c[0];") != nullptr);
}

TEST(translates_pixel_alu_dp4_and_texld) {
    uint32_t tok[] = {
        0xFFFF0300u,                              // ps_3_0
        1u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000), // mov r0,r1
        9u, ptoken(0, 3, 0xF0000), ptoken(0, 0, 0xE40000), ptoken(2, 0, 0xE40000), // dp4 r3,r0,c0
        66u, ptoken(8, 0, 0xF0000), ptoken(3, 0, 0xE40000), ptoken(10, 0, 0xE40000), // texld o0,t0,s0
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "r[0] = r[1];") != nullptr);
    CHECK(strstr(glsl.c_str(), "dot(r[0], pc[0])") != nullptr);
    CHECK(strstr(glsl.c_str(), "texture(uTex0, (t0).xy)") != nullptr);
}

TEST(translates_cmp_texkill_dp2add_dsx) {
    uint32_t tok[] = {
        0xFFFF0300u,
        88u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000), ptoken(0, 2, 0xE40000), ptoken(0, 3, 0xE40000),
        65u, ptoken(3, 0, 0xE40000),
        90u, ptoken(0, 4, 0xF0000), ptoken(0, 1, 0xE40000), ptoken(0, 2, 0xE40000), ptoken(0, 3, 0xE40000),
        91u, ptoken(8, 0, 0xF0000), ptoken(0, 4, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "mix(r[3], r[2], greaterThanEqual(r[1], vec4(0.0)))") != nullptr);
    CHECK(strstr(glsl.c_str(), "discard;") != nullptr);
    CHECK(strstr(glsl.c_str(), "dot((r[1]).xy, (r[2]).xy)") != nullptr);
    CHECK(strstr(glsl.c_str(), "dFdx(r[4])") != nullptr);
}

TEST(translates_crs_nrm_sign_and_texldd) {
    uint32_t tok[] = {
        0xFFFF0300u,
        33u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000), ptoken(0, 2, 0xE40000),
        36u, ptoken(0, 3, 0xF0000), ptoken(0, 1, 0xE40000),
        34u, ptoken(0, 4, 0xF0000), ptoken(0, 1, 0xE40000),
        93u, ptoken(8, 0, 0xF0000), ptoken(3, 0, 0xE40000), ptoken(10, 0, 0xE40000),
        ptoken(3, 1, 0xE40000), ptoken(3, 2, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "cross((r[1]).xyz, (r[2]).xyz)") != nullptr);
    CHECK(strstr(glsl.c_str(), "normalize(r[1])") != nullptr);
    CHECK(strstr(glsl.c_str(), "sign(r[1])") != nullptr);
    CHECK(strstr(glsl.c_str(), "textureGrad(uTex0, (t0).xy") != nullptr);
}

TEST(unsupported_opcode_requests_fallback) {
    uint32_t tok[] = {0xFFFF0300u, 91u, 0x0000FFFFu}; // dsx-ish unknown
    std::string glsl;
    CHECK(!gles_shader::translate(tok, 3, true, &glsl));
    uint32_t bad[] = {0x12345678u};
    CHECK(!gles_shader::translate(bad, 1, false, &glsl));
}

static uint32_t dcl_sem(int usage, int index, int tex_type = 0) {
    return ((uint32_t)usage & 0xFu) | (((uint32_t)index & 0xFu) << 16) |
           (((uint32_t)tex_type & 0xFu) << 27);
}

TEST(emits_main_semantic_interface_and_alpha_test) {
    uint32_t vs[] = {
        0xFFFE0300u,
        31u, dcl_sem(0, 0), ptoken(1, 0, 0xF0000),   // dcl_position v0
        31u, dcl_sem(5, 0), ptoken(1, 1, 0xF0000),   // dcl_texcoord0 v1
        31u, dcl_sem(0, 0), ptoken(6, 0, 0xF0000),   // dcl_position o0
        31u, dcl_sem(5, 0), ptoken(6, 1, 0xF0000),   // dcl_texcoord0 o1
        1u, ptoken(6, 0, 0xF0000), ptoken(1, 0, 0xE40000),
        1u, ptoken(6, 1, 0xF0000), ptoken(1, 1, 0xE40000),
        0x0000FFFFu
    };
    std::string vglsl;
    CHECK(gles_shader::translate(vs, sizeof vs / sizeof vs[0], false, &vglsl));
    CHECK(strstr(vglsl.c_str(), "layout(location = 0) in vec4 v0;") != nullptr);
    CHECK(strstr(vglsl.c_str(), "layout(location = 1) in vec4 v1;") != nullptr);
    CHECK(strstr(vglsl.c_str(), "out vec4 vTexcoord0;") != nullptr);
    CHECK(strstr(vglsl.c_str(), "void main() {") != nullptr);
    CHECK(strstr(vglsl.c_str(), "gl_Position = v0;") != nullptr);
    CHECK(strstr(vglsl.c_str(), "vTexcoord0 = v1;") != nullptr);
    CHECK(strstr(vglsl.c_str(), "translate_body") == nullptr);

    uint32_t ps[] = {
        0xFFFF0300u,
        31u, dcl_sem(5, 0), ptoken(1, 0, 0xF0000),   // dcl_texcoord0 v0
        31u, dcl_sem(0, 0, 2), ptoken(10, 0, 0xF0000), // dcl_2d s0
        66u, ptoken(8, 0, 0xF0000), ptoken(1, 0, 0xE40000), ptoken(10, 0, 0xE40000),
        0x0000FFFFu
    };
    std::string pglsl;
    CHECK(gles_shader::translate(ps, sizeof ps / sizeof ps[0], true, &pglsl));
    CHECK(strstr(pglsl.c_str(), "in vec4 vTexcoord0;") != nullptr);
    CHECK(strstr(pglsl.c_str(), "uniform sampler2D uTex0;") != nullptr);
    CHECK(strstr(pglsl.c_str(), "texture(uTex0, (vTexcoord0).xy)") != nullptr);
    CHECK(strstr(pglsl.c_str(), "uniform int uAlphaTest;") != nullptr);
    CHECK(strstr(pglsl.c_str(), "_frag0 = o0;") != nullptr);
    CHECK(strstr(pglsl.c_str(), "void main() {") != nullptr);
}

TEST(literal_def_and_int_loop_definitions) {
    float vals[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    uint32_t vb[4];
    memcpy(vb, vals, sizeof vb);
    uint32_t vs[] = {
        0xFFFE0300u,
        81u, ptoken(2, 0, 0xF0000), vb[0], vb[1], vb[2], vb[3], // def c0, 1,2,3,4
        1u, ptoken(0, 0, 0xF0000), ptoken(2, 0, 0xE40000),
        0x0000FFFFu
    };
    std::string vglsl;
    CHECK(gles_shader::translate(vs, sizeof vs / sizeof vs[0], false, &vglsl));
    CHECK(strstr(vglsl.c_str(), "vec4(1, 2, 3, 4)") != nullptr);
    uint32_t ps[] = {
        0xFFFF0300u,
        48u, ptoken(7, 0, 0xF0000), 2u, 0u, 1u, 0u, // defi i0, 2,0,1,0
        38u, ptoken(7, 0, 0xE40000),                 // rep i0
        1u, ptoken(0, 0, 0xF0000), ptoken(2, 0, 0xE40000),
        39u,                                         // endrep
        0x0000FFFFu
    };
    std::string pglsl;
    CHECK(gles_shader::translate(ps, sizeof ps / sizeof ps[0], true, &pglsl));
    CHECK(strstr(pglsl.c_str(), "for (int _rep0 = 0; _rep0 < (2); _rep0++) {") != nullptr);
    CHECK(strstr(pglsl.c_str(), "r[0] = pc[0];") != nullptr);
}

TEST(partial_write_mask_and_saturation) {
    uint32_t tok[] = {
        0xFFFF0300u,
        1u, ptoken(0, 1, (1u << 16) | (1u << 20)), ptoken(0, 2, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "r[1].x = _d0.x;") != nullptr);
    CHECK(strstr(glsl.c_str(), "clamp(r[2], 0.0, 1.0)") != nullptr);
}

TEST(control_flow_and_relative_constants) {
    uint32_t tok[] = {
        0xFFFE0300u,
        40u, ptoken(2, 0, 0xE40000),                 // if c0
        1u, ptoken(0, 0, 0xF0000), ptoken(2, 1, 0xE40000),
        42u,                                         // else
        1u, ptoken(0, 1, 0xF0000), ptoken(2, 2, 0xE40000),
        43u,                                         // endif
        1u, ptoken(0, 2, 0xF0000), ptoken(2, 3, 0xE40000 | (1u << 13)), ptoken(3, 0, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], false, &glsl));
    CHECK(strstr(glsl.c_str(), "if (((c[0]).x != 0.0)) {") != nullptr);
    CHECK(strstr(glsl.c_str(), "} else {") != nullptr);
    CHECK(strstr(glsl.c_str(), "c[int(a0.x) + 3]") != nullptr);
    CHECK(strstr(glsl.c_str(), "vec4 a0;") != nullptr);
}

TEST(new_alu_ops_and_break_outside_loop) {
    uint32_t tok[] = {
        0xFFFF0300u,
        37u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000), // sincos
        14u, ptoken(0, 2, 0xF0000), ptoken(0, 1, 0xE40000), // exp
        15u, ptoken(0, 3, 0xF0000), ptoken(0, 1, 0xE40000), // log
        17u, ptoken(0, 4, 0xF0000), ptoken(0, 1, 0xE40000), ptoken(0, 2, 0xE40000), // dst
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "cos((r[1]).x)") != nullptr);
    CHECK(strstr(glsl.c_str(), "exp2(r[1])") != nullptr);
    CHECK(strstr(glsl.c_str(), "log2(abs(r[1]))") != nullptr);
    CHECK(strstr(glsl.c_str(), "vec4(1.0, (r[1]).y * (r[2]).y, (r[1]).z, (r[2]).w)") != nullptr);
    uint32_t badbreak[] = {0xFFFF0300u, 44u, 0x0000FFFFu};
    std::string dummy;
    CHECK(!gles_shader::translate(badbreak, 3, true, &dummy));
    uint32_t noendif[] = {0xFFFF0300u, 40u, ptoken(2, 0, 0xE40000), 0x0000FFFFu};
    CHECK(!gles_shader::translate(noendif, 4, true, &dummy));
}

TEST(ps2_implicit_r0_and_texcoord_registers) {
    uint32_t ps[] = {
        0xFFFF0200u,
        31u, dcl_sem(5, 0), ptoken(3, 0, 0xF0000),  // dcl_texcoord t0
        66u, ptoken(0, 1, 0xF0000), ptoken(3, 0, 0xE40000), ptoken(10, 0, 0xE40000),
        1u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(ps, sizeof ps / sizeof ps[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "in vec4 vTexcoord0;") != nullptr);
    CHECK(strstr(glsl.c_str(), "texture(uTex0, (vTexcoord0).xy)") != nullptr);
    CHECK(strstr(glsl.c_str(), "_frag0 = r[0];") != nullptr);
    CHECK(strstr(glsl.c_str(), "r[0].a") != nullptr);
}

TEST(setp_and_predicated_instruction) {
    uint32_t tok[] = {
        0xFFFF0300u,
        94u | (1u << 16), ptoken(19, 0, 0xF0000), ptoken(0, 1, 0xE40000), ptoken(0, 2, 0xE40000),
        1u | (1u << 28), ptoken(0, 0, 0xF0000), ptoken(19, 0, 0xE40000), ptoken(0, 3, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(tok, sizeof tok / sizeof tok[0], true, &glsl));
    CHECK(strstr(glsl.c_str(), "bool p0 = false;") != nullptr);
    CHECK(strstr(glsl.c_str(), "p0 = ((r[1]).x > (r[2]).x);") != nullptr);
    CHECK(strstr(glsl.c_str(), "if (p0) {") != nullptr);
    CHECK(strstr(glsl.c_str(), "r[0] = r[3];") != nullptr);
}

TEST(emits_flip_y_uniform_for_vertex_stage) {
    uint32_t vs[] = {
        0xFFFE0300u,
        1u, ptoken(4, 0, 0xF0000), ptoken(2, 0, 0xE40000),
        0x0000FFFFu
    };
    std::string glsl;
    CHECK(gles_shader::translate(vs, sizeof vs / sizeof vs[0], false, &glsl));
    CHECK(strstr(glsl.c_str(), "uniform float uFlipY;") != nullptr);
    CHECK(strstr(glsl.c_str(), "gl_Position.y *= uFlipY;") != nullptr);
    uint32_t ps[] = {
        0xFFFF0200u,
        1u, ptoken(0, 0, 0xF0000), ptoken(0, 1, 0xE40000),
        0x0000FFFFu
    };
    std::string pglsl;
    CHECK(gles_shader::translate(ps, sizeof ps / sizeof ps[0], true, &pglsl));
    CHECK(strstr(pglsl.c_str(), "uFlipY") == nullptr);
}

int main() {
    RUN(translates_vertex_mov_and_end);
    RUN(translates_pixel_alu_dp4_and_texld);
    RUN(translates_cmp_texkill_dp2add_dsx);
    RUN(translates_crs_nrm_sign_and_texldd);
    RUN(emits_main_semantic_interface_and_alpha_test);
    RUN(literal_def_and_int_loop_definitions);
    RUN(partial_write_mask_and_saturation);
    RUN(control_flow_and_relative_constants);
    RUN(new_alu_ops_and_break_outside_loop);
    RUN(ps2_implicit_r0_and_texcoord_registers);
    RUN(setp_and_predicated_instruction);
    RUN(emits_flip_y_uniform_for_vertex_stage);
    RUN(unsupported_opcode_requests_fallback);
    return th_report("gles_shader");
}
