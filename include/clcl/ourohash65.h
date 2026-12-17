#ifndef CXC_MOD_OUROHASH65_H
#define CXC_MOD_OUROHASH65_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OURO65_DEFAULT_SEED 0x12345678u

/*
 * Standalone 6502/65C02 OuroHash Engine (Locked to 11, 13, 5 Tap Set)
 * Part of Trinity-65.
 * Designed by Luis Espinoza (LaffinToo).
 *
 * Multiplier-free, zero-allocation pure ALU conveyor for 6502 architectures.
 * Bypasses all multi-lane scaling structures and contexts.
 */
uint16_t ouro65(const void *data, size_t len, uint32_t seed);
uint16_t ouro65_str(const char *str, uint32_t seed);

#ifdef __cplusplus
}
#endif

#endif /* CXC_MOD_OUROHASH65_H */
