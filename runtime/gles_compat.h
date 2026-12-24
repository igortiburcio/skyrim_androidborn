// Pure D3D9 -> OpenGL ES 3 format mapping used by the GLES backend.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace gles {

enum : uint32_t {
    GL_RGBA8_ = 0x8058, GL_RGB565_ = 0x8D62, GL_RGBA4_ = 0x8056,
    GL_RGB5_A1_ = 0x8057, GL_RGB8_ = 0x8051, GL_R8_ = 0x8229,
    GL_RGBA_ = 0x1908, GL_RGB_ = 0x1907, GL_RGBA16F_ = 0x881A,
    GL_RGBA32F_ = 0x8814,
    GL_DEPTH_COMPONENT16_ = 0x81A5, GL_DEPTH_COMPONENT24_ = 0x81A6,
    GL_DEPTH24_STENCIL8_ = 0x88F0, GL_DEPTH_COMPONENT32F_ = 0x8CAC,
    GL_DEPTH_COMPONENT_ = 0x1902,
    GL_UNSIGNED_BYTE_ = 0x1401, GL_UNSIGNED_SHORT_5_6_5_ = 0x8363,
    GL_UNSIGNED_SHORT_4_4_4_4_ = 0x8033, GL_UNSIGNED_SHORT_5_5_5_1_ = 0x8034,
    GL_UNSIGNED_INT_24_8_ = 0x84FA, GL_HALF_FLOAT_ = 0x140B, GL_FLOAT_ = 0x1406,
};

enum : uint32_t {
    D3DFMT_R8G8B8 = 20, D3DFMT_A8R8G8B8 = 21, D3DFMT_X8R8G8B8 = 22,
    D3DFMT_R5G6B5 = 23, D3DFMT_X1R5G5B5 = 24, D3DFMT_A1R5G5B5 = 25,
    D3DFMT_A4R4G4B4 = 26, D3DFMT_X4R4G4B4 = 30, D3DFMT_A8 = 28,
    D3DFMT_A8B8G8R8 = 32, D3DFMT_X8B8G8R8 = 33, D3DFMT_G16R16 = 34,
    D3DFMT_L8 = 50, D3DFMT_A8L8 = 51, D3DFMT_L16 = 81,
    D3DFMT_A16B16G16R16 = 36, D3DFMT_R16F = 111, D3DFMT_G16R16F = 112,
    D3DFMT_A16B16G16R16F = 113, D3DFMT_R32F = 114, D3DFMT_G32R32F = 115,
    D3DFMT_A32B32G32R32F = 116,
    D3DFMT_D16 = 80, D3DFMT_D24S8 = 75, D3DFMT_D24X8 = 77, D3DFMT_D32 = 71,
    D3DFMT_DXT1 = 0x31545844u, D3DFMT_DXT2 = 0x32545844u, D3DFMT_DXT3 = 0x33545844u,
    D3DFMT_DXT4 = 0x34545844u, D3DFMT_DXT5 = 0x35545844u,
};

// Returns false for formats the GLES 3 backend has no mapping for yet.
inline bool map_color_format(uint32_t d3d, uint32_t *internal, uint32_t *format,
                             uint32_t *type) {
    switch (d3d) {
    case D3DFMT_A8R8G8B8:
    case D3DFMT_X8R8G8B8:
    case D3DFMT_A8B8G8R8:
    case D3DFMT_X8B8G8R8:
        *internal = GL_RGBA8_; *format = GL_RGBA_; *type = GL_UNSIGNED_BYTE_; return true;
    case D3DFMT_R8G8B8:
        *internal = GL_RGB8_; *format = GL_RGB_; *type = GL_UNSIGNED_BYTE_; return true;
    case D3DFMT_R5G6B5:
        *internal = GL_RGB565_; *format = GL_RGB_; *type = GL_UNSIGNED_SHORT_5_6_5_; return true;
    case D3DFMT_A4R4G4B4:
    case D3DFMT_X4R4G4B4:
        *internal = GL_RGBA4_; *format = GL_RGBA_; *type = GL_UNSIGNED_SHORT_4_4_4_4_; return true;
    case D3DFMT_X1R5G5B5:
    case D3DFMT_A1R5G5B5:
        *internal = GL_RGB5_A1_; *format = GL_RGBA_; *type = GL_UNSIGNED_SHORT_5_5_5_1_; return true;
    case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_A8L8: case D3DFMT_L16:
        *internal = GL_RGBA8_; *format = GL_RGBA_; *type = GL_UNSIGNED_BYTE_; return true;
    case D3DFMT_G16R16:
        *internal = 0x822Bu; *format = 0x8227u; *type = GL_UNSIGNED_BYTE_; return true;
    case D3DFMT_R16F:
        *internal = 0x822Du; *format = 0x1903u; *type = GL_HALF_FLOAT_; return true;
    case D3DFMT_G16R16F:
        *internal = 0x822Fu; *format = 0x8227u; *type = GL_HALF_FLOAT_; return true;
    case D3DFMT_A16B16G16R16:
        *internal = 0x805Bu; *format = GL_RGBA_; *type = 0x1403u; return true;
    case D3DFMT_A16B16G16R16F:
        *internal = GL_RGBA16F_; *format = GL_RGBA_; *type = GL_HALF_FLOAT_; return true;
    case D3DFMT_R32F:
        *internal = 0x822Eu; *format = 0x1903u; *type = GL_FLOAT_; return true;
    case D3DFMT_G32R32F:
        *internal = 0x8230u; *format = 0x8227u; *type = GL_FLOAT_; return true;
    case D3DFMT_A32B32G32R32F:
        *internal = GL_RGBA32F_; *format = GL_RGBA_; *type = GL_FLOAT_; return true;
    default:
        return false;
    }
}

inline bool map_depth_format(uint32_t d3d, uint32_t *internal, uint32_t *format,
                             uint32_t *type) {
    switch (d3d) {
    case D3DFMT_D16:
        *internal = GL_DEPTH_COMPONENT16_; *format = GL_DEPTH_COMPONENT_;
        *type = GL_UNSIGNED_BYTE_; return false; // no 16-bit type mapped: use 24
    case D3DFMT_D24S8:
        *internal = GL_DEPTH24_STENCIL8_; *format = GL_DEPTH_COMPONENT_;
        *type = GL_UNSIGNED_INT_24_8_; return true;
    case D3DFMT_D24X8:
        *internal = GL_DEPTH_COMPONENT24_; *format = GL_DEPTH_COMPONENT_;
        *type = GL_UNSIGNED_BYTE_; return false;
    case D3DFMT_D32:
        *internal = GL_DEPTH_COMPONENT32F_; *format = GL_DEPTH_COMPONENT_;
        *type = GL_FLOAT_; return true;
    default:
        return false;
    }
}

inline bool is_compressed(uint32_t d3d) {
    return d3d == D3DFMT_DXT1 || d3d == D3DFMT_DXT2 || d3d == D3DFMT_DXT3 ||
           d3d == D3DFMT_DXT4 || d3d == D3DFMT_DXT5;
}

inline bool map_compressed_format(uint32_t d3d, uint32_t *gl_internal, uint32_t *block_bytes) {
    switch (d3d) {
    case D3DFMT_DXT1: *gl_internal = 0x83F1u; *block_bytes = 8; return true;
    case D3DFMT_DXT3: case D3DFMT_DXT2: *gl_internal = 0x83F2u; *block_bytes = 16; return true;
    case D3DFMT_DXT5: case D3DFMT_DXT4: *gl_internal = 0x83F3u; *block_bytes = 16; return true;
    default: return false;
    }
}

// Source memory bytes for a full-surface upload at level 0.
inline bool texture_source_bytes(uint32_t d3d, uint32_t w, uint32_t h, size_t *bytes) {
    if (!bytes) return false;
    if (is_compressed(d3d)) {
        uint32_t glint, blk;
        if (!map_compressed_format(d3d, &glint, &blk)) return false;
        *bytes = (size_t)((w + 3) / 4) * ((h + 3) / 4) * blk;
        return true;
    }
    uint32_t bpp = 0;
    switch (d3d) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
    case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8: bpp = 4; break;
    case D3DFMT_R8G8B8: bpp = 3; break;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5:
    case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4: bpp = 2; break;
    case D3DFMT_A8: case D3DFMT_L8: bpp = 1; break;
    case D3DFMT_A8L8: case D3DFMT_L16: case D3DFMT_R16F: case D3DFMT_G16R16: bpp = 2; break;
    case D3DFMT_R32F: case D3DFMT_G16R16F: bpp = 4; break;
    case D3DFMT_G32R32F: case D3DFMT_A16B16G16R16:
    case D3DFMT_A16B16G16R16F: bpp = 8; break;
    case D3DFMT_A32B32G32R32F: bpp = 16; break;
    default: return false;
    }
    *bytes = (size_t)w * h * bpp;
    return true;
}

// Optional D3D9 memory layout -> GLES upload layout swizzle (ARGB8 is BGRA).
inline bool needs_bgra_swizzle(uint32_t d3d) {
    return d3d == D3DFMT_A8R8G8B8 || d3d == D3DFMT_X8R8G8B8;
}

inline const char *shader_version() { return "#version 300 es\n"; }

// D3DDECLTYPE values used by D3DVERTEXELEMENT9.
enum : uint32_t {
    DECLTYPE_FLOAT1 = 0, DECLTYPE_FLOAT2 = 1, DECLTYPE_FLOAT3 = 2, DECLTYPE_FLOAT4 = 3,
    DECLTYPE_D3DCOLOR = 4, DECLTYPE_UBYTE4 = 5, DECLTYPE_SHORT2 = 6, DECLTYPE_SHORT4 = 7,
    DECLTYPE_UBYTE4N = 8, DECLTYPE_SHORT2N = 9, DECLTYPE_SHORT4N = 10,
    DECLTYPE_USHORT2N = 11, DECLTYPE_USHORT4N = 12, DECLTYPE_FLOAT16_2 = 15,
    DECLTYPE_FLOAT16_4 = 16,
};
enum : uint32_t {
    DECLUSAGE_POSITION = 0, DECLUSAGE_BLENDWEIGHT = 1, DECLUSAGE_BLENDINDICES = 2,
    DECLUSAGE_NORMAL = 3, DECLUSAGE_PSIZE = 4, DECLUSAGE_TEXCOORD = 5,
    DECLUSAGE_TANGENT = 6, DECLUSAGE_BINORMAL = 7, DECLUSAGE_COLOR = 10,
};

inline bool map_decl_type(uint32_t d3d, uint32_t *gl_type, int *components,
                          bool *normalized) {
    switch (d3d) {
    case DECLTYPE_FLOAT1: *gl_type = 0x1406; *components = 1; *normalized = false; return true;
    case DECLTYPE_FLOAT2: *gl_type = 0x1406; *components = 2; *normalized = false; return true;
    case DECLTYPE_FLOAT3: *gl_type = 0x1406; *components = 3; *normalized = false; return true;
    case DECLTYPE_FLOAT4: *gl_type = 0x1406; *components = 4; *normalized = false; return true;
    case DECLTYPE_D3DCOLOR: *gl_type = 0x1401; *components = 4; *normalized = true; return true;
    case DECLTYPE_UBYTE4: *gl_type = 0x1401; *components = 4; *normalized = false; return true;
    case DECLTYPE_UBYTE4N: *gl_type = 0x1401; *components = 4; *normalized = true; return true;
    case DECLTYPE_SHORT2: *gl_type = 0x1402; *components = 2; *normalized = false; return true;
    case DECLTYPE_SHORT4: *gl_type = 0x1402; *components = 4; *normalized = false; return true;
    case DECLTYPE_SHORT2N: *gl_type = 0x1402; *components = 2; *normalized = true; return true;
    case DECLTYPE_SHORT4N: *gl_type = 0x1402; *components = 4; *normalized = true; return true;
    case DECLTYPE_USHORT2N: *gl_type = 0x1403; *components = 2; *normalized = true; return true;
    case DECLTYPE_USHORT4N: *gl_type = 0x1403; *components = 4; *normalized = true; return true;
    case DECLTYPE_FLOAT16_2: *gl_type = 0x140B; *components = 2; *normalized = false; return true;
    case DECLTYPE_FLOAT16_4: *gl_type = 0x140B; *components = 4; *normalized = false; return true;
    default: return false;
    }
}

inline int decl_attrib_location(uint32_t usage, uint32_t index) {
    switch (usage) {
    case DECLUSAGE_POSITION: return 0;
    case DECLUSAGE_TEXCOORD: return 1 + (int)(index < 7 ? index : 7);
    case DECLUSAGE_COLOR: return index == 0 ? 9 : 10;
    case DECLUSAGE_NORMAL: return 11;
    case DECLUSAGE_TANGENT: return 12;
    case DECLUSAGE_BINORMAL: return 13;
    case DECLUSAGE_BLENDWEIGHT: return 14;
    case DECLUSAGE_BLENDINDICES: return 15;
    case DECLUSAGE_PSIZE: return 10;
    default: return 10;
    }
}

struct FvfDecl { uint16_t offset; uint8_t type, usage, usage_index; };

inline int fvf_declare(uint32_t fvf, FvfDecl *out, int max) {
    if (!out || max <= 0) return -1;
    int n = 0, off = 0;
    uint32_t pos = fvf & 0x00E;
    auto add = [&](uint8_t type, uint8_t usage, uint8_t idx, int bytes) -> bool {
        if (n >= max) return false;
        out[n++] = {(uint16_t)off, type, usage, idx};
        off += bytes;
        return true;
    };
    if (pos == 0x002) { if (!add(DECLTYPE_FLOAT3, DECLUSAGE_POSITION, 0, 12)) return -1; }
    else if (pos == 0x004) { if (!add(DECLTYPE_FLOAT4, DECLUSAGE_POSITION, 0, 16)) return -1; }
    else return -1;
    if (fvf & 0x010) { if (!add(DECLTYPE_FLOAT3, DECLUSAGE_NORMAL, 0, 12)) return -1; }
    if (fvf & 0x020) { if (!add(DECLTYPE_FLOAT1, DECLUSAGE_PSIZE, 0, 4)) return -1; }
    if (fvf & 0x040) { if (!add(DECLTYPE_D3DCOLOR, DECLUSAGE_COLOR, 0, 4)) return -1; }
    if (fvf & 0x080) { if (!add(DECLTYPE_D3DCOLOR, DECLUSAGE_COLOR, 1, 4)) return -1; }
    uint32_t nt = (fvf & 0x0F00) >> 8;
    for (uint32_t i = 0; i < nt && i < 8; i++)
        if (!add(DECLTYPE_FLOAT2, DECLUSAGE_TEXCOORD, (uint8_t)i, 8)) return -1;
    return n;
}

inline const char *decl_usage_name(uint32_t usage) {
    switch (usage) {
    case DECLUSAGE_POSITION: return "POSITION";
    case DECLUSAGE_BLENDWEIGHT: return "BLENDWEIGHT";
    case DECLUSAGE_BLENDINDICES: return "BLENDINDICES";
    case DECLUSAGE_NORMAL: return "NORMAL";
    case DECLUSAGE_PSIZE: return "PSIZE";
    case DECLUSAGE_TEXCOORD: return "TEXCOORD";
    case DECLUSAGE_TANGENT: return "TANGENT";
    case DECLUSAGE_BINORMAL: return "BINORMAL";
    case DECLUSAGE_COLOR: return "COLOR";
    default: return "UNKNOWN";
    }
}

} // namespace gles
