// Per-line checkerboard reconstruction helpers, free of D3D so host tests can
// compile them. Even lines stay untouched; odd lines are rebuilt from the two
// neighbouring even lines (or the single neighbour at the bottom edge).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace checker {

inline bool is_odd_row(int y) { return (y & 1) != 0; }

inline void reconstruct_row(uint8_t *dst, const uint8_t *above, const uint8_t *below,
                            int width, int bpp, int pitch) {
    int bytes = width * bpp;
    for (int i = 0; i < bytes; i++)
        dst[i] = (uint8_t)(((int)above[i] + (int)below[i] + 1) >> 1);
    (void)pitch;
}

} // namespace checker
