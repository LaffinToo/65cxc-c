#ifndef CODEX_CXC_PARSER_H
#define CODEX_CXC_PARSER_H

#include "cxc.h"
#include "cxc_lexer.h"
#include "cxc_packet.h"
#include "cxc_symbols.h"

typedef enum {
    OP_NOP = 0,
    OP_LOAD_IMM,       /* rX = imm16 */
    OP_LOAD_FIELD,     /* rX = packet[offset] */
    OP_STORE_FIELD,    /* packet[offset] = rX */
    OP_MOV,            /* rX = rY */
    OP_ADD,            /* rX += rY */
    OP_SUB,            /* rX -= rY */
    OP_MUL,            /* rX *= rY */
    OP_DIV,            /* rX /= rY */
    OP_MOD,            /* rX %= rY */
    OP_AND,            /* rX &= rY */
    OP_OR,             /* rX |= rY */
    OP_XOR,            /* rX ^= rY */
    OP_SHL,            /* rX <<= rY */
    OP_SHR,            /* rX >>= rY */
    OP_CMP_EQ,         /* rX = (rX == rY) */
    OP_CMP_NE,         /* rX = (rX != rY) */
    OP_CMP_LT,         /* rX = (rX < rY) */
    OP_CMP_LE,         /* rX = (rX <= rY) */
    OP_CMP_GT,         /* rX = (rX > rY) */
    OP_CMP_GE,         /* rX = (rX >= rY) */
    OP_NOT,            /* rX = !rX */
    OP_JMP,            /* IP = target */
    OP_JZ,             /* if (!rX) IP = target */
    OP_JNZ,            /* if (rX) IP = target */
    OP_LOAD_ELEM,      /* r_dst = packet[imm_or_offset + (r_src * 2)] */
    OP_STORE_ELEM,     /* packet[imm_or_offset + (r_src * 2)] = r_dst */
    OP_LOAD_ELEM_U8,   /* r_dst = (uint8_t)packet[imm_or_offset + r_src] */
    OP_STORE_ELEM_U8,  /* packet[imm_or_offset + r_src] = (uint8_t)r_dst */
    OP_LOAD_STR,       /* r_dst = str_table[imm_or_offset] */
    OP_CALL_INTERNAL,  /* Call function at IP */
    OP_CALL_CODEX,     /* Call external Codex Coord */
    OP_RET,            /* return rX */
    OP_HALT,           /* halt execution */
    OP_STACK_CHECK,    /* Check stack headroom: imm_or_offset = required_bytes */
    OP_PUSH_ARG,       /* Push r_src onto stack */
    OP_POP_ARGS,       /* Clean imm_or_offset bytes from stack */
    OP_LOAD_STACK,     /* r_dst = stack[imm_or_offset + SP] */
    OP_STORE_STACK,    /* stack[imm_or_offset + SP] = r_src */
    OP_RAW_ASM,        /* Raw inline assembly: imm_or_offset = string table idx */
    OP_LOAD_ZP,        /* r_dst = ZP[imm_or_offset] (16-bit) */
    OP_STORE_ZP,       /* ZP[imm_or_offset] = r_src (16-bit) */
    OP_LOAD_ZP_U8,     /* r_dst = (uint8_t)ZP[imm_or_offset] */
    OP_STORE_ZP_U8,    /* ZP[imm_or_offset] = (uint8_t)r_src */
    OP_CALL_IND,       /* Indirect call through address in r_dst */
    OP_SP_SUB,         /* SP -= imm_or_offset (downward stack frame alloc) */
    OP_SP_ADD,         /* SP += imm_or_offset (downward stack frame free) */
    /* 32-bit long operations (t0=$02/$03/$08/$09, t1=$04/$05/$0A/$0B) */
    OP_LOAD_IMM32_HI,  /* tX_hi16 = imm_or_offset */
    OP_LOAD_STACK32,   /* tX_32 = stack[imm_or_offset + SP] */
    OP_STORE_STACK32,  /* stack[imm_or_offset + SP] = tX_32 */
    OP_LOAD_FIELD32,   /* tX_32 = packet[offset] */
    OP_STORE_FIELD32,  /* packet[offset] = tX_32 */
    OP_LOAD_ZP32,      /* tX_32 = ZP[imm_or_offset] */
    OP_STORE_ZP32,     /* ZP[imm_or_offset] = tX_32 */
    OP_LOAD_ELEM32,    /* t_dst_32 = *(uint32_t *)t_src */
    OP_STORE_ELEM32,   /* *(uint32_t *)t_src = t_dst_32 */
    OP_MOV32,          /* tX_32 = tY_32 */
    OP_ADD32,          /* tX_32 += tY_32 */
    OP_SUB32,          /* tX_32 -= tY_32 */
    OP_MUL32,          /* tX_32 *= tY_32 */
    OP_DIV32,          /* tX_32 /= tY_32 */
    OP_MOD32,          /* tX_32 %= tY_32 */
    OP_AND32,          /* tX_32 &= tY_32 */
    OP_OR32,           /* tX_32 |= tY_32 */
    OP_XOR32,          /* tX_32 ^= tY_32 */
    OP_SHL32,          /* tX_32 <<= 1 */
    OP_SHR32,          /* tX_32 >>= 1 */
    OP_CMP_EQ32,       /* tX_16 = (tX_32 == tY_32) */
    OP_CMP_NE32,       /* tX_16 = (tX_32 != tY_32) */
    OP_CMP_LT32,       /* tX_16 = (tX_32 < tY_32) */
    OP_CMP_LE32,       /* tX_16 = (tX_32 <= tY_32) */
    OP_CMP_GT32,       /* tX_16 = (tX_32 > tY_32) */
    OP_CMP_GE32,       /* tX_16 = (tX_32 >= tY_32) */
    OP_NOT32,          /* tX_16 = !tX_32 */
    OP_JZ32,           /* if (!tX_32) IP = target */
    OP_JNZ32,          /* if (tX_32) IP = target */
    OP_SEXT16_32,      /* sign-extend tX_16 -> tX_32 */
    OP_ZEXT16_32,      /* zero-extend tX_16 -> tX_32 */
    OP_CMP_SLT,        /* signed 16-bit < */
    OP_CMP_SLE,        /* signed 16-bit <= */
    OP_CMP_SGT,        /* signed 16-bit > */
    OP_CMP_SGE,        /* signed 16-bit >= */
    OP_CMP_SLT32,      /* signed 32-bit < */
    OP_CMP_SLE32,      /* signed 32-bit <= */
    OP_CMP_SGT32,      /* signed 32-bit > */
    OP_CMP_SGE32,      /* signed 32-bit >= */
    OP_PUSH_TMP,       /* push tX (16-bit) onto hardware Page-1 stack */
    OP_POP_TMP,        /* pop tX (16-bit) from hardware Page-1 stack */
    OP_BR_EQ,          /* if (rX == rY) IP = target */
    OP_BR_NE,          /* if (rX != rY) IP = target */
    OP_BR_LT,          /* if (rX < rY) IP = target */
    OP_BR_LE,          /* if (rX <= rY) IP = target */
    OP_BR_GT,          /* if (rX > rY) IP = target */
    OP_BR_GE,          /* if (rX >= rY) IP = target */
    OP_BR_SLT,         /* if ((int)rX < (int)rY) IP = target */
    OP_BR_SLE,         /* if ((int)rX <= (int)rY) IP = target */
    OP_BR_SGT,         /* if ((int)rX > (int)rY) IP = target */
    OP_BR_SGE          /* if ((int)rX >= (int)rY) IP = target */
} CxCOpcode;

#define OP_COUNT (OP_BR_SGE + 1)

#define CXC_MAX_STRINGS 256
#define CXC_MAX_ASM_EQUS 64
#define CXC_MAX_IMPORTS 16
#define CXC_MAX_FIXUPS  512
#define CXC_MAX_FNLOWERS 16

typedef struct {
    char    target[32];
    uint8_t rank; /* 1=byte, 2=str, 3=int, 4=long, 5=float */
} CxCFnLowerTier;

typedef struct {
    char           name[32];
    CxCFnLowerTier tiers[8];
    int            tier_count;
    char           fallback[32];
} CxCFnLower;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    char     name[48];
    uint16_t value;
} CxCAsmEqu;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    char           name[64];
    char           filepath[256];
    CxCSymbolTable symbols;
    CxCPacketDef   packet;
    bool           is_loaded;
} CxCImportedModule;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    int  instr_ip;
    char func_name[32];
    int  line;
} CxCFixup;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    CxCOpcode opcode;
    uint8_t   r_dst;       /* Destination register index (0..7) */
    uint8_t   r_src;       /* Source register index (0..7) */
    uint16_t  imm_or_offset; /* Immediate value, field offset, or target IP */
    int       line;        /* Source line for debugging */
} CxCInstr;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    char              module_name[64];
    char              source_path[256];
    CxCPacketDef      packet;
    CxCSymbolTable    symbols;
    CxCInstr          code[CXC_MAX_CODE_SIZE];
    int               code_len;
    int               entry_ip;
    char              str_table[CXC_MAX_STRINGS][256];
    int               str_count;
    char              asm_table[CXC_MAX_STRINGS][2048];
    int               asm_count;
    CxCAsmEqu         asm_equs[CXC_MAX_ASM_EQUS];
    int               asm_equ_count;
    CxCImportedModule imports[CXC_MAX_IMPORTS];
    int               import_count;
    uint16_t          org;          /* Code origin (default: 0x0800) */
    uint8_t           data_mode;    /* Data placement mode: 0=Front, 1=End, 2=Ext, 3=Legacy */
    uint16_t          data_addr;    /* External data address for Mode 2 */
    bool              is_rom;       /* Emit as padded ROM image with $FFFA..$FFFF vectors */
    uint16_t          rom_size;     /* ROM size in bytes (8192, 12288, 16384, 32768) */
    bool              is_routine;   /* Emit as callable routine/library (no startup STP, pure RTS) */
    bool              is_reloc;     /* Emit self-relocating binary with delta table preamble */
    uint8_t           zp_lomem;     /* LOMEM ZP pointer (default: $69) */
    uint8_t           zp_sp;        /* SP ZP pointer (default: $6F) */
    uint8_t           zp_himem;     /* HIMEM ZP pointer (default: $73) */
    uint16_t          default_himem;/* Fallback HIMEM address (default: $9600) */
    uint16_t          cout_addr;    /* Character output routine (default: $FDED) */
    uint8_t           exit_mode;    /* 0=caller RTS, 1=Apple zp-save/restore RTS, 2=JMP quit_addr */
    uint16_t          quit_addr;    /* Quit vector for exit_mode 2 (default: $E000 ProDOS) */
    uint16_t          ceiling;      /* Profile memory ceiling (0 = format default) */
    bool              sp_used;      /* True if any function uses downward stack frames */
    bool              print_used;   /* True if print_u16 runtime is needed */
    bool              string_hb;    /* True if strings are high-bit terminated (.asciihb) */
    uint8_t           cpu_model;    /* 0 = 65C02, 1 = 6502 */
    CxCFnLower        fn_lowers[CXC_MAX_FNLOWERS];
    int               fn_lower_count;
} CxCProgram;

#define CXC_CPU_65C02 0
#define CXC_CPU_6502  1

typedef struct {
    CxCLexer    lexer;
    CxCToken    current;
    CxCToken    previous;
    CxCProgram *prog;
    CxCFixup    fixups[CXC_MAX_FIXUPS];
    int         fixup_count;
    bool        had_error;
} CxCParser;

void cxc_program_init(CxCProgram *prog);
int  cxc_parse_source(CxCProgram *prog, const char *source);
int  cxc_parse_file(CxCProgram *prog, const char *filepath);

#endif /* CODEX_CXC_PARSER_H */