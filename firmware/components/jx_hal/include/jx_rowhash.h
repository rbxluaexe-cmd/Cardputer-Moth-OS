// Hash of one framebuffer row for display_push_changed() (no ESP-IDF dependency: the simulator uses the same code
// to check that pushing only the changed rows never leaves stale rows on the panel).
#pragma once
#include <stdint.h>

namespace jx::hal {

// FNV-1a on 32-bit words alone is not enough: a multiply only carries bits upwards, so a change in the top bit of
// two words cancelled out (the top bit of the hash was just their parity). Anti-aliased text that changed only
// slightly (a title fading, a sliding edge) then hashed the same and its rows were not sent: the panel kept the old
// pixels until the next full push. Rotating before each multiply brings the high bits back down into the mix.
inline uint32_t row_hash(const uint16_t *row, int w)
{
    const uint32_t *p = (const uint32_t *)row;  // the framebuffer is 4-byte aligned and w is even
    uint32_t h = 2166136261u;
    for (int i = 0; i < w / 2; i++) {
        h = (h << 13) | (h >> 19);
        h = (h ^ p[i]) * 0x9E3779B1u;
    }
    h ^= h >> 16;  // final mix (bijective: no new collisions, just spreads the bits)
    return h;
}

}  // namespace jx::hal
