#ifndef CODEX_CXC_SYMBOLS_H
#define CODEX_CXC_SYMBOLS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "cxc.h"
#include "cxc_packet.h"

typedef enum {
    SYM_FIELD,
    SYM_REGISTER,
    SYM_FUNC,
    SYM_EXTERN_CODEX,
    SYM_CONST,
    SYM_MODULE
} CxCSymbolType;

typedef struct {
    char          name[32];
    uint32_t      hash;
    CxCSymbolType type;
    uint16_t      offset;       /* Packet offset, FlatTable Coord, or ROM Address */
    int64_t       const_val;
    bool          is_exported;
    bool          is_step;
    bool          is_forward_decl;
    bool          is_referenced;
    int           func_entry_ip;
    int           line_declared;
} CxCSymbol;

typedef struct {
    int       count;
    CxCSymbol symbols[CXC_MAX_SYMBOLS];
} CxCSymbolTable;

uint32_t   cxc_hash_symbol(const char *name);
void       cxc_symbols_init(CxCSymbolTable *table);
int        cxc_symbols_add(CxCSymbolTable *table, const char *name, CxCSymbolType type, uint16_t offset);
CxCSymbol *cxc_symbols_find(CxCSymbolTable *table, const char *name);
int        cxc_symbols_add_forward_decl(CxCSymbolTable *table, const char *name, bool is_export, bool is_step, int line);

#endif /* CODEX_CXC_SYMBOLS_H */