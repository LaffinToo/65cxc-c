/* ==============================================================================
 * mod_ourohash65.c — Specialized Standalone OuroHash Engine for 6502 / Trinity-65
 *
 * Derived from mod_ourohash (OuroHash 2.5-Locked) by Luis Espinoza (LaffinToo).
 *
 * Multiplier-free, zero-allocation, pure ALU integer pipeline locked to
 * systolic taps (11, 13, 5) and cycled 0xA5 <-> 0x5A checkerboard finalizer.
 * Bypasses all multi-lane scaling and OuroCtx context allocation.
 * ============================================================================== */

#include <string.h>
#include "clcl/ourohash65.h"

uint16_t ouro65(const void *data, size_t len, uint32_t seed) {
    uint32_t s0 = seed ? seed : OURO65_DEFAULT_SEED;
    uint8_t *b = (uint8_t *)&s0;
    const uint8_t *p = (const uint8_t *)data;

    /* Countdown pointer load: lo=0x5678, hi=0x1234 */
    uint16_t lo = ((uint16_t)b[1] << 8) | b[0];
    uint16_t hi = ((uint16_t)b[3] << 8) | b[2];

    for (size_t i = 0; i < len; i++) {
        uint16_t in_lo = lo ^ (uint16_t)p[i];
        uint16_t sp_hi = hi >> 5;
        uint16_t nh_lo = ~( (in_lo << 11) | ((in_lo >> 5) ^ sp_hi) );
        lo = nh_lo ^ (nh_lo >> 5);

        uint16_t sp_lo = (lo >> 3) ^ ((uint16_t)(i & 31u) | 1u);
        uint16_t nh_hi = ~( (hi << 13) | ((hi >> 3) ^ sp_lo) );
        hi = nh_hi ^ (nh_hi >> 5);
    }

    /* Cycled finalizer */
    uint16_t in_lo = lo ^ (uint16_t)(len & 0xFFu) ^ 0xA5u;
    uint16_t sp_hi = hi >> 5;
    uint16_t nh_lo = ~( (in_lo << 11) | ((in_lo >> 5) ^ sp_hi) );
    lo = nh_lo ^ (nh_lo >> 5);

    uint16_t sp_lo = (lo >> 3) ^ ((uint16_t)((len >> 8) & 0xFFu) ^ 0x5Au);
    uint16_t nh_hi = ~( (hi << 13) | ((hi >> 3) ^ sp_lo) );
    hi = nh_hi ^ (nh_hi >> 5);

    uint32_t h = ((uint32_t)hi << 16) | lo;
    h ^= h >> 16;
    h ^= h << 13;
    h ^= h >> 7;
    return (uint16_t)(h ^ (h >> 16));
}

uint16_t ouro65_str(const char *str, uint32_t seed) {
    if (!str) return 0;
    return ouro65(str, strlen(str), seed);
}
