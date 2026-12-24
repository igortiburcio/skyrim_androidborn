// Tiny PE header classifier for SKSE plugin discovery, free of OS headers so
// tests/native can compile it on the host.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum {
    SKSE_PE_UNKNOWN = 0,
    SKSE_PE_X86_32 = 1,
    SKSE_PE_X86_64 = 2,
};

inline uint16_t skse_le16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

inline uint32_t skse_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

// 1 = 32-bit x86 DLL, 2 = 64-bit x64 DLL, 0 = not a PE image.
inline int skse_pe_machine(const uint8_t *buf, size_t n) {
    if (!buf || n < 0x40) return SKSE_PE_UNKNOWN;
    if (buf[0] != 'M' || buf[1] != 'Z') return SKSE_PE_UNKNOWN;
    uint32_t pe = skse_le32(buf + 0x3C);
    if (pe > n || (size_t)pe + 24 > n) return SKSE_PE_UNKNOWN;
    if (buf[pe] != 'P' || buf[pe + 1] != 'E' || buf[pe + 2] || buf[pe + 3])
        return SKSE_PE_UNKNOWN;
    uint16_t machine = skse_le16(buf + pe + 4);
    if (machine == 0x014C) return SKSE_PE_X86_32;
    if (machine == 0x8664) return SKSE_PE_X86_64;
    return SKSE_PE_UNKNOWN;
}
