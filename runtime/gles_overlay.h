// GLES 3 overlay drawing for the touch controls (XYZRHW + color + one texture).
// Used only when the direct GLES window presentation path is active; otherwise
// the same calls are no-ops and the DXVK path keeps drawing the overlay.
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 if direct GLES presentation is showing this frame. */
int gles_overlay_begin(uint32_t fb_width, uint32_t fb_height);
int gles_overlay_active(void);
void gles_overlay_register_texture(void *key, const void *pixels, uint32_t width,
                                   uint32_t height, uint32_t pitch);
void gles_overlay_set_texture(void *key);
void gles_overlay_draw_xyzrhw(const void *verts, uint32_t vertex_count, size_t stride);
void gles_overlay_end(void);
void gles_overlay_reset_frame(void);
unsigned int gles_overlay_texture(void);

#ifdef __cplusplus
}
#endif
