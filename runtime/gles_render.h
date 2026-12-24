// Active OpenGL ES 3 translation layer for the D3D9-subset primitives used by
// the GLES backend: textures, state, viewport/scissor, render targets, shader
// program, VBO draw and readback. The full Skyrim D3D9 bridge still falls back
// to DXVK when unsupported calls are needed.
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t width, height;
    uint32_t clear_color;
    uint8_t alpha_blend;
    uint8_t depth_test;
    uint8_t scissor_test;
    uint8_t cull;
    int32_t scissor[4];
    float viewport[4];      /* x, y, width, height */
    float mvp[16];          /* row-major D3D world*view*projection */
    float world[16], view[16], proj[16];
    uint32_t min_filter, mag_filter, wrap_s, wrap_t; /* D3D9 TEXF/ADDRESS values */
    uint8_t depth_write, depth_func; /* D3D9 cmp values */
    uint32_t src_blend, dst_blend;   /* D3D9 blend values */
    uint32_t src_blend_alpha, dst_blend_alpha;
    uint32_t blend_op, blend_op_alpha; /* D3DBLENDOP values */
    float blend_color[4];
    uint8_t separate_alpha_blend;
    uint8_t color_write;             /* D3D9 D3DRS_COLORWRITEENABLE bits */
    uint8_t alpha_test, alpha_func;
    uint32_t alpha_ref;
    uint8_t stencil_enable, stencil_func, stencil_fail, stencil_zfail, stencil_pass;
    uint32_t stencil_ref, stencil_mask, stencil_write;
    uint8_t srgb_write;
} GlesState;

void gles_render_lock(void);
void gles_render_unlock(void);
int gles_render_init(void);
void gles_render_shutdown(void);
void gles_render_default_state(GlesState *s, uint32_t w, uint32_t h);
int gles_render_upload_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h,
                               const void *data, size_t bytes);
int gles_render_create_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h);
int gles_render_create_cube_texture(int id, uint32_t d3dfmt, uint32_t edge);
int gles_render_upload_cube_face(int id, int face, uint32_t d3dfmt, uint32_t w, uint32_t h,
                                 const void *data, size_t bytes);
int gles_render_create_volume_texture(int id, uint32_t d3dfmt, uint32_t w, uint32_t h, uint32_t depth);
int gles_render_upload_volume(int id, uint32_t d3dfmt, uint32_t w, uint32_t h, uint32_t depth,
                              const void *data, size_t bytes);
int gles_render_update_cube_face(int id, int face, uint32_t d3dfmt, uint32_t x, uint32_t y,
                                 uint32_t w, uint32_t h, const void *data, size_t bytes);
int gles_render_update_volume(int id, uint32_t d3dfmt, uint32_t x, uint32_t y, uint32_t z,
                              uint32_t w, uint32_t h, uint32_t depth, const void *data, size_t bytes);
int gles_render_set_mrt_targets(int primary_id, const int extra[3]);
int gles_render_target_set_high_top(int id, int high_top);
int gles_render_copy_target(int dst_id, int src_id);
int gles_render_upload_target_bgra_high_top(int id, const uint8_t *bgra_topdown,
                                            uint32_t w, uint32_t h);
int gles_render_present_composite(int cur_id, int prev_id, float prev_weight, int override_id,
                                  int checkerboard, uint32_t overlay_tex);
int gles_render_copy_texture_rect(int dst_id, int src_id,
                                  int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1,
                                  int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1,
                                  int src_flip, int dst_flip);
int gles_render_create_target(int id, uint32_t w, uint32_t h, uint32_t d3dfmt);
int gles_render_bind_target(int id);
int gles_render_clear(uint32_t color, int depth);
int gles_render_clear_flags(uint32_t color, uint32_t flags, float depth, uint32_t stencil);
int gles_render_clear_region(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color,
                             uint32_t flags, float depth, uint32_t stencil);
int gles_render_draw_quad(int tex_id, const GlesState *st);

typedef struct {
    uint16_t stream, offset;
    uint8_t type, method;
    uint8_t usage, usage_index;
} GlesVertexElement;

typedef struct {
    int vb_id;
    uint32_t stride, offset;
} GlesStreamBinding;

int gles_render_upload_buffer(int id, int index_buffer, const void *data, size_t bytes);
int gles_render_draw_indexed(int vb_id, int ib_id, uint32_t index_count,
                             uint32_t index_offset_bytes,
                             const GlesVertexElement *decl, int ndecl, int stride,
                             int tex_id, uint32_t program, uint32_t prim_type,
                             const GlesState *st);
int gles_render_draw_arrays(int vb_id, uint32_t vertex_count,
                            const GlesVertexElement *decl, int ndecl, int stride,
                            int tex_id, uint32_t program, uint32_t prim_type,
                            const GlesState *st);
int gles_render_draw_indexed_streams(int ib_id, uint32_t index_count,
                                     uint32_t index_offset_bytes,
                                     const GlesVertexElement *decl, int ndecl,
                                     const GlesStreamBinding *streams, int nstreams,
                                     int tex_id, uint32_t program, uint32_t prim_type,
                                     const GlesState *st);
int gles_render_draw_arrays_streams(uint32_t vertex_count,
                                    const GlesVertexElement *decl, int ndecl,
                                    const GlesStreamBinding *streams, int nstreams,
                                    int tex_id, uint32_t program, uint32_t prim_type,
                                    const GlesState *st);
int gles_render_create_target_from_texture(int id, int tex_id, uint32_t w, uint32_t h);
int gles_render_update_subtexture(int id, uint32_t d3dfmt, uint32_t x, uint32_t y,
                                  uint32_t w, uint32_t h, const uint8_t *data);
int gles_render_program_constants(uint32_t program, int pixel,
                                  const float *vec4_data, int count);
int gles_render_program_int_constants(uint32_t program, int pixel,
                                      const int32_t *ivec4_data, int count);
int gles_render_program_samplers(uint32_t program, const int *tex_ids, const int *kinds,
                                 int count, const GlesState *st);
int gles_render_program_alpha_test(uint32_t program, int enabled, int func, float ref);
int gles_render_program_flip_y(uint32_t program, float flip_y);
int gles_render_read_pixel(int x, int y, uint8_t out[4]);
int gles_render_read_target(int id, uint8_t *rgba);
int gles_render_blit_to_window(int src_id);
int gles_render_present_window(int src_id, int checkerboard);
int gles_render_target_size(int id, uint32_t *w, uint32_t *h);
int gles_render_blit_rect(int src_id, int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1,
                          int dst_id, int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1,
                          int linear);
int gles_render_color_fill(int target_id, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                           uint32_t argb);
int gles_render_last_error(void);

/* Translate D3D9 shader bytecode (vs/ps 2.0/3.0 subset) and compile it as a
 * GLES 3 shader object; returns the GLES shader id or 0 on failure. */
uint32_t gles_render_compile_d3d9_shader(int pixel, const uint32_t *tokens,
                                         size_t count);
int gles_render_use_program(uint32_t program);
uint32_t gles_render_link_program(uint32_t vs, uint32_t fs);

#ifdef __cplusplus
}
#endif
