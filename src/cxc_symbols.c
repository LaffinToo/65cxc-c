#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cxc_symbols.h"

/* Bernstein / CAFEBABE hash function matching Codex mod_symbols */
uint32_t cxc_hash_symbol(const char *name) {
    if (!name) return 0;
    uint32_t hash = 0xCAFEBABE;
    while (*name) {
        hash = ((hash << 5) + hash) + (uint8_t)(*name++);
    }
    return hash;
}

void cxc_symbols_init(CxCSymbolTable *table) {
    memset(table, 0, sizeof(*table));

    /* Populate default registers r0..r15 */
    for (int i = 0; i < 16; i++) {
        char reg_name[8];
        snprintf(reg_name, sizeof(reg_name), "r%d", i);
        cxc_symbols_add(table, reg_name, SYM_REGISTER, (uint16_t)(i * 2));
    }
    cxc_symbols_add(table, "zp", SYM_REGISTER, 0);
}

int cxc_symbols_add(CxCSymbolTable *table, const char *name, CxCSymbolType type, uint16_t offset) {
    if (table->count >= CXC_MAX_SYMBOLS || !name) return -1;

    for (int i = 0; i < table->count; i++) {
        if (strcmp(table->symbols[i].name, name) == 0) {
            table->symbols[i].type   = type;
            table->symbols[i].offset = offset;
            return i;
        }
    }

    int idx = table->count++;
    CxCSymbol *sym = &table->symbols[idx];
    strncpy(sym->name, name, sizeof(sym->name) - 1);
    sym->hash            = cxc_hash_symbol(name);
    sym->type            = type;
    sym->offset          = offset;
    sym->const_val       = 0;
    sym->is_exported     = false;
    sym->is_step         = false;
    sym->is_forward_decl = false;
    sym->is_referenced   = false;
    sym->func_entry_ip   = -1;
    sym->line_declared   = 0;
    return idx;
}

int cxc_symbols_add_forward_decl(CxCSymbolTable *table, const char *name, bool is_export, bool is_step, int line) {
    if (!table || !name) return -1;
    for (int i = 0; i < table->count; i++) {
        if (strcmp(table->symbols[i].name, name) == 0) {
            table->symbols[i].is_exported     = is_export;
            table->symbols[i].is_step         = is_step;
            table->symbols[i].is_forward_decl = true;
            table->symbols[i].line_declared   = line;
            return i;
        }
    }

    if (table->count >= CXC_MAX_SYMBOLS) return -1;
    int idx = table->count++;
    CxCSymbol *sym = &table->symbols[idx];
    strncpy(sym->name, name, sizeof(sym->name) - 1);
    sym->hash            = cxc_hash_symbol(name);
    sym->type            = SYM_FUNC;
    sym->offset          = 0;
    sym->const_val       = 0;
    sym->is_exported     = is_export;
    sym->is_step         = is_step;
    sym->is_forward_decl = true;
    sym->is_referenced   = false;
    sym->func_entry_ip   = -1;
    sym->line_declared   = line;
    return idx;
}

CxCSymbol *cxc_symbols_find(CxCSymbolTable *table, const char *name) {
    if (!table || !name) return NULL;
    for (int i = 0; i < table->count; i++) {
        if (strcmp(table->symbols[i].name, name) == 0) {
            return &table->symbols[i];
        }
    }
    return NULL;
}