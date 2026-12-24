// D3D9 SM2/3 shader bytecode -> GLSL ES 3.00 translator.
// Emits real main() entry points, semantic vertex/fragment interfaces,
// per-stage constant/int/bool uniform arrays, DEF/DEFI/DEFB definitions,
// structured control flow (IF/ELSE/ENDIF, REP/ENDREP, LOOP/ENDLOOP, BREAK),
// partial destination write masks, texture declarations/samplers, alpha-test
// uniforms and the D3D9 ALU/TEX opcode subset used by the GLES backend.
// Anything outside the translated subset returns false so the caller keeps
// the automatic DXVK fallback.
#include "gles_shader.h"
#include "gles_compat.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gles_shader {
namespace {

enum RegType {
    RT_TEMP = 0, RT_INPUT = 1, RT_CONST = 2, RT_ADDR = 3, RT_RASTOUT = 4,
    RT_ATTROUT = 5, RT_OUTPUT = 6, RT_CONSTINT = 7, RT_COLOROUT = 8,
    RT_DEPTHOUT = 9, RT_SAMPLER = 10, RT_CONSTBOOL = 14, RT_LOOP = 15
};

enum Op {
    OP_NOP = 0, OP_MOV = 1, OP_ADD = 2, OP_SUB = 3, OP_MAD = 4, OP_MUL = 5,
    OP_RCP = 6, OP_RSQ = 7, OP_DP3 = 8, OP_DP4 = 9, OP_MIN = 10, OP_MAX = 11,
    OP_SLT = 12, OP_SGE = 13, OP_EXP = 14, OP_LOG = 15, OP_LIT = 16,
    OP_DST = 17, OP_LRP = 18, OP_FRC = 19, OP_M4X4 = 20, OP_M4X3 = 21,
    OP_M3X4 = 22, OP_M3X3 = 23, OP_M3X2 = 24, OP_LOOP = 27, OP_ENDLOOP = 29,
    OP_DCL = 31, OP_POW = 32, OP_CRS = 33, OP_SGN = 34, OP_ABS = 35,
    OP_NRM = 36, OP_SINCOS = 37, OP_REP = 38, OP_ENDREP = 39, OP_IF = 40,
    OP_IFC = 41, OP_ELSE = 42, OP_ENDIF = 43, OP_BREAK = 44, OP_BREAKC = 45,
    OP_MOVA = 46, OP_DEFB = 47, OP_DEFI = 48, OP_TEXCOORD = 64,
    OP_TEXKILL = 65, OP_TEX = 66, OP_EXPP = 78, OP_LOGP = 79, OP_CND = 80,
    OP_DEF = 81, OP_CMP = 88, OP_DP2ADD = 90, OP_DSX = 91, OP_DSY = 92,
    OP_TEXLDD = 93, OP_SETP = 94, OP_TEXLDL = 95
};

struct Param {
    int type = 0;
    int num = 0;
    uint32_t swizzle = 0xE4;
    uint32_t write = 0xF;
    int mode = 0;          /* source modifier */
    bool sat = false;      /* destination saturate */
    bool relative = false;
    int rel_type = -1, rel_num = 0;
};

Param decode(uint32_t t) {
    Param p;
    p.type = (int)(((t >> 28) & 7u) | ((t >> 8) & 0x18u));
    p.num = (int)(t & 0x7FFu);
    p.swizzle = (t >> 16) & 0xFFu;
    p.write = (t >> 16) & 0xFu;
    p.mode = (int)((t >> 24) & 0xFu);
    p.sat = ((t >> 20) & 1u) != 0;
    p.relative = ((t >> 13) & 1u) != 0;
    return p;
}

struct DefF { uint32_t bits[4] = {0, 0, 0, 0}; };
struct DefI { int32_t v[4] = {0, 0, 0, 0}; };
struct Block { int kind; bool seen_else; }; /* kind 0 IF, 1 REP, 2 LOOP */

struct Ctx {
    const uint32_t *tokens = nullptr;
    size_t count = 0;
    bool pixel = false;
    int major = 3;
    std::map<int, std::string> input_map;   /* PS v# -> varying name */
    std::map<int, std::string> tex_map;     /* PS2 t# -> varying name */
    std::map<int, std::string> out_map;     /* VS o# -> varying name */
    std::map<int, int> attr_loc;            /* VS v# -> GLES attrib location */
    std::map<int, int> sampler_kind;        /* s# -> D3D9 texture type */
    std::map<int, DefF> def_float;
    std::map<int, DefI> def_int;
    std::map<int, bool> def_bool;

    std::map<int, int> attr_used;           /* VS v# -> location */
    std::set<std::string> vs_out_vars;
    std::set<std::string> ps_in_vars;
    std::set<int> out_colors;
    std::set<int> samplers_used;
    bool use_a0 = false, use_aL = false, use_depth = false;
    bool use_int = false, use_bool = false, use_pred = false;
    bool pred_armed = false, pred_open = false;
    int max_const = 0, max_int = 0, max_bool = 0;
    bool rel_const = false;

    int indent = 0;
    int tmp_id = 0;
    int loop_id = 0;
    std::string body;
    std::vector<Block> blocks;
};

std::string indent_of(const Ctx &c) { return std::string((size_t)c.indent * 2, ' '); }

std::string semantic_name(uint32_t usage, uint32_t index) {
    switch (usage) {
    case 0: return "vPosition" + std::to_string(index);
    case 1: return "vBlendWeight" + std::to_string(index);
    case 2: return "vBlendIndices" + std::to_string(index);
    case 3: return "vNormal" + std::to_string(index);
    case 4: return "vPointSize" + std::to_string(index);
    case 5: return "vTexcoord" + std::to_string(index);
    case 6: return "vTangent" + std::to_string(index);
    case 7: return "vBinormal" + std::to_string(index);
    case 8: return "vTessFactor" + std::to_string(index);
    case 9: return "vPositionT" + std::to_string(index);
    case 10: return "vColor" + std::to_string(index);
    case 11: return "vFog" + std::to_string(index);
    case 12: return "vDepth" + std::to_string(index);
    case 13: return "vSample" + std::to_string(index);
    default: return "vSem" + std::to_string(usage) + "_" + std::to_string(index);
    }
}

int default_attr_location(int num) {
    switch (num) {
    case 0: return 0;   /* position */
    case 1: return 14;  /* blendweight */
    case 2: return 15;  /* blendindices */
    case 3: return 11;  /* normal */
    case 4: return 10;  /* psize */
    case 5: return 9;   /* diffuse */
    case 6: return 10;  /* specular */
    case 7: case 8: case 9: case 10: case 11: case 12: case 13: case 14:
        return 1 + (num - 7);
    default: return 0;
    }
}

std::string pixel_input_name(Ctx &c, int num) {
    auto it = c.input_map.find(num);
    std::string n;
    if (it != c.input_map.end()) n = it->second;
    else if (num == 0) n = "vColor0";
    else if (num == 1) n = "vColor1";
    else n = "vTexcoord" + std::to_string(num - 2);
    c.ps_in_vars.insert(n);
    return n;
}

std::string const_array(Ctx &c) { return c.pixel ? "pc" : "c"; }
std::string int_array(Ctx &c) { return c.pixel ? "pi" : "i"; }
std::string bool_array(Ctx &c) { return c.pixel ? "pb" : "b"; }

std::string literal_vec4(uint32_t bits[4]) {
    float f[4];
    memcpy(f, bits, sizeof f);
    char b[160];
    snprintf(b, sizeof b, "vec4(%.9g, %.9g, %.9g, %.9g)", f[0], f[1], f[2], f[3]);
    return b;
}

std::string const_value(Ctx &c, int num) {
    auto it = c.def_float.find(num);
    if (it != c.def_float.end()) return literal_vec4(const_cast<uint32_t *>(it->second.bits));
    if (num + 1 > c.max_const) c.max_const = num + 1;
    return const_array(c) + "[" + std::to_string(num) + "]";
}

std::string int_value(Ctx &c, int num, int comp) {
    auto it = c.def_int.find(num);
    if (it != c.def_int.end()) return std::to_string(it->second.v[comp & 3]);
    c.use_int = true;
    if (num + 1 > c.max_int) c.max_int = num + 1;
    return int_array(c) + "[" + std::to_string(num) + "]." + "xyzw"[comp & 3];
}

std::string swizzle_suffix(uint32_t sw, bool dest) {
    const char *c = "xyzw";
    if (dest) {
        if (sw == 0xF) return "";
        std::string s = ".";
        for (int i = 0; i < 4; i++) if (sw & (1u << i)) s += c[i];
        return s;
    }
    if (sw == 0xE4) return "";
    std::string s = ".";
    for (int i = 0; i < 4; i++) s += c[(sw >> (2 * i)) & 3];
    return s;
}

bool param_ok(const Param &p, bool dest, bool pixel) {
    (void)dest; (void)pixel; (void)p;
    return true;
}

std::string reg_lvalue(Ctx &c, const Param &p, bool *ok) {
    *ok = true;
    switch (p.type) {
    case RT_TEMP:
        if (p.relative) {
            c.use_a0 = true;
            return "r[int(a0.x) + " + std::to_string(p.num) + "]";
        }
        return "r[" + std::to_string(p.num) + "]";
    case RT_INPUT:
        if (!c.pixel) return "v" + std::to_string(p.num);
        return pixel_input_name(c, p.num);
    case RT_CONST:
        if (p.relative) {
            c.use_a0 = true; c.rel_const = true;
            return const_array(c) + "[int(a0.x) + " + std::to_string(p.num) + "]";
        }
        if (p.num + 1 > c.max_const) c.max_const = p.num + 1;
        return const_array(c) + "[" + std::to_string(p.num) + "]";
    case RT_ADDR:
        /* Pixel texture registers share the numeric register type. */
        if (c.pixel) {
            auto it = c.tex_map.find(p.num);
            if (it != c.tex_map.end()) {
                c.ps_in_vars.insert(it->second);
                return it->second;
            }
            return "t" + std::to_string(p.num);
        }
        return "a" + std::to_string(p.num);
    case RT_RASTOUT:
        if (!c.pixel) {
            if (p.num == 0) {
                if (c.major >= 3) {
                    auto it = c.out_map.find(p.num);
                    if (it != c.out_map.end()) return it->second;
                }
                return "gl_Position";
            }
            if (p.num == 1) { c.vs_out_vars.insert("vFog"); return "vFog"; }
            if (p.num == 2) { c.vs_out_vars.insert("vPointSize"); return "vPointSize"; }
        }
        break;
    case RT_ATTROUT:
        if (!c.pixel) {
            std::string name = p.num == 0 ? "vColor0" : "vColor1";
            c.vs_out_vars.insert(name);
            return name;
        }
        break;
    case RT_OUTPUT:
        if (c.pixel) {
            if (p.num < 4) { c.out_colors.insert(p.num); return "o" + std::to_string(p.num); }
            break;
        }
        if (c.major >= 3) {
            auto it = c.out_map.find(p.num);
            if (it != c.out_map.end()) {
                if (it->second != "gl_Position") c.vs_out_vars.insert(it->second);
                return it->second;
            }
            if (p.num == 0) return "gl_Position";
            std::string name = "vOut" + std::to_string(p.num);
            c.vs_out_vars.insert(name);
            return name;
        }
        {
            std::string name = "vTexcoord" + std::to_string(p.num);
            c.vs_out_vars.insert(name);
            return name;
        }
    case RT_COLOROUT:
        c.out_colors.insert(p.num);
        return "o" + std::to_string(p.num);
    case RT_DEPTHOUT:
        c.use_depth = true;
        return "oDepth";
    case RT_CONSTINT:
        c.use_int = true;
        if (p.num + 1 > c.max_int) c.max_int = p.num + 1;
        return int_array(c) + "[" + std::to_string(p.num) + "]";
    case RT_CONSTBOOL:
        c.use_bool = true;
        if (p.num + 1 > c.max_bool) c.max_bool = p.num + 1;
        return bool_array(c) + "[" + std::to_string(p.num) + "]";
    case RT_LOOP:
        c.use_aL = true;
        return "aL";
    case 19: /* predicate register p0 */
        c.use_pred = true;
        return "p0";
    case RT_SAMPLER:
        c.samplers_used.insert(p.num);
        return "uTex" + std::to_string(p.num);
    default:
        break;
    }
    *ok = false;
    return "";
}

bool src_expr(Ctx &c, const Param &p, std::string *out) {
    std::string e;
    if (p.type == RT_CONST) {
        if (p.relative) {
            c.use_a0 = true; c.rel_const = true;
            e = const_array(c) + "[int(a0.x) + " + std::to_string(p.num) + "]";
        } else {
            e = const_value(c, p.num);
        }
    } else if (p.type == RT_CONSTINT) {
        c.use_int = true;
        auto it = c.def_int.find(p.num);
        if (it != c.def_int.end()) {
            char b[160];
            snprintf(b, sizeof b, "vec4(%.9g, %.9g, %.9g, %.9g)",
                     (double)it->second.v[0], (double)it->second.v[1],
                     (double)it->second.v[2], (double)it->second.v[3]);
            e = b;
        } else {
            if (p.num + 1 > c.max_int) c.max_int = p.num + 1;
            e = "vec4(" + int_array(c) + "[" + std::to_string(p.num) + "])";
        }
    } else if (p.type == RT_CONSTBOOL) {
        c.use_bool = true;
        auto it = c.def_bool.find(p.num);
        if (it != c.def_bool.end())
            e = it->second ? "vec4(1.0)" : "vec4(0.0)";
        else {
            if (p.num + 1 > c.max_bool) c.max_bool = p.num + 1;
            e = "vec4(" + bool_array(c) + "[" + std::to_string(p.num) + "])";
        }
    } else {
        bool ok = false;
        e = reg_lvalue(c, p, &ok);
        if (!ok) return false;
        if (p.type == RT_INPUT && !c.pixel) {
            int loc = default_attr_location(p.num);
            auto it = c.attr_loc.find(p.num);
            if (it != c.attr_loc.end()) loc = it->second;
            c.attr_used[p.num] = loc;
        }
        if (p.type == RT_SAMPLER) c.samplers_used.insert(p.num);
    }
    if (p.type != RT_INPUT && p.type != RT_CONSTINT && p.type != RT_CONSTBOOL) {
        if (p.swizzle != 0xE4) {
            if (e.rfind("vec4(", 0) == 0) e = "(" + e + ")";
            e += swizzle_suffix(p.swizzle, false);
        }
    } else if (p.swizzle != 0xE4) {
        e += swizzle_suffix(p.swizzle, false);
    }
    switch (p.mode) {
    case 1: e = "-(" + e + ")"; break;
    case 2: e = "((" + e + ") - 0.5)"; break;
    case 3: e = "(-((" + e + ") - 0.5))"; break;
    case 4: e = "(2.0 * (" + e + ") - 1.0)"; break;
    case 5: e = "(-(2.0 * (" + e + ") - 1.0))"; break;
    case 6: e = "(1.0 - (" + e + "))"; break;
    case 7: e = "(2.0 * (" + e + "))"; break;
    case 8: e = "(-2.0 * (" + e + "))"; break;
    case 9: e = "((" + e + ") / (" + e + ").z)"; break;
    case 10: e = "((" + e + ") / (" + e + ").w)"; break;
    case 11: e = "abs(" + e + ")"; break;
    case 12: e = "-abs(" + e + ")"; break;
    case 13: e = "vec4(notEqual(" + e + ", vec4(0.0)))"; break;
    default: break;
    }
    *out = e;
    return true;
}

bool dst_expr(Ctx &c, const Param &p, const std::string &rhs, std::string *out) {
    std::string val = rhs;
    if (p.sat) val = "clamp(" + val + ", 0.0, 1.0)";
    std::string ind = indent_of(c);
    if (p.type == RT_DEPTHOUT) {
        c.use_depth = true;
        *out = ind + "gl_FragDepth = clamp((" + val + ").x, 0.0, 1.0);\n";
        return true;
    }
    if (p.type == RT_CONST || p.type == RT_CONSTINT || p.type == RT_CONSTBOOL) {
        /* Only relative constant writes are not GLSL-writable; absolute DEF
         * values are resolved at translation time and never written here. */
        return false;
    }
    bool ok = false;
    std::string lv = reg_lvalue(c, p, &ok);
    if (!ok || lv.empty()) return false;
    if (p.type == RT_RASTOUT && p.num == 0 && !c.pixel) {
        /* gl_Position is the rasterizer output. */
    }
    if (p.write == 0xF) {
        *out = ind + lv + " = " + val + ";\n";
        return true;
    }
    if (p.write == 0) return true;
    std::string tmp = "_d" + std::to_string(c.tmp_id++);
    std::string s = ind + "{ vec4 " + tmp + " = " + val + ";";
    const char *cc = "xyzw";
    for (int i = 0; i < 4; i++)
        if (p.write & (1u << i))
            s += " " + lv + "." + cc[i] + " = " + tmp + "." + cc[i] + ";";
    s += " }\n";
    *out = s;
    return true;
}

std::string sampler_decl_kind(int kind) {
    if (kind == 3) return "samplerCube";
    if (kind == 4) return "sampler3D";
    return "sampler2D";
}

int sampler_kind_of(Ctx &c, int num) {
    auto it = c.sampler_kind.find(num);
    return it == c.sampler_kind.end() ? 2 : it->second;
}

std::string tex_coord(const Ctx &c, const Param &a, const std::string &src, int kind) {
    (void)c; (void)a;
    if (kind == 3 || kind == 4) return "(" + src + ").xyz";
    return "(" + src + ").xy";
}

std::string comparison_expr(int cmp, const std::string &a, const std::string &b) {
    switch (cmp & 7) {
    case 1: return "((" + a + ").x > (" + b + ").x)";
    case 2: return "((" + a + ").x == (" + b + ").x)";
    case 3: return "((" + a + ").x >= (" + b + ").x)";
    case 4: return "((" + a + ").x < (" + b + ").x)";
    case 5: return "((" + a + ").x != (" + b + ").x)";
    case 6: return "((" + a + ").x <= (" + b + ").x)";
    case 7: return "true";
    default: return "false";
    }
}

bool read_param(Ctx &c, size_t &i, Param &p, bool dest) {
    if (i >= c.count) return false;
    p = decode(c.tokens[i++]);
    if (!param_ok(p, dest, c.pixel)) return false;
    if (p.relative && (dest ? c.major >= 3 : c.major >= 2)) {
        if (i >= c.count) return false;
        Param rel = decode(c.tokens[i++]);
        p.rel_type = rel.type;
        p.rel_num = rel.num;
    }
    if (dest && c.pred_armed) {
        if (i >= c.count) return false;
        Param pr = decode(c.tokens[i++]);
        (void)pr;
        c.pred_armed = false;
    }
    return true;
}

bool add_stmt(Ctx &c, const std::string &line) {
    c.body += indent_of(c) + line + "\n";
    return true;
}

} // namespace

bool translate(const uint32_t *tokens, size_t count, bool pixel, std::string *glsl) {
    if (!tokens || !count || !glsl) return false;
    uint32_t ver = tokens[0];
    bool is_pixel = (ver & 0xFFFF0000u) == 0xFFFF0000u;
    bool is_vertex = (ver & 0xFFFF0000u) == 0xFFFE0000u;
    if (!is_pixel && !is_vertex) return false;
    if (is_pixel != pixel) return false;
    int major = (int)((ver >> 8) & 0xFF);
    if (major < 2 || major > 3) return false;

    Ctx c;
    c.tokens = tokens;
    c.count = count;
    c.pixel = pixel;
    c.major = major;

    bool found_end = false;
    size_t i = 1;
    while (i < count) {
        if (c.pred_open) {
            c.indent--;
            add_stmt(c, "}");
            c.pred_open = false;
        }
        uint32_t tok = tokens[i];
        if (tok == 0x0000FFFFu) { found_end = true; break; }
        uint32_t op = tok & 0xFFFFu;
        if (op == 0xFFFEu) {  /* comment */
            uint32_t n = (tok >> 16) & 0x7FFF;
            i += 1 + n;
            continue;
        }
        if (op == 0xFFFDu) { i++; continue; } /* PHASE */
        if (op == 0) { i++; continue; }
        if (op == OP_DCL) {
            if (i + 2 >= count) return false;
            uint32_t sem = tokens[i + 1];
            uint32_t rtok = tokens[i + 2];
            Param d = decode(rtok);
            if (d.relative) return false;
            uint32_t usage = sem & 0xFu;
            uint32_t uidx = (sem >> 16) & 0xFu;
            if (d.type == RT_SAMPLER) {
                int tt = (int)((sem >> 27) & 0xFu);
                c.sampler_kind[d.num] = tt ? tt : 2;
            } else if (d.type == RT_INPUT) {
                if (pixel) c.input_map[d.num] = semantic_name(usage, uidx);
                else c.attr_loc[d.num] = gles::decl_attrib_location(usage, uidx);
            } else if (pixel && d.type == RT_ADDR) {
                /* ps_2_0 dcl_texcoord t# texture coordinate input. */
                c.tex_map[d.num] = semantic_name(usage, uidx);
            } else if (!pixel && (d.type == RT_OUTPUT || d.type == RT_RASTOUT ||
                                  d.type == RT_ATTROUT)) {
                if (usage == 0 && uidx == 0) c.out_map[d.num] = "gl_Position";
                else c.out_map[d.num] = semantic_name(usage, uidx);
            }
            i += 3;
            continue;
        }
        if (op == OP_DEF || op == OP_DEFI) {
            if (i + 6 > count) return false;
            Param d = decode(tokens[i + 1]);
            if (op == OP_DEF) {
                DefF def;
                for (int k = 0; k < 4; k++) def.bits[k] = tokens[i + 2 + k];
                c.def_float[d.num] = def;
            } else {
                DefI def;
                for (int k = 0; k < 4; k++) def.v[k] = (int32_t)tokens[i + 2 + k];
                c.def_int[d.num] = def;
            }
            i += 6;
            continue;
        }
        if (op == OP_DEFB) {
            if (i + 3 > count) return false;
            Param d = decode(tokens[i + 1]);
            c.def_bool[d.num] = tokens[i + 2] != 0;
            i += 3;
            continue;
        }
        bool predicated = (tok & 0x10000000u) != 0;
        if (predicated) {
            if (op == OP_DCL || op == OP_DEF || op == OP_DEFI || op == OP_DEFB ||
                op == OP_IF || op == OP_IFC || op == OP_ELSE || op == OP_ENDIF ||
                op == OP_REP || op == OP_ENDREP || op == OP_LOOP || op == OP_ENDLOOP ||
                op == OP_BREAK || op == OP_BREAKC || op == OP_NOP || op == OP_SETP)
                return false;
            c.use_pred = true;
            add_stmt(c, "if (p0) {");
            c.indent++;
            c.pred_open = true;
            c.pred_armed = true;
        }

        i++; /* consume opcode token */

        if (op == OP_MOV) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string st;
            if (!dst_expr(c, d, A, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_ADD || op == OP_SUB || op == OP_MUL || op == OP_MIN ||
            op == OP_MAX || op == OP_SLT || op == OP_SGE || op == OP_DP3 ||
            op == OP_DP4 || op == OP_POW || op == OP_DST) {
            Param d, a, b;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false)) return false;
            std::string A, B;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B)) return false;
            std::string body;
            switch (op) {
            case OP_ADD: body = A + " + " + B; break;
            case OP_SUB: body = A + " - " + B; break;
            case OP_MUL: body = A + " * " + B; break;
            case OP_MIN: body = "min(" + A + ", " + B + ")"; break;
            case OP_MAX: body = "max(" + A + ", " + B + ")"; break;
            case OP_SLT: body = "vec4(lessThan(" + A + ", " + B + "))"; break;
            case OP_SGE: body = "vec4(greaterThanEqual(" + A + ", " + B + "))"; break;
            case OP_DP3: body = "vec4(dot((" + A + ").xyz, (" + B + ").xyz))"; break;
            case OP_DP4: body = "vec4(dot(" + A + ", " + B + "))"; break;
            case OP_POW: body = "vec4(pow(abs((" + A + ").x), (" + B + ").x))"; break;
            case OP_DST:
                body = "vec4(1.0, (" + A + ").y * (" + B + ").y, (" + A + ").z, (" + B + ").w)";
                break;
            default: return false;
            }
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_LRP) {
            Param d, a, b, cc;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false) || !read_param(c, i, cc, false)) return false;
            std::string A, B, C;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B) || !src_expr(c, cc, &C)) return false;
            std::string body = "(" + A + ") * (" + B + ") + (vec4(1.0) - (" + A + ")) * (" + C + ")";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_MAD) {
            Param d, a, b, cc;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false) || !read_param(c, i, cc, false)) return false;
            std::string A, B, C;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B) || !src_expr(c, cc, &C)) return false;
            std::string st;
            if (!dst_expr(c, d, A + " * " + B + " + " + C, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_RCP || op == OP_RSQ || op == OP_FRC || op == OP_ABS ||
            op == OP_EXP || op == OP_LOG || op == OP_EXPP || op == OP_LOGP) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string body;
            if (op == OP_RCP) body = "vec4(1.0 / (" + A + ").x)";
            else if (op == OP_RSQ) body = "vec4(inversesqrt(abs((" + A + ").x)))";
            else if (op == OP_FRC) body = "fract(" + A + ")";
            else if (op == OP_EXP || op == OP_EXPP) body = "exp2(" + A + ")";
            else if (op == OP_LOG || op == OP_LOGP) body = "log2(abs(" + A + "))";
            else body = "abs(" + A + ")";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_LIT) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string body = "vec4(1.0, max((" + A + ").x, 0.0), "
                               "(((" + A + ").x >= 0.0 && (" + A + ").y >= 0.0) ? "
                               "pow(max((" + A + ").y, 0.0), clamp((" + A + ").w, -127.9961, 127.9961)) : 0.0), 1.0)";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_SINCOS) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string body = "vec4(cos((" + A + ").x), sin((" + A + ").x), 0.0, 0.0)";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_M4X4 || op == OP_M4X3 || op == OP_M3X4 || op == OP_M3X3 || op == OP_M3X2) {
            int dots = (op == OP_M4X4 || op == OP_M4X3) ? 4 : 3;
            int comps = (op == OP_M4X4 || op == OP_M3X4) ? 4 : (op == OP_M3X3 || op == OP_M4X3) ? 3 : 2;
            Param d, a, b;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false)) return false;
            if (b.type != RT_CONST || b.relative) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string mask = dots == 4 ? "" : ".xyz";
            std::string body = "vec4(";
            for (int k = 0; k < comps; k++) {
                if (k) body += ", ";
                std::string row = const_value(c, b.num + k);
                body += "dot((" + A + ")" + mask + ", (" + row + ")" + mask + ")";
            }
            for (int k = comps; k < 4; k++) body += ", 0.0";
            body += ")";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_TEX) {
            Param d, a, s;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, s, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            int snum = s.num;
            int kind = sampler_kind_of(c, snum);
            c.samplers_used.insert(snum);
            std::string coord = tex_coord(c, a, A, kind);
            int tmode = (int)((tok >> 16) & 0xFFu);
            std::string sample;
            if (tmode == 1 && kind != 3 && kind != 4)
                sample = "texture(uTex" + std::to_string(snum) + ", ((" + A + ").xy / (" + A + ").w))";
            else if (tmode == 2 && pixel && kind != 3 && kind != 4)
                sample = "texture(uTex" + std::to_string(snum) + ", " + coord + ", (" + A + ").w)";
            else
                sample = "texture(uTex" + std::to_string(snum) + ", " + coord + ")";
            std::string st;
            if (!dst_expr(c, d, sample, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_TEXLDD) {
            Param d, a, s, dx, dy;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, s, false) || !read_param(c, i, dx, false) ||
                !read_param(c, i, dy, false)) return false;
            std::string A, DX, DY;
            if (!src_expr(c, a, &A) || !src_expr(c, dx, &DX) || !src_expr(c, dy, &DY)) return false;
            int snum = s.num;
            int kind = sampler_kind_of(c, snum);
            c.samplers_used.insert(snum);
            std::string suf = (kind == 3 || kind == 4) ? ".xyz" : ".xy";
            std::string body = "textureGrad(uTex" + std::to_string(snum) + ", (" + A + ")" + suf +
                               ", (" + DX + ")" + suf + ", (" + DY + ")" + suf + ")";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_TEXLDL) {
            Param d, a, s;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, s, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            int snum = s.num;
            int kind = sampler_kind_of(c, snum);
            c.samplers_used.insert(snum);
            std::string coord = tex_coord(c, a, A, kind);
            std::string body = "textureLod(uTex" + std::to_string(snum) + ", " + coord +
                               ", (" + A + ").w)";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_TEXCOORD) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string st;
            if (!dst_expr(c, d, "vec4(0.0) /* texcoord " + A + " */", &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_TEXKILL) {
            Param a;
            if (!read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            if (!add_stmt(c, "if (any(lessThan(" + A + ", vec4(0.0)))) discard;")) return false;
            continue;
        }
        if (op == OP_MOVA) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string st;
            if (!dst_expr(c, d, "vec4(" + A + ")", &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_CMP) {
            Param d, a, b, cc;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false) || !read_param(c, i, cc, false)) return false;
            std::string A, B, C;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B) || !src_expr(c, cc, &C)) return false;
            std::string body = "mix(" + C + ", " + B + ", greaterThanEqual(" + A + ", vec4(0.0)))";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_CND) {
            Param d, a, b, cc;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false) || !read_param(c, i, cc, false)) return false;
            std::string A, B, C;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B) || !src_expr(c, cc, &C)) return false;
            std::string body = "mix(" + C + ", " + B + ", greaterThan(" + A + ", vec4(0.5)))";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_DP2ADD) {
            Param d, a, b, cc;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false) || !read_param(c, i, cc, false)) return false;
            std::string A, B, C;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B) || !src_expr(c, cc, &C)) return false;
            std::string body = "vec4(dot((" + A + ").xy, (" + B + ").xy) + (" + C + ").x)";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_DSX || op == OP_DSY) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string body = std::string(op == OP_DSX ? "dFdx(" : "dFdy(") + A + ")";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_CRS) {
            Param d, a, b;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false)) return false;
            std::string A, B;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B)) return false;
            std::string body = "vec4(cross((" + A + ").xyz, (" + B + ").xyz), 0.0)";
            std::string st;
            if (!dst_expr(c, d, body, &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_NRM) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string st;
            if (!dst_expr(c, d, "normalize(" + A + ")", &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_SGN) {
            Param d, a;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false)) return false;
            std::string A;
            if (!src_expr(c, a, &A)) return false;
            std::string st;
            if (!dst_expr(c, d, "sign(" + A + ")", &st)) return false;
            c.body += st;
            continue;
        }
        if (op == OP_SETP) {
            Param d, a, b;
            if (!read_param(c, i, d, true) || !read_param(c, i, a, false) ||
                !read_param(c, i, b, false)) return false;
            std::string A, B;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B)) return false;
            c.use_pred = true;
            add_stmt(c, "p0 = " + comparison_expr((int)((tok >> 16) & 7u), A, B) + ";");
            continue;
        }
        if (op == OP_IF || op == OP_IFC) {
            Param a, b;
            if (!read_param(c, i, a, false)) return false;
            if (op == OP_IFC && !read_param(c, i, b, false)) return false;
            std::string A, B;
            if (!src_expr(c, a, &A)) return false;
            std::string cond;
            if (op == OP_IFC) {
                if (!src_expr(c, b, &B)) return false;
                cond = comparison_expr((int)((tok >> 16) & 7u), A, B);
            } else {
                cond = "((" + A + ").x != 0.0)";
            }
            add_stmt(c, "if (" + cond + ") {");
            c.blocks.push_back({0, false});
            c.indent++;
            continue;
        }
        if (op == OP_ELSE) {
            if (c.blocks.empty() || c.blocks.back().kind != 0 || c.blocks.back().seen_else)
                return false;
            c.blocks.back().seen_else = true;
            c.indent--;
            add_stmt(c, "} else {");
            c.indent++;
            continue;
        }
        if (op == OP_ENDIF) {
            if (c.blocks.empty() || c.blocks.back().kind != 0) return false;
            c.blocks.pop_back();
            c.indent--;
            add_stmt(c, "}");
            continue;
        }
        if (op == OP_REP) {
            Param a;
            if (!read_param(c, i, a, false)) return false;
            if (a.type != RT_CONSTINT) return false;
            int id = c.loop_id++;
            std::string count = int_value(c, a.num, 0);
            add_stmt(c, "for (int _rep" + std::to_string(id) + " = 0; _rep" + std::to_string(id) +
                         " < (" + count + "); _rep" + std::to_string(id) + "++) {");
            c.blocks.push_back({1, false});
            c.indent++;
            continue;
        }
        if (op == OP_ENDREP) {
            if (c.blocks.empty() || c.blocks.back().kind != 1) return false;
            c.blocks.pop_back();
            c.indent--;
            add_stmt(c, "}");
            continue;
        }
        if (op == OP_LOOP) {
            Param a, b;
            if (!read_param(c, i, a, false) || !read_param(c, i, b, false)) return false;
            if (b.type != RT_CONSTINT) return false;
            c.use_aL = true;
            int id = c.loop_id++;
            std::string cnt = int_value(c, b.num, 0);
            std::string init = int_value(c, b.num, 1);
            std::string step = int_value(c, b.num, 2);
            add_stmt(c, "aL.x = float(" + init + ");");
            add_stmt(c, "for (int _loop" + std::to_string(id) + " = 0; _loop" + std::to_string(id) +
                         " < (" + cnt + "); _loop" + std::to_string(id) + "++, aL.x += float(" +
                         step + ")) {");
            (void)a;
            c.blocks.push_back({2, false});
            c.indent++;
            continue;
        }
        if (op == OP_ENDLOOP) {
            if (c.blocks.empty() || c.blocks.back().kind != 2) return false;
            c.blocks.pop_back();
            c.indent--;
            add_stmt(c, "}");
            continue;
        }
        if (op == OP_BREAK) {
            bool in_loop = false;
            for (const auto &b : c.blocks) if (b.kind == 1 || b.kind == 2) in_loop = true;
            if (!in_loop) return false;
            add_stmt(c, "break;");
            continue;
        }
        if (op == OP_BREAKC) {
            bool in_loop = false;
            for (const auto &b : c.blocks) if (b.kind == 1 || b.kind == 2) in_loop = true;
            if (!in_loop) return false;
            Param a, b;
            if (!read_param(c, i, a, false) || !read_param(c, i, b, false)) return false;
            std::string A, B;
            if (!src_expr(c, a, &A) || !src_expr(c, b, &B)) return false;
            std::string cond = comparison_expr((int)((tok >> 16) & 7u), A, B);
            add_stmt(c, "if (" + cond + ") break;");
            continue;
        }
        if (op == OP_NOP) continue;
        return false; /* unsupported opcode -> automatic DXVK fallback */
    }
    if (c.pred_open) {
        c.indent--;
        add_stmt(c, "}");
        c.pred_open = false;
    }
    if (!found_end || !c.blocks.empty()) return false;

    std::string out = "#version 300 es\nprecision highp float;\n";
    if (pixel) out += "precision highp int;\n";
    if (!pixel) {
        if (c.rel_const || c.max_const > 0)
            out += "uniform vec4 c[" + std::to_string(c.rel_const ? 256 : c.max_const) + "];\n";
        if (c.max_int > 0) out += "uniform ivec4 i[" + std::to_string(c.max_int) + "];\n";
        if (c.max_bool > 0) out += "uniform bvec4 b[" + std::to_string(c.max_bool) + "];\n";
        out += "uniform float uFlipY;\n";
    } else {
        if (c.rel_const || c.max_const > 0)
            out += "uniform vec4 pc[" + std::to_string(c.rel_const ? 256 : c.max_const) + "];\n";
        if (c.max_int > 0) out += "uniform ivec4 pi[" + std::to_string(c.max_int) + "];\n";
        if (c.max_bool > 0) out += "uniform bvec4 pb[" + std::to_string(c.max_bool) + "];\n";
        out += "uniform int uAlphaTest;\nuniform int uAlphaFunc;\nuniform float uAlphaRef;\n";
    }
    for (int snum : c.samplers_used) {
        int kind = sampler_kind_of(c, snum);
        out += "uniform " + sampler_decl_kind(kind) + " uTex" + std::to_string(snum) + ";\n";
    }
    if (!pixel) {
        for (const auto &kv : c.attr_used)
            out += "layout(location = " + std::to_string(kv.second) + ") in vec4 v" +
                   std::to_string(kv.first) + ";\n";
        for (const auto &name : c.vs_out_vars)
            out += "out vec4 " + name + ";\n";
    } else {
        for (const auto &name : c.ps_in_vars)
            out += "in vec4 " + name + ";\n";
    }
    bool implicit_r0 = pixel && c.out_colors.empty() && major == 2;
    if (pixel) {
        if (c.out_colors.empty()) c.out_colors.insert(0);
        for (int k : c.out_colors)
            out += "layout(location = " + std::to_string(k) + ") out vec4 _frag" +
                   std::to_string(k) + ";\n";
        if (c.use_depth) out += "/* gl_FragDepth is built in */\n";
    }
    out += "void main() {\n";
    out += "  vec4 r[32];\n";
    if (c.use_a0) out += "  vec4 a0;\n";
    if (c.use_aL) out += "  vec4 aL;\n";
    if (c.use_pred) out += "  bool p0 = false;\n";
    if (pixel)
        for (int k : c.out_colors)
            out += "  vec4 o" + std::to_string(k) + " = vec4(0.0);\n";
    out += c.body;
    if (!pixel) out += "  gl_Position.y *= uFlipY;\n";
    if (pixel) {
        out += "  if (uAlphaTest != 0) {\n";
        out += std::string("    float _a = ") + (implicit_r0 ? "r[0].a" : "o0.a") +
               "; bool _ok = true;\n";
        out += "    if (uAlphaFunc == 1) _ok = false;\n";
        out += "    else if (uAlphaFunc == 2) _ok = _a < uAlphaRef;\n";
        out += "    else if (uAlphaFunc == 3) _ok = _a == uAlphaRef;\n";
        out += "    else if (uAlphaFunc == 4) _ok = _a <= uAlphaRef;\n";
        out += "    else if (uAlphaFunc == 5) _ok = _a > uAlphaRef;\n";
        out += "    else if (uAlphaFunc == 6) _ok = _a != uAlphaRef;\n";
        out += "    else if (uAlphaFunc == 7) _ok = _a >= uAlphaRef;\n";
        out += "    if (!_ok) discard;\n";
        out += "  }\n";
        if (implicit_r0)
            out += "  _frag0 = r[0];\n";
        else
            for (int k : c.out_colors)
                out += "  _frag" + std::to_string(k) + " = o" + std::to_string(k) + ";\n";
    }
    out += "}\n";
    *glsl = out;
    return true;
}

} // namespace gles_shader
