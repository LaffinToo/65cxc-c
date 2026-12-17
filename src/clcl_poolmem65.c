/* ==============================================================================
 * mod_poolmem65.c — Bare-Metal 6502 Bump / Arena Allocator
 *
 * Part of Trinity-65.
 * Designed for 6502 / Apple II compilers and runtimes.
 * Provides contiguous 16-bit bump allocation with instant O(1) reset.
 * ============================================================================== */

#include <string.h>
#include "clcl/poolmem65.h"

void cx_pool65_init(CXPoolMem65 *pool, void *storage, uint16_t capacity) {
    if (!pool) return;
    pool->buffer = (uint8_t *)storage;
    pool->capacity = capacity;
    pool->used = 0;
    pool->entry_count = 0;
}

void cx_pool65_reset(CXPoolMem65 *pool) {
    if (!pool) return;
    pool->used = 0;
    pool->entry_count = 0;
}

uint16_t cx_pool65_add(CXPoolMem65 *pool, const void *data, uint16_t len) {
    if (!pool || !pool->buffer || !data || len == 0) return 0xFFFF;
    /* Word-align (2-byte boundary) for 16-bit bus */
    uint16_t aligned_used = (pool->used + 1u) & ~1u;
    if ((uint32_t)aligned_used + len > pool->capacity) {
        return 0xFFFF; /* Out of pool memory */
    }

    uint16_t offset = aligned_used;
    memcpy(pool->buffer + offset, data, len);
    pool->used = offset + len;
    pool->entry_count++;
    return offset;
}

uint16_t cx_pool65_add_str(CXPoolMem65 *pool, const char *str) {
    if (!str) return 0xFFFF;
    size_t slen = strlen(str) + 1; /* include null terminator */
    if (slen > 0xFFFF) return 0xFFFF;
    return cx_pool65_add(pool, str, (uint16_t)slen);
}

void* cx_pool65_get(const CXPoolMem65 *pool, uint16_t offset) {
    if (!pool || !pool->buffer || offset >= pool->used) return NULL;
    return (void *)(pool->buffer + offset);
}

const char* cx_pool65_get_str(const CXPoolMem65 *pool, uint16_t offset) {
    return (const char *)cx_pool65_get(pool, offset);
}
