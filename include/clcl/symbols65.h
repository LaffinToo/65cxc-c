#ifndef CXC_MOD_SYMBOLS65_H
#define CXC_MOD_SYMBOLS65_H

#include <stdint.h>
#include <stdbool.h>
#include "ourohash65.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CX_SYM65_BUCKETS 32
#define CX_SYM65_MAX_ENTRIES 256

/*
 * mod_symbols65 — 6502 Hash-Indexed Symbol Table
 * Part of Trinity-65.
 *
 * Designed for 6502 / Apple II compilers and interpreters.
 * Uses OuroHash 65 (ouro65) for O(1) symbol lookups without string thrashing.
 */
typedef struct CXSym65Entry {
    uint16_t hash65;        /* OH-65 hash of symbol identifier */
    uint16_t name_offset;   /* Offset into poolmem string arena */
    uint16_t type;          /* Symbol type / storage class */
    uint16_t val;           /* Address, frame offset, or imm value */
    uint8_t  is_zp;         /* 1 if bound to Zero Page ($00..$FF) */
    uint8_t  zp_addr;       /* Zero Page address if is_zp is set */
    uint8_t  scope_depth;   /* 0 for global, 1+ for local */
    struct CXSym65Entry *next;
} CXSym65Entry;

typedef struct {
    CXSym65Entry entries[CX_SYM65_MAX_ENTRIES];
    CXSym65Entry *buckets[CX_SYM65_BUCKETS];
    uint16_t entry_count;
    uint8_t  current_scope;
} CXSymTable65;

void          cx_sym65_init(CXSymTable65 *st);
void          cx_sym65_reset(CXSymTable65 *st);
CXSym65Entry* cx_sym65_lookup(CXSymTable65 *st, uint16_t hash65, const char *name, const char *arena_base);
CXSym65Entry* cx_sym65_add(CXSymTable65 *st, uint16_t hash65, uint16_t name_offset);
void          cx_sym65_enter_scope(CXSymTable65 *st);
void          cx_sym65_exit_scope(CXSymTable65 *st);

#ifdef __cplusplus
}
#endif

#endif /* CXC_MOD_SYMBOLS65_H */
