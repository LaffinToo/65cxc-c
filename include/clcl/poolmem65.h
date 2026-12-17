#ifndef CXC_MOD_POOLMEM65_H
#define CXC_MOD_POOLMEM65_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * mod_poolmem65 — Bare-Metal 6502 Bump / Arena Allocator
 * Part of Trinity-65.
 *
 * Designed for 6502 / Apple II and constrained compiler frontends.
 * Zero dynamic heap calls, zero fragmentation, pure 16-bit offsets.
 */
typedef struct {
    uint8_t  *buffer;
    uint16_t  capacity;
    uint16_t  used;
    uint16_t  entry_count;
} CXPoolMem65;

void        cx_pool65_init(CXPoolMem65 *pool, void *storage, uint16_t capacity);
void        cx_pool65_reset(CXPoolMem65 *pool);
uint16_t    cx_pool65_add(CXPoolMem65 *pool, const void *data, uint16_t len);
uint16_t    cx_pool65_add_str(CXPoolMem65 *pool, const char *str);
void*       cx_pool65_get(const CXPoolMem65 *pool, uint16_t offset);
const char* cx_pool65_get_str(const CXPoolMem65 *pool, uint16_t offset);

#ifdef __cplusplus
}
#endif

#endif /* CXC_MOD_POOLMEM65_H */
