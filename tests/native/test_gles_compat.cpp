#include "harness.h"
#include "gles_compat.h"

TEST(maps_common_d3d9_color_formats) {
    uint32_t in, fmt, type;
    CHECK(gles::map_color_format(gles::D3DFMT_A8R8G8B8, &in, &fmt, &type));
    CHECK_INT(in, gles::GL_RGBA8_);
    CHECK_INT(fmt, gles::GL_RGBA_);
    CHECK_INT(type, gles::GL_UNSIGNED_BYTE_);
    CHECK(gles::map_color_format(gles::D3DFMT_R5G6B5, &in, &fmt, &type));
    CHECK_INT(in, gles::GL_RGB565_);
    CHECK_INT(type, gles::GL_UNSIGNED_SHORT_5_6_5_);
    CHECK(gles::map_color_format(gles::D3DFMT_A16B16G16R16F, &in, &fmt, &type));
    CHECK_INT(in, gles::GL_RGBA16F_);
    CHECK(!gles::map_color_format(gles::D3DFMT_DXT1, &in, &fmt, &type));
}

TEST(maps_depth_formats_and_compression) {
    uint32_t in, fmt, type;
    CHECK(gles::map_depth_format(gles::D3DFMT_D24S8, &in, &fmt, &type));
    CHECK_INT(in, gles::GL_DEPTH24_STENCIL8_);
    CHECK_INT(type, gles::GL_UNSIGNED_INT_24_8_);
    CHECK(gles::map_depth_format(gles::D3DFMT_D32, &in, &fmt, &type));
    CHECK(gles::is_compressed(gles::D3DFMT_DXT1));
    uint32_t ci, cb;
    CHECK(gles::map_compressed_format(gles::D3DFMT_DXT5, &ci, &cb));
    CHECK_INT(cb, 16);
    CHECK_INT(ci, 0x83F3u);
    CHECK(gles::is_compressed(gles::D3DFMT_DXT5));
    CHECK(!gles::is_compressed(gles::D3DFMT_A8R8G8B8));
    CHECK(gles::needs_bgra_swizzle(gles::D3DFMT_A8R8G8B8));
    CHECK(strstr(gles::shader_version(), "300 es") != nullptr);
}

TEST(maps_vertex_declaration_types) {
    uint32_t glt; int comps; bool norm;
    CHECK(gles::map_decl_type(gles::DECLTYPE_FLOAT3, &glt, &comps, &norm));
    CHECK_INT(glt, 0x1406); CHECK_INT(comps, 3); CHECK(!norm);
    CHECK(gles::map_decl_type(gles::DECLTYPE_D3DCOLOR, &glt, &comps, &norm));
    CHECK_INT(comps, 4); CHECK(norm);
    CHECK(gles::map_decl_type(gles::DECLTYPE_USHORT2N, &glt, &comps, &norm));
    CHECK_INT(glt, 0x1403); CHECK(norm);
    CHECK(!gles::map_decl_type(99, &glt, &comps, &norm));
    CHECK_STR(gles::decl_usage_name(gles::DECLUSAGE_POSITION), "POSITION");
    CHECK_STR(gles::decl_usage_name(gles::DECLUSAGE_TEXCOORD), "TEXCOORD");
    CHECK_INT(gles::decl_attrib_location(gles::DECLUSAGE_POSITION, 0), 0);
    CHECK_INT(gles::decl_attrib_location(gles::DECLUSAGE_TEXCOORD, 0), 1);
    CHECK_INT(gles::decl_attrib_location(gles::DECLUSAGE_TEXCOORD, 1), 2);
    CHECK_INT(gles::decl_attrib_location(gles::DECLUSAGE_COLOR, 0), 9);
}

TEST(decodes_common_fvf_layouts) {
    gles::FvfDecl d[8];
    int n = gles::fvf_declare(0x002 | 0x040 | 0x100, d, 8);
    CHECK_INT(n, 3);
    CHECK_INT(d[0].offset, 0); CHECK_INT(d[0].type, gles::DECLTYPE_FLOAT3);
    CHECK_INT(d[1].offset, 12); CHECK_INT(d[1].type, gles::DECLTYPE_D3DCOLOR);
    CHECK_INT(d[2].offset, 16); CHECK_INT(d[2].type, gles::DECLTYPE_FLOAT2);
    CHECK_INT(d[2].usage_index, 0);
    CHECK_INT(gles::fvf_declare(0x004 | 0x200, d, 8), 3);
    CHECK_INT(d[0].type, gles::DECLTYPE_FLOAT4);
    CHECK_INT(d[2].usage_index, 1);
    CHECK_INT(gles::fvf_declare(0, d, 8), -1);
}

TEST(maps_extra_texture_formats_and_upload_sizes) {
    uint32_t internal, format, type;
    CHECK(gles::map_color_format(gles::D3DFMT_L8, &internal, &format, &type));
    CHECK(gles::map_color_format(gles::D3DFMT_A8L8, &internal, &format, &type));
    CHECK(gles::map_color_format(gles::D3DFMT_A1R5G5B5, &internal, &format, &type));
    CHECK(gles::map_color_format(gles::D3DFMT_A16B16G16R16F, &internal, &format, &type));
    CHECK(!gles::map_color_format(0xDEADBEEFu, &internal, &format, &type));
    size_t bytes = 0;
    CHECK(gles::texture_source_bytes(gles::D3DFMT_A8R8G8B8, 16, 8, &bytes));
    CHECK_INT(bytes, 16u * 8u * 4u);
    CHECK(gles::texture_source_bytes(gles::D3DFMT_L8, 16, 8, &bytes));
    CHECK_INT(bytes, 16u * 8u);
    CHECK(gles::texture_source_bytes(gles::D3DFMT_A32B32G32R32F, 4, 4, &bytes));
    CHECK_INT(bytes, 4u * 4u * 16u);
    CHECK(gles::texture_source_bytes(gles::D3DFMT_DXT1, 8, 8, &bytes));
    CHECK_INT(bytes, 32u);
    CHECK(gles::texture_source_bytes(gles::D3DFMT_DXT5, 8, 8, &bytes));
    CHECK_INT(bytes, 8u * 8u);
    CHECK(!gles::texture_source_bytes(0xDEADBEEFu, 8, 8, &bytes));
    CHECK(gles::map_color_format(gles::D3DFMT_A8B8G8R8, &internal, &format, &type));
    CHECK(!gles::needs_bgra_swizzle(gles::D3DFMT_A8B8G8R8));
    CHECK(gles::needs_bgra_swizzle(gles::D3DFMT_A8R8G8B8));
    CHECK(gles::map_color_format(gles::D3DFMT_G16R16, &internal, &format, &type));
    CHECK(gles::is_compressed(gles::D3DFMT_DXT2));
    CHECK(gles::is_compressed(gles::D3DFMT_DXT4));
    uint32_t glint = 0, blk = 0;
    CHECK(gles::map_compressed_format(gles::D3DFMT_DXT4, &glint, &blk));
    CHECK_INT(blk, 16u);
    CHECK(gles::texture_source_bytes(gles::D3DFMT_A8B8G8R8, 4, 4, &bytes));
    CHECK_INT(bytes, 4u * 4u * 4u);
}

int main() {
    RUN(maps_common_d3d9_color_formats);
    RUN(maps_depth_formats_and_compression);
    RUN(maps_vertex_declaration_types);
    RUN(decodes_common_fvf_layouts);
    RUN(maps_extra_texture_formats_and_upload_sizes);
    return th_report("gles_compat");
}
