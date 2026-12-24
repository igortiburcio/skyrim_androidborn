#include "harness.h"
#include "gles_state.h"

TEST(maps_render_states_to_gles_state) {
    GlesState s;
    gles_state::reset_state(&s);
    CHECK(gles_state::apply_render_state(gles_state::RS_ZENABLE, 0, &s));
    CHECK_INT(s.depth_test, 0);
    CHECK(gles_state::apply_render_state(gles_state::RS_ZFUNC, 2, &s));
    CHECK_INT(s.depth_func, 2);
    CHECK(gles_state::apply_render_state(gles_state::RS_ALPHABLENDENABLE, 1, &s));
    CHECK_INT(s.alpha_blend, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_SRCBLEND, 2, &s));
    CHECK_INT(s.src_blend, 2);
    CHECK(gles_state::apply_render_state(gles_state::RS_DESTBLEND, 1, &s));
    CHECK_INT(s.dst_blend, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_CULLMODE, 1, &s));
    CHECK_INT(s.cull, 0);
    CHECK(gles_state::apply_render_state(gles_state::RS_SCISSORTESTENABLE, 1, &s));
    CHECK_INT(s.scissor_test, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_COLORWRITEENABLE, 0x7, &s));
    CHECK_INT(s.color_write, 0x7);
    CHECK(gles_state::apply_render_state(gles_state::RS_SEPARATEALPHABLENDENABLE, 1, &s));
    CHECK_INT(s.separate_alpha_blend, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_SRCBLENDALPHA, 2, &s));
    CHECK_INT(s.src_blend_alpha, 2);
    CHECK(gles_state::apply_render_state(gles_state::RS_DESTBLENDALPHA, 1, &s));
    CHECK_INT(s.dst_blend_alpha, 1);
    CHECK(!gles_state::apply_render_state(9999, 1, &s));
}

TEST(maps_sampler_states) {
    GlesState s;
    gles_state::reset_state(&s);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_ADDRESSU, 3, &s));
    CHECK_INT(s.wrap_s, 3);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_ADDRESSV, 2, &s));
    CHECK_INT(s.wrap_t, 2);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_MAGFILTER, 1, &s));
    CHECK_INT(s.mag_filter, 1);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_MINFILTER, 2, &s));
    CHECK_INT(s.min_filter, 2);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_MIPFILTER, 0, &s));
    CHECK(!gles_state::apply_sampler_state(77, 0, &s));
}

TEST(composes_transforms_in_row_major_order) {
    GlesState s;
    gles_state::reset_state(&s);
    float tr[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 5,6,7,1};
    memcpy(s.world, tr, sizeof tr);
    s.proj[0] = 2; s.proj[5] = 3; s.proj[10] = 4;
    gles_state::compose_mvp(&s);
    CHECK_NEAR(s.mvp[12], 10.0, 1e-5);
    CHECK_NEAR(s.mvp[13], 18.0, 1e-5);
    CHECK_NEAR(s.mvp[14], 28.0, 1e-5);
    CHECK_NEAR(s.mvp[15], 1.0, 1e-5);
}

TEST(maps_extended_blend_alpha_and_stencil_states) {
    GlesState s;
    gles_state::reset_state(&s);
    CHECK(gles_state::apply_render_state(gles_state::RS_BLENDOP, 2, &s));
    CHECK_INT(s.blend_op, 2);
    CHECK(gles_state::apply_render_state(gles_state::RS_BLENDOPALPHA, 3, &s));
    CHECK_INT(s.blend_op_alpha, 3);
    CHECK(gles_state::apply_render_state(gles_state::RS_BLENDFACTOR, 0x80402010u, &s));
    CHECK_NEAR(s.blend_color[0], 0x40 / 255.0, 1e-4);
    CHECK_NEAR(s.blend_color[1], 0x20 / 255.0, 1e-4);
    CHECK_NEAR(s.blend_color[2], 0x10 / 255.0, 1e-4);
    CHECK_NEAR(s.blend_color[3], 0x80 / 255.0, 1e-4);
    CHECK(gles_state::apply_render_state(gles_state::RS_SRGBWRITEENABLE, 1, &s));
    CHECK_INT(s.srgb_write, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_ALPHATESTENABLE, 1, &s));
    CHECK_INT(s.alpha_test, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_ALPHAFUNC, 5, &s));
    CHECK_INT(s.alpha_func, 5);
    CHECK(gles_state::apply_render_state(gles_state::RS_ALPHAREF, 200, &s));
    CHECK_INT(s.alpha_ref, 200);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILENABLE, 1, &s));
    CHECK_INT(s.stencil_enable, 1);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILFUNC, 7, &s));
    CHECK_INT(s.stencil_func, 7);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILFAIL, 2, &s));
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILZFAIL, 4, &s));
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILPASS, 3, &s));
    CHECK_INT(s.stencil_fail, 2); CHECK_INT(s.stencil_zfail, 4); CHECK_INT(s.stencil_pass, 3);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILREF, 0x1FF, &s));
    CHECK_INT(s.stencil_ref, 0xFF);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILMASK, 0x0F, &s));
    CHECK_INT(s.stencil_mask, 0x0F);
    CHECK(gles_state::apply_render_state(gles_state::RS_STENCILWRITEMASK, 0x0F, &s));
    CHECK_INT(s.stencil_write, 0x0F);
    CHECK(gles_state::apply_sampler_state(gles_state::SAMP_ADDRESSW, 3, &s));
    CHECK(gles_state::render_state_is_shader_controlled(137));
    CHECK(gles_state::render_state_is_shader_controlled(174) == false);
    CHECK(gles_state::render_state_is_shader_controlled(194) == false);
    CHECK(gles_state::render_state_is_shader_controlled(12345) == false);
}

int main() {
    RUN(maps_render_states_to_gles_state);
    RUN(maps_sampler_states);
    RUN(composes_transforms_in_row_major_order);
    RUN(maps_extended_blend_alpha_and_stencil_states);
    return th_report("gles_state");
}
