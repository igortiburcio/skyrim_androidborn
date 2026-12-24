// D3D9 bridge -> GLES translation layer and stream audit.
// With renderer.txt=gles and a passing GLES3 probe, the bridge mirrors the
// real D3D9 resource/state/draw stream into the GLES 3 render layer and
// presents complete frames directly on the Android window via EGL when
// available (or through the D3D9 backbuffer for opt-in post passes). Any
// missing feature releases EGL and falls back cleanly to DXVK, logged.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "x86.h"
#ifdef __cplusplus
extern "C" {
#endif

int gles_bridge_enabled(void);
void gles_bridge_note(const char *method, CPU *c);
void gles_bridge_present(void);
void gles_bridge_device(void *device, uint32_t w, uint32_t h, uint32_t fmt);
int gles_bridge_prepare_frame(void *device);
int gles_bridge_finish_present(int mode);
int gles_bridge_direct_presenting(void);
void gles_bridge_created(int kind, void *host, void *data);
void gles_bridge_surface_created(void *host, uint32_t w, uint32_t h, uint32_t fmt, int kind);
void gles_bridge_surface_owner(void *surf, void *tex, uint32_t sub);
void gles_bridge_cube_texture(void *host, uint32_t edge, uint32_t fmt);
void gles_bridge_volume_texture(void *host, uint32_t w, uint32_t h, uint32_t depth, uint32_t fmt);
void gles_bridge_texture(void *host, uint32_t w, uint32_t h, uint32_t fmt,
                         uint32_t pool, uint32_t levels);
void gles_bridge_texture_upload(void *host, uint32_t sub, const uint8_t *data, size_t size);
void gles_bridge_buffer(void *host, uint32_t size, int index);
void gles_bridge_buffer_upload(void *host, const uint8_t *data, size_t size);
void gles_bridge_buffer_readback(void *host, const uint8_t *data, size_t size);
void gles_bridge_texture_lock(void *host, uint32_t sub, int32_t x, int32_t y,
                              uint32_t w, uint32_t h, uint32_t pitch);
void gles_bridge_surface_lock(void *surf, int32_t x, int32_t y, uint32_t w, uint32_t h,
                              uint32_t pitch);
void gles_bridge_volume_lock(void *host, uint32_t sub, int32_t x, int32_t y, int32_t z,
                             uint32_t w, uint32_t h, uint32_t depth,
                             uint32_t row_pitch, uint32_t slice_pitch);

#ifdef __cplusplus
}
#endif
