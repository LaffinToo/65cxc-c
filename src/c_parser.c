#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include "c_parser.h"

static void advance(CParser *p) {
    p->previous = p->current;
    p->current  = c_lexer_next(&p->lexer);
}

static bool check(CParser *p, CTokenType type) {
    return p->current.type == type;
}

static bool match(CParser *p, CTokenType type) {
    if (!check(p, type)) return false;
    advance(p);
    return true;
}

static void error_at(CParser *p, CToken *tok, const char *msg) {
    fprintf(stderr, "[cxc-c error] Line %d, Col %d: %s (at '%.*s')\n",
            tok->line, tok->col, msg, (int)tok->length, tok->start);
    p->had_error = true;
}

static void consume(CParser *p, CTokenType type, const char *msg) {
    if (p->current.type == type) {
        advance(p);
        return;
    }
    error_at(p, &p->current, msg);
}

/* Instruction emission */
static int emit_instr(CxCProgram *prog, CxCOpcode op, uint8_t dst, uint8_t src, uint16_t imm, int line) {
    if (prog->code_len >= CXC_MAX_CODE_SIZE) return -1;
    int ip = prog->code_len++;
    CxCInstr *in = &prog->code[ip];
    in->opcode        = op;
    in->r_dst         = dst;
    in->r_src         = src;
    in->imm_or_offset = imm;
    in->line          = line;
    return ip;
}

static int add_string_to_table(char table[][256], int *count, const char *str) {
    for (int i = 0; i < *count; i++) {
        if (strcmp(table[i], str) == 0) return i;
    }
    if (*count < CXC_MAX_STRINGS) {
        int idx = (*count)++;
        strncpy(table[idx], str, 255);
        table[idx][255] = '\0';
        return idx;
    }
    return 0;
}

static int add_string(CxCProgram *prog, const char *str) {
    return add_string_to_table(prog->str_table, &prog->str_count, str);
}

static int add_asm_string(CxCProgram *prog, const char *str) {
    if (!prog || !str) return 0;
    for (int i = 0; i < prog->asm_count; i++) {
        if (strcmp(prog->asm_table[i], str) == 0) return i;
    }
    if (prog->asm_count >= CXC_MAX_STRINGS) return 0;
    int idx = prog->asm_count++;
    strncpy(prog->asm_table[idx], str, 2047);
    prog->asm_table[idx][2047] = '\0';
    return idx;
}

/* Symbol Management */
static CSymbol *add_symbol(CParser *p, const char *name, CTypeKind type, bool is_global, bool is_func, uint16_t offset, int array_len) {
    if (p->symbol_count >= C_MAX_SYMBOLS) return NULL;
    CSymbol *sym = &p->symbols[p->symbol_count++];
    strncpy(sym->name, name, sizeof(sym->name) - 1);
    sym->name[sizeof(sym->name) - 1] = '\0';
    sym->type          = type;
    sym->is_global     = is_global;
    sym->is_func       = is_func;
    sym->offset        = offset;
    sym->array_len     = array_len;
    sym->elem_size     = 2;
    sym->func_entry_ip = -1;
    sym->scope_level   = is_global ? 0 : p->current_scope;
    sym->struct_id     = -1;
    sym->is_stack_param= false;
    sym->is_stack      = false;
    sym->stack_offset  = 0;
    sym->is_zp         = false;
    sym->zp_addr       = 0;

    if (!is_func) {
        bool exists = false;
        for (int i = 0; i < p->packet_var_count; i++) {
            if (strcmp(p->packet_vars[i].name, name) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists && p->packet_var_count < C_MAX_SYMBOLS) {
            CPacketVar *pv = &p->packet_vars[p->packet_var_count++];
            strncpy(pv->name, name, sizeof(pv->name) - 1);
            pv->name[sizeof(pv->name) - 1] = '\0';
            pv->type = type;
            pv->is_global = is_global;
            pv->offset = offset;
            pv->array_len = array_len;
            pv->is_table = false;
            pv->elem_size = 2;
        }
    }

    return sym;
}

static CSymbol *find_symbol(CParser *p, const char *name) {
    /* Search local scope first, then global */
    for (int i = p->symbol_count - 1; i >= 0; i--) {
        if (strcmp(p->symbols[i].name, name) == 0) {
            return &p->symbols[i];
        }
    }
    return NULL;
}

static CStructDef *find_struct(CParser *p, const char *tag) {
    for (int i = 0; i < p->struct_count; i++) {
        if (strcmp(p->structs[i].tag, tag) == 0) {
            return &p->structs[i];
        }
    }
    return NULL;
}


static void pop_scope(CParser *p, int target_scope) {
    while (p->symbol_count > 0 && p->symbols[p->symbol_count - 1].scope_level > target_scope) {
        p->symbol_count--;
    }
}

static void add_fixup(CParser *p, const char *fn_name, int instr_ip, int line) {
    if (p->fixup_count >= C_MAX_FIXUPS) return;
    CFixup *fix = &p->fixups[p->fixup_count++];
    strncpy(fix->func_name, fn_name, sizeof(fix->func_name) - 1);
    fix->func_name[sizeof(fix->func_name) - 1] = '\0';
    fix->instr_ip = instr_ip;
    fix->line     = line;
}

static void apply_fixups_for_func(CParser *p, const char *fn_name, int entry_ip) {
    for (int i = 0; i < p->fixup_count; i++) {
        if (strcmp(p->fixups[i].func_name, fn_name) == 0) {
            p->prog->code[p->fixups[i].instr_ip].imm_or_offset = (uint16_t)entry_ip;
        }
    }
    for (int i = 0; i < p->table_fixup_count; i++) {
        if (strcmp(p->table_fixups[i].func_name, fn_name) == 0) {
            int f_idx = p->table_fixups[i].field_idx;
            int e_idx = p->table_fixups[i].elem_idx;
            if (f_idx >= 0 && f_idx < p->prog->packet.field_count && e_idx >= 0 && e_idx < 256) {
                p->prog->packet.fields[f_idx].table_data[e_idx] =
                    (int32_t)((uint32_t)entry_ip | CXC_TBL_FUNC_TAG);
            }
        }
    }
}

static CFuncSig *find_func_sig(CParser *p, const char *name) {
    for (int i = 0; i < p->func_count; i++) {
        if (strcmp(p->funcs[i].name, name) == 0) return &p->funcs[i];
    }
    return NULL;
}

static CFuncSig *get_or_add_func_sig(CParser *p, const char *name) {
    CFuncSig *fs = find_func_sig(p, name);
    if (fs) return fs;
    if (p->func_count >= C_MAX_FUNCS) return NULL;
    fs = &p->funcs[p->func_count++];
    memset(fs, 0, sizeof(*fs));
    strncpy(fs->name, name, sizeof(fs->name) - 1);
    return fs;
}

static void emit_promote_to_long(CParser *p, uint8_t reg, bool is_unsigned, int line) {
    emit_instr(p->prog, is_unsigned ? OP_ZEXT16_32 : OP_SEXT16_32, reg, 0, 0, line);
}

static void emit_load_var(CParser *p, const CSymbol *sym, uint8_t target_reg, int line) {
    if (sym->type == C_TYPE_ARRAY && !sym->is_zp && !sym->is_stack && !sym->is_stack_param) {
        emit_instr(p->prog, OP_LOAD_IMM, target_reg, 2, sym->offset, line);
        p->last_expr_is_long = false;
        p->last_expr_is_unsigned = true;
        p->last_ptr_elem_size = sym->elem_size;
        p->last_ptr_struct_id = sym->struct_id;
        return;
    }
    if (sym->type == C_TYPE_ARRAY && sym->is_stack) {
        uint16_t off = (uint16_t)(sym->stack_offset + p->sp_bias);
        emit_instr(p->prog, OP_LOAD_ZP, target_reg, 0, (uint16_t)p->prog->zp_sp, line);
        if (off > 0) {
            uint8_t tmp_reg = (target_reg == 0) ? 1 : 0;
            emit_instr(p->prog, OP_LOAD_IMM, tmp_reg, 0, off, line);
            emit_instr(p->prog, OP_ADD, target_reg, tmp_reg, 0, line);
        }
        p->last_expr_is_long = false;
        p->last_expr_is_unsigned = true;
        p->last_ptr_elem_size = sym->elem_size;
        p->last_ptr_struct_id = sym->struct_id;
        return;
    }
    if (sym->elem_size == 4) {
        if (sym->is_zp) {
            emit_instr(p->prog, OP_LOAD_ZP32, target_reg, 0, (uint16_t)sym->zp_addr, line);
        } else if (sym->is_stack || sym->is_stack_param) {
            emit_instr(p->prog, OP_LOAD_STACK32, target_reg, 0, (uint16_t)(sym->stack_offset + p->sp_bias), line);
        } else {
            emit_instr(p->prog, OP_LOAD_FIELD32, target_reg, 0, sym->offset, line);
        }
        p->last_expr_is_long = true;
        p->last_expr_is_unsigned = sym->is_unsigned;
        return;
    }
    uint8_t is_u8 = (sym->elem_size == 1) ? 1 : 0;
    if (sym->is_zp) {
        emit_instr(p->prog, is_u8 ? OP_LOAD_ZP_U8 : OP_LOAD_ZP, target_reg, 0, (uint16_t)sym->zp_addr, line);
    } else if (sym->is_stack || sym->is_stack_param) {
        emit_instr(p->prog, OP_LOAD_STACK, target_reg, is_u8, (uint16_t)(sym->stack_offset + p->sp_bias), line);
    } else {
        emit_instr(p->prog, OP_LOAD_FIELD, target_reg, is_u8, sym->offset, line);
    }
    p->last_expr_is_long = false;
    p->last_expr_is_unsigned = sym->is_unsigned;
    p->last_expr_is_u8 = (sym->elem_size == 1 && sym->type != C_TYPE_PTR && sym->type != C_TYPE_ARRAY);
    p->last_ptr_elem_size = (sym->type == C_TYPE_PTR) ? sym->ptr_elem_size : 0;
    p->last_ptr_target_is_long = (sym->type == C_TYPE_PTR && sym->ptr_elem_size == 4);
    p->last_ptr_struct_id = (sym->type == C_TYPE_PTR || sym->type == C_TYPE_ARRAY) ? sym->struct_id : -1;
}

static uint8_t pick_scratch_reg(uint8_t avoid_a, uint8_t avoid_b) {
    for (uint8_t r = 0; r < 8; r++) {
        if (r != avoid_a && r != avoid_b) return r;
    }
    return 0;
}

static void emit_array_elem_addr(CParser *p, const CSymbol *sym, uint8_t idx_reg,
                                 uint16_t extra_off, uint8_t ptr_reg, int line) {
    if (!p || !p->prog || !sym) return;
    uint16_t esz = (sym->type == C_TYPE_PTR) ? (sym->ptr_elem_size ? sym->ptr_elem_size : 1)
                                             : (sym->elem_size ? sym->elem_size : 2);
    if (esz == 2 || esz == 4 || esz == 8) {
        int sh = (esz == 2) ? 1 : ((esz == 4) ? 2 : 3);
        for (int s = 0; s < sh; s++) emit_instr(p->prog, OP_SHL, idx_reg, 0, 1, line);
    } else if (esz > 1) {
        uint8_t sc_reg = pick_scratch_reg(idx_reg, ptr_reg);
        emit_instr(p->prog, OP_LOAD_IMM, sc_reg, 0, esz, line);
        emit_instr(p->prog, OP_MUL, idx_reg, sc_reg, 0, line);
    }
    if (sym->type == C_TYPE_PTR) {
        emit_load_var(p, sym, ptr_reg, line);
        if (extra_off > 0) {
            uint8_t tmp_reg = pick_scratch_reg(idx_reg, ptr_reg);
            emit_instr(p->prog, OP_LOAD_IMM, tmp_reg, 0, extra_off, line);
            emit_instr(p->prog, OP_ADD, ptr_reg, tmp_reg, 0, line);
        }
    } else if (sym->is_stack) {
        uint16_t off = (uint16_t)(sym->stack_offset + p->sp_bias + extra_off);
        emit_instr(p->prog, OP_LOAD_ZP, ptr_reg, 0, (uint16_t)p->prog->zp_sp, line);
        if (off > 0) {
            uint8_t tmp_reg = pick_scratch_reg(idx_reg, ptr_reg);
            emit_instr(p->prog, OP_LOAD_IMM, tmp_reg, 0, off, line);
            emit_instr(p->prog, OP_ADD, ptr_reg, tmp_reg, 0, line);
        }
    } else {
        emit_instr(p->prog, OP_LOAD_IMM, ptr_reg, 2, (uint16_t)(sym->offset + extra_off), line);
    }
    emit_instr(p->prog, OP_ADD, ptr_reg, idx_reg, 0, line);
}

static void emit_store_var(CParser *p, const CSymbol *sym, uint8_t val_reg, int line) {
    if (sym->elem_size == 4) {
        if (!p->last_expr_is_long) {
            emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
        }
        if (sym->is_zp) {
            emit_instr(p->prog, OP_STORE_ZP32, 0, val_reg, (uint16_t)sym->zp_addr, line);
        } else if (sym->is_stack || sym->is_stack_param) {
            emit_instr(p->prog, OP_STORE_STACK32, val_reg, 0, (uint16_t)(sym->stack_offset + p->sp_bias), line);
        } else {
            emit_instr(p->prog, OP_STORE_FIELD32, val_reg, 0, sym->offset, line);
        }
        return;
    }
    uint8_t is_u8 = (sym->elem_size == 1) ? 1 : 0;
    if (sym->is_zp) {
        emit_instr(p->prog, is_u8 ? OP_STORE_ZP_U8 : OP_STORE_ZP, 0, val_reg, (uint16_t)sym->zp_addr, line);
    } else if (sym->is_stack || sym->is_stack_param) {
        emit_instr(p->prog, OP_STORE_STACK, val_reg, is_u8, (uint16_t)(sym->stack_offset + p->sp_bias), line);
    } else {
        emit_instr(p->prog, OP_STORE_FIELD, val_reg, is_u8, sym->offset, line);
    }
}

static int emit_save_live_regs(CParser *p, uint8_t target_reg, int line) {
    if (target_reg == 0) return 0;
    uint16_t bytes = (uint16_t)(target_reg * 2);
    p->prog->sp_used = true;
    emit_instr(p->prog, OP_SP_SUB, 0, 0, bytes, line);
    p->sp_bias += bytes;
    for (uint8_t r = 0; r < target_reg; r++) {
        emit_instr(p->prog, OP_STORE_STACK, r, 0, (uint16_t)(r * 2), line);
    }
    return (int)bytes;
}

static void emit_restore_live_regs(CParser *p, uint8_t target_reg, int saved_bytes, int line) {
    if (saved_bytes <= 0) return;
    for (uint8_t r = 0; r < target_reg; r++) {
        emit_instr(p->prog, OP_LOAD_STACK, r, 0, (uint16_t)(r * 2), line);
    }
    emit_instr(p->prog, OP_SP_ADD, 0, 0, (uint16_t)saved_bytes, line);
    p->sp_bias -= (uint16_t)saved_bytes;
}

/* Forward declarations */
static void parse_expression(CParser *p, uint8_t target_reg);
static void parse_assignment(CParser *p, uint8_t target_reg);
static void parse_statement(CParser *p);
static void parse_block(CParser *p);

void c_parser_init(CParser *p, const char *source, CxCProgram *prog) {
    memset(p, 0, sizeof(*p));
    p->source             = source;
    c_lexer_init(&p->lexer, source);
    p->prog               = prog;
    p->next_global_offset = 0;  /* Resident packet frame starts at 0 */
    p->next_local_reg     = 0;
    p->next_zp_addr       = 0x40; /* Safe Zero Page allocation pool ($40..$FF) */
    p->current_scope      = 0;  /* Global */
    p->last_lvalue_sym    = NULL;
    p->cur_fn_idx         = -1;
    advance(p);
}


static CTypedef *find_typedef(CParser *p, const char *name) {
    for (int i = 0; i < p->typedef_count; i++) {
        if (strcmp(p->typedefs[i].name, name) == 0) return &p->typedefs[i];
    }
    return NULL;
}

static CEnumConst *find_enum_const(CParser *p, const char *name) {
    for (int i = 0; i < p->enum_count; i++) {
        if (strcmp(p->enums[i].name, name) == 0) return &p->enums[i];
    }
    return NULL;
}

static void push_loop_ctx(CParser *p, bool allow_continue) {
    if (p->loop_depth < C_MAX_BREAK_NEST) {
        CLoopCtx *lc = &p->loop_stack[p->loop_depth++];
        memset(lc, 0, sizeof(*lc));
        lc->allow_continue = allow_continue;
    }
}

static void pop_loop_ctx(CParser *p, uint16_t break_target, uint16_t cont_target) {
    if (p->loop_depth <= 0) return;
    CLoopCtx *lc = &p->loop_stack[--p->loop_depth];
    for (int i = 0; i < lc->break_count; i++) {
        p->prog->code[lc->break_ips[i]].imm_or_offset = break_target;
    }
    for (int i = 0; i < lc->cont_count; i++) {
        p->prog->code[lc->cont_ips[i]].imm_or_offset = cont_target;
    }
}

static bool is_type_keyword(CParser *p) {
    if (check(p, CTOK_IDENT) && find_typedef(p, p->current.str_val) != NULL) return true;
    return check(p, CTOK_INT) ||
           check(p, CTOK_CHAR) ||
           check(p, CTOK_SHORT) ||
           check(p, CTOK_LONG) ||
           check(p, CTOK_VOID) ||
           check(p, CTOK_CONST) ||
           check(p, CTOK_STRUCT) ||
           check(p, CTOK_UINT8) ||
           check(p, CTOK_INT8) ||
           check(p, CTOK_UINT16) ||
           check(p, CTOK_INT16) ||
           check(p, CTOK_UNSIGNED) ||
           check(p, CTOK_ZP);
}

static CTypeKind parse_type_specifier_full(CParser *p, bool *out_unsigned, bool *out_ptr_to_long,
                                           int *out_struct_id, uint16_t *out_ptr_elem_size) {
    while (match(p, CTOK_CONST)) {}
    bool is_uns = false;
    bool ptr_long = false;
    int sid = -1;
    uint16_t pelem_sz = 0;
    CTypeKind kind = C_TYPE_INT;

    if (check(p, CTOK_IDENT)) {
        CTypedef *td = find_typedef(p, p->current.str_val);
        if (td) {
            advance(p);
            kind = td->type;
            is_uns = td->is_unsigned;
            ptr_long = td->ptr_to_long;
            sid = td->struct_id;
            pelem_sz = td->ptr_elem_size;
        }
    } else if (match(p, CTOK_CHAR) || match(p, CTOK_UINT8) || match(p, CTOK_INT8)) {
        kind = C_TYPE_CHAR;
        if (p->previous.type == CTOK_UINT8) is_uns = true;
    } else if (match(p, CTOK_LONG)) {
        kind = C_TYPE_LONG;
    } else if (match(p, CTOK_INT) || match(p, CTOK_SHORT) ||
               match(p, CTOK_UINT16) || match(p, CTOK_INT16)) {
        kind = C_TYPE_INT;
        if (p->previous.type == CTOK_UINT16) is_uns = true;
    } else if (match(p, CTOK_UNSIGNED)) {
        is_uns = true;
        if (match(p, CTOK_CHAR) || match(p, CTOK_UINT8)) {
            kind = C_TYPE_CHAR;
        } else if (match(p, CTOK_LONG)) {
            kind = C_TYPE_LONG;
        } else {
            match(p, CTOK_INT);
            match(p, CTOK_SHORT);
            kind = C_TYPE_INT;
        }
    } else if (match(p, CTOK_VOID)) {
        kind = C_TYPE_VOID;
    } else if (match(p, CTOK_STRUCT)) {
        kind = C_TYPE_STRUCT;
        if (match(p, CTOK_IDENT)) {
            CStructDef *sd = find_struct(p, p->previous.str_val);
            if (sd) {
                sid = (int)(sd - p->structs);
                pelem_sz = sd->total_size;
            }
        }
    }

    while (match(p, CTOK_STAR) || match(p, CTOK_CONST)) {
        if (p->previous.type == CTOK_STAR) {
            if (kind == C_TYPE_LONG) { ptr_long = true; pelem_sz = 4; }
            else if (kind == C_TYPE_INT) pelem_sz = 2;
            else if (kind == C_TYPE_CHAR || kind == C_TYPE_VOID) pelem_sz = 1;
            else if (kind == C_TYPE_PTR) pelem_sz = 2;
            else if (kind == C_TYPE_STRUCT && sid >= 0) pelem_sz = p->structs[sid].total_size;
            kind = C_TYPE_PTR;
        }
    }
    if (out_unsigned) *out_unsigned = is_uns;
    if (out_ptr_to_long) *out_ptr_to_long = ptr_long;
    if (out_struct_id) *out_struct_id = sid;
    if (out_ptr_elem_size) *out_ptr_elem_size = pelem_sz;
    return kind;
}

static CTypeKind parse_type_specifier(CParser *p) {
    return parse_type_specifier_full(p, NULL, NULL, NULL, NULL);
}

static uint8_t type_elem_size(CTypeKind tk) {
    if (tk == C_TYPE_CHAR) return 1;
    if (tk == C_TYPE_LONG) return 4;
    return 2;
}

/* =========================================================================
 * Expression Parsing (Zero-AST, Direct Code Generation)
 * ========================================================================= */

static void parse_unary(CParser *p, uint8_t target_reg);

static void parse_primary(CParser *p, uint8_t target_reg) {
    int line = p->current.line;
    p->last_lvalue_sym = NULL;
    p->last_ptr_elem_size = 0;
    p->last_ptr_struct_id = -1;

    /* Integer Literal */
    if (match(p, CTOK_INT_LIT) || match(p, CTOK_CHAR_LIT)) {
        int64_t val = p->previous.int_val;
        emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, (uint16_t)(val & 0xFFFF), line);
        if (p->previous.type == CTOK_INT_LIT && (val > 65535 || val < -32768)) {
            emit_instr(p->prog, OP_LOAD_IMM32_HI, target_reg, 0, (uint16_t)((val >> 16) & 0xFFFF), line);
            p->last_expr_is_long = true;
            p->last_expr_is_unsigned = (val > 0x7FFFFFFF);
        } else {
            p->last_expr_is_long = false;
            p->last_expr_is_unsigned = false;
        }
        return;
    }

    /* String Literal */
    if (match(p, CTOK_STR_LIT)) {
        int s_idx = add_string(p->prog, p->previous.str_val);
        emit_instr(p->prog, OP_LOAD_STR, target_reg, 0, (uint16_t)s_idx, line);
        p->last_expr_is_long = false;
        p->last_expr_is_unsigned = true;
        return;
    }

    /* Variable or Function Call */
    if (match(p, CTOK_IDENT)) {
        char name[32];
        strncpy(name, p->previous.str_val, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';

        /* Function Call: name(arg0, arg1, ...) or Indirect Call via variable fp(...) */
        if (match(p, CTOK_LPAREN)) {
            CSymbol *sym = find_symbol(p, name);
            bool is_builtin = (strcmp(name, "print") == 0 || strcmp(name, "println") == 0 ||
                               ((strcmp(name, "putchar") == 0 || strcmp(name, "putc") == 0) &&
                                find_func_sig(p, name) == NULL));
            bool is_var_fp = (sym && !sym->is_func && !is_builtin);

            if (is_builtin) {
                uint8_t arg_reg = 0;
                int arg_idx = 0;
                bool is_first_arg_str = false;
                int first_arg_ptr_elem = 0;
                int saved_bytes = emit_save_live_regs(p, target_reg, line);
                if (!check(p, CTOK_RPAREN)) {
                    do {
                        if (arg_idx == 0 && check(p, CTOK_STR_LIT)) {
                            advance(p);
                            int s_idx = add_string(p->prog, p->previous.str_val);
                            emit_instr(p->prog, OP_LOAD_STR, arg_reg, 0, (uint16_t)s_idx, line);
                            is_first_arg_str = true;
                        } else {
                            parse_assignment(p, arg_reg);
                            if (arg_idx == 0) first_arg_ptr_elem = p->last_ptr_elem_size;
                        }
                        arg_idx++;
                    } while (match(p, CTOK_COMMA));
                }
                consume(p, CTOK_RPAREN, "Expected ')' after function arguments");

                if (strcmp(name, "print") == 0) {
                    if (arg_idx > 0 && (is_first_arg_str || first_arg_ptr_elem == 1)) {
                        emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0x0016, line);
                    } else {
                        p->prog->print_used = true;
                        emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0x0017, line);
                    }
                } else if (strcmp(name, "println") == 0) {
                    if (arg_idx == 0) {
                        emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0x001A, line);
                    } else if (is_first_arg_str || first_arg_ptr_elem == 1) {
                        emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0x0018, line);
                    } else {
                        p->prog->print_used = true;
                        emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0x0019, line);
                    }
                } else {
                emit_instr(p->prog, OP_CALL_CODEX, 0, 0, 0xFDED, line);
            }

            if (target_reg != 0) {
                emit_instr(p->prog, OP_MOV, target_reg, 0, 0, line);
            }
            emit_restore_live_regs(p, target_reg, saved_bytes, line);
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
            return;
        }

            /* Save live caller evaluation registers r0..r(target_reg-1) across call */
            int saved_bytes = emit_save_live_regs(p, target_reg, line);

            if (is_var_fp) {
                while (!check(p, CTOK_RPAREN) && !check(p, CTOK_EOF)) {
                    advance(p);
                }
                consume(p, CTOK_RPAREN, "Expected ')' after indirect call");
                emit_load_var(p, sym, 0, line);
                emit_instr(p->prog, OP_CALL_IND, 0, 0, 0, line);
                if (target_reg != 0) {
                    emit_instr(p->prog, OP_MOV, target_reg, 0, 0, line);
                }
                emit_restore_live_regs(p, target_reg, saved_bytes, line);
                p->last_ptr_elem_size = 0;
                p->last_expr_is_u8 = false;
                return;
            }

            /* User Function Call: Downward HIMEM/SP frame ((zp_sp),Y + sp_bias) */
            CFuncSig *fs = find_func_sig(p, name);
            uint16_t call_arg_size = fs ? fs->arg_size : 0;
            uint8_t var_arg_sizes[C_MAX_ARGS_PER_FUNC];
            memset(var_arg_sizes, 2, sizeof(var_arg_sizes));
            if (fs) {
                for (int ai = 0; ai < fs->arg_count && ai < C_MAX_ARGS_PER_FUNC; ai++) {
                    var_arg_sizes[ai] = fs->arg_sizes[ai];
                }
            }
            if (fs && fs->is_variadic && !check(p, CTOK_RPAREN)) {
                CLexer saved_lex = p->lexer;
                CToken saved_curr = p->current;
                CToken saved_prev = p->previous;
                int paren_depth = 0;
                int arg_i = 0;
                bool arg_is_long = false;
                uint16_t extra_sz = 0;
                while (!check(p, CTOK_EOF)) {
                    if (paren_depth == 0) {
                        if (check(p, CTOK_IDENT)) {
                            CSymbol *asym = find_symbol(p, p->current.str_val);
                            if (asym && asym->elem_size == 4) arg_is_long = true;
                            CFuncSig *afs = find_func_sig(p, p->current.str_val);
                            if (afs && afs->ret_is_long) arg_is_long = true;
                        } else if (check(p, CTOK_LONG)) {
                            arg_is_long = true;
                        } else if (check(p, CTOK_INT_LIT) &&
                                   (p->current.int_val > 65535 || p->current.int_val < -32768)) {
                            arg_is_long = true;
                        }
                    }
                    if (check(p, CTOK_LPAREN)) paren_depth++;
                    else if (check(p, CTOK_RPAREN)) {
                        if (paren_depth == 0) {
                            if (arg_i >= fs->arg_count && arg_i < C_MAX_ARGS_PER_FUNC) {
                                uint8_t sz = arg_is_long ? 4 : 2;
                                var_arg_sizes[arg_i] = sz;
                                extra_sz += sz;
                            }
                            break;
                        }
                        paren_depth--;
                    } else if (check(p, CTOK_COMMA) && paren_depth == 0) {
                        if (arg_i >= fs->arg_count && arg_i < C_MAX_ARGS_PER_FUNC) {
                            uint8_t sz = arg_is_long ? 4 : 2;
                            var_arg_sizes[arg_i] = sz;
                            extra_sz += sz;
                        }
                        arg_i++;
                        arg_is_long = false;
                    }
                    advance(p);
                }
                p->lexer = saved_lex;
                p->current = saved_curr;
                p->previous = saved_prev;
                call_arg_size = (uint16_t)(fs->arg_size + extra_sz);
            } else if (!fs && !check(p, CTOK_RPAREN)) {
                call_arg_size = 0;
            }
            if (call_arg_size > 0) {
                p->prog->sp_used = true;
                emit_instr(p->prog, OP_SP_SUB, 0, 0, call_arg_size, line);
                p->sp_bias += call_arg_size;
            }

            int arg_idx = 0;
            uint16_t arg_off = 0;
            uint8_t max_arg_rank = 0;
            if (!check(p, CTOK_RPAREN)) {
                do {
                    uint8_t asz = (arg_idx < C_MAX_ARGS_PER_FUNC) ? var_arg_sizes[arg_idx] : 2;
                    uint8_t is_u8 = (asz == 1) ? 1 : 0;
                    p->last_expr_is_u8 = false;
                    p->last_ptr_elem_size = 0;
                    if (check(p, CTOK_STR_LIT)) {
                        advance(p);
                        int s_idx = add_string(p->prog, p->previous.str_val);
                        emit_instr(p->prog, OP_LOAD_STR, 0, 0, (uint16_t)s_idx, line);
                        p->last_expr_is_long = false;
                        p->last_ptr_elem_size = 1;
                    } else {
                        parse_assignment(p, 0);
                    }
                    if (arg_idx >= 1) {
                        uint8_t rank = 3; /* int default */
                        if (p->last_expr_is_long) rank = 4;
                        else if (p->last_ptr_elem_size == 1) rank = 2; /* str / char * */
                        else if (p->last_expr_is_u8) rank = 1; /* byte / char */
                        if (rank > max_arg_rank) max_arg_rank = rank;
                    }
                    if (arg_off + asz <= call_arg_size) {
                        if (asz == 4) {
                            if (!p->last_expr_is_long) {
                                emit_promote_to_long(p, 0, p->last_expr_is_unsigned, line);
                            }
                            emit_instr(p->prog, OP_STORE_STACK32, 0, 0, arg_off, line);
                        } else {
                            emit_instr(p->prog, OP_STORE_STACK, 0, is_u8, arg_off, line);
                        }
                    }
                    arg_off += asz;
                    arg_idx++;
                } while (match(p, CTOK_COMMA));
            }
            consume(p, CTOK_RPAREN, "Expected ')' after function arguments");

            /* Declarative #fnlower call-site tier lowering */
            for (int fl = 0; fl < p->prog->fn_lower_count; fl++) {
                const CxCFnLower *rule = &p->prog->fn_lowers[fl];
                if (strcmp(rule->name, name) == 0) {
                    const char *lowered = NULL;
                    if (arg_idx <= 1 && rule->fallback[0]) {
                        lowered = rule->fallback;
                    } else {
                        if (max_arg_rank == 1) {
                            bool has_byte = false;
                            for (int t = 0; t < rule->tier_count; t++) {
                                if (rule->tiers[t].rank == 1) has_byte = true;
                            }
                            if (!has_byte) max_arg_rank = 3; /* C variadic promotion: char -> int */
                        }
                        uint8_t best_rank = 255;
                        for (int t = 0; t < rule->tier_count; t++) {
                            if (rule->tiers[t].rank >= max_arg_rank && rule->tiers[t].rank < best_rank) {
                                best_rank = rule->tiers[t].rank;
                                lowered = rule->tiers[t].target;
                            }
                        }
                        if (!lowered && rule->tier_count > 0) lowered = rule->tiers[0].target;
                    }
                    if (lowered && lowered[0]) {
                        strncpy(name, lowered, sizeof(name) - 1);
                        name[sizeof(name) - 1] = '\0';
                        sym = find_symbol(p, name);
                    }
                    break;
                }
            }

            if (sym && sym->is_func && sym->func_entry_ip >= 0) {
                emit_instr(p->prog, OP_CALL_INTERNAL, 0, 0, (uint16_t)sym->func_entry_ip, line);
            } else {
                int instr_ip = emit_instr(p->prog, OP_CALL_INTERNAL, 0, 0, 0, line);
                add_fixup(p, name, instr_ip, line);
            }

            if (call_arg_size > 0) {
                emit_instr(p->prog, OP_SP_ADD, 0, 0, call_arg_size, line);
                p->sp_bias -= call_arg_size;
            }

            if (target_reg != 0) {
                emit_instr(p->prog, (fs && fs->ret_is_long) ? OP_MOV32 : OP_MOV, target_reg, 0, 0, line);
            }
            p->last_expr_is_long = (fs && fs->ret_is_long);
            p->last_ptr_elem_size = (sym && sym->type == C_TYPE_PTR) ? sym->ptr_elem_size : 0;
            p->last_expr_is_u8 = false;
            emit_restore_live_regs(p, target_reg, saved_bytes, line);
            return;
        }

        /* Array subscript: name[index] or jump-table call name[index]() */
        if (match(p, CTOK_LBRACKET)) {
            CSymbol *sym = find_symbol(p, name);
            uint16_t base_offset = sym ? sym->offset : 0;

            /* Non-power-of-two multi-byte element indexing via array_indexer() */
            if (sym && sym->elem_size > 1 && (sym->elem_size & (sym->elem_size - 1)) != 0 &&
                find_func_sig(p, "array_indexer") != NULL) {
                bool is_const_idx = check(p, CTOK_INT_LIT);
                bool idx_u8_proven = false;
                if (check(p, CTOK_IDENT)) {
                    CSymbol *isym = find_symbol(p, p->current.str_val);
                    if (isym && isym->elem_size == 1) idx_u8_proven = true;
                } else if (is_const_idx && p->current.int_val >= 0 && p->current.int_val <= 255) {
                    idx_u8_proven = true;
                }
                if (!is_const_idx && idx_u8_proven) {
                    int saved_bytes = emit_save_live_regs(p, target_reg, line);
                    p->prog->sp_used = true;
                    emit_instr(p->prog, OP_SP_SUB, 0, 0, 6, line);
                    p->sp_bias += 6;
                    emit_load_var(p, sym, 0, line);
                    emit_instr(p->prog, OP_STORE_STACK, 0, 0, 0, line);
                    parse_expression(p, 0);
                    consume(p, CTOK_RBRACKET, "Expected ']' after array index");
                    emit_instr(p->prog, OP_STORE_STACK, 0, 1, 2, line);
                    emit_instr(p->prog, OP_LOAD_IMM, 0, 0, sym->elem_size, line);
                    emit_instr(p->prog, OP_STORE_STACK, 0, 1, 3, line);
                    emit_instr(p->prog, OP_LOAD_IMM, 0, 0, 0, line);
                    emit_instr(p->prog, OP_STORE_STACK, 0, 1, 4, line);
                    CSymbol *aisym = find_symbol(p, "array_indexer");
                    if (aisym && aisym->is_func && aisym->func_entry_ip >= 0) {
                        emit_instr(p->prog, OP_CALL_INTERNAL, 0, 0, (uint16_t)aisym->func_entry_ip, line);
                    } else {
                        int ip = emit_instr(p->prog, OP_CALL_INTERNAL, 0, 0, 0, line);
                        add_fixup(p, "array_indexer", ip, line);
                    }
                    emit_instr(p->prog, OP_SP_ADD, 0, 0, 6, line);
                    p->sp_bias -= 6;
                    if (target_reg != 0) emit_instr(p->prog, OP_MOV, target_reg, 0, 0, line);
                    emit_restore_live_regs(p, target_reg, saved_bytes, line);
                    return;
                }
            }

            uint8_t idx_reg = 1;
            parse_expression(p, idx_reg);
            consume(p, CTOK_RBRACKET, "Expected ']' after array index");
            if (match(p, CTOK_DOT) && sym && sym->struct_id >= 0 && sym->struct_id < p->struct_count) {
                consume(p, CTOK_IDENT, "Expected struct member name after '.'");
                CStructDef *sd = &p->structs[sym->struct_id];
                CStructMember *m = find_struct_member(sd, p->previous.str_val);
                if (!m) { error_at(p, &p->previous, "Unknown struct member"); return; }
                uint8_t ptr_reg = 2;
                emit_array_elem_addr(p, sym, idx_reg, m->offset, ptr_reg, line);
                if (m->elem_size == 4) {
                    emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
                    p->last_expr_is_long = true;
                } else if (m->elem_size == 1) {
                    emit_instr(p->prog, OP_LOAD_ELEM_U8, target_reg, ptr_reg, 0xFFFFu, line);
                    p->last_expr_is_long = false;
                } else {
                    emit_instr(p->prog, OP_LOAD_ELEM, target_reg, ptr_reg, 0xFFFFu, line);
                    p->last_expr_is_long = false;
                }
                return;
            }
            if (match(p, CTOK_LPAREN)) {
                consume(p, CTOK_RPAREN, "Expected ')' after jump table call");
                int saved_bytes = emit_save_live_regs(p, target_reg, line);
                if (sym && sym->elem_size == 1) {
                    emit_instr(p->prog, OP_LOAD_ELEM_U8, 0, idx_reg, base_offset, line);
                } else {
                    emit_instr(p->prog, OP_LOAD_ELEM, 0, idx_reg, base_offset, line);
                }
                emit_instr(p->prog, OP_CALL_IND, 0, 0, 0, line);
                if (target_reg != 0) {
                    emit_instr(p->prog, OP_MOV, target_reg, 0, 0, line);
                }
                emit_restore_live_regs(p, target_reg, saved_bytes, line);
                return;
            }
            if (sym && sym->elem_size == 4) {
                uint8_t ptr_reg = 2;
                emit_array_elem_addr(p, sym, idx_reg, 0, ptr_reg, line);
                emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
                p->last_expr_is_long = true;
            } else if (sym && (sym->is_stack || sym->type == C_TYPE_PTR)) {
                uint8_t ptr_reg = 2;
                emit_array_elem_addr(p, sym, idx_reg, 0, ptr_reg, line);
                uint16_t esz = (sym->type == C_TYPE_PTR) ? (sym->ptr_elem_size ? sym->ptr_elem_size : 1) : sym->elem_size;
                if (esz == 4) {
                    emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
                    p->last_expr_is_long = true;
                } else {
                    emit_instr(p->prog, (esz == 1) ? OP_LOAD_ELEM_U8 : OP_LOAD_ELEM, target_reg, ptr_reg, 0xFFFFu, line);
                    p->last_expr_is_long = false;
                }
            } else if (sym && sym->elem_size == 1) {
                emit_instr(p->prog, OP_LOAD_ELEM_U8, target_reg, idx_reg, base_offset, line);
                p->last_expr_is_long = false;
            } else {
                emit_instr(p->prog, OP_LOAD_ELEM, target_reg, idx_reg, base_offset, line);
                p->last_expr_is_long = false;
            }
            return;
        }

        /* Struct member read: name.member */
        if (match(p, CTOK_DOT)) {
            consume(p, CTOK_IDENT, "Expected struct member name after '.'");
            char mname[32];
            strncpy(mname, p->previous.str_val, sizeof(mname) - 1);
            mname[sizeof(mname) - 1] = '\0';

            CSymbol *sym = find_symbol(p, name);
            if (!sym || sym->struct_id < 0 || sym->struct_id >= p->struct_count) {
                error_at(p, &p->previous, "Variable is not a struct");
                return;
            }
            CStructDef *sd = &p->structs[sym->struct_id];
            CStructMember *m = find_struct_member(sd, mname);
            if (!m) {
                error_at(p, &p->previous, "Unknown struct member");
                return;
            }
            if (m->elem_size == 4) {
                if (sym->is_stack || sym->is_stack_param) {
                    emit_instr(p->prog, OP_LOAD_STACK32, target_reg, 0,
                               (uint16_t)(sym->stack_offset + p->sp_bias + m->offset), line);
                } else {
                    emit_instr(p->prog, OP_LOAD_FIELD32, target_reg, 0,
                               (uint16_t)(sym->offset + m->offset), line);
                }
                p->last_expr_is_long = true;
            } else {
                uint8_t is_u8 = (m->elem_size == 1) ? 1 : 0;
                if (sym->is_stack || sym->is_stack_param) {
                    emit_instr(p->prog, OP_LOAD_STACK, target_reg, is_u8,
                               (uint16_t)(sym->stack_offset + p->sp_bias + m->offset), line);
                } else {
                    emit_instr(p->prog, OP_LOAD_FIELD, target_reg, is_u8,
                               (uint16_t)(sym->offset + m->offset), line);
                }
                p->last_expr_is_long = false;
            }
            return;
        }

        /* Identifier Variable or Function Address Reference */
        CSymbol *sym = find_symbol(p, name);
        if (sym) {
            if (sym->is_func) {
                CxCSymbol *cs = cxc_symbols_find(&p->prog->symbols, name);
                if (cs) cs->is_referenced = true;
                if (sym->func_entry_ip >= 0) {
                    emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, (uint16_t)sym->func_entry_ip, line);
                } else {
                    int ip = emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, 0, line);
                    add_fixup(p, name, ip, line);
                }
                return;
            }
            if (match(p, CTOK_ARROW)) {
                consume(p, CTOK_IDENT, "Expected struct member name after '->'");
                char mname[32];
                strncpy(mname, p->previous.str_val, sizeof(mname) - 1);
                mname[sizeof(mname) - 1] = '\0';
                if (sym->struct_id < 0 || sym->struct_id >= p->struct_count) {
                    error_at(p, &p->previous, "Pointer is not a struct pointer");
                    return;
                }
                CStructDef *sd = &p->structs[sym->struct_id];
                CStructMember *m = find_struct_member(sd, mname);
                if (!m) {
                    error_at(p, &p->previous, "Unknown struct member");
                    return;
                }
                uint8_t ptr_reg = 1;
                emit_load_var(p, sym, ptr_reg, line);
                if (m->offset > 0) {
                    uint8_t off_reg = (ptr_reg == 0) ? 1 : 0;
                    emit_instr(p->prog, OP_LOAD_IMM, off_reg, 0, m->offset, line);
                    emit_instr(p->prog, OP_ADD, ptr_reg, off_reg, 0, line);
                }
                if (m->elem_size == 4) {
                    emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
                    p->last_expr_is_long = true;
                } else if (m->elem_size == 1) {
                    emit_instr(p->prog, OP_LOAD_ELEM_U8, target_reg, ptr_reg, 0xFFFFu, line);
                    p->last_expr_is_long = false;
                } else {
                    emit_instr(p->prog, OP_LOAD_ELEM, target_reg, ptr_reg, 0xFFFFu, line);
                    p->last_expr_is_long = false;
                }
                p->last_ptr_elem_size = 0;
                return;
            }
            p->last_lvalue_sym = sym;
            emit_load_var(p, sym, target_reg, line);
            return;
        }
        CEnumConst *ec = find_enum_const(p, name);
        if (ec) {
            emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, (uint16_t)ec->value, line);
            p->last_expr_is_long = false;
            p->last_expr_is_unsigned = false;
            p->last_ptr_elem_size = 0;
            return;
        }
        if (find_func_sig(p, name) != NULL) {
            int ip = emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, 0, line);
            add_fixup(p, name, ip, line);
            return;
        }

        error_at(p, &p->previous, "Undefined variable");
        return;
    }

    if (match(p, CTOK_SIZEOF)) {
        consume(p, CTOK_LPAREN, "Expected '(' after sizeof");
        uint16_t sz = 2;
        if (match(p, CTOK_STRUCT)) {
            consume(p, CTOK_IDENT, "Expected struct tag in sizeof");
            CStructDef *sd = find_struct(p, p->previous.str_val);
            sz = sd ? sd->total_size : 2;
            if (match(p, CTOK_STAR)) {
                while (match(p, CTOK_STAR)) {}
                sz = 2;
            }
        } else if (is_type_keyword(p)) {
            CTypeKind tk = parse_type_specifier(p);
            sz = type_elem_size(tk);
            if (match(p, CTOK_STAR)) {
                while (match(p, CTOK_STAR)) {}
                sz = 2;
            }
        } else if (match(p, CTOK_IDENT)) {
            CSymbol *sym = find_symbol(p, p->previous.str_val);
            if (sym) {
                sz = (sym->array_len > 0) ? (uint16_t)(sym->array_len * sym->elem_size) : (uint16_t)sym->elem_size;
            }
        }
        consume(p, CTOK_RPAREN, "Expected ')' after sizeof");
        emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, sz, line);
        p->last_expr_is_long = false;
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    if (match(p, CTOK_LPAREN)) {
        if (is_type_keyword(p)) {
            bool cast_uns = false;
            bool cast_ptr_long = false;
            int cast_sid = -1;
            uint16_t cast_pelem_sz = 0;
            CTypeKind cast_type = parse_type_specifier_full(p, &cast_uns, &cast_ptr_long, &cast_sid, &cast_pelem_sz);
            consume(p, CTOK_RPAREN, "Expected ')' after cast type");
            parse_unary(p, target_reg);
            if (cast_type == C_TYPE_CHAR) {
                uint8_t mask_reg = (target_reg == 0) ? 1 : 0;
                emit_instr(p->prog, OP_LOAD_IMM, mask_reg, 0, 255, line);
                emit_instr(p->prog, OP_AND, target_reg, mask_reg, 0, line);
                p->last_expr_is_long = false;
            } else if (cast_type == C_TYPE_LONG) {
                if (!p->last_expr_is_long) {
                    emit_promote_to_long(p, target_reg, p->last_expr_is_unsigned, line);
                }
                p->last_expr_is_long = true;
            } else {
                p->last_expr_is_long = false;
            }
            p->last_expr_is_unsigned = cast_uns;
            p->last_ptr_target_is_long = cast_ptr_long;
            p->last_ptr_elem_size = (cast_type == C_TYPE_PTR) ? (cast_pelem_sz ? cast_pelem_sz : 1) : 0;
            p->last_ptr_struct_id = (cast_type == C_TYPE_PTR) ? cast_sid : -1;
            p->last_expr_is_u8 = false;
            return;
        }
        parse_expression(p, target_reg);
        consume(p, CTOK_RPAREN, "Expected ')' after expression");
        if (match(p, CTOK_ARROW)) {
            consume(p, CTOK_IDENT, "Expected struct member name after '->'");
            int sid = p->last_ptr_struct_id;
            if (sid < 0 || sid >= p->struct_count) {
                error_at(p, &p->previous, "Pointer is not a struct pointer");
                return;
            }
            CStructDef *sd = &p->structs[sid];
            CStructMember *m = find_struct_member(sd, p->previous.str_val);
            if (!m) { error_at(p, &p->previous, "Unknown struct member"); return; }
            uint8_t ptr_reg = 1;
            if (target_reg != ptr_reg) emit_instr(p->prog, OP_MOV, ptr_reg, target_reg, 0, line);
            if (m->offset > 0) {
                uint8_t off_reg = (ptr_reg == 0) ? 2 : 0;
                emit_instr(p->prog, OP_LOAD_IMM, off_reg, 0, m->offset, line);
                emit_instr(p->prog, OP_ADD, ptr_reg, off_reg, 0, line);
            }
            if (m->elem_size == 4) {
                emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
                p->last_expr_is_long = true;
            } else if (m->elem_size == 1) {
                emit_instr(p->prog, OP_LOAD_ELEM_U8, target_reg, ptr_reg, 0xFFFFu, line);
                p->last_expr_is_long = false;
            } else {
                emit_instr(p->prog, OP_LOAD_ELEM, target_reg, ptr_reg, 0xFFFFu, line);
                p->last_expr_is_long = false;
            }
            p->last_ptr_elem_size = 0;
            p->last_ptr_struct_id = -1;
        }
        return;
    }

    error_at(p, &p->current, "Expected expression");
    advance(p);
}

static void parse_unary(CParser *p, uint8_t target_reg) {
    int line = p->current.line;

    if (match(p, CTOK_MINUS)) {
        parse_unary(p, target_reg);
        uint8_t zero_reg = (target_reg == 0) ? 1 : 0;
        emit_instr(p->prog, OP_LOAD_IMM, zero_reg, 0, 0, line);
        if (p->last_expr_is_long) {
            emit_instr(p->prog, OP_LOAD_IMM32_HI, zero_reg, 0, 0, line);
            emit_instr(p->prog, OP_SUB32, zero_reg, target_reg, 0, line);
            emit_instr(p->prog, OP_MOV32, target_reg, zero_reg, 0, line);
        } else {
            emit_instr(p->prog, OP_SUB, zero_reg, target_reg, 0, line);
            emit_instr(p->prog, OP_MOV, target_reg, zero_reg, 0, line);
        }
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    if (match(p, CTOK_BANG)) {
        parse_unary(p, target_reg);
        if (p->last_expr_is_long) {
            emit_instr(p->prog, OP_NOT32, target_reg, target_reg, 0, line);
            p->last_expr_is_long = false;
        } else {
            emit_instr(p->prog, OP_NOT, target_reg, target_reg, 0, line);
        }
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    if (match(p, CTOK_TILDE)) {
        parse_unary(p, target_reg);
        uint8_t mask_reg = (target_reg == 0) ? 1 : 0;
        emit_instr(p->prog, OP_LOAD_IMM, mask_reg, 0, 0xFFFF, line);
        if (p->last_expr_is_long) {
            emit_instr(p->prog, OP_LOAD_IMM32_HI, mask_reg, 0, 0xFFFF, line);
            emit_instr(p->prog, OP_XOR32, target_reg, mask_reg, 0, line);
        } else {
            emit_instr(p->prog, OP_XOR, target_reg, mask_reg, 0, line);
        }
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    if (match(p, CTOK_STAR)) {
        /* Pointer dereference: *ptr */
        uint8_t ptr_reg = 1;
        p->last_ptr_target_is_long = false;
        parse_unary(p, ptr_reg);
        if (p->last_ptr_target_is_long) {
            emit_instr(p->prog, OP_LOAD_ELEM32, target_reg, ptr_reg, 0, line);
            p->last_expr_is_long = true;
            p->last_ptr_target_is_long = false;
        } else {
            emit_instr(p->prog, OP_LOAD_ELEM, target_reg, ptr_reg, 0xFFFFu, line);
            p->last_expr_is_long = false;
        }
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    if (match(p, CTOK_AMP)) {
        /* Address-of: &var or &func */
        consume(p, CTOK_IDENT, "Expected identifier after '&'");
        CSymbol *sym = find_symbol(p, p->previous.str_val);
        if (sym && sym->is_func) {
            CxCSymbol *cs = cxc_symbols_find(&p->prog->symbols, sym->name);
            if (cs) cs->is_referenced = true;
            if (sym->func_entry_ip >= 0) {
                emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, (uint16_t)sym->func_entry_ip, line);
            } else {
                int ip = emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, 0, line);
                add_fixup(p, sym->name, ip, line);
            }
            return;
        }
        if (!sym && find_func_sig(p, p->previous.str_val) != NULL) {
            int ip = emit_instr(p->prog, OP_LOAD_IMM, target_reg, 1, 0, line);
            add_fixup(p, p->previous.str_val, ip, line);
            return;
        }
        if (sym && (sym->is_stack || sym->is_stack_param)) {
            uint16_t off = (uint16_t)(sym->stack_offset + p->sp_bias);
            uint8_t tmp_reg = (target_reg == 0) ? 1 : 0;
            emit_instr(p->prog, OP_LOAD_ZP, target_reg, 0, (uint16_t)p->prog->zp_sp, line);
            if (off > 0) {
                emit_instr(p->prog, OP_LOAD_IMM, tmp_reg, 0, off, line);
                emit_instr(p->prog, OP_ADD, target_reg, tmp_reg, 0, line);
            }
            return;
        }
        if (sym && sym->is_zp) {
            emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, (uint16_t)sym->zp_addr, line);
            return;
        }
        if (sym && !sym->is_func) {
            emit_instr(p->prog, OP_LOAD_IMM, target_reg, 2, sym->offset, line);
            return;
        }
        emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, 0, line);
        return;
    }

    if (match(p, CTOK_PLUS_PLUS) || match(p, CTOK_MINUS_MINUS)) {
        CTokenType op = p->previous.type;
        parse_unary(p, target_reg);
        CSymbol *sym = p->last_lvalue_sym;
        if (!sym) {
            error_at(p, &p->previous, "lvalue required as increment/decrement operand");
            return;
        }
        uint8_t one_reg = (uint8_t)((target_reg + 1) % 8);
        emit_instr(p->prog, OP_LOAD_IMM, one_reg, 0, 1, line);
        emit_instr(p->prog, (op == CTOK_PLUS_PLUS) ? OP_ADD : OP_SUB, target_reg, one_reg, 0, line);
        emit_store_var(p, sym, target_reg, line);
        return;
    }

    if (match(p, CTOK_SIZEOF)) {
        consume(p, CTOK_LPAREN, "Expected '(' after sizeof");
        int sz = 2;
        if (is_type_keyword(p)) {
            int sid = -1;
            CTypeKind k = parse_type_specifier_full(p, NULL, NULL, &sid, NULL);
            if (k == C_TYPE_STRUCT && sid >= 0 && sid < p->struct_count) {
                sz = p->structs[sid].total_size;
            } else {
                sz = type_elem_size(k);
            }
        } else if (match(p, CTOK_IDENT)) {
            CSymbol *sym = find_symbol(p, p->previous.str_val);
            if (sym && sym->type == C_TYPE_ARRAY) {
                sz = sym->array_len * (sym->elem_size ? sym->elem_size : 2);
            } else if (sym && sym->type == C_TYPE_STRUCT && sym->struct_id >= 0 && sym->struct_id < p->struct_count) {
                sz = p->structs[sym->struct_id].total_size;
            } else if (sym) {
                sz = sym->elem_size ? sym->elem_size : 2;
            }
        }
        consume(p, CTOK_RPAREN, "Expected ')' after sizeof argument");
        emit_instr(p->prog, OP_LOAD_IMM, target_reg, 0, (uint16_t)sz, line);
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
        return;
    }

    parse_primary(p, target_reg);

    /* Postfix ++ / -- */
    if (match(p, CTOK_PLUS_PLUS) || match(p, CTOK_MINUS_MINUS)) {
        CTokenType op = p->previous.type;
        CSymbol *sym = p->last_lvalue_sym;
        if (!sym) {
            error_at(p, &p->previous, "lvalue required as increment/decrement operand");
            return;
        }
        uint8_t one_reg = (uint8_t)((target_reg + 1) % 8);
        uint8_t orig_reg = (uint8_t)((target_reg + 2) % 8);
        if (orig_reg == one_reg) orig_reg = (uint8_t)((target_reg + 3) % 8);
        emit_instr(p->prog, OP_MOV, orig_reg, target_reg, 0, line);
        emit_instr(p->prog, OP_LOAD_IMM, one_reg, 0, 1, line);
        if (op == CTOK_PLUS_PLUS) {
            emit_instr(p->prog, OP_ADD, target_reg, one_reg, 0, line);
        } else {
            emit_instr(p->prog, OP_SUB, target_reg, one_reg, 0, line);
        }

        /* Write back updated value to the variable */
        emit_store_var(p, sym, target_reg, line);
        emit_instr(p->prog, OP_MOV, target_reg, orig_reg, 0, line);
    }
}

static void parse_multiplicative(CParser *p, uint8_t target_reg) {
    parse_unary(p, target_reg);
    while (check(p, CTOK_STAR) || check(p, CTOK_SLASH) || check(p, CTOK_PERCENT)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        advance(p);
        CTokenType op = p->previous.type;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_unary(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            CxCOpcode cop = (op == CTOK_STAR) ? OP_MUL32 : ((op == CTOK_SLASH) ? OP_DIV32 : OP_MOD32);
            emit_instr(p->prog, cop, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_expr_is_unsigned = (lhs_uns || rhs_uns);
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            CxCOpcode cop = (op == CTOK_STAR) ? OP_MUL : ((op == CTOK_SLASH) ? OP_DIV : OP_MOD);
            emit_instr(p->prog, cop, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_additive(CParser *p, uint8_t target_reg) {
    parse_multiplicative(p, target_reg);
    while (check(p, CTOK_PLUS) || check(p, CTOK_MINUS)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        uint16_t lhs_ptr_sz = p->last_ptr_elem_size;
        int lhs_ptr_sid = p->last_ptr_struct_id;
        advance(p);
        CTokenType op = p->previous.type;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_multiplicative(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_ptr_sz > 1 && !rhs_long && !lhs_long) {
            if (lhs_ptr_sz == 2 || lhs_ptr_sz == 4 || lhs_ptr_sz == 8) {
                int shifts = (lhs_ptr_sz == 2) ? 1 : ((lhs_ptr_sz == 4) ? 2 : 3);
                for (int s = 0; s < shifts; s++) {
                    emit_instr(p->prog, OP_SHL, rhs_reg, 0, 1, p->previous.line);
                }
            } else {
                uint8_t sc_reg = (rhs_reg == 0) ? 1 : (rhs_reg + 1);
                if (sc_reg == target_reg) sc_reg = 2;
                emit_instr(p->prog, OP_LOAD_IMM, sc_reg, 0, lhs_ptr_sz, p->previous.line);
                emit_instr(p->prog, OP_MUL, rhs_reg, sc_reg, 0, p->previous.line);
            }
        }
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            emit_instr(p->prog, (op == CTOK_PLUS) ? OP_ADD32 : OP_SUB32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_expr_is_unsigned = (lhs_uns || rhs_uns);
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, (op == CTOK_PLUS) ? OP_ADD : OP_SUB, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = lhs_ptr_sz;
            p->last_ptr_target_is_long = (lhs_ptr_sz == 4);
            p->last_ptr_struct_id = lhs_ptr_sid;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_shift(CParser *p, uint8_t target_reg) {
    parse_additive(p, target_reg);
    while (check(p, CTOK_LSHIFT) || check(p, CTOK_RSHIFT)) {
        bool lhs_long = p->last_expr_is_long;
        advance(p);
        CTokenType op = p->previous.type;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_additive(p, rhs_reg);
        if (lhs_long) {
            emit_instr(p->prog, (op == CTOK_LSHIFT) ? OP_SHL32 : OP_SHR32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, (op == CTOK_LSHIFT) ? OP_SHL : OP_SHR, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_relational(CParser *p, uint8_t target_reg) {
    parse_shift(p, target_reg);
    while (check(p, CTOK_LT) || check(p, CTOK_LT_EQ) ||
           check(p, CTOK_GT) || check(p, CTOK_GT_EQ)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        advance(p);
        CTokenType op = p->previous.type;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_shift(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        bool is_uns = (lhs_uns || rhs_uns);
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            CxCOpcode cop;
            if (is_uns) {
                cop = (op == CTOK_LT) ? OP_CMP_LT32 :
                      ((op == CTOK_LT_EQ) ? OP_CMP_LE32 :
                      ((op == CTOK_GT) ? OP_CMP_GT32 : OP_CMP_GE32));
            } else {
                cop = (op == CTOK_LT) ? OP_CMP_SLT32 :
                      ((op == CTOK_LT_EQ) ? OP_CMP_SLE32 :
                      ((op == CTOK_GT) ? OP_CMP_SGT32 : OP_CMP_SGE32));
            }
            emit_instr(p->prog, cop, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_expr_is_unsigned = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            CxCOpcode cop;
            if (is_uns) {
                cop = (op == CTOK_LT) ? OP_CMP_LT :
                      ((op == CTOK_LT_EQ) ? OP_CMP_LE :
                      ((op == CTOK_GT) ? OP_CMP_GT : OP_CMP_GE));
            } else {
                cop = (op == CTOK_LT) ? OP_CMP_SLT :
                      ((op == CTOK_LT_EQ) ? OP_CMP_SLE :
                      ((op == CTOK_GT) ? OP_CMP_SGT : OP_CMP_SGE));
            }
            emit_instr(p->prog, cop, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_expr_is_unsigned = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_equality(CParser *p, uint8_t target_reg) {
    parse_relational(p, target_reg);
    while (check(p, CTOK_EQ_EQ) || check(p, CTOK_BANG_EQ)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        advance(p);
        CTokenType op = p->previous.type;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_relational(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            emit_instr(p->prog, (op == CTOK_EQ_EQ) ? OP_CMP_EQ32 : OP_CMP_NE32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, (op == CTOK_EQ_EQ) ? OP_CMP_EQ : OP_CMP_NE, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_bitwise_and(CParser *p, uint8_t target_reg) {
    parse_equality(p, target_reg);
    while (match(p, CTOK_AMP)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_equality(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            emit_instr(p->prog, OP_AND32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, OP_AND, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_bitwise_xor(CParser *p, uint8_t target_reg) {
    parse_bitwise_and(p, target_reg);
    while (match(p, CTOK_CARET)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_bitwise_and(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            emit_instr(p->prog, OP_XOR32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, OP_XOR, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_bitwise_or(CParser *p, uint8_t target_reg) {
    parse_bitwise_xor(p, target_reg);
    while (match(p, CTOK_PIPE)) {
        bool lhs_long = p->last_expr_is_long;
        bool lhs_uns  = p->last_expr_is_unsigned;
        uint8_t rhs_reg = (target_reg == 0) ? 1 : (target_reg + 1);
        parse_bitwise_xor(p, rhs_reg);
        bool rhs_long = p->last_expr_is_long;
        bool rhs_uns  = p->last_expr_is_unsigned;
        if (lhs_long || rhs_long) {
            if (!lhs_long) emit_promote_to_long(p, target_reg, lhs_uns, p->previous.line);
            if (!rhs_long) emit_promote_to_long(p, rhs_reg, rhs_uns, p->previous.line);
            emit_instr(p->prog, OP_OR32, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = true;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        } else {
            emit_instr(p->prog, OP_OR, target_reg, rhs_reg, 0, p->previous.line);
            p->last_expr_is_long = false;
            p->last_ptr_elem_size = 0;
            p->last_expr_is_u8 = false;
        }
    }
}

static void parse_logical_and(CParser *p, uint8_t target_reg) {
    parse_bitwise_or(p, target_reg);
    while (match(p, CTOK_AMP_AMP)) {
        /* Short-circuit logical AND */
        int jz_ip = emit_instr(p->prog, p->last_expr_is_long ? OP_JZ32 : OP_JZ, target_reg, 0, 0, p->previous.line);
        parse_bitwise_or(p, target_reg);
        /* Normalize boolean */
        uint8_t zero_reg = (target_reg == 0) ? 1 : 0;
        emit_instr(p->prog, OP_LOAD_IMM, zero_reg, 0, 0, p->previous.line);
        emit_instr(p->prog, OP_CMP_NE, target_reg, zero_reg, 0, p->previous.line);
        p->prog->code[jz_ip].imm_or_offset = (uint16_t)p->prog->code_len;
        p->last_expr_is_long = false;
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
    }
}

static void parse_logical_or(CParser *p, uint8_t target_reg) {
    parse_logical_and(p, target_reg);
    while (match(p, CTOK_PIPE_PIPE)) {
        /* Short-circuit logical OR */
        int jnz_ip = emit_instr(p->prog, p->last_expr_is_long ? OP_JNZ32 : OP_JNZ, target_reg, 0, 0, p->previous.line);
        parse_logical_and(p, target_reg);
        /* Normalize boolean */
        uint8_t zero_reg = (target_reg == 0) ? 1 : 0;
        emit_instr(p->prog, OP_LOAD_IMM, zero_reg, 0, 0, p->previous.line);
        emit_instr(p->prog, OP_CMP_NE, target_reg, zero_reg, 0, p->previous.line);
        p->prog->code[jnz_ip].imm_or_offset = (uint16_t)p->prog->code_len;
        p->last_expr_is_long = false;
        p->last_ptr_elem_size = 0;
        p->last_expr_is_u8 = false;
    }
}

static void parse_conditional(CParser *p, uint8_t target_reg) {
    parse_logical_or(p, target_reg);
    if (match(p, CTOK_QUESTION)) {
        int line = p->previous.line;
        int jz_ip = emit_instr(p->prog, p->last_expr_is_long ? OP_JZ32 : OP_JZ, target_reg, 0, 0, line);
        parse_expression(p, target_reg);
        bool then_long = p->last_expr_is_long;
        int jmp_end = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);
        p->prog->code[jz_ip].imm_or_offset = (uint16_t)p->prog->code_len;
        consume(p, CTOK_COLON, "Expected ':' in ternary expression");
        parse_conditional(p, target_reg);
        if (then_long && !p->last_expr_is_long) {
            emit_promote_to_long(p, target_reg, p->last_expr_is_unsigned, line);
            p->last_expr_is_long = true;
        }
        p->prog->code[jmp_end].imm_or_offset = (uint16_t)p->prog->code_len;
    }
}

static bool ir_range_clobbers_reg(const CxCProgram *prog, int start_ip, int end_ip, uint8_t reg) {
    for (int ip = start_ip; ip < end_ip; ip++) {
        const CxCInstr *in = &prog->code[ip];
        if (in->opcode == OP_NOP) continue;
        if (in->r_dst == reg) return true;
        if (in->opcode == OP_CALL_INTERNAL || in->opcode == OP_CALL_IND ||
            in->opcode == OP_CALL_CODEX || in->opcode == OP_RAW_ASM ||
            in->opcode == OP_MUL || in->opcode == OP_DIV || in->opcode == OP_MOD ||
            in->opcode == OP_MUL32 || in->opcode == OP_DIV32 || in->opcode == OP_MOD32) {
            return true;
        }
        if ((in->opcode == OP_CMP_LE || in->opcode == OP_CMP_GT ||
             in->opcode == OP_CMP_SLE || in->opcode == OP_CMP_SGT) && in->r_src == reg) {
            return true;
        }
    }
    return false;
}

static void insert_push_tmp_before(CxCProgram *prog, int insert_ip, uint8_t reg, int line) {
    if (!prog || prog->code_len >= CXC_MAX_CODE_SIZE) return;
    if (insert_ip < 0 || insert_ip > prog->code_len) return;
    for (int i = prog->code_len; i > insert_ip; i--) {
        prog->code[i] = prog->code[i - 1];
    }
    prog->code_len++;
    prog->code[insert_ip].opcode = OP_PUSH_TMP;
    prog->code[insert_ip].r_dst = reg;
    prog->code[insert_ip].r_src = 0;
    prog->code[insert_ip].imm_or_offset = 0;
    prog->code[insert_ip].line = line;
    for (int i = 0; i < prog->code_len; i++) {
        if (i == insert_ip) continue;
        CxCOpcode op = prog->code[i].opcode;
        if ((op == OP_JMP || op == OP_JZ || op == OP_JNZ || op == OP_JZ32 || op == OP_JNZ32 || op == OP_CALL_INTERNAL) &&
            prog->code[i].imm_or_offset >= (uint16_t)insert_ip) {
            prog->code[i].imm_or_offset++;
        }
    }
}

static void parse_assignment(CParser *p, uint8_t target_reg) {
    int line = p->current.line;

    /* Check for identifier assignment: name = expr, name += expr, name -= expr, name[idx] = expr */
    if (check(p, CTOK_IDENT)) {
        CLexer saved_lex = p->lexer;
        CToken saved_curr = p->current;
        CToken saved_prev = p->previous;
        int saved_code_len = p->prog->code_len;
        int saved_fixups = p->fixup_count;
        int saved_sp_bias = p->sp_bias;

        char name[32];
        strncpy(name, p->current.str_val, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        advance(p);

        if (match(p, CTOK_LBRACKET)) {
            uint8_t idx_reg = 1;
            parse_expression(p, idx_reg);
            if (match(p, CTOK_RBRACKET)) {
                CSymbol *sym = find_symbol(p, name);
                if (match(p, CTOK_DOT) && sym && sym->struct_id >= 0 && sym->struct_id < p->struct_count) {
                    consume(p, CTOK_IDENT, "Expected struct member name after '.'");
                    CStructDef *sd = &p->structs[sym->struct_id];
                    CStructMember *m = find_struct_member(sd, p->previous.str_val);
                    if (!m) { error_at(p, &saved_curr, "Unknown struct member"); return; }
                    if (match(p, CTOK_ASSIGN)) {
                        uint8_t val_reg = 0;
                        int rhs_start = p->prog->code_len;
                        parse_assignment(p, val_reg);
                        if (ir_range_clobbers_reg(p->prog, rhs_start, p->prog->code_len, idx_reg)) {
                            insert_push_tmp_before(p->prog, rhs_start, idx_reg, line);
                            emit_instr(p->prog, OP_POP_TMP, idx_reg, 0, 0, line);
                            for (int f = 0; f < p->fixup_count; f++) {
                                if (p->fixups[f].instr_ip >= rhs_start) p->fixups[f].instr_ip++;
                            }
                        }
                        uint8_t ptr_reg = 2;
                        emit_array_elem_addr(p, sym, idx_reg, m->offset, ptr_reg, line);
                        if (m->elem_size == 4) {
                            if (!p->last_expr_is_long) emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
                            emit_instr(p->prog, OP_STORE_ELEM32, val_reg, ptr_reg, 0, line);
                        } else if (m->elem_size == 1) {
                            emit_instr(p->prog, OP_STORE_ELEM_U8, ptr_reg, val_reg, 0xFFFFu, line);
                        } else {
                            emit_instr(p->prog, OP_STORE_ELEM, ptr_reg, val_reg, 0xFFFFu, line);
                        }
                        if (target_reg != val_reg) emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
                        return;
                    }
                } else if (match(p, CTOK_ASSIGN)) {
                    uint8_t val_reg = 0;
                    int rhs_start = p->prog->code_len;
                    parse_assignment(p, val_reg);
                    if (ir_range_clobbers_reg(p->prog, rhs_start, p->prog->code_len, idx_reg)) {
                        insert_push_tmp_before(p->prog, rhs_start, idx_reg, line);
                        emit_instr(p->prog, OP_POP_TMP, idx_reg, 0, 0, line);
                        for (int f = 0; f < p->fixup_count; f++) {
                            if (p->fixups[f].instr_ip >= rhs_start) p->fixups[f].instr_ip++;
                        }
                    }
                    uint16_t base_offset = sym ? sym->offset : 0;
                    if (sym && sym->elem_size == 4) {
                        if (!p->last_expr_is_long) emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
                        uint8_t ptr_reg = 2;
                        emit_array_elem_addr(p, sym, idx_reg, 0, ptr_reg, line);
                        emit_instr(p->prog, OP_STORE_ELEM32, val_reg, ptr_reg, 0, line);
                    } else if (sym && (sym->is_stack || sym->type == C_TYPE_PTR)) {
                        uint8_t ptr_reg = 2;
                        emit_array_elem_addr(p, sym, idx_reg, 0, ptr_reg, line);
                        uint16_t esz = (sym->type == C_TYPE_PTR) ? (sym->ptr_elem_size ? sym->ptr_elem_size : 1) : sym->elem_size;
                        if (esz == 4) {
                            if (!p->last_expr_is_long) emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
                            emit_instr(p->prog, OP_STORE_ELEM32, val_reg, ptr_reg, 0, line);
                        } else {
                            emit_instr(p->prog, (esz == 1) ? OP_STORE_ELEM_U8 : OP_STORE_ELEM, ptr_reg, val_reg, 0xFFFFu, line);
                        }
                    } else if (sym && sym->elem_size == 1) {
                        emit_instr(p->prog, OP_STORE_ELEM_U8, val_reg, idx_reg, base_offset, line);
                    } else {
                        emit_instr(p->prog, OP_STORE_ELEM, val_reg, idx_reg, base_offset, line);
                    }
                    if (target_reg != val_reg) {
                        emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
                    }
                    return;
                }
            }
        } else if (match(p, CTOK_ARROW)) {
            consume(p, CTOK_IDENT, "Expected struct member name after '->'");
            char mname[32];
            strncpy(mname, p->previous.str_val, sizeof(mname) - 1);
            mname[sizeof(mname) - 1] = '\0';
            if (match(p, CTOK_ASSIGN)) {
                CSymbol *sym = find_symbol(p, name);
                if (!sym || sym->struct_id < 0 || sym->struct_id >= p->struct_count) {
                    error_at(p, &saved_curr, "Pointer is not a struct pointer");
                    return;
                }
                CStructDef *sd = &p->structs[sym->struct_id];
                CStructMember *m = find_struct_member(sd, mname);
                if (!m) {
                    error_at(p, &saved_curr, "Unknown struct member");
                    return;
                }
                uint8_t val_reg = 0;
                parse_assignment(p, val_reg);
                uint8_t ptr_reg = 1;
                emit_load_var(p, sym, ptr_reg, line);
                if (m->offset > 0) {
                    uint8_t off_reg = 2;
                    emit_instr(p->prog, OP_LOAD_IMM, off_reg, 0, m->offset, line);
                    emit_instr(p->prog, OP_ADD, ptr_reg, off_reg, 0, line);
                }
                if (m->elem_size == 4) {
                    if (!p->last_expr_is_long) emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
                    emit_instr(p->prog, OP_STORE_ELEM32, val_reg, ptr_reg, 0, line);
                } else if (m->elem_size == 1) {
                    emit_instr(p->prog, OP_STORE_ELEM_U8, ptr_reg, val_reg, 0xFFFFu, line);
                } else {
                    emit_instr(p->prog, OP_STORE_ELEM, ptr_reg, val_reg, 0xFFFFu, line);
                }
                if (target_reg != val_reg) emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
                return;
            }
        } else if (match(p, CTOK_DOT)) {
            consume(p, CTOK_IDENT, "Expected struct member name after '.'");
            char mname[32];
            strncpy(mname, p->previous.str_val, sizeof(mname) - 1);
            mname[sizeof(mname) - 1] = '\0';
            if (match(p, CTOK_ASSIGN) || match(p, CTOK_PLUS_ASSIGN) || match(p, CTOK_MINUS_ASSIGN)) {
                CTokenType op = p->previous.type;
                CSymbol *sym = find_symbol(p, name);
                if (!sym || sym->struct_id < 0 || sym->struct_id >= p->struct_count) {
                    error_at(p, &saved_curr, "Variable is not a struct");
                    return;
                }
                CStructDef *sd = &p->structs[sym->struct_id];
                CStructMember *m = find_struct_member(sd, mname);
                if (!m) {
                    error_at(p, &saved_curr, "Unknown struct member");
                    return;
                }
                uint8_t is_u8 = (m->elem_size == 1) ? 1 : 0;
                uint8_t val_reg = 0;
                parse_assignment(p, val_reg);
                if (op == CTOK_PLUS_ASSIGN) {
                    uint8_t cur_reg = 1;
                    if (sym->is_stack || sym->is_stack_param) {
                        emit_instr(p->prog, OP_LOAD_STACK, cur_reg, is_u8,
                                   (uint16_t)(sym->stack_offset + p->sp_bias + m->offset), line);
                    } else {
                        emit_instr(p->prog, OP_LOAD_FIELD, cur_reg, is_u8,
                                   (uint16_t)(sym->offset + m->offset), line);
                    }
                    emit_instr(p->prog, OP_ADD, val_reg, cur_reg, 0, line);
                } else if (op == CTOK_MINUS_ASSIGN) {
                    uint8_t cur_reg = 1;
                    if (sym->is_stack || sym->is_stack_param) {
                        emit_instr(p->prog, OP_LOAD_STACK, cur_reg, is_u8,
                                   (uint16_t)(sym->stack_offset + p->sp_bias + m->offset), line);
                    } else {
                        emit_instr(p->prog, OP_LOAD_FIELD, cur_reg, is_u8,
                                   (uint16_t)(sym->offset + m->offset), line);
                    }
                    emit_instr(p->prog, OP_SUB, cur_reg, val_reg, 0, line);
                    emit_instr(p->prog, OP_MOV, val_reg, cur_reg, 0, line);
                }
                if (sym->is_stack || sym->is_stack_param) {
                    emit_instr(p->prog, OP_STORE_STACK, val_reg, is_u8,
                               (uint16_t)(sym->stack_offset + p->sp_bias + m->offset), line);
                } else {
                    emit_instr(p->prog, OP_STORE_FIELD, val_reg, is_u8,
                               (uint16_t)(sym->offset + m->offset), line);
                }
                if (target_reg != val_reg) {
                    emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
                }
                return;
            }
        } else if (match(p, CTOK_ASSIGN) || match(p, CTOK_PLUS_ASSIGN) || match(p, CTOK_MINUS_ASSIGN) ||
                   match(p, CTOK_STAR_ASSIGN) || match(p, CTOK_SLASH_ASSIGN) || match(p, CTOK_PERCENT_ASSIGN) ||
                   match(p, CTOK_AMP_ASSIGN) || match(p, CTOK_PIPE_ASSIGN) || match(p, CTOK_CARET_ASSIGN) ||
                   match(p, CTOK_LSHIFT_ASSIGN) || match(p, CTOK_RSHIFT_ASSIGN)) {
            CTokenType op = p->previous.type;
            CSymbol *sym = find_symbol(p, name);
            if (!sym) {
                error_at(p, &saved_curr, "Assignment to undeclared variable");
                return;
            }

            uint8_t val_reg = 0;
            parse_assignment(p, val_reg);
            bool rhs_long = p->last_expr_is_long;
            bool rhs_uns  = p->last_expr_is_unsigned;
            if (op != CTOK_ASSIGN) {
                uint8_t cur_reg = 1;
                emit_load_var(p, sym, cur_reg, line);
                bool lhs_long = (sym->elem_size == 4);
                uint16_t ptr_sz = (sym->type == C_TYPE_PTR) ? sym->ptr_elem_size : 0;
                if (ptr_sz > 1 && (op == CTOK_PLUS_ASSIGN || op == CTOK_MINUS_ASSIGN) && !rhs_long) {
                    if (ptr_sz == 2 || ptr_sz == 4 || ptr_sz == 8) {
                        int sh = (ptr_sz == 2) ? 1 : ((ptr_sz == 4) ? 2 : 3);
                        for (int s = 0; s < sh; s++) emit_instr(p->prog, OP_SHL, val_reg, 0, 1, line);
                    } else {
                        emit_instr(p->prog, OP_LOAD_IMM, 2, 0, ptr_sz, line);
                        emit_instr(p->prog, OP_MUL, val_reg, 2, 0, line);
                    }
                }
                if (lhs_long || rhs_long) {
                    if (!lhs_long) emit_promote_to_long(p, cur_reg, sym->is_unsigned, line);
                    if (!rhs_long) emit_promote_to_long(p, val_reg, rhs_uns, line);
                    CxCOpcode cop = OP_ADD32;
                    switch (op) {
                        case CTOK_PLUS_ASSIGN:   cop = OP_ADD32; break;
                        case CTOK_MINUS_ASSIGN:  cop = OP_SUB32; break;
                        case CTOK_STAR_ASSIGN:   cop = OP_MUL32; break;
                        case CTOK_SLASH_ASSIGN:  cop = OP_DIV32; break;
                        case CTOK_PERCENT_ASSIGN:cop = OP_MOD32; break;
                        case CTOK_AMP_ASSIGN:    cop = OP_AND32; break;
                        case CTOK_PIPE_ASSIGN:   cop = OP_OR32;  break;
                        case CTOK_CARET_ASSIGN:  cop = OP_XOR32; break;
                        case CTOK_LSHIFT_ASSIGN: cop = OP_SHL32; break;
                        case CTOK_RSHIFT_ASSIGN: cop = OP_SHR32; break;
                        default: break;
                    }
                    emit_instr(p->prog, cop, cur_reg, val_reg, 0, line);
                    emit_instr(p->prog, OP_MOV32, val_reg, cur_reg, 0, line);
                    p->last_expr_is_long = true;
                } else {
                    CxCOpcode cop = OP_ADD;
                    switch (op) {
                        case CTOK_PLUS_ASSIGN:   cop = OP_ADD; break;
                        case CTOK_MINUS_ASSIGN:  cop = OP_SUB; break;
                        case CTOK_STAR_ASSIGN:   cop = OP_MUL; break;
                        case CTOK_SLASH_ASSIGN:  cop = OP_DIV; break;
                        case CTOK_PERCENT_ASSIGN:cop = OP_MOD; break;
                        case CTOK_AMP_ASSIGN:    cop = OP_AND; break;
                        case CTOK_PIPE_ASSIGN:   cop = OP_OR;  break;
                        case CTOK_CARET_ASSIGN:  cop = OP_XOR; break;
                        case CTOK_LSHIFT_ASSIGN: cop = OP_SHL; break;
                        case CTOK_RSHIFT_ASSIGN: cop = OP_SHR; break;
                        default: break;
                    }
                    emit_instr(p->prog, cop, cur_reg, val_reg, 0, line);
                    emit_instr(p->prog, OP_MOV, val_reg, cur_reg, 0, line);
                    p->last_expr_is_long = false;
                }
            }
            emit_store_var(p, sym, val_reg, line);
            if (target_reg != val_reg) {
                emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
            }
            return;
        }

        /* Not an assignment; backtrack (also roll back IR emitted by the
           speculative index parse, whose side effects must not fire twice) */
        p->lexer    = saved_lex;
        p->current  = saved_curr;
        p->previous = saved_prev;
        p->prog->code_len = saved_code_len;
        p->fixup_count = saved_fixups;
        p->sp_bias = saved_sp_bias;
    } else if (check(p, CTOK_STAR)) {
        /* Pointer write: *ptr = val */
        CLexer saved_lex = p->lexer;
        CToken saved_curr = p->current;
        CToken saved_prev = p->previous;
        int saved_code_len = p->prog->code_len;
        int saved_fixups = p->fixup_count;
        int saved_sp_bias = p->sp_bias;

        advance(p);
        uint8_t ptr_reg = 1;
        p->last_ptr_target_is_long = false;
        parse_unary(p, ptr_reg);
        bool ptr_long = p->last_ptr_target_is_long;
        if (match(p, CTOK_ASSIGN)) {
            uint8_t val_reg = 0;
            parse_assignment(p, val_reg);
            if (ptr_long) {
                if (!p->last_expr_is_long) emit_promote_to_long(p, val_reg, p->last_expr_is_unsigned, line);
                emit_instr(p->prog, OP_STORE_ELEM32, val_reg, ptr_reg, 0, line);
            } else if (p->last_ptr_elem_size == 1) {
                emit_instr(p->prog, OP_STORE_ELEM_U8, ptr_reg, val_reg, 0xFFFFu, line);
            } else {
                emit_instr(p->prog, OP_STORE_ELEM, ptr_reg, val_reg, 0xFFFFu, line);
            }
            if (target_reg != val_reg) {
                emit_instr(p->prog, OP_MOV, target_reg, val_reg, 0, line);
            }
            return;
        }

        /* Not a pointer assignment; backtrack (roll back speculative IR too) */
        p->lexer    = saved_lex;
        p->current  = saved_curr;
        p->previous = saved_prev;
        p->prog->code_len = saved_code_len;
        p->fixup_count = saved_fixups;
        p->sp_bias = saved_sp_bias;
    }

    parse_conditional(p, target_reg);
}

static void parse_expression(CParser *p, uint8_t target_reg) {
    parse_assignment(p, target_reg);
    while (match(p, CTOK_COMMA)) {
        parse_assignment(p, target_reg);
    }
}

/* =========================================================================
 * Statement & Block Parsing
 * ========================================================================= */

static void parse_if_statement(CParser *p) {
    int line = p->previous.line;
    consume(p, CTOK_LPAREN, "Expected '(' after 'if'");
    parse_expression(p, 0); /* condition evaluated in r0 */
    consume(p, CTOK_RPAREN, "Expected ')' after if condition");

    int jz_ip = emit_instr(p->prog, p->last_expr_is_long ? OP_JZ32 : OP_JZ, 0, 0, 0, line);
    parse_statement(p);

    if (match(p, CTOK_ELSE)) {
        int jmp_ip = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);
        p->prog->code[jz_ip].imm_or_offset = (uint16_t)p->prog->code_len;
        parse_statement(p);
        p->prog->code[jmp_ip].imm_or_offset = (uint16_t)p->prog->code_len;
    } else {
        p->prog->code[jz_ip].imm_or_offset = (uint16_t)p->prog->code_len;
    }
}

static void parse_while_statement(CParser *p) {
    int line = p->previous.line;
    consume(p, CTOK_LPAREN, "Expected '(' after 'while'");

    int loop_start = p->prog->code_len;

    parse_expression(p, 0); /* condition evaluated in r0 */
    consume(p, CTOK_RPAREN, "Expected ')' after while condition");

    int jz_ip = emit_instr(p->prog, p->last_expr_is_long ? OP_JZ32 : OP_JZ, 0, 0, 0, line);
    push_loop_ctx(p, true);
    parse_statement(p);
    emit_instr(p->prog, OP_JMP, 0, 0, (uint16_t)loop_start, line);
    uint16_t exit_ip = (uint16_t)p->prog->code_len;
    p->prog->code[jz_ip].imm_or_offset = exit_ip;
    pop_loop_ctx(p, exit_ip, (uint16_t)loop_start);
}

static void parse_for_statement(CParser *p) {
    int line = p->previous.line;
    int saved_scope = p->current_scope;
    p->current_scope++;
    consume(p, CTOK_LPAREN, "Expected '(' after 'for'");

    /* Init */
    if (!match(p, CTOK_SEMICOLON)) {
        if (is_type_keyword(p)) {
            CTypeKind ltype = parse_type_specifier(p);
            uint8_t elem_size = type_elem_size(ltype);
            consume(p, CTOK_IDENT, "Expected loop variable name");
            char vname[32];
            strncpy(vname, p->previous.str_val, sizeof(vname) - 1);
            vname[sizeof(vname) - 1] = '\0';
            if (p->cur_fn_idx >= 0) {
                uint16_t soff = p->cur_local_alloc;
                p->cur_local_alloc += elem_size;
                CSymbol *sym = add_symbol(p, vname, ltype, false, false, 0, 0);
                if (sym) {
                    sym->elem_size = elem_size;
                    sym->is_stack = true;
                    sym->stack_offset = (int)soff;
                }
                if (match(p, CTOK_ASSIGN)) {
                    parse_assignment(p, 0);
                    if (elem_size == 4) {
                        if (!p->last_expr_is_long) emit_promote_to_long(p, 0, p->last_expr_is_unsigned, line);
                        emit_instr(p->prog, OP_STORE_STACK32, 0, 0, (uint16_t)(soff + p->sp_bias), line);
                    } else {
                        emit_instr(p->prog, OP_STORE_STACK, 0, (elem_size == 1) ? 1 : 0, (uint16_t)(soff + p->sp_bias), line);
                    }
                }
            } else {
                uint16_t offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += elem_size;
                CSymbol *sym = add_symbol(p, vname, ltype, false, false, offset, 0);
                if (sym) sym->elem_size = elem_size;
                cxc_packet_add_field(&p->prog->packet, vname, (elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16);
                if (match(p, CTOK_ASSIGN)) {
                    parse_assignment(p, 0);
                    if (elem_size == 4) {
                        if (!p->last_expr_is_long) emit_promote_to_long(p, 0, p->last_expr_is_unsigned, line);
                        emit_instr(p->prog, OP_STORE_FIELD32, 0, 0, offset, line);
                    } else {
                        emit_instr(p->prog, OP_STORE_FIELD, 0, (elem_size == 1) ? 1 : 0, offset, line);
                    }
                }
            }
        } else {
            parse_expression(p, 0);
        }
        consume(p, CTOK_SEMICOLON, "Expected ';' after for init");
    }

    int cond_ip = p->prog->code_len;
    int jz_exit = -1;

    /* Condition */
    if (!match(p, CTOK_SEMICOLON)) {
        parse_expression(p, 0);
        jz_exit = emit_instr(p->prog, p->last_expr_is_long ? OP_JZ32 : OP_JZ, 0, 0, 0, line);
        consume(p, CTOK_SEMICOLON, "Expected ';' after for condition");
    }

    /* Jump over step to body */
    int jmp_body = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);

    /* Step */
    int step_ip = p->prog->code_len;
    if (!check(p, CTOK_RPAREN)) {
        parse_expression(p, 0);
    }

    consume(p, CTOK_RPAREN, "Expected ')' after for step");
    emit_instr(p->prog, OP_JMP, 0, 0, (uint16_t)cond_ip, line);

    /* Body */
    p->prog->code[jmp_body].imm_or_offset = (uint16_t)p->prog->code_len;
    push_loop_ctx(p, true);
    parse_statement(p);
    emit_instr(p->prog, OP_JMP, 0, 0, (uint16_t)step_ip, line);

    uint16_t exit_ip = (uint16_t)p->prog->code_len;
    if (jz_exit >= 0) {
        p->prog->code[jz_exit].imm_or_offset = exit_ip;
    }
    pop_loop_ctx(p, exit_ip, (uint16_t)step_ip);
    pop_scope(p, saved_scope);
    p->current_scope = saved_scope;
}

static void parse_do_while_statement(CParser *p) {
    int line = p->previous.line;
    int body_ip = p->prog->code_len;
    push_loop_ctx(p, true);
    parse_statement(p);
    int cond_ip = p->prog->code_len;
    consume(p, CTOK_WHILE, "Expected 'while' after 'do' body");
    consume(p, CTOK_LPAREN, "Expected '(' after 'while'");
    parse_expression(p, 0);
    consume(p, CTOK_RPAREN, "Expected ')' after do-while condition");
    consume(p, CTOK_SEMICOLON, "Expected ';' after do-while");
    emit_instr(p->prog, p->last_expr_is_long ? OP_JNZ32 : OP_JNZ, 0, 0, (uint16_t)body_ip, line);
    pop_loop_ctx(p, (uint16_t)p->prog->code_len, (uint16_t)cond_ip);
}

static int64_t parse_const_case_val(CParser *p) {
    bool neg = match(p, CTOK_MINUS);
    int64_t val = 0;
    if (match(p, CTOK_INT_LIT) || match(p, CTOK_CHAR_LIT)) {
        val = p->previous.int_val;
    } else if (match(p, CTOK_IDENT)) {
        CEnumConst *ec = find_enum_const(p, p->previous.str_val);
        if (!ec) {
            fprintf(stderr, "[C Error] Line %d: Expected constant integer or enum in case\n", p->previous.line);
            p->had_error = true;
        } else {
            val = ec->value;
        }
    } else {
        fprintf(stderr, "[C Error] Line %d: Expected constant expression after 'case'\n", p->current.line);
        p->had_error = true;
    }
    return neg ? -val : val;
}

static void parse_switch_statement(CParser *p) {
    int line = p->previous.line;
    consume(p, CTOK_LPAREN, "Expected '(' after 'switch'");
    parse_expression(p, 0);
    bool is_long = p->last_expr_is_long;
    consume(p, CTOK_RPAREN, "Expected ')' after switch expression");
    consume(p, CTOK_LBRACE, "Expected '{' after switch(...)");

    int jmp_dispatch = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);
    push_loop_ctx(p, false);

    typedef struct { int64_t val; uint16_t ip; } SwitchCase;
    SwitchCase cases[64];
    int case_count = 0;
    int default_ip = -1;

    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
        if (match(p, CTOK_CASE)) {
            int64_t cval = parse_const_case_val(p);
            consume(p, CTOK_COLON, "Expected ':' after case value");
            if (case_count < 64) {
                cases[case_count].val = cval;
                cases[case_count].ip = (uint16_t)p->prog->code_len;
                case_count++;
            }
        } else if (match(p, CTOK_DEFAULT)) {
            consume(p, CTOK_COLON, "Expected ':' after default");
            default_ip = p->prog->code_len;
        } else {
            parse_statement(p);
        }
    }
    consume(p, CTOK_RBRACE, "Expected '}' after switch body");
    int jmp_end = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);

    p->prog->code[jmp_dispatch].imm_or_offset = (uint16_t)p->prog->code_len;
    emit_instr(p->prog, is_long ? OP_MOV32 : OP_MOV, 1, 0, 0, line);
    for (int i = 0; i < case_count; i++) {
        uint16_t lo = (uint16_t)(cases[i].val & 0xFFFF);
        emit_instr(p->prog, OP_LOAD_IMM, 0, 0, lo, line);
        if (is_long) {
            uint16_t hi = (uint16_t)(((uint32_t)cases[i].val >> 16) & 0xFFFF);
            emit_instr(p->prog, OP_LOAD_IMM32_HI, 0, 0, hi, line);
            emit_instr(p->prog, OP_CMP_EQ32, 0, 1, 0, line);
        } else {
            emit_instr(p->prog, OP_CMP_EQ, 0, 1, 0, line);
        }
        emit_instr(p->prog, OP_JNZ, 0, 0, cases[i].ip, line);
    }
    if (default_ip >= 0) {
        emit_instr(p->prog, OP_JMP, 0, 0, (uint16_t)default_ip, line);
    }

    uint16_t end_ip = (uint16_t)p->prog->code_len;
    p->prog->code[jmp_end].imm_or_offset = end_ip;
    pop_loop_ctx(p, end_ip, 0);
}

static void parse_top_asm_equs(CxCProgram *prog, const char *asm_code) {
    if (!prog || !asm_code) return;
    const char *p = asm_code;
    while (*p) {
        const char *ls = p;
        while (*p && *p != '\n') p++;
        size_t len = (size_t)(p - ls);
        if (*p == '\n') p++;
        char line[256];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, ls, len);
        line[len] = '\0';
        char *semi = strchr(line, ';');
        if (semi) *semi = '\0';
        char *s = line;
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) continue;
        char name[48]; int ni = 0;
        if (isalpha((unsigned char)*s) || *s == '_') {
            while ((isalnum((unsigned char)*s) || *s == '_') && ni < 47) name[ni++] = *s++;
            name[ni] = '\0';
            while (*s && isspace((unsigned char)*s)) s++;
            bool is_equ = false;
            if (*s == '=') { s++; is_equ = true; }
            else if (strncasecmp(s, ".equ", 4) == 0 && isspace((unsigned char)s[4])) { s += 4; is_equ = true; }
            if (is_equ) {
                while (*s && isspace((unsigned char)*s)) s++;
                uint16_t val = 0;
                if (*s == '$') val = (uint16_t)strtoul(s + 1, NULL, 16);
                else val = (uint16_t)strtoul(s, NULL, 0);
                if (prog->asm_equ_count < CXC_MAX_ASM_EQUS) {
                    CxCAsmEqu *eq = &prog->asm_equs[prog->asm_equ_count++];
                    strncpy(eq->name, name, sizeof(eq->name) - 1);
                    eq->name[sizeof(eq->name) - 1] = '\0';
                    eq->value = val;
                }
            }
        }
    }
}

static void resolve_fn_asm_block(CParser *p, const char *asm_code, char *out, size_t max_out) {
    size_t oi = 0;
    const char *fn_name = p->cur_fn_name[0] ? p->cur_fn_name : "fn";
    const char *src = asm_code;
    while (*src && oi + 4 < max_out) {
        const char *ls = src;
        while (*src && *src != '\n') src++;
        size_t llen = (size_t)(src - ls);
        if (*src == '\n') src++;

        char line[512];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, ls, llen);
        line[llen] = '\0';

        /* Trim leading whitespace */
        char *s = line;
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) continue;

        /* Extract comment if any */
        char *semi = strchr(s, ';');
        char comment[128] = "";
        if (semi) {
            strncpy(comment, semi, sizeof(comment) - 1);
            *semi = '\0';
        }
        size_t slen = strlen(s);
        while (slen > 0 && isspace((unsigned char)s[slen - 1])) s[--slen] = '\0';
        if (!*s) {
            if (comment[0]) {
                int n = snprintf(out + oi, max_out - oi, "%s\n", comment);
                if (n > 0) oi += (size_t)n;
            }
            continue;
        }

        /* Mangle local labels (.loop -> _fn__loop) first into mline */
        char mline[512];
        size_t mi = 0;
        for (size_t i = 0; s[i] && mi + 64 < sizeof(mline);) {
            bool is_dir = (strncasecmp(&s[i], ".byte", 5) == 0 && !isalnum((unsigned char)s[i + 5]) && s[i + 5] != '_') ||
                          (strncasecmp(&s[i], ".word", 5) == 0 && !isalnum((unsigned char)s[i + 5]) && s[i + 5] != '_') ||
                          (strncasecmp(&s[i], ".equ", 4) == 0 && !isalnum((unsigned char)s[i + 4]) && s[i + 4] != '_');
            if (!is_dir && s[i] == '.' && (isalpha((unsigned char)s[i + 1]) || s[i + 1] == '_')) {
                i++;
                char lbl[48]; int li = 0;
                while ((isalnum((unsigned char)s[i]) || s[i] == '_') && li < 47) lbl[li++] = s[i++];
                lbl[li] = '\0';
                int n = snprintf(mline + mi, sizeof(mline) - mi, "_%s__%s", fn_name, lbl);
                if (n > 0) mi += (size_t)n;
            } else {
                mline[mi++] = s[i++];
            }
        }
        mline[mi] = '\0';

        /* Check for label prefix on the line */
        char *colon = strchr(mline, ':');
        if (colon) {
            *colon = '\0';
            int n = snprintf(out + oi, max_out - oi, "%s:\n", mline);
            if (n > 0) oi += (size_t)n;
            char *rest = colon + 1;
            while (*rest && isspace((unsigned char)*rest)) rest++;
            if (!*rest) continue;
            memmove(mline, rest, strlen(rest) + 1);
        }

        /* Parse mnemonic + operand */
        char mnem[16] = "";
        char *sp = mline;
        int mni = 0;
        while (*sp && !isspace((unsigned char)*sp) && mni < 15) mnem[mni++] = *sp++;
        mnem[mni] = '\0';
        while (*sp && isspace((unsigned char)*sp)) sp++;

        /* Check if operand is [#]ident[+1] */
        bool is_imm = (*sp == '#');
        const char *opnd = is_imm ? (sp + 1) : sp;
        if (isalpha((unsigned char)*opnd) || *opnd == '_') {
            const char *ip = opnd;
            char ident[48]; int idi = 0;
            while ((isalnum((unsigned char)*ip) || *ip == '_') && idi < 47) ident[idi++] = *ip++;
            ident[idi] = '\0';
            int plus_off = 0;
            const char *after = ip;
            while (*after && isspace((unsigned char)*after)) after++;
            if (*after == '+') {
                after++;
                while (*after && isspace((unsigned char)*after)) after++;
                plus_off = (int)strtol(after, (char **)&after, 0);
            }
            while (*after && isspace((unsigned char)*after)) after++;
            if (*after == '\0') {
                CSymbol *sym = find_symbol(p, ident);
                if (sym && (sym->is_stack || sym->is_stack_param)) {
                    uint16_t off = (uint16_t)(sym->stack_offset + p->sp_bias + plus_off);
                    if (is_imm) {
                        int n = snprintf(out + oi, max_out - oi, "%s #$%02X\n", mnem, (uint8_t)off);
                        if (n > 0) oi += (size_t)n;
                        continue;
                    } else if (strcasecmp(mnem, "stz") == 0) {
                        int n = snprintf(out + oi, max_out - oi, "ldy #$%02X\nlda #$00\nsta ($%02X),y\n",
                                         (uint8_t)off, p->prog->zp_sp);
                        if (n > 0) oi += (size_t)n;
                        continue;
                    } else {
                        int n = snprintf(out + oi, max_out - oi, "ldy #$%02X\n%s ($%02X),y\n",
                                         (uint8_t)off, mnem, p->prog->zp_sp);
                        if (n > 0) oi += (size_t)n;
                        continue;
                    }
                } else if (sym && sym->is_zp && !is_imm) {
                    uint8_t zpa = (uint8_t)(sym->zp_addr + plus_off);
                    int n = snprintf(out + oi, max_out - oi, "%s $%02X\n", mnem, zpa);
                    if (n > 0) oi += (size_t)n;
                    continue;
                } else if (strcmp(ident, "zp_lomem") == 0 && !is_imm) {
                    int n = snprintf(out + oi, max_out - oi, "%s $%02X\n", mnem, (uint8_t)(p->prog->zp_lomem + plus_off));
                    if (n > 0) oi += (size_t)n;
                    continue;
                } else if (strcmp(ident, "zp_sp") == 0 && !is_imm) {
                    int n = snprintf(out + oi, max_out - oi, "%s $%02X\n", mnem, (uint8_t)(p->prog->zp_sp + plus_off));
                    if (n > 0) oi += (size_t)n;
                    continue;
                } else if (sym && !sym->is_func && !is_imm) {
                    uint16_t goff = (uint16_t)(sym->offset + plus_off);
                    int n = snprintf(out + oi, max_out - oi,
                                     goff ? "%s pkt_base+%u\n" : "%s pkt_base\n", mnem, goff);
                    if (n > 0) oi += (size_t)n;
                    continue;
                }
            }
        }

        int n = snprintf(out + oi, max_out - oi, "%s\n", mline);
        if (n > 0) oi += (size_t)n;
    }
    out[oi] = '\0';
}

static void parse_enum_def(CParser *p) {
    if (check(p, CTOK_IDENT)) advance(p); /* optional enum tag */
    if (match(p, CTOK_LBRACE)) {
        int64_t next_val = 0;
        while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
            if (!check(p, CTOK_IDENT)) { advance(p); continue; }
            advance(p);
            char ename[32];
            strncpy(ename, p->previous.str_val, sizeof(ename) - 1);
            ename[sizeof(ename) - 1] = '\0';
            if (match(p, CTOK_ASSIGN)) {
                bool neg = match(p, CTOK_MINUS);
                if (match(p, CTOK_INT_LIT) || match(p, CTOK_CHAR_LIT)) {
                    next_val = neg ? -p->previous.int_val : p->previous.int_val;
                }
            }
            if (!find_enum_const(p, ename) && p->enum_count < C_MAX_ENUMS) {
                CEnumConst *ec = &p->enums[p->enum_count++];
                strncpy(ec->name, ename, sizeof(ec->name) - 1);
                ec->name[sizeof(ec->name) - 1] = '\0';
                ec->value = next_val;
            }
            next_val++;
            if (!match(p, CTOK_COMMA)) break;
        }
        consume(p, CTOK_RBRACE, "Expected '}' after enum");
    }
}

static void parse_typedef_decl(CParser *p) {
    bool is_uns = false, is_ptr_long = false;
    int s_id = -1;
    uint16_t ptr_sz = 1;
    CTypeKind base_type = C_TYPE_INT;
    if (match(p, CTOK_STRUCT)) {
        char tag[32] = "";
        if (check(p, CTOK_IDENT)) {
            advance(p);
            strncpy(tag, p->previous.str_val, sizeof(tag) - 1);
            tag[sizeof(tag) - 1] = '\0';
        }
        if (match(p, CTOK_LBRACE)) {
            if (p->struct_count < C_MAX_STRUCTS) {
                CStructDef *sd = tag[0] ? find_struct(p, tag) : NULL;
                if (!sd) {
                    sd = &p->structs[p->struct_count++];
                    strncpy(sd->tag, tag, sizeof(sd->tag) - 1);
                    sd->tag[sizeof(sd->tag) - 1] = '\0';
                    sd->total_size = 0;
                    sd->member_count = 0;
                    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
                        CTypeKind mtype = parse_type_specifier(p);
                        if (!check(p, CTOK_IDENT)) { advance(p); continue; }
                        advance(p);
                        if (sd->member_count < C_MAX_STRUCT_MEMBERS) {
                            CStructMember *m = &sd->members[sd->member_count++];
                            strncpy(m->name, p->previous.str_val, sizeof(m->name) - 1);
                            m->name[sizeof(m->name) - 1] = '\0';
                            m->type = mtype;
                            m->elem_size = type_elem_size(mtype);
                            m->offset = sd->total_size;
                            sd->total_size += m->elem_size;
                        }
                        match(p, CTOK_SEMICOLON);
                    }
                } else {
                    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) advance(p);
                }
                s_id = (int)(sd - p->structs);
            }
            consume(p, CTOK_RBRACE, "Expected '}' after typedef struct");
        } else if (tag[0]) {
            CStructDef *sd = find_struct(p, tag);
            if (sd) s_id = (int)(sd - p->structs);
        }
        base_type = C_TYPE_STRUCT;
        while (match(p, CTOK_STAR)) {
            base_type = C_TYPE_PTR;
            if (s_id >= 0) ptr_sz = p->structs[s_id].total_size;
        }
    } else if (match(p, CTOK_ENUM)) {
        parse_enum_def(p);
        base_type = C_TYPE_INT;
        while (match(p, CTOK_STAR)) { base_type = C_TYPE_PTR; ptr_sz = 2; }
    } else {
        base_type = parse_type_specifier_full(p, &is_uns, &is_ptr_long, &s_id, &ptr_sz);
    }
    if (check(p, CTOK_IDENT)) {
        advance(p);
        if (!find_typedef(p, p->previous.str_val) && p->typedef_count < C_MAX_TYPEDEFS) {
            CTypedef *td = &p->typedefs[p->typedef_count++];
            strncpy(td->name, p->previous.str_val, sizeof(td->name) - 1);
            td->name[sizeof(td->name) - 1] = '\0';
            td->type = base_type;
            td->is_unsigned = is_uns;
            td->ptr_to_long = is_ptr_long;
            td->struct_id = s_id;
            td->ptr_elem_size = ptr_sz;
        }
    }
    consume(p, CTOK_SEMICOLON, "Expected ';' after typedef");
}

static void parse_statement(CParser *p) {
    int line = p->current.line;

    if (match(p, CTOK_LBRACE)) {
        parse_block(p);
        return;
    }

    if (match(p, CTOK_IF)) {
        parse_if_statement(p);
        return;
    }

    if (match(p, CTOK_WHILE)) {
        parse_while_statement(p);
        return;
    }

    if (match(p, CTOK_FOR)) {
        parse_for_statement(p);
        return;
    }

    if (match(p, CTOK_DO)) {
        parse_do_while_statement(p);
        return;
    }

    if (match(p, CTOK_SWITCH)) {
        parse_switch_statement(p);
        return;
    }

    if (match(p, CTOK_BREAK)) {
        consume(p, CTOK_SEMICOLON, "Expected ';' after 'break'");
        if (p->loop_depth <= 0) {
            fprintf(stderr, "[C Error] Line %d: 'break' outside loop or switch\n", line);
            p->had_error = true;
            return;
        }
        CLoopCtx *lc = &p->loop_stack[p->loop_depth - 1];
        if (lc->break_count < 32) {
            lc->break_ips[lc->break_count++] = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);
        }
        return;
    }

    if (match(p, CTOK_CONTINUE)) {
        consume(p, CTOK_SEMICOLON, "Expected ';' after 'continue'");
        int idx = p->loop_depth - 1;
        while (idx >= 0 && !p->loop_stack[idx].allow_continue) idx--;
        if (idx < 0) {
            fprintf(stderr, "[C Error] Line %d: 'continue' outside loop\n", line);
            p->had_error = true;
            return;
        }
        CLoopCtx *lc = &p->loop_stack[idx];
        if (lc->cont_count < 32) {
            lc->cont_ips[lc->cont_count++] = emit_instr(p->prog, OP_JMP, 0, 0, 0, line);
        }
        return;
    }

    if (match(p, CTOK_RETURN)) {
        if (!check(p, CTOK_SEMICOLON)) {
            parse_expression(p, 0); /* Return value in r0 */
        }
        consume(p, CTOK_SEMICOLON, "Expected ';' after return");
        if (p->cur_fn_local_size > 0) {
            emit_instr(p->prog, OP_SP_ADD, 0, 0, p->cur_fn_local_size, line);
        }
        emit_instr(p->prog, OP_RET, 0, 0, 0, line);
        return;
    }

    if (match(p, CTOK_ASM)) {
        consume(p, CTOK_LPAREN, "Expected '(' after asm");
        consume(p, CTOK_STR_LIT, "Expected string literal in asm(...)");
        char resolved[2048];
        resolve_fn_asm_block(p, p->previous.str_val, resolved, sizeof(resolved));
        int s_idx = add_asm_string(p->prog, resolved);
        emit_instr(p->prog, OP_RAW_ASM, 0, 0, (uint16_t)s_idx, line);
        consume(p, CTOK_RPAREN, "Expected ')' after asm string");
        consume(p, CTOK_SEMICOLON, "Expected ';' after asm statement");
        return;
    }

    if (match(p, CTOK_STRUCT)) {
        consume(p, CTOK_IDENT, "Expected struct tag name");
        char tag[32];
        strncpy(tag, p->previous.str_val, sizeof(tag) - 1);
        tag[sizeof(tag) - 1] = '\0';
        if (match(p, CTOK_LBRACE)) {
            if (!find_struct(p, tag) && p->struct_count < C_MAX_STRUCTS) {
                CStructDef *sd = &p->structs[p->struct_count++];
                strncpy(sd->tag, tag, sizeof(sd->tag) - 1);
                sd->tag[sizeof(sd->tag) - 1] = '\0';
                sd->total_size = 0;
                sd->member_count = 0;
                while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
                    CTypeKind mtype = parse_type_specifier(p);
                    consume(p, CTOK_IDENT, "Expected member name");
                    if (sd->member_count < C_MAX_STRUCT_MEMBERS) {
                        CStructMember *m = &sd->members[sd->member_count++];
                        strncpy(m->name, p->previous.str_val, sizeof(m->name) - 1);
                        m->name[sizeof(m->name) - 1] = '\0';
                        m->type = mtype;
                        m->elem_size = type_elem_size(mtype);
                        m->offset = sd->total_size;
                        sd->total_size += m->elem_size;
                    }
                    consume(p, CTOK_SEMICOLON, "Expected ';' after member");
                }
                consume(p, CTOK_RBRACE, "Expected '}' after struct members");
                consume(p, CTOK_SEMICOLON, "Expected ';' after struct definition");
            } else {
                while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) advance(p);
                consume(p, CTOK_RBRACE, "Expected '}' after struct members");
                consume(p, CTOK_SEMICOLON, "Expected ';' after struct definition");
            }
            return;
        } else {
            consume(p, CTOK_IDENT, "Expected variable name after struct tag");
            char vname[32];
            strncpy(vname, p->previous.str_val, sizeof(vname) - 1);
            vname[sizeof(vname) - 1] = '\0';
            CStructDef *sd = find_struct(p, tag);
            int s_id = sd ? (int)(sd - p->structs) : -1;
            uint16_t sz = sd ? sd->total_size : 2;
            if (p->cur_fn_idx >= 0) {
                uint16_t soff = p->cur_local_alloc;
                p->cur_local_alloc += sz;
                CSymbol *sym = add_symbol(p, vname, C_TYPE_STRUCT, false, false, 0, 0);
                if (sym) {
                    sym->struct_id = s_id;
                    sym->elem_size = (sz > 255) ? 255 : (uint8_t)sz;
                    sym->is_stack = true;
                    sym->stack_offset = (int)soff;
                }
            } else {
                uint16_t offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += sz;
                CSymbol *sym = add_symbol(p, vname, C_TYPE_STRUCT, true, false, offset, 0);
                if (sym) sym->struct_id = s_id;
                if (sd) {
                    for (int m = 0; m < sd->member_count; m++) {
                        char field_name[64];
                        snprintf(field_name, sizeof(field_name), "%s_%s", vname, sd->members[m].name);
                        uint16_t m_off = offset + sd->members[m].offset;
                        if (p->packet_var_count < C_MAX_SYMBOLS) {
                            CPacketVar *pv = &p->packet_vars[p->packet_var_count++];
                            strncpy(pv->name, field_name, sizeof(pv->name) - 1);
                            pv->name[sizeof(pv->name) - 1] = '\0';
                            pv->type = sd->members[m].type;
                            pv->is_global = true;
                            pv->offset = m_off;
                            pv->array_len = 0;
                            pv->is_table = false;
                            pv->elem_size = sd->members[m].elem_size;
                        }
                        cxc_packet_add_field(&p->prog->packet, field_name,
                                             (sd->members[m].elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16);
                    }
                }
            }
            consume(p, CTOK_SEMICOLON, "Expected ';' after struct variable");
            return;
        }
    }

    /* Local Variable Declaration: int x = 10; or __zp int x = 10; or char buf[20]; */
    bool is_static_local = match(p, CTOK_STATIC);
    bool is_zp = false;
    uint8_t zp_addr = 0;
    if (match(p, CTOK_ZP)) {
        is_zp = true;
        if (match(p, CTOK_LPAREN)) {
            consume(p, CTOK_INT_LIT, "Expected zero-page address integer");
            zp_addr = (uint8_t)p->previous.int_val;
            consume(p, CTOK_RPAREN, "Expected ')' after zero-page address");
        }
    }
    if (match(p, CTOK_TYPEDEF)) {
        parse_typedef_decl(p);
        return;
    }

    if (match(p, CTOK_ENUM)) {
        parse_enum_def(p);
        if (check(p, CTOK_IDENT)) {
            advance(p);
            char vname[32];
            strncpy(vname, p->previous.str_val, sizeof(vname) - 1);
            vname[sizeof(vname) - 1] = '\0';
            if (p->cur_fn_idx >= 0) {
                uint16_t soff = p->cur_local_alloc;
                p->cur_local_alloc += 2;
                CSymbol *sym = add_symbol(p, vname, C_TYPE_INT, false, false, 0, 0);
                if (sym) { sym->elem_size = 2; sym->is_stack = true; sym->stack_offset = (int)soff; }
                if (match(p, CTOK_ASSIGN)) {
                    parse_expression(p, 0);
                    emit_instr(p->prog, OP_STORE_STACK, 0, 0, (uint16_t)(soff + p->sp_bias), p->current.line);
                }
            }
        }
        consume(p, CTOK_SEMICOLON, "Expected ';' after enum");
        return;
    }

    if (is_type_keyword(p) || is_zp || is_static_local) {
        bool is_uns = false, is_ptr_long = false;
        int s_id = -1;
        uint16_t ptr_sz = 1;
        CTypeKind base_type = parse_type_specifier_full(p, &is_uns, &is_ptr_long, &s_id, &ptr_sz);
        do {
            CTypeKind type = base_type;
            uint16_t decl_ptr_sz = ptr_sz;
            if (match(p, CTOK_STAR)) {
                if (base_type == C_TYPE_LONG) decl_ptr_sz = 4;
                else if (base_type == C_TYPE_INT) decl_ptr_sz = 2;
                else if (base_type == C_TYPE_CHAR || base_type == C_TYPE_VOID) decl_ptr_sz = 1;
                else if (base_type == C_TYPE_STRUCT && s_id >= 0) decl_ptr_sz = p->structs[s_id].total_size;
                type = C_TYPE_PTR;
                while (match(p, CTOK_STAR)) { decl_ptr_sz = 2; }
            }
            uint16_t full_elem_size = (type == C_TYPE_STRUCT && s_id >= 0) ? p->structs[s_id].total_size : type_elem_size(type);
            uint8_t elem_size = (full_elem_size > 255) ? 255 : (uint8_t)full_elem_size;
            consume(p, CTOK_IDENT, "Expected variable name");
            char vname[32];
            strncpy(vname, p->previous.str_val, sizeof(vname) - 1);
            vname[sizeof(vname) - 1] = '\0';

            if (match(p, CTOK_AT)) {
                is_zp = true;
                consume(p, CTOK_LPAREN, "Expected '(' after __at");
                consume(p, CTOK_INT_LIT, "Expected zero-page address integer");
                zp_addr = (uint8_t)p->previous.int_val;
                consume(p, CTOK_RPAREN, "Expected ')' after address");
            }

            if (is_zp && zp_addr == 0) {
                zp_addr = (uint8_t)p->next_zp_addr;
                p->next_zp_addr += elem_size;
            }

            int arr_len = 0;
            if (match(p, CTOK_LBRACKET)) {
                consume(p, CTOK_INT_LIT, "Expected array length integer");
                arr_len = (int)p->previous.int_val;
                consume(p, CTOK_RBRACKET, "Expected ']' after array length");
                type = C_TYPE_ARRAY;
            }

            uint16_t offset = 0;
            if (type == C_TYPE_ARRAY && p->cur_fn_idx >= 0 && !is_static_local) {
                /* Local array: allocate on downward HIMEM (zp_sp),Y stack frame */
                uint16_t total_sz = (uint16_t)(arr_len * full_elem_size);
                uint16_t soff = p->cur_local_alloc;
                p->cur_local_alloc += total_sz;
                CSymbol *sym = add_symbol(p, vname, type, false, false, 0, arr_len);
                if (sym) {
                    sym->elem_size = elem_size;
                    sym->struct_id = s_id;
                    sym->is_stack = true;
                    sym->stack_offset = (int)soff;
                }
            } else if (type == C_TYPE_ARRAY) {
                /* Global array: allocate space in packet frame */
                offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += (arr_len * full_elem_size);
                cxc_packet_add_array(&p->prog->packet, vname, offset, arr_len, (elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16);
                CSymbol *sym = add_symbol(p, vname, type, true, false, offset, arr_len);
                if (sym) { sym->elem_size = elem_size; sym->struct_id = s_id; }
            } else if (is_zp) {
                CSymbol *sym = add_symbol(p, vname, type, false, false, 0, 0);
                if (sym) {
                    sym->is_zp = true;
                    sym->zp_addr = zp_addr;
                    sym->elem_size = elem_size;
                    sym->ptr_elem_size = decl_ptr_sz;
                }
                if (match(p, CTOK_ASSIGN)) {
                    parse_assignment(p, 0);
                    if (elem_size == 4) {
                        if (!p->last_expr_is_long) emit_promote_to_long(p, 0, p->last_expr_is_unsigned, p->current.line);
                        emit_instr(p->prog, OP_STORE_ZP32, 0, 0, (uint16_t)zp_addr, p->current.line);
                    } else if (elem_size == 1) {
                        emit_instr(p->prog, OP_STORE_ZP_U8, 0, 0, (uint16_t)zp_addr, p->current.line);
                    } else {
                        emit_instr(p->prog, OP_STORE_ZP, 0, 0, (uint16_t)zp_addr, p->current.line);
                    }
                }
            } else if (p->cur_fn_idx >= 0 && !is_static_local) {
                /* Scalar local: allocate on downward (zp_sp),Y stack frame */
                uint16_t soff = p->cur_local_alloc;
                p->cur_local_alloc += full_elem_size;
                CSymbol *sym = add_symbol(p, vname, type, false, false, 0, 0);
                if (sym) {
                    sym->elem_size = elem_size;
                    sym->is_unsigned = is_uns;
                    sym->struct_id = s_id;
                    sym->ptr_elem_size = decl_ptr_sz;
                    sym->is_stack = true;
                    sym->stack_offset = (int)soff;
                }
                if (match(p, CTOK_ASSIGN)) {
                    parse_assignment(p, 0);
                    if (elem_size == 4) {
                        if (!p->last_expr_is_long) emit_promote_to_long(p, 0, p->last_expr_is_unsigned, p->current.line);
                        emit_instr(p->prog, OP_STORE_STACK32, 0, 0, (uint16_t)(soff + p->sp_bias), p->current.line);
                    } else {
                        emit_instr(p->prog, OP_STORE_STACK, 0, (elem_size == 1) ? 1 : 0,
                                   (uint16_t)(soff + p->sp_bias), p->current.line);
                    }
                }
            } else {
                /* Scalar outside function: allocate in resident packet frame */
                offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += full_elem_size;
                CSymbol *sym = add_symbol(p, vname, type, false, false, offset, 0);
                if (sym) { sym->elem_size = elem_size; sym->is_unsigned = is_uns; sym->struct_id = s_id; sym->ptr_elem_size = decl_ptr_sz; }
                cxc_packet_add_field(&p->prog->packet, vname, (elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16);
                if (elem_size == 4) {
                    cxc_packet_add_field(&p->prog->packet, "_hi", FIELD_TYPE_U16);
                }

                if (match(p, CTOK_ASSIGN)) {
                    if (is_static_local && check(p, CTOK_INT_LIT) && p->current.int_val == 0) {
                        advance(p); /* pkt_base is zero-initialized */
                    } else {
                        parse_assignment(p, 0);
                        if (elem_size == 4) {
                            if (!p->last_expr_is_long) emit_promote_to_long(p, 0, p->last_expr_is_unsigned, p->current.line);
                            emit_instr(p->prog, OP_STORE_FIELD32, 0, 0, offset, p->current.line);
                        } else {
                            emit_instr(p->prog, OP_STORE_FIELD, 0, (elem_size == 1) ? 1 : 0, offset, p->current.line);
                        }
                    }
                }
            }
        } while (match(p, CTOK_COMMA));

        consume(p, CTOK_SEMICOLON, "Expected ';' after variable declaration");
        return;
    }

    /* Expression Statement */
    parse_expression(p, 0);
    consume(p, CTOK_SEMICOLON, "Expected ';' after expression");
}

static void parse_block(CParser *p) {
    int saved_scope = p->current_scope;
    p->current_scope++;

    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
        parse_statement(p);
    }
    consume(p, CTOK_RBRACE, "Expected '}' to close block");

    pop_scope(p, saved_scope);
    p->current_scope = saved_scope;
}

/* Pass 1: Scoped Symbol, Struct, Arg & Local Frame Size Discovery */
static void c_scan_symbols(CParser *p) {
    if (!p || !p->source) return;
    CLexer saved_lex  = p->lexer;
    CToken saved_curr = p->current;
    CToken saved_prev = p->previous;

    c_lexer_init(&p->lexer, p->source);
    advance(p);

    int cur_fn = -1;
    int brace_depth = 0;

    while (!check(p, CTOK_EOF)) {
        if (check(p, CTOK_LBRACE)) {
            if (cur_fn >= 0) brace_depth++;
            advance(p);
            continue;
        }
        if (check(p, CTOK_RBRACE)) {
            if (cur_fn >= 0) {
                brace_depth--;
                if (brace_depth <= 0) {
                    if (p->funcs[cur_fn].arg_size > 0 || p->funcs[cur_fn].local_size > 0) {
                        p->prog->sp_used = true;
                    }
                    cur_fn = -1;
                    brace_depth = 0;
                }
            }
            advance(p);
            continue;
        }
        if (match(p, CTOK_STATIC)) {
            if (cur_fn >= 0) {
                while (!check(p, CTOK_SEMICOLON) && !check(p, CTOK_EOF)) advance(p);
                match(p, CTOK_SEMICOLON);
            }
            continue;
        }
        if (match(p, CTOK_EXTERN) || match(p, CTOK_INLINE)) {
            continue;
        }
        if (match(p, CTOK_TYPEDEF)) {
            parse_typedef_decl(p);
            continue;
        }
        if (match(p, CTOK_ENUM)) {
            parse_enum_def(p);
            if (check(p, CTOK_IDENT)) {
                advance(p);
                if (cur_fn >= 0) p->funcs[cur_fn].local_size += 2;
            }
            match(p, CTOK_SEMICOLON);
            continue;
        }
        if (match(p, CTOK_STRUCT)) {
            if (!check(p, CTOK_IDENT)) continue;
            advance(p);
            char tag[32];
            strncpy(tag, p->previous.str_val, sizeof(tag) - 1);
            tag[sizeof(tag) - 1] = '\0';
            if (match(p, CTOK_LBRACE)) {
                if (!find_struct(p, tag) && p->struct_count < C_MAX_STRUCTS) {
                    CStructDef *sd = &p->structs[p->struct_count++];
                    strncpy(sd->tag, tag, sizeof(sd->tag) - 1);
                    sd->tag[sizeof(sd->tag) - 1] = '\0';
                    sd->total_size = 0;
                    sd->member_count = 0;
                    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
                        CTypeKind mtype = parse_type_specifier(p);
                        if (!check(p, CTOK_IDENT)) { advance(p); continue; }
                        advance(p);
                        if (sd->member_count < C_MAX_STRUCT_MEMBERS) {
                            CStructMember *m = &sd->members[sd->member_count++];
                            strncpy(m->name, p->previous.str_val, sizeof(m->name) - 1);
                            m->name[sizeof(m->name) - 1] = '\0';
                            m->type = mtype;
                            m->elem_size = (mtype == C_TYPE_CHAR) ? 1 : 2;
                            m->offset = sd->total_size;
                            sd->total_size += m->elem_size;
                        }
                        match(p, CTOK_SEMICOLON);
                    }
                    match(p, CTOK_RBRACE);
                    match(p, CTOK_SEMICOLON);
                } else {
                    while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) advance(p);
                    match(p, CTOK_RBRACE);
                    match(p, CTOK_SEMICOLON);
                }
            } else if (check(p, CTOK_IDENT)) {
                advance(p);
                if (cur_fn >= 0) {
                    CStructDef *sd = find_struct(p, tag);
                    uint16_t sz = sd ? sd->total_size : 2;
                    p->funcs[cur_fn].local_size += sz;
                }
                match(p, CTOK_SEMICOLON);
            }
            continue;
        }
        if (match(p, CTOK_ZP)) {
            if (match(p, CTOK_LPAREN)) {
                while (!check(p, CTOK_RPAREN) && !check(p, CTOK_EOF)) advance(p);
                match(p, CTOK_RPAREN);
            }
            while (!check(p, CTOK_SEMICOLON) && !check(p, CTOK_EOF)) advance(p);
            match(p, CTOK_SEMICOLON);
            continue;
        }
        if (match(p, CTOK_SIZEOF)) {
            if (match(p, CTOK_LPAREN)) {
                int pd = 1;
                while (pd > 0 && !check(p, CTOK_EOF)) {
                    if (check(p, CTOK_LPAREN)) pd++;
                    else if (check(p, CTOK_RPAREN)) pd--;
                    advance(p);
                }
            }
            continue;
        }
        if (is_type_keyword(p)) {
            int fsid = -1;
            CTypeKind type = parse_type_specifier_full(p, NULL, NULL, &fsid, NULL);
            uint8_t elem_size = (type == C_TYPE_STRUCT && fsid >= 0) ? (uint8_t)p->structs[fsid].total_size : type_elem_size(type);
            if (!check(p, CTOK_IDENT)) continue;
            advance(p);
            char name[32];
            strncpy(name, p->previous.str_val, sizeof(name) - 1);
            name[sizeof(name) - 1] = '\0';

            bool has_at = false;
            if (match(p, CTOK_AT)) {
                has_at = true;
                if (match(p, CTOK_LPAREN)) {
                    while (!check(p, CTOK_RPAREN) && !check(p, CTOK_EOF)) advance(p);
                    match(p, CTOK_RPAREN);
                }
            }
            if (cur_fn < 0 && match(p, CTOK_LPAREN)) {
                CFuncSig *fs = get_or_add_func_sig(p, name);
                int idx = fs ? (int)(fs - p->funcs) : -1;
                if (fs && !fs->is_defined) {
                    fs->arg_count = 0;
                    fs->arg_size = 0;
                    fs->ret_is_long = (type == C_TYPE_LONG);
                }
                int pidx = 0;
                if (!check(p, CTOK_RPAREN)) {
                    do {
                        if (match(p, CTOK_ELLIPSIS)) {
                            if (fs && !fs->is_defined) fs->is_variadic = true;
                            break;
                        }
                        if (check(p, CTOK_VOID)) {
                            advance(p);
                            if (!check(p, CTOK_STAR)) break;
                            CTypeKind ptype = C_TYPE_PTR;
                            while (match(p, CTOK_STAR)) {}
                            if (check(p, CTOK_IDENT)) advance(p);
                            if (fs && !fs->is_defined && pidx < C_MAX_ARGS_PER_FUNC) {
                                fs->arg_sizes[pidx] = 2;
                                fs->arg_count = pidx + 1;
                                fs->arg_size += 2;
                            }
                            pidx++;
                            (void)ptype;
                            continue;
                        }
                        if (!is_type_keyword(p)) break;
                        CTypeKind ptype = parse_type_specifier(p);
                        uint8_t psz = type_elem_size(ptype);
                        if (check(p, CTOK_IDENT)) advance(p);
                        if (fs && !fs->is_defined && pidx < C_MAX_ARGS_PER_FUNC) {
                            fs->arg_sizes[pidx] = psz;
                            fs->arg_count = pidx + 1;
                            fs->arg_size += psz;
                        }
                        pidx++;
                    } while (match(p, CTOK_COMMA));
                }
                while (!check(p, CTOK_RPAREN) && !check(p, CTOK_EOF)) advance(p);
                match(p, CTOK_RPAREN);
                if (match(p, CTOK_SEMICOLON)) {
                    cur_fn = -1;
                } else if (check(p, CTOK_LBRACE)) {
                    advance(p);
                    if (fs) {
                        fs->is_defined = true;
                        fs->local_size = 0;
                    }
                    cur_fn = idx;
                    brace_depth = 1;
                }
                continue;
            }
            if (cur_fn >= 0 && !has_at) {
                if (match(p, CTOK_LBRACKET)) {
                    int alen = 1;
                    if (match(p, CTOK_INT_LIT)) alen = (int)p->previous.int_val;
                    match(p, CTOK_RBRACKET);
                    p->funcs[cur_fn].local_size += (uint16_t)(alen * elem_size);
                } else {
                    p->funcs[cur_fn].local_size += elem_size;
                }
                int pd = 0;
                while (!check(p, CTOK_SEMICOLON) && !check(p, CTOK_EOF)) {
                    if (check(p, CTOK_LPAREN) || check(p, CTOK_LBRACKET)) pd++;
                    else if (check(p, CTOK_RPAREN) || check(p, CTOK_RBRACKET)) { if (pd > 0) pd--; }
                    else if (pd == 0 && check(p, CTOK_COMMA)) {
                        advance(p);
                        bool is_ptr_decl = match(p, CTOK_STAR);
                        while (match(p, CTOK_STAR)) {}
                        if (check(p, CTOK_IDENT)) advance(p);
                        uint16_t dsz = is_ptr_decl ? 2 : elem_size;
                        if (match(p, CTOK_LBRACKET)) {
                            int alen = 1;
                            if (match(p, CTOK_INT_LIT)) alen = (int)p->previous.int_val;
                            match(p, CTOK_RBRACKET);
                            p->funcs[cur_fn].local_size += (uint16_t)(alen * dsz);
                        } else {
                            p->funcs[cur_fn].local_size += dsz;
                        }
                        continue;
                    }
                    advance(p);
                }
            }
            continue;
        }
        advance(p);
    }

    p->lexer    = saved_lex;
    p->current  = saved_curr;
    p->previous = saved_prev;
}

/* Top-level parsing */
bool c_parse_all(CParser *p) {
    /* Pass 1: Scoped symbol, struct, arg_size & local_size discovery */
    c_scan_symbols(p);

    /* Pass 2: Global Variables and Functions */
    while (!check(p, CTOK_EOF)) {
        bool is_export = false;
        bool is_inline = false;
        if (match(p, CTOK_EXTERN)) is_export = true;
        else if (match(p, CTOK_STATIC)) is_export = false;
        if (match(p, CTOK_INLINE)) is_inline = true;
        (void)is_inline;

        if (match(p, CTOK_STRUCT)) {
            consume(p, CTOK_IDENT, "Expected struct tag name");
            char tag[32];
            strncpy(tag, p->previous.str_val, sizeof(tag) - 1);
            tag[sizeof(tag) - 1] = '\0';
            if (match(p, CTOK_LBRACE)) {
            if (!find_struct(p, tag) && p->struct_count < C_MAX_STRUCTS) {
                CStructDef *sd = &p->structs[p->struct_count++];
                strncpy(sd->tag, tag, sizeof(sd->tag) - 1);
                sd->tag[sizeof(sd->tag) - 1] = '\0';
                sd->total_size = 0;
                sd->member_count = 0;
                while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) {
                    CTypeKind mtype = parse_type_specifier(p);
                    consume(p, CTOK_IDENT, "Expected member name");
                    if (sd->member_count < C_MAX_STRUCT_MEMBERS) {
                        CStructMember *m = &sd->members[sd->member_count++];
                        strncpy(m->name, p->previous.str_val, sizeof(m->name) - 1);
                        m->name[sizeof(m->name) - 1] = '\0';
                        m->type = mtype;
                        m->elem_size = type_elem_size(mtype);
                        m->offset = sd->total_size;
                        sd->total_size += m->elem_size;
                    }
                    consume(p, CTOK_SEMICOLON, "Expected ';' after member");
                }
                consume(p, CTOK_RBRACE, "Expected '}' after struct members");
                consume(p, CTOK_SEMICOLON, "Expected ';' after struct definition");
            } else {
                while (!check(p, CTOK_RBRACE) && !check(p, CTOK_EOF)) advance(p);
                consume(p, CTOK_RBRACE, "Expected '}' after struct members");
                consume(p, CTOK_SEMICOLON, "Expected ';' after struct definition");
            }
            continue;
            } else {
                consume(p, CTOK_IDENT, "Expected variable name after struct tag");
                char vname[32];
                strncpy(vname, p->previous.str_val, sizeof(vname) - 1);
                vname[sizeof(vname) - 1] = '\0';
                CStructDef *sd = find_struct(p, tag);
                int s_id = sd ? (int)(sd - p->structs) : -1;
                uint16_t sz = sd ? sd->total_size : 2;
                uint16_t offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += sz;
                CSymbol *sym = add_symbol(p, vname, C_TYPE_STRUCT, true, false, offset, 0);
                if (sym) sym->struct_id = s_id;
                if (sd) {
                    for (int m = 0; m < sd->member_count; m++) {
                        char field_name[64];
                        snprintf(field_name, sizeof(field_name), "%s_%s", vname, sd->members[m].name);
                        uint16_t m_off = offset + sd->members[m].offset;
                        if (p->packet_var_count < C_MAX_SYMBOLS) {
                            CPacketVar *pv = &p->packet_vars[p->packet_var_count++];
                            strncpy(pv->name, field_name, sizeof(pv->name) - 1);
                            pv->name[sizeof(pv->name) - 1] = '\0';
                            pv->type = sd->members[m].type;
                            pv->is_global = true;
                            pv->offset = m_off;
                            pv->array_len = 0;
                            pv->is_table = false;
                            pv->elem_size = sd->members[m].elem_size;
                        }
                        cxc_packet_add_field(&p->prog->packet, field_name,
                                             (sd->members[m].elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16);
                    }
                }
                consume(p, CTOK_SEMICOLON, "Expected ';' after struct variable");
                continue;
            }
        }

        if (match(p, CTOK_TYPEDEF)) {
            parse_typedef_decl(p);
            continue;
        }
        if (match(p, CTOK_ENUM)) {
            parse_enum_def(p);
            if (check(p, CTOK_IDENT)) {
                advance(p);
                uint16_t offset = (uint16_t)p->next_global_offset;
                p->next_global_offset += 2;
                CSymbol *sym = add_symbol(p, p->previous.str_val, C_TYPE_INT, true, false, offset, 0);
                if (sym) sym->elem_size = 2;
                cxc_packet_add_field(&p->prog->packet, p->previous.str_val, FIELD_TYPE_U16);
                if (match(p, CTOK_ASSIGN)) {
                    parse_expression(p, 0);
                    emit_instr(p->prog, OP_STORE_FIELD, 0, 0, offset, p->current.line);
                }
            }
            consume(p, CTOK_SEMICOLON, "Expected ';' after enum");
            continue;
        }
        if (match(p, CTOK_ASM)) {
            consume(p, CTOK_LPAREN, "Expected '(' after asm");
            consume(p, CTOK_STR_LIT, "Expected string literal in top-level asm");
            parse_top_asm_equs(p->prog, p->previous.str_val);
            consume(p, CTOK_RPAREN, "Expected ')' after asm string");
            consume(p, CTOK_SEMICOLON, "Expected ';' after asm block");
            continue;
        }
        if (match(p, CTOK_FNLOWER)) {
            consume(p, CTOK_LPAREN, "Expected '(' after __fnlower__");
            consume(p, CTOK_STR_LIT, "Expected function name in __fnlower__");
            char fl_name[32];
            strncpy(fl_name, p->previous.str_val, 31);
            fl_name[31] = '\0';
            consume(p, CTOK_COMMA, "Expected ',' in __fnlower__");
            consume(p, CTOK_STR_LIT, "Expected lowering spec in __fnlower__");
            if (p->prog->fn_lower_count < CXC_MAX_FNLOWERS) {
                CxCFnLower *rule = &p->prog->fn_lowers[p->prog->fn_lower_count++];
                memset(rule, 0, sizeof(*rule));
                strncpy(rule->name, fl_name, 31);
                char spec[256];
                strncpy(spec, p->previous.str_val, sizeof(spec) - 1);
                spec[sizeof(spec) - 1] = '\0';
                char *tok = strtok(spec, ", \t\r\n");
                while (tok) {
                    char *col = strchr(tok, ':');
                    if (col) {
                        *col = '\0';
                        const char *tname = col + 1;
                        uint8_t rk = 3;
                        if (strcmp(tname, "byte") == 0 || strcmp(tname, "char") == 0) rk = 1;
                        else if (strcmp(tname, "str") == 0 || strcmp(tname, "ptr") == 0) rk = 2;
                        else if (strcmp(tname, "int") == 0) rk = 3;
                        else if (strcmp(tname, "long") == 0) rk = 4;
                        else if (strcmp(tname, "float") == 0) rk = 5;
                        if (rule->tier_count < 8) {
                            strncpy(rule->tiers[rule->tier_count].target, tok, 31);
                            rule->tiers[rule->tier_count].rank = rk;
                            rule->tier_count++;
                        }
                    } else if (tok[0]) {
                        strncpy(rule->fallback, tok, 31);
                    }
                    tok = strtok(NULL, ", \t\r\n");
                }
            }
            consume(p, CTOK_RPAREN, "Expected ')' after __fnlower__");
            consume(p, CTOK_SEMICOLON, "Expected ';' after __fnlower__");
            continue;
        }

        bool is_zp = false;
        uint8_t zp_addr = 0;
        if (match(p, CTOK_ZP)) {
            is_zp = true;
            if (match(p, CTOK_LPAREN)) {
                consume(p, CTOK_INT_LIT, "Expected zero-page address integer");
                zp_addr = (uint8_t)p->previous.int_val;
                consume(p, CTOK_RPAREN, "Expected ')' after zero-page address");
            }
        }

        if (!is_type_keyword(p) && !is_zp) {
            error_at(p, &p->current, "Expected type specifier at top-level");
            advance(p);
            continue;
        }

        int line = p->current.line;
        bool g_uns = false, g_ptr_long = false;
        int g_sid = -1;
        uint16_t g_ptr_sz = 1;
        CTypeKind type = parse_type_specifier_full(p, &g_uns, &g_ptr_long, &g_sid, &g_ptr_sz);

        consume(p, CTOK_IDENT, "Expected identifier after type");
        char name[32];
        strncpy(name, p->previous.str_val, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';

        if (match(p, CTOK_AT)) {
            is_zp = true;
            consume(p, CTOK_LPAREN, "Expected '(' after __at");
            consume(p, CTOK_INT_LIT, "Expected zero-page address integer");
            zp_addr = (uint8_t)p->previous.int_val;
            consume(p, CTOK_RPAREN, "Expected ')' after address");
        }

        /* Function Definition or Prototype: type name(params) ... */
        if (match(p, CTOK_LPAREN)) {
            CSymbol *fn_sym = find_symbol(p, name);
            if (!fn_sym) {
                fn_sym = add_symbol(p, name, type, true, true, 0, 0);
            }

            /* Parse Parameters into local scope (scope 1) */
            p->current_scope = 1;
            CFuncSig *fs = find_func_sig(p, name);
            p->cur_fn_idx = fs ? (int)(fs - p->funcs) : -1;
            strncpy(p->cur_fn_name, name, sizeof(p->cur_fn_name) - 1);
            p->cur_fn_name[sizeof(p->cur_fn_name) - 1] = '\0';
            p->cur_fn_local_size = fs ? fs->local_size : 0;
            p->cur_local_alloc = 0;
            p->sp_bias = 0;

            int param_idx = 0;
            uint16_t param_off = 0;
            if (!check(p, CTOK_RPAREN)) {
                do {
                    if (match(p, CTOK_ELLIPSIS)) {
                        break;
                    }
                    if (check(p, CTOK_VOID)) {
                        advance(p);
                        if (!check(p, CTOK_STAR)) break;
                        while (match(p, CTOK_STAR)) {}
                        consume(p, CTOK_IDENT, "Expected parameter name");
                        char pname[32];
                        strncpy(pname, p->previous.str_val, sizeof(pname) - 1);
                        pname[sizeof(pname) - 1] = '\0';
                        CSymbol *psym = add_symbol(p, pname, C_TYPE_PTR, false, false, (uint8_t)param_idx, 0);
                        if (psym) {
                            psym->elem_size = 2;
                            psym->is_stack = true;
                            psym->is_stack_param = true;
                            psym->stack_offset = (int)(p->cur_fn_local_size + param_off);
                        }
                        param_off += 2;
                        param_idx++;
                        continue;
                    }
                    bool puns = false, pptr_long = false;
                    int psid = -1;
                    uint16_t pptr_sz = 1;
                    CTypeKind ptype = parse_type_specifier_full(p, &puns, &pptr_long, &psid, &pptr_sz);
                    uint8_t pelem_size = type_elem_size(ptype);
                    consume(p, CTOK_IDENT, "Expected parameter name");
                    char pname[32];
                    strncpy(pname, p->previous.str_val, sizeof(pname) - 1);
                    pname[sizeof(pname) - 1] = '\0';

                    uint8_t preg = (uint8_t)param_idx;
                    CSymbol *psym = add_symbol(p, pname, ptype, false, false, preg, 0);
                    if (psym) {
                        psym->elem_size = pelem_size;
                        psym->is_unsigned = puns;
                        psym->struct_id = psid;
                        psym->ptr_elem_size = pptr_sz;
                        psym->is_stack = true;
                        psym->is_stack_param = true;
                        /* Parameters sit directly above locals on downward (zp_sp),Y frame */
                        psym->stack_offset = (int)(p->cur_fn_local_size + param_off);
                    }
                    param_off += pelem_size;
                    param_idx++;
                } while (match(p, CTOK_COMMA));
            }
            consume(p, CTOK_RPAREN, "Expected ')' after parameters");

            if (match(p, CTOK_SEMICOLON)) {
                /* Function prototype: declaration only, does NOT count as used, emits 0 code bytes */
                if (fn_sym) {
                    fn_sym->func_entry_ip = -1; /* Mark as declared, not defined */
                }
                pop_scope(p, 0);
                p->current_scope = 0;
                p->cur_fn_idx = -1;
                p->cur_fn_local_size = 0;
                continue;
            }

            /* Function Body Definition */
            int entry_ip = p->prog->code_len;
            if (strcmp(name, "main") == 0) {
                p->prog->entry_ip = entry_ip;
                is_export = true;
            }

            if (fn_sym) {
                fn_sym->func_entry_ip = entry_ip;
                fn_sym->offset = (uint16_t)entry_ip;
            }

            /* Register in cxc symbol table */
            int cxc_sym_idx = cxc_symbols_add(&p->prog->symbols, name, SYM_FUNC, (uint16_t)entry_ip);
            if (cxc_sym_idx >= 0) {
                p->prog->symbols.symbols[cxc_sym_idx].is_exported   = is_export;
                p->prog->symbols.symbols[cxc_sym_idx].func_entry_ip = entry_ip;
                for (int ti = 0; ti < p->table_fixup_count; ti++) {
                    if (strcmp(p->table_fixups[ti].func_name, name) == 0) {
                        p->prog->symbols.symbols[cxc_sym_idx].is_referenced = true;
                        break;
                    }
                }
                for (int fi = 0; fi < p->fixup_count; fi++) {
                    if (strcmp(p->fixups[fi].func_name, name) == 0 &&
                        p->prog->code[p->fixups[fi].instr_ip].opcode == OP_LOAD_IMM &&
                        p->prog->code[p->fixups[fi].instr_ip].r_src == 1) {
                        p->prog->symbols.symbols[cxc_sym_idx].is_referenced = true;
                        break;
                    }
                }
            }

            /* Resolve fixups for forward calls & table entries */
            apply_fixups_for_func(p, name, entry_ip);

            /* Allocate local stack frame */
            if (p->cur_fn_local_size > 0) {
                emit_instr(p->prog, OP_SP_SUB, 0, 0, p->cur_fn_local_size, line);
            }

            consume(p, CTOK_LBRACE, "Expected '{' to start function body");
            parse_block(p);

            /* Ensure return instruction with local stack cleanup */
            if (p->prog->code_len == 0 || p->prog->code[p->prog->code_len - 1].opcode != OP_RET) {
                if (p->cur_fn_local_size > 0) {
                    emit_instr(p->prog, OP_SP_ADD, 0, 0, p->cur_fn_local_size, line);
                }
                emit_instr(p->prog, OP_RET, 0, 0, 0, line);
            }

            pop_scope(p, 0);
            p->current_scope = 0;
            p->cur_fn_idx = -1;
            p->cur_fn_local_size = 0;
            p->cur_local_alloc = 0;
            p->sp_bias = 0;
        } else {
            /* Global Variable */
            int arr_len = 0;
            CTypeKind elem_type = type;
            uint8_t elem_size = type_elem_size(elem_type);

            if (is_zp && zp_addr == 0) {
                zp_addr = (uint8_t)p->next_zp_addr;
                p->next_zp_addr += elem_size;
            }

            if (is_zp) {
                CSymbol *sym = add_symbol(p, name, type, true, false, 0, 0);
                if (sym) {
                    sym->is_zp = true;
                    sym->zp_addr = zp_addr;
                    sym->elem_size = elem_size;
                }
                if (match(p, CTOK_ASSIGN)) {
                    int sign = 1;
                    if (match(p, CTOK_MINUS)) sign = -1;
                    else if (match(p, CTOK_PLUS)) sign = 1;
                    if (match(p, CTOK_INT_LIT) || match(p, CTOK_CHAR_LIT)) {
                        int64_t ival = (p->previous.type == CTOK_CHAR_LIT) ? p->previous.int_val : (sign * p->previous.int_val);
                        emit_instr(p->prog, OP_LOAD_IMM, 0, 0, (uint16_t)(ival & 0xFFFF), line);
                        if (elem_size == 4) {
                            emit_instr(p->prog, OP_LOAD_IMM32_HI, 0, 0, (uint16_t)((ival >> 16) & 0xFFFF), line);
                            emit_instr(p->prog, OP_STORE_ZP32, 0, 0, (uint16_t)zp_addr, line);
                        } else if (elem_size == 1) {
                            emit_instr(p->prog, OP_STORE_ZP_U8, 0, 0, (uint16_t)zp_addr, line);
                        } else {
                            emit_instr(p->prog, OP_STORE_ZP, 0, 0, (uint16_t)zp_addr, line);
                        }
                    } else {
                        error_at(p, &p->current, "Expected constant integer for zero-page initializer");
                    }
                }
                consume(p, CTOK_SEMICOLON, "Expected ';' after zero-page variable declaration");
                continue;
            }

            if (match(p, CTOK_LBRACKET)) {
                if (match(p, CTOK_INT_LIT)) {
                    arr_len = (int)p->previous.int_val;
                }
                consume(p, CTOK_RBRACKET, "Expected ']' after array length");
                type = C_TYPE_ARRAY;
            }

            bool is_table = false;
            bool has_scalar_init = false;
            int32_t scalar_init = 0;
            int32_t init_vals[256];
            int init_count = 0;

            if (match(p, CTOK_ASSIGN)) {
                if (match(p, CTOK_LBRACE)) {
                    int target_field_idx = p->prog->packet.field_count;
                    do {
                        int sign = 1;
                        if (match(p, CTOK_MINUS)) sign = -1;
                        else if (match(p, CTOK_PLUS)) sign = 1;

                        if (match(p, CTOK_INT_LIT)) {
                            if (init_count < 256) init_vals[init_count++] = sign * (int32_t)p->previous.int_val;
                        } else if (match(p, CTOK_CHAR_LIT)) {
                            if (init_count < 256) init_vals[init_count++] = (int32_t)p->previous.int_val;
                        } else if (match(p, CTOK_STR_LIT)) {
                            int s_idx = add_string(p->prog, p->previous.str_val);
                            if (init_count < 256) init_vals[init_count++] = (int32_t)((uint32_t)s_idx | CXC_TBL_STR_TAG);
                        } else if (match(p, CTOK_AMP) || check(p, CTOK_IDENT)) {
                            if (p->previous.type == CTOK_AMP) {
                                consume(p, CTOK_IDENT, "Expected function name after '&'");
                            } else {
                                advance(p);
                            }
                            const char *fn = p->previous.str_val;
                            CSymbol *fsym = find_symbol(p, fn);
                            CxCSymbol *cs = cxc_symbols_find(&p->prog->symbols, fn);
                            if (cs) cs->is_referenced = true;
                            if (fsym && fsym->is_func && fsym->func_entry_ip >= 0) {
                                if (init_count < 256) {
                                    init_vals[init_count++] = (int32_t)((uint32_t)fsym->func_entry_ip | CXC_TBL_FUNC_TAG);
                                }
                            } else {
                                if (p->table_fixup_count < C_MAX_TABLE_FIXUPS && init_count < 256) {
                                    CTableFixup *tf = &p->table_fixups[p->table_fixup_count++];
                                    tf->field_idx = target_field_idx;
                                    tf->elem_idx = init_count;
                                    strncpy(tf->func_name, fn, sizeof(tf->func_name) - 1);
                                    tf->func_name[sizeof(tf->func_name) - 1] = '\0';
                                }
                                if (init_count < 256) init_vals[init_count++] = 0;
                            }
                        } else {
                            error_at(p, &p->current, "Expected constant integer, char, or function in array initializer");
                        }
                    } while (match(p, CTOK_COMMA) && !check(p, CTOK_RBRACE));
                    consume(p, CTOK_RBRACE, "Expected '}' after array initializer");
                    is_table = true;
                    if (arr_len == 0) arr_len = init_count;
                } else {
                    int sign = 1;
                    if (match(p, CTOK_MINUS)) sign = -1;
                    else if (match(p, CTOK_PLUS)) sign = 1;
                    if (match(p, CTOK_INT_LIT) || match(p, CTOK_CHAR_LIT)) {
                        scalar_init = (p->previous.type == CTOK_CHAR_LIT)
                            ? (int32_t)p->previous.int_val
                            : (int32_t)(sign * (int64_t)p->previous.int_val);
                        has_scalar_init = true;
                    } else {
                        error_at(p, &p->current, "Expected integer constant for global initializer");
                    }
                }
            }

            uint16_t offset = (uint16_t)p->next_global_offset;
            int alloc_size = (arr_len > 0) ? (arr_len * elem_size) : elem_size;
            p->next_global_offset += alloc_size;

            if (is_table) {
                cxc_packet_add_table(&p->prog->packet, name, offset, arr_len, elem_size, init_vals);
                cxc_symbols_add(&p->prog->symbols, name, SYM_FIELD, offset);
                CSymbol *sym = add_symbol(p, name, type, true, false, offset, arr_len);
                if (sym) { sym->elem_size = elem_size; sym->is_unsigned = g_uns; sym->struct_id = g_sid; sym->ptr_elem_size = g_ptr_sz; }

                for (int i = 0; i < p->packet_var_count; i++) {
                    if (strcmp(p->packet_vars[i].name, name) == 0) {
                        p->packet_vars[i].is_table = true;
                        p->packet_vars[i].elem_size = elem_size;
                        p->packet_vars[i].array_len = arr_len;
                        memcpy(p->packet_vars[i].table_data, init_vals, arr_len * sizeof(int32_t));
                        break;
                    }
                }
            } else if (arr_len > 0) {
                cxc_packet_add_array(&p->prog->packet, name, offset, arr_len, (elem_size == 1) ? FIELD_TYPE_U8_LOW : (elem_size == 4) ? FIELD_TYPE_U32 : FIELD_TYPE_U16);
                cxc_symbols_add(&p->prog->symbols, name, SYM_FIELD, offset);
                CSymbol *sym = add_symbol(p, name, type, true, false, offset, arr_len);
                if (sym) { sym->elem_size = elem_size; sym->is_unsigned = g_uns; sym->struct_id = g_sid; sym->ptr_elem_size = g_ptr_sz; }
            } else {
                cxc_packet_add_field(&p->prog->packet, name, (elem_size == 1) ? FIELD_TYPE_U8_LOW : (elem_size == 4) ? FIELD_TYPE_U32 : FIELD_TYPE_U16);
                if (has_scalar_init) {
                    CxCPacketField *ff = cxc_packet_find_field(&p->prog->packet, name);
                    if (ff) { ff->init_value = scalar_init; ff->has_init = true; }
                }
                cxc_symbols_add(&p->prog->symbols, name, SYM_FIELD, offset);
                CSymbol *sym = add_symbol(p, name, type, true, false, offset, 0);
                if (sym) { sym->elem_size = elem_size; sym->is_unsigned = g_uns; sym->struct_id = g_sid; sym->ptr_elem_size = g_ptr_sz; }
            }

            consume(p, CTOK_SEMICOLON, "Expected ';' after global variable");
        }
    }

    /* Check for unresolved function calls */
    for (int i = 0; i < p->fixup_count; i++) {
        CSymbol *sym = find_symbol(p, p->fixups[i].func_name);
        if (!sym || !sym->is_func || sym->func_entry_ip < 0) {
            fprintf(stderr, "[cxc-c error] Undefined function '%s' called at line %d\n",
                    p->fixups[i].func_name, p->fixups[i].line);
            p->had_error = true;
        }
    }

    return !p->had_error;
}

void cxc_program_init(CxCProgram *prog) {
    memset(prog, 0, sizeof(*prog));
    strcpy(prog->module_name, "Main");
    cxc_packet_init(&prog->packet, "State");
    cxc_symbols_init(&prog->symbols);
    prog->code_len = 0;
    prog->entry_ip = 0;
    prog->import_count = 0;
    prog->str_count = 0;
    prog->org = 0x0800;
    prog->data_mode = 0;
    prog->data_addr = 0x0000;
    prog->zp_lomem = 0x69;
    prog->zp_sp = 0x6F;
    prog->zp_himem = 0x73;
    prog->default_himem = 0x9600;
    prog->cout_addr = 0xFDED;
    prog->sp_used = false;
    prog->print_used = false;
    prog->string_hb = false;
    prog->cpu_model = 0;
}
