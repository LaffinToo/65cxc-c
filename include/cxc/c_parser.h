#ifndef CODEX_C_PARSER_H
#define CODEX_C_PARSER_H

#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include "c_lexer.h"
#include "cxc.h"
#include "cxc_parser.h"
#include "cxc_packet.h"
#include "cxc_symbols.h"

#define C_MAX_SYMBOLS        512
#define C_MAX_FIXUPS         256
#define C_MAX_FUNCS          128
#define C_MAX_ARGS_PER_FUNC  32
#define C_MAX_TABLE_FIXUPS   256

typedef enum {
    C_TYPE_VOID,
    C_TYPE_CHAR,
    C_TYPE_INT,
    C_TYPE_LONG,
    C_TYPE_PTR,
    C_TYPE_ARRAY,
    C_TYPE_STRUCT
} CTypeKind;

#ifndef CXC_ENABLE_STRUCTS
#define CXC_ENABLE_STRUCTS 1
#endif

#if CXC_ENABLE_STRUCTS
#include "c_structs.h"
#else
#define C_MAX_STRUCTS 1
#define C_MAX_STRUCT_MEMBERS 1
typedef struct { char name[1]; uint8_t type; uint16_t offset; uint8_t elem_size; } CStructMember;
typedef struct { char tag[1]; uint16_t total_size; int member_count; CStructMember members[1]; } CStructDef;
static inline CStructMember *find_struct_member(CStructDef *sd, const char *name) { (void)sd; (void)name; return 0; }
#endif

typedef struct {
    char name[32];
    CTypeKind type;
    bool is_global;
    bool is_func;
    uint16_t offset;      /* Packet byte offset or register number (0..15) */
    int array_len;
    uint8_t elem_size;    /* 1 for byte/char, 2 for word/int */
    int func_entry_ip;
    int scope_level;      /* 0 = global, 1 = param/local */
    int struct_id;        /* Index in parser->structs, or -1 */
    bool is_stack_param;  /* True if parameter is passed on stack */
    bool is_stack;        /* True if allocated on downward (zp_sp),Y stack frame */
    int stack_offset;     /* Offset from SP: (zp_sp),Y */
    bool is_zp;           /* True if explicitly bound to Zero Page */
    uint8_t zp_addr;      /* Zero Page hardware address ($00..$FF) */
    bool is_unsigned;     /* True if unsigned */
    uint16_t ptr_elem_size; /* Element size when pointer (e.g. 2 for int*, 4 for long*, struct size) */
} CSymbol;

typedef struct {
    char func_name[32];
    int instr_ip;
    int line;
} CFixup;

typedef struct {
    char name[32];
    CTypeKind type;
    bool is_global;
    uint16_t offset;
    int array_len;
    bool is_table;
    uint8_t elem_size;
    int32_t table_data[256];
} CPacketVar;

typedef struct {
    char     name[32];
    int      arg_count;
    uint8_t  arg_sizes[C_MAX_ARGS_PER_FUNC];
    uint16_t arg_size;
    uint16_t local_size;
    bool     is_defined;
    bool     is_variadic;
    bool     ret_is_long;
} CFuncSig;

typedef struct {
    int  field_idx;
    int  elem_idx;
    char func_name[32];
} CTableFixup;

#define C_MAX_TYPEDEFS   64
#define C_MAX_ENUMS      256
#define C_MAX_BREAK_NEST 16
#define C_MAX_PATCH_IPS  64

typedef struct {
    char      name[32];
    CTypeKind type;
    uint8_t   elem_size;
    bool      is_unsigned;
    bool      ptr_to_long;
    uint16_t  ptr_elem_size;
    int       struct_id;
} CTypedef;

typedef struct {
    char    name[32];
    int32_t value;
} CEnumConst;

typedef struct {
    int break_ips[C_MAX_PATCH_IPS];
    int break_count;
    int cont_ips[C_MAX_PATCH_IPS];
    int cont_count;
    bool allow_continue;
} CLoopCtx;

typedef struct {
    const char *source;
    CLexer lexer;
    CToken current;
    CToken previous;
    bool had_error;

    CxCProgram *prog;

    CSymbol symbols[C_MAX_SYMBOLS];
    int symbol_count;

    CPacketVar packet_vars[C_MAX_SYMBOLS];
    int packet_var_count;

    CFixup fixups[C_MAX_FIXUPS];
    int fixup_count;

    CStructDef structs[C_MAX_STRUCTS];
    int struct_count;

    CFuncSig funcs[C_MAX_FUNCS];
    int func_count;

    CTableFixup table_fixups[C_MAX_TABLE_FIXUPS];
    int table_fixup_count;

    uint16_t sp_bias;
    int cur_fn_idx;
    char cur_fn_name[32];
    uint16_t cur_fn_local_size;
    uint16_t cur_local_alloc;

    int next_global_offset; /* Starts at 0 (resident RAM packet frame) */
    int next_local_reg;     /* Legacy field maintained for compatibility (unused) */
    int next_zp_addr;       /* Auto Zero Page allocator pool ($40..$FF) */
    int current_scope;

    CSymbol *last_lvalue_sym;
    bool     last_expr_is_long;
    bool     last_expr_is_unsigned;
    bool     last_expr_is_u8;
    bool     last_ptr_target_is_long;
    uint16_t last_ptr_elem_size;
    int      last_ptr_struct_id;
    CTypedef   typedefs[C_MAX_TYPEDEFS];
    int        typedef_count;
    CEnumConst enums[C_MAX_ENUMS];
    int        enum_count;
    CLoopCtx   loop_stack[C_MAX_BREAK_NEST];
    int        loop_depth;
} CParser;

void c_parser_init(CParser *parser, const char *source, CxCProgram *prog);
bool c_parse_all(CParser *parser);

#endif /* CODEX_C_PARSER_H */
