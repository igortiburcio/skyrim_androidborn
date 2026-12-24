// D3D9 shader bytecode (vs_2_0/3_0, ps_2_0/3_0) to GLSL ES 3.00 translator.
// Supports the integer/float ALU ops, TEXLD and declarations needed by the
// GLES 3 backend subset; unsupported opcodes return false so the caller can
// keep the DXVK fallback.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace gles_shader {
bool translate(const uint32_t *tokens, size_t count, bool pixel, std::string *glsl);
}
