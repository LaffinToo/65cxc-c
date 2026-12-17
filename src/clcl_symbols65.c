/* ==============================================================================
 * mod_symbols65.c — 6502 Hash-Indexed Symbol Table
 *
 * Part of Trinity-65.
 * Designed for 6502 / Apple II compilers and interpreters.
 * Uses OuroHash 65 (ouro65) for O(1) hash bucket dispatch and zero dynamic heap.
 * ============================================================================== */

#include <string.h>
#include "clcl/symbols65.h"

void cx_sym65_init(CXSymTable65 *st) {
    if (!st) return;
    st->entry_count = 0;
    st->current_scope = 0;
    for (int i = 0; i < CX_SYM65_BUCKETS; i++) {
        st->buckets[i] = NULL;
    }
}

void cx_sym65_reset(CXSymTable65 *st) {
    cx_sym65_init(st);
}

CXSym65Entry* cx_sym65_lookup(CXSymTable65 *st, uint16_t hash65, const char *name, const char *arena_base) {
    if (!st || !name) return NULL;
    unsigned b = hash65 % CX_SYM65_BUCKETS;
    CXSym65Entry *curr = st->buckets[b];

    while (curr) {
        if (curr->hash65 == hash65) {
            /* If arena provided, verify exact string match to handle hash collisions */
            if (arena_base) {
                const char *entry_name = arena_base + curr->name_offset;
                if (strcmp(entry_name, name) == 0) {
                    return curr;
                }
            } else {
                return curr;
            }
        }
        curr = curr->next;
    }
    return NULL;
}

CXSym65Entry* cx_sym65_add(CXSymTable65 *st, uint16_t hash65, uint16_t name_offset) {
    if (!st || st->entry_count >= CX_SYM65_MAX_ENTRIES) return NULL;

    CXSym65Entry *e = &st->entries[st->entry_count++];
    e->hash65 = hash65;
    e->name_offset = name_offset;
    e->type = 0;
    e->val = 0;
    e->is_zp = 0;
    e->zp_addr = 0;
    e->scope_depth = st->current_scope;

    unsigned b = hash65 % CX_SYM65_BUCKETS;
    /* Prepend to bucket so innermost scope shadowed symbols are discovered first */
    e->next = st->buckets[b];
    st->buckets[b] = e;
    return e;
}

void cx_sym65_enter_scope(CXSymTable65 *st) {
    if (st) st->current_scope++;
}

void cx_sym65_exit_scope(CXSymTable65 *st) {
    if (!st || st->current_scope == 0) return;
    uint8_t target_scope = st->current_scope;
    st->current_scope--;

    /* Pop all symbols declared at target_scope */
    while (st->entry_count > 0 && st->entries[st->entry_count - 1].scope_depth == target_scope) {
        st->entry_count--;
        CXSym65Entry *popped = &st->entries[st->entry_count];
        unsigned b = popped->hash65 % CX_SYM65_BUCKETS;
        /* Remove from bucket chain */
        if (st->buckets[b] == popped) {
            st->buckets[b] = popped->next;
        } else {
            CXSym65Entry *prev = st->buckets[b];
            while (prev && prev->next != popped) {
                prev = prev->next;
            }
            if (prev) {
                prev->next = popped->next;
            }
        }
    }
}
