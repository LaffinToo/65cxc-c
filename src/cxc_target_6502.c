/*
 * cxc_target_6502.c -- MOS 65C02 Code Generator & Container Output Extension
 *
 * Written by Luis Espinoza (Laffin) <laffintoo@gmail.com>
 *
 * Table-driven micro-step instruction emitter with 256-entry opcode table
 * derived from cx65 (mod_65cpu.c). Uses direct jump-table dispatch.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifndef _MSC_VER
#include <strings.h>
#endif
#include <stdint.h>
#include <stdbool.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif
#include "cxc_target_6502.h"
#include "sys/dos33.h"

static inline void close_output_file(FILE *fp, bool to_stdout) {
    if (!fp) return;
    if (to_stdout) fflush(fp);
    else fclose(fp);
}

/* Zero page register bases:
 * $10..$1F: Temporary Evaluation Registers (t0..t7)
 * $20..$3F: User Virtual Registers / Packet State (r0..r15)
 */
#define ZP_EVAL_BASE 0x10
#define ZP_USER_BASE 0x20
#define ZP_REG_BASE  0x20

#define CXC_RELOC_PREAMBLE_SIZE 306

/* =============================================================================
 * 6502/65C02 256-Element Opcode Table (cx65 mod_65cpu.c unified design)
 * ============================================================================= */

typedef enum {
    M65_AM_IMP = 0, /* Implied / Inherent / Accumulator */
    M65_AM_IMM,     /* Immediate: #$nn */
    M65_AM_ZP,      /* Zero Page: $nn */
    M65_AM_ZP_X,    /* Zero Page, X: $nn,X */
    M65_AM_ZP_Y,    /* Zero Page, Y: $nn,Y */
    M65_AM_ABS,     /* Absolute: $nnnn */
    M65_AM_ABS_X,   /* Absolute, X: $nnnn,X */
    M65_AM_ABS_Y,   /* Absolute, Y: $nnnn,Y */
    M65_AM_IND,     /* Indirect: ($nnnn) */
    M65_AM_IND_X,   /* Indexed Indirect: ($nn,X) */
    M65_AM_IND_Y,   /* Indirect Indexed: ($nn),Y */
    M65_AM_REL      /* Relative: label */
} AddressingMode;

typedef struct {
    const char     *name;
    AddressingMode  mode;
    uint8_t         bytes;
} OpcodeInfo;

static const OpcodeInfo g_65_opcodes[256] = {
    /* 0x00 */ { "BRK", M65_AM_IMP,   1 },
    /* 0x01 */ { "ORA", M65_AM_IND_X, 2 },
    /* 0x02 */ { "???", M65_AM_IMP,   1 },
    /* 0x03 */ { "???", M65_AM_IMP,   1 },
    /* 0x04 */ { "TSB", M65_AM_ZP,    2 },
    /* 0x05 */ { "ORA", M65_AM_ZP,    2 },
    /* 0x06 */ { "ASL", M65_AM_ZP,    2 },
    /* 0x07 */ { "RMB0",M65_AM_ZP,    2 },
    /* 0x08 */ { "PHP", M65_AM_IMP,   1 },
    /* 0x09 */ { "ORA", M65_AM_IMM,   2 },
    /* 0x0A */ { "ASL", M65_AM_IMP,   1 },
    /* 0x0B */ { "???", M65_AM_IMP,   1 },
    /* 0x0C */ { "TSB", M65_AM_ABS,   3 },
    /* 0x0D */ { "ORA", M65_AM_ABS,   3 },
    /* 0x0E */ { "ASL", M65_AM_ABS,   3 },
    /* 0x0F */ { "BBR0",M65_AM_ZP,    3 },
    /* 0x10 */ { "BPL", M65_AM_REL,   2 },
    /* 0x11 */ { "ORA", M65_AM_IND_Y, 2 },
    /* 0x12 */ { "ORA", M65_AM_ZP,    2 },
    /* 0x13 */ { "???", M65_AM_IMP,   1 },
    /* 0x14 */ { "TRB", M65_AM_ZP,    2 },
    /* 0x15 */ { "ORA", M65_AM_ZP_X,  2 },
    /* 0x16 */ { "ASL", M65_AM_ZP_X,  2 },
    /* 0x17 */ { "RMB1",M65_AM_ZP,    2 },
    /* 0x18 */ { "CLC", M65_AM_IMP,   1 },
    /* 0x19 */ { "ORA", M65_AM_ABS_Y, 3 },
    /* 0x1A */ { "INC", M65_AM_IMP,   1 },
    /* 0x1B */ { "???", M65_AM_IMP,   1 },
    /* 0x1C */ { "TRB", M65_AM_ABS,   3 },
    /* 0x1D */ { "ORA", M65_AM_ABS_X, 3 },
    /* 0x1E */ { "ASL", M65_AM_ABS_X, 3 },
    /* 0x1F */ { "BBR1",M65_AM_ZP,    3 },
    /* 0x20 */ { "JSR", M65_AM_ABS,   3 },
    /* 0x21 */ { "AND", M65_AM_IND_X, 2 },
    /* 0x22 */ { "???", M65_AM_IMP,   1 },
    /* 0x23 */ { "???", M65_AM_IMP,   1 },
    /* 0x24 */ { "BIT", M65_AM_ZP,    2 },
    /* 0x25 */ { "AND", M65_AM_ZP,    2 },
    /* 0x26 */ { "ROL", M65_AM_ZP,    2 },
    /* 0x27 */ { "RMB2",M65_AM_ZP,    2 },
    /* 0x28 */ { "PLP", M65_AM_IMP,   1 },
    /* 0x29 */ { "AND", M65_AM_IMM,   2 },
    /* 0x2A */ { "ROL", M65_AM_IMP,   1 },
    /* 0x2B */ { "???", M65_AM_IMP,   1 },
    /* 0x2C */ { "BIT", M65_AM_ABS,   3 },
    /* 0x2D */ { "AND", M65_AM_ABS,   3 },
    /* 0x2E */ { "ROL", M65_AM_ABS,   3 },
    /* 0x2F */ { "BBR2",M65_AM_ZP,    3 },
    /* 0x30 */ { "BMI", M65_AM_REL,   2 },
    /* 0x31 */ { "AND", M65_AM_IND_Y, 2 },
    /* 0x32 */ { "AND", M65_AM_ZP,    2 },
    /* 0x33 */ { "???", M65_AM_IMP,   1 },
    /* 0x34 */ { "BIT", M65_AM_ZP_X,  2 },
    /* 0x35 */ { "AND", M65_AM_ZP_X,  2 },
    /* 0x36 */ { "ROL", M65_AM_ZP_X,  2 },
    /* 0x37 */ { "RMB3",M65_AM_ZP,    2 },
    /* 0x38 */ { "SEC", M65_AM_IMP,   1 },
    /* 0x39 */ { "AND", M65_AM_ABS_Y, 3 },
    /* 0x3A */ { "DEC", M65_AM_IMP,   1 },
    /* 0x3B */ { "???", M65_AM_IMP,   1 },
    /* 0x3C */ { "BIT", M65_AM_ABS_X, 3 },
    /* 0x3D */ { "AND", M65_AM_ABS_X, 3 },
    /* 0x3E */ { "ROL", M65_AM_ABS_X, 3 },
    /* 0x3F */ { "BBR3",M65_AM_ZP,    3 },
    /* 0x40 */ { "RTI", M65_AM_IMP,   1 },
    /* 0x41 */ { "EOR", M65_AM_IND_X, 2 },
    /* 0x42 */ { "???", M65_AM_IMP,   1 },
    /* 0x43 */ { "???", M65_AM_IMP,   1 },
    /* 0x44 */ { "???", M65_AM_IMP,   1 },
    /* 0x45 */ { "EOR", M65_AM_ZP,    2 },
    /* 0x46 */ { "LSR", M65_AM_ZP,    2 },
    /* 0x47 */ { "RMB4",M65_AM_ZP,    2 },
    /* 0x48 */ { "PHA", M65_AM_IMP,   1 },
    /* 0x49 */ { "EOR", M65_AM_IMM,   2 },
    /* 0x4A */ { "LSR", M65_AM_IMP,   1 },
    /* 0x4B */ { "???", M65_AM_IMP,   1 },
    /* 0x4C */ { "JMP", M65_AM_ABS,   3 },
    /* 0x4D */ { "EOR", M65_AM_ABS,   3 },
    /* 0x4E */ { "LSR", M65_AM_ABS,   3 },
    /* 0x4F */ { "BBR4",M65_AM_ZP,    3 },
    /* 0x50 */ { "BVC", M65_AM_REL,   2 },
    /* 0x51 */ { "EOR", M65_AM_IND_Y, 2 },
    /* 0x52 */ { "EOR", M65_AM_ZP,    2 },
    /* 0x53 */ { "???", M65_AM_IMP,   1 },
    /* 0x54 */ { "???", M65_AM_IMP,   1 },
    /* 0x55 */ { "EOR", M65_AM_ZP_X,  2 },
    /* 0x56 */ { "LSR", M65_AM_ZP_X,  2 },
    /* 0x57 */ { "RMB5",M65_AM_ZP,    2 },
    /* 0x58 */ { "CLI", M65_AM_IMP,   1 },
    /* 0x59 */ { "EOR", M65_AM_ABS_Y, 3 },
    /* 0x5A */ { "PHY", M65_AM_IMP,   1 },
    /* 0x5B */ { "???", M65_AM_IMP,   1 },
    /* 0x5C */ { "???", M65_AM_IMP,   1 },
    /* 0x5D */ { "EOR", M65_AM_ABS_X, 3 },
    /* 0x5E */ { "LSR", M65_AM_ABS_X, 3 },
    /* 0x5F */ { "BBR5",M65_AM_ZP,    3 },
    /* 0x60 */ { "RTS", M65_AM_IMP,   1 },
    /* 0x61 */ { "ADC", M65_AM_IND_X, 2 },
    /* 0x62 */ { "???", M65_AM_IMP,   1 },
    /* 0x63 */ { "???", M65_AM_IMP,   1 },
    /* 0x64 */ { "STZ", M65_AM_ZP,    2 },
    /* 0x65 */ { "ADC", M65_AM_ZP,    2 },
    /* 0x66 */ { "ROR", M65_AM_ZP,    2 },
    /* 0x67 */ { "RMB6",M65_AM_ZP,    2 },
    /* 0x68 */ { "PLA", M65_AM_IMP,   1 },
    /* 0x69 */ { "ADC", M65_AM_IMM,   2 },
    /* 0x6A */ { "ROR", M65_AM_IMP,   1 },
    /* 0x6B */ { "???", M65_AM_IMP,   1 },
    /* 0x6C */ { "JMP", M65_AM_IND,   3 },
    /* 0x6D */ { "ADC", M65_AM_ABS,   3 },
    /* 0x6E */ { "ROR", M65_AM_ABS,   3 },
    /* 0x6F */ { "BBR6",M65_AM_ZP,    3 },
    /* 0x70 */ { "BVS", M65_AM_REL,   2 },
    /* 0x71 */ { "ADC", M65_AM_IND_Y, 2 },
    /* 0x72 */ { "ADC", M65_AM_ZP,    2 },
    /* 0x73 */ { "???", M65_AM_IMP,   1 },
    /* 0x74 */ { "STZ", M65_AM_ZP_X,  2 },
    /* 0x75 */ { "ADC", M65_AM_ZP_X,  2 },
    /* 0x76 */ { "ROR", M65_AM_ZP_X,  2 },
    /* 0x77 */ { "RMB7",M65_AM_ZP,    2 },
    /* 0x78 */ { "SEI", M65_AM_IMP,   1 },
    /* 0x79 */ { "ADC", M65_AM_ABS_Y, 3 },
    /* 0x7A */ { "PLY", M65_AM_IMP,   1 },
    /* 0x7B */ { "???", M65_AM_IMP,   1 },
    /* 0x7C */ { "JMP", M65_AM_IND_X, 3 },
    /* 0x7D */ { "ADC", M65_AM_ABS_X, 3 },
    /* 0x7E */ { "ROR", M65_AM_ABS_X, 3 },
    /* 0x7F */ { "BBR7",M65_AM_ZP,    3 },
    /* 0x80 */ { "BRA", M65_AM_REL,   2 },
    /* 0x81 */ { "STA", M65_AM_IND_X, 2 },
    /* 0x82 */ { "???", M65_AM_IMP,   1 },
    /* 0x83 */ { "???", M65_AM_IMP,   1 },
    /* 0x84 */ { "STY", M65_AM_ZP,    2 },
    /* 0x85 */ { "STA", M65_AM_ZP,    2 },
    /* 0x86 */ { "STX", M65_AM_ZP,    2 },
    /* 0x87 */ { "SMB0",M65_AM_ZP,    2 },
    /* 0x88 */ { "DEY", M65_AM_IMP,   1 },
    /* 0x89 */ { "BIT", M65_AM_IMM,   2 },
    /* 0x8A */ { "TXA", M65_AM_IMP,   1 },
    /* 0x8B */ { "???", M65_AM_IMP,   1 },
    /* 0x8C */ { "STY", M65_AM_ABS,   3 },
    /* 0x8D */ { "STA", M65_AM_ABS,   3 },
    /* 0x8E */ { "STX", M65_AM_ABS,   3 },
    /* 0x8F */ { "BBS0",M65_AM_ZP,    3 },
    /* 0x90 */ { "BCC", M65_AM_REL,   2 },
    /* 0x91 */ { "STA", M65_AM_IND_Y, 2 },
    /* 0x92 */ { "STA", M65_AM_ZP,    2 },
    /* 0x93 */ { "???", M65_AM_IMP,   1 },
    /* 0x94 */ { "STY", M65_AM_ZP_X,  2 },
    /* 0x95 */ { "STA", M65_AM_ZP_X,  2 },
    /* 0x96 */ { "STX", M65_AM_ZP_Y,  2 },
    /* 0x97 */ { "SMB1",M65_AM_ZP,    2 },
    /* 0x98 */ { "TYA", M65_AM_IMP,   1 },
    /* 0x99 */ { "STA", M65_AM_ABS_Y, 3 },
    /* 0x9A */ { "TXS", M65_AM_IMP,   1 },
    /* 0x9B */ { "???", M65_AM_IMP,   1 },
    /* 0x9C */ { "STZ", M65_AM_ABS,   3 },
    /* 0x9D */ { "STA", M65_AM_ABS_X, 3 },
    /* 0x9E */ { "STZ", M65_AM_ABS_X, 3 },
    /* 0x9F */ { "BBS1",M65_AM_ZP,    3 },
    /* 0xA0 */ { "LDY", M65_AM_IMM,   2 },
    /* 0xA1 */ { "LDA", M65_AM_IND_X, 2 },
    /* 0xA2 */ { "LDX", M65_AM_IMM,   2 },
    /* 0xA3 */ { "???", M65_AM_IMP,   1 },
    /* 0xA4 */ { "LDY", M65_AM_ZP,    2 },
    /* 0xA5 */ { "LDA", M65_AM_ZP,    2 },
    /* 0xA6 */ { "LDX", M65_AM_ZP,    2 },
    /* 0xA7 */ { "SMB2",M65_AM_ZP,    2 },
    /* 0xA8 */ { "TAY", M65_AM_IMP,   1 },
    /* 0xA9 */ { "LDA", M65_AM_IMM,   2 },
    /* 0xAA */ { "TAX", M65_AM_IMP,   1 },
    /* 0xAB */ { "???", M65_AM_IMP,   1 },
    /* 0xAC */ { "LDY", M65_AM_ABS,   3 },
    /* 0xAD */ { "LDA", M65_AM_ABS,   3 },
    /* 0xAE */ { "LDX", M65_AM_ABS,   3 },
    /* 0xAF */ { "BBS2",M65_AM_ZP,    3 },
    /* 0xB0 */ { "BCS", M65_AM_REL,   2 },
    /* 0xB1 */ { "LDA", M65_AM_IND_Y, 2 },
    /* 0xB2 */ { "LDA", M65_AM_ZP,    2 },
    /* 0xB3 */ { "???", M65_AM_IMP,   1 },
    /* 0xB4 */ { "LDY", M65_AM_ZP_X,  2 },
    /* 0xB5 */ { "LDA", M65_AM_ZP_X,  2 },
    /* 0xB6 */ { "LDX", M65_AM_ZP_Y,  2 },
    /* 0xB7 */ { "SMB3",M65_AM_ZP,    2 },
    /* 0xB8 */ { "CLV", M65_AM_IMP,   1 },
    /* 0xB9 */ { "LDA", M65_AM_ABS_Y, 3 },
    /* 0xBA */ { "TSX", M65_AM_IMP,   1 },
    /* 0xBB */ { "???", M65_AM_IMP,   1 },
    /* 0xBC */ { "LDY", M65_AM_ABS_X, 3 },
    /* 0xBD */ { "LDA", M65_AM_ABS_X, 3 },
    /* 0xBE */ { "LDX", M65_AM_ABS_Y, 3 },
    /* 0xBF */ { "BBS3",M65_AM_ZP,    3 },
    /* 0xC0 */ { "CPY", M65_AM_IMM,   2 },
    /* 0xC1 */ { "CMP", M65_AM_IND_X, 2 },
    /* 0xC2 */ { "???", M65_AM_IMP,   1 },
    /* 0xC3 */ { "???", M65_AM_IMP,   1 },
    /* 0xC4 */ { "CPY", M65_AM_ZP,    2 },
    /* 0xC5 */ { "CMP", M65_AM_ZP,    2 },
    /* 0xC6 */ { "DEC", M65_AM_ZP,    2 },
    /* 0xC7 */ { "SMB4",M65_AM_ZP,    2 },
    /* 0xC8 */ { "INY", M65_AM_IMP,   1 },
    /* 0xC9 */ { "CMP", M65_AM_IMM,   2 },
    /* 0xCA */ { "DEX", M65_AM_IMP,   1 },
    /* 0xCB */ { "WAI", M65_AM_IMP,   1 },
    /* 0xCC */ { "CPY", M65_AM_ABS,   3 },
    /* 0xCD */ { "CMP", M65_AM_ABS,   3 },
    /* 0xCE */ { "DEC", M65_AM_ABS,   3 },
    /* 0xCF */ { "BBS4",M65_AM_ZP,    3 },
    /* 0xD0 */ { "BNE", M65_AM_REL,   2 },
    /* 0xD1 */ { "CMP", M65_AM_IND_Y, 2 },
    /* 0xD2 */ { "CMP", M65_AM_ZP,    2 },
    /* 0xD3 */ { "???", M65_AM_IMP,   1 },
    /* 0xD4 */ { "???", M65_AM_IMP,   1 },
    /* 0xD5 */ { "CMP", M65_AM_ZP_X,  2 },
    /* 0xD6 */ { "DEC", M65_AM_ZP_X,  2 },
    /* 0xD7 */ { "SMB5",M65_AM_ZP,    2 },
    /* 0xD8 */ { "CLD", M65_AM_IMP,   1 },
    /* 0xD9 */ { "CMP", M65_AM_ABS_Y, 3 },
    /* 0xDA */ { "PHX", M65_AM_IMP,   1 },
    /* 0xDB */ { "STP", M65_AM_IMP,   1 },
    /* 0xDC */ { "???", M65_AM_IMP,   1 },
    /* 0xDD */ { "CMP", M65_AM_ABS_X, 3 },
    /* 0xDE */ { "DEC", M65_AM_ABS_X, 3 },
    /* 0xDF */ { "BBS5",M65_AM_ZP,    3 },
    /* 0xE0 */ { "CPX", M65_AM_IMM,   2 },
    /* 0xE1 */ { "SBC", M65_AM_IND_X, 2 },
    /* 0xE2 */ { "???", M65_AM_IMP,   1 },
    /* 0xE3 */ { "???", M65_AM_IMP,   1 },
    /* 0xE4 */ { "CPX", M65_AM_ZP,    2 },
    /* 0xE5 */ { "SBC", M65_AM_ZP,    2 },
    /* 0xE6 */ { "INC", M65_AM_ZP,    2 },
    /* 0xE7 */ { "SMB6",M65_AM_ZP,    2 },
    /* 0xE8 */ { "INX", M65_AM_IMP,   1 },
    /* 0xE9 */ { "SBC", M65_AM_IMM,   2 },
    /* 0xEA */ { "NOP", M65_AM_IMP,   1 },
    /* 0xEB */ { "???", M65_AM_IMP,   1 },
    /* 0xEC */ { "CPX", M65_AM_ABS,   3 },
    /* 0xED */ { "SBC", M65_AM_ABS,   3 },
    /* 0xEE */ { "INC", M65_AM_ABS,   3 },
    /* 0xEF */ { "BBS6",M65_AM_ZP,    3 },
    /* 0xF0 */ { "BEQ", M65_AM_REL,   2 },
    /* 0xF1 */ { "SBC", M65_AM_IND_Y, 2 },
    /* 0xF2 */ { "SBC", M65_AM_ZP,    2 },
    /* 0xF3 */ { "???", M65_AM_IMP,   1 },
    /* 0xF4 */ { "???", M65_AM_IMP,   1 },
    /* 0xF5 */ { "SBC", M65_AM_ZP_X,  2 },
    /* 0xF6 */ { "INC", M65_AM_ZP_X,  2 },
    /* 0xF7 */ { "SMB7",M65_AM_ZP,    2 },
    /* 0xF8 */ { "SED", M65_AM_IMP,   1 },
    /* 0xF9 */ { "SBC", M65_AM_ABS_Y, 3 },
    /* 0xFA */ { "PLX", M65_AM_IMP,   1 },
    /* 0xFB */ { "???", M65_AM_IMP,   1 },
    /* 0xFC */ { "???", M65_AM_IMP,   1 },
    /* 0xFD */ { "SBC", M65_AM_ABS_X, 3 },
    /* 0xFE */ { "INC", M65_AM_ABS_X, 3 },
    /* 0xFF */ { "BBS7",M65_AM_ZP,    3 }
};

/* =============================================================================
 * CPU Variants (cpus.tini) + Profile Output Blocks
 *
 * g_op_disabled is a parallel 1-byte-per-entry mask over g_65_opcodes
 * (zero-initialized = all enabled, so default behaviour is unchanged).
 * cxc_cpu_apply() resets it and flips entries named in the selected
 * [cpu/<name>] disable= list (base= chains inherited). find_opcode_*()
 * skips disabled entries, so both the standalone assembler and inline
 * #asm reject them. The 6502<->65C02 *form* delta stays code-side
 * (sa_is_65c02_only); cpus.tini adds mnemonic-level flips for variants
 * (e.g. cpu=nes disables SED/CLD on a 6502 base).
 * ============================================================================= */

static uint8_t g_op_disabled[256];
static char g_cpu_name[32] = "rockwell";  /* default = fullest chip (all enabled) */
static const TiniDoc *g_cpu_doc = NULL;
static char *g_asm_header = NULL;   /* [output/<fmt>/header] $text (asm fmt) */
static char *g_asm_footer = NULL;   /* [output/<fmt>/footer] $text (asm fmt) */

static char *cx_dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

bool cxc_mnem_disabled(const char *mnem) {
    bool any = false;
    if (!mnem) return false;
    for (int i = 0; i < 256; i++) {
        if (strcasecmp(g_65_opcodes[i].name, mnem) == 0) {
            any = true;
            if (!g_op_disabled[i]) return false;
        }
    }
    return any;
}

const char *cxc_cpu_name(void) { return g_cpu_name; }

static bool cpu_apply_disable_list(const char *list, const char *cpuname) {
    char buf[1024];
    strncpy(buf, list, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *tok = strtok(buf, ", \t\r\n");
    while (tok) {
        int matches = 0;
        for (int i = 0; i < 256; i++) {
            if (strcasecmp(g_65_opcodes[i].name, tok) == 0) {
                g_op_disabled[i] = 1;
                matches++;
            }
        }
        if (!matches) {
            fprintf(stderr, "[cxc-c error] cpus.tini: cpu '%s' disables unknown mnemonic '%s'\n", cpuname, tok);
            return false;
        }
        tok = strtok(NULL, ", \t\r\n");
    }
    return true;
}

static bool cpu_name_is_builtin(const char *name) {
    /* 6502/65c02 families plus rockwell (the full/default CMOS chip). */
    return strcasecmp(name, "6502") == 0 || strcasecmp(name, "65c02") == 0 ||
           strcasecmp(name, "rockwell") == 0;
}

bool cxc_cpu_apply(const char *name, const TiniDoc *doc) {
    char name_buf[32];
    if (!name || !*name) name = "rockwell";  /* default = fullest chip */
    /* Defensive: cut any trailing comment/whitespace a looser parser left. */
    strncpy(name_buf, name, sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = '\0';
    for (char *p = name_buf; *p; p++) {
        if (*p == ';' || *p == '#' || *p == ' ' || *p == '\t') { *p = '\0'; break; }
    }
    name = name_buf;
    memset(g_op_disabled, 0, sizeof(g_op_disabled));
    strncpy(g_cpu_name, name, sizeof(g_cpu_name) - 1);
    g_cpu_name[sizeof(g_cpu_name) - 1] = '\0';
    if (doc) g_cpu_doc = doc;

    char cur[32];
    strncpy(cur, name, sizeof(cur) - 1);
    cur[sizeof(cur) - 1] = '\0';
    for (int depth = 0; depth < 8; depth++) {
        char sec[48];
        snprintf(sec, sizeof(sec), "cpu/%s", cur);
        const char *base = NULL, *dis = NULL;
        bool found = false;
        if (g_cpu_doc && tini_find_section(g_cpu_doc, sec)) {
            found = true;
            base = tini_get_value(g_cpu_doc, sec, "base");
            dis = tini_get_value(g_cpu_doc, sec, "disable");
        }
        if (!found) {
            if (cpu_name_is_builtin(cur)) return true;  /* builtin: no flips needed */
            fprintf(stderr, "[cxc-c error] unknown cpu '%s' (no [cpu/%s] in cpus.tini)\n", name, cur);
            return false;
        }
        if (dis && !cpu_apply_disable_list(dis, cur)) return false;
        if (!base || !*base || strcasecmp(base, "none") == 0) return true;
        strncpy(cur, base, sizeof(cur) - 1);
        cur[sizeof(cur) - 1] = '\0';
    }
    fprintf(stderr, "[cxc-c error] cpu '%s': base= chain too deep (cycle?)\n", name);
    return false;
}

int cxc_cpu_model_of(const char *name, const TiniDoc *doc) {
    if (!name || !*name) return -1;
    const TiniDoc *d = doc ? doc : g_cpu_doc;
    char cur[32];
    strncpy(cur, name, sizeof(cur) - 1);
    cur[sizeof(cur) - 1] = '\0';
    for (int depth = 0; depth < 8; depth++) {
        if (strcasecmp(cur, "6502") == 0) return 1;
        if (strcasecmp(cur, "65c02") == 0 || strcasecmp(cur, "rockwell") == 0) return 0;
        if (!d) return -1;
        char sec[48];
        snprintf(sec, sizeof(sec), "cpu/%s", cur);
        if (!tini_find_section(d, sec)) return -1;
        const char *base = tini_get_value(d, sec, "base");
        if (!base || !*base || strcasecmp(base, "none") == 0) return 0;  /* chain root = fullest (default) chip */
        strncpy(cur, base, sizeof(cur) - 1);
        cur[sizeof(cur) - 1] = '\0';
    }
    return -1;
}

void cxc_set_asm_output_blocks(const char *header, const char *footer) {
    free(g_asm_header);
    free(g_asm_footer);
    g_asm_header = cx_dup_str(header);
    g_asm_footer = cx_dup_str(footer);
}

/* =============================================================================
 * Micro-Step Emitter Engine & Operand Resolvers
 * ============================================================================= */

#define EMIT_ASM 0
#define EMIT_BIN 1
#define EMIT_LEN 2

#define ARG_TAG_MASK     0xFF0000u
#define ARG_TAG_T_LO     0x100000u
#define ARG_TAG_T_HI     0x200000u
#define ARG_TAG_R_LO     0x300000u
#define ARG_TAG_R_HI     0x400000u
#define ARG_TAG_R_OFF    0x500000u
#define ARG_TAG_IMM_LO   0x600000u
#define ARG_TAG_IMM_HI   0x700000u
#define ARG_TAG_LABEL    0x800000u
#define ARG_TAG_STR_LO   0x900000u
#define ARG_TAG_STR_HI   0xA00000u
#define ARG_TAG_LABEL_LO 0xB00000u
#define ARG_TAG_LABEL_HI 0xC00000u
#define ARG_TAG_TBL      0xD00000u
#define ARG_TAG_SYS      0xE00000u
#define ARG_TAG_R_OFF_LO 0xF00000u
#define ARG_TAG_R_OFF_HI 0xF10000u
#define ARG_TAG_T32_B2     0xF20000u
#define ARG_TAG_T32_B3     0xF30000u
#define ARG_TAG_TPL_HELPER 0xF40000u

#define SYS_SP_SUB       0x0001u
#define SYS_SP_ADD       0x0002u
#define SYS_SP_TMP       0x0003u
#define SYS_PRINT_U16    0x0004u
#define SYS_RTS_TRAMP    0x0005u
#define SYS_DATA_BASE    0x0006u
#define SYS_DATA_BASE1   0x0007u
#define SYS_ZP_PTR_LO    0x0008u
#define SYS_ZP_PTR_HI    0x0009u
#define SYS_PTMP_0       0x0010u
#define SYS_PTMP_1       0x0011u
#define SYS_PTMP_2       0x0012u
#define SYS_PTMP_3       0x0013u
#define SYS_MUL16        0x0014u
#define SYS_DIV16        0x0015u
#define SYS_MUL32        0x0016u
#define SYS_DIV32        0x0017u

#define ARG_T_LO(idx)     (ARG_TAG_T_LO     | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_T_HI(idx)     (ARG_TAG_T_HI     | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_T32_B2(idx)   (ARG_TAG_T32_B2   | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_T32_B3(idx)   (ARG_TAG_T32_B3     | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_TPL(tid)      (ARG_TAG_TPL_HELPER | ((uint32_t)(tid) & 0xFFFFu))
#define ARG_R_LO(idx)     (ARG_TAG_R_LO     | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_R_HI(idx)     (ARG_TAG_R_HI     | ((uint32_t)(idx) & 0xFFFFu))
#define ARG_R_OFF(off)    (ARG_TAG_R_OFF    | ((uint32_t)(off) & 0xFFFFu))
#define ARG_R_OFF_LO(off) (ARG_TAG_R_OFF_LO | ((uint32_t)(off) & 0xFFFFu))
#define ARG_R_OFF_HI(off) (ARG_TAG_R_OFF_HI | ((uint32_t)(off) & 0xFFFFu))
#define ARG_IMM_LO(val)   (ARG_TAG_IMM_LO   | ((uint32_t)(val) & 0xFFFFu))
#define ARG_IMM_HI(val)   (ARG_TAG_IMM_HI   | ((uint32_t)(val) & 0xFFFFu))
#define ARG_LABEL(ip)     (ARG_TAG_LABEL    | ((uint32_t)(ip)  & 0xFFFFu))
#define ARG_STR_LO(s)     (ARG_TAG_STR_LO   | ((uint32_t)(s)   & 0xFFFFu))
#define ARG_STR_HI(s)     (ARG_TAG_STR_HI   | ((uint32_t)(s)   & 0xFFFFu))
#define ARG_LABEL_LO(ip)  (ARG_TAG_LABEL_LO | ((uint32_t)(ip)  & 0xFFFFu))
#define ARG_LABEL_HI(ip)  (ARG_TAG_LABEL_HI | ((uint32_t)(ip)  & 0xFFFFu))
#define ARG_TBL(fi, del)  (ARG_TAG_TBL      | (((uint32_t)(del) & 0xFFu) << 8) | ((uint32_t)(fi) & 0xFFu))
#define ARG_SP_SUB        (ARG_TAG_SYS      | SYS_SP_SUB)
#define ARG_SP_ADD        (ARG_TAG_SYS      | SYS_SP_ADD)
#define ARG_SP_TMP        (ARG_TAG_SYS      | SYS_SP_TMP)
#define ARG_PRINT_U16     (ARG_TAG_SYS      | SYS_PRINT_U16)
#define ARG_RTS_TRAMP     (ARG_TAG_SYS      | SYS_RTS_TRAMP)
#define ARG_DATA_BASE     (ARG_TAG_SYS      | SYS_DATA_BASE)
#define ARG_DATA_BASE1    (ARG_TAG_SYS      | SYS_DATA_BASE1)
#define ARG_ZP_PTR_LO     (ARG_TAG_SYS      | SYS_ZP_PTR_LO)
#define ARG_ZP_PTR_HI     (ARG_TAG_SYS      | SYS_ZP_PTR_HI)
#define ARG_PTMP(n)       (ARG_TAG_SYS      | (uint32_t)(SYS_PTMP_0 + (n)))

typedef struct {
    uint8_t  op;
    uint8_t  bytes;
    uint32_t arg;
    int16_t  ir_ip;
    int16_t  tpl_id;
    uint8_t  flags;
    uint16_t addr;
} AsmOutInstr;

#define AOF_RAW_ASM    0x01u
#define AOF_LABEL_HEAD 0x02u

#define MAX_ASM_OUT_BUF 32768
#define TPL_STK_LOAD0   48
#define TPL_STK_LOAD1   49
#define TPL_STK_STORE0  50
#define TPL_STK_STORE1  51
static AsmOutInstr s_code_buf[MAX_ASM_OUT_BUF];
static int         s_code_buf_len = 0;
static uint16_t    s_tpl_addrs[64];
static bool        s_tpl_outlined[64];
static uint16_t    s_str_offsets[CXC_MAX_STRINGS];

typedef struct {
    uint8_t  op;
    uint8_t  bytes;
    uint32_t arg;
    int16_t  ir_ip;
    int16_t  tpl_id;
    uint8_t  flags;
} WinSlot;

typedef struct {
    int               mode;       /* EMIT_ASM, EMIT_BIN, EMIT_LEN */
    FILE             *fp;

    uint8_t          *bin;
    size_t            sz;
    size_t            cap;
    int               overflow;
    const CxCProgram *prog;
    const uint16_t   *label_addrs;
    const uint16_t   *str_offsets;
    const uint16_t   *tbl_addrs;
    uint16_t          code_load_addr;
    uint16_t          str_base;
    uint16_t          data_base;
    uint16_t          pkt_base;
    uint16_t          sp_tmp_addr;
    uint16_t          print_tmp_addr;
    uint16_t          sp_sub_addr;
    uint16_t          sp_add_addr;
    uint16_t          rts_tramp_addr;
    uint16_t          print_u16_addr;
    uint16_t          mul16_addr;
    uint16_t          div16_addr;
    uint16_t          mul32_addr;
    uint16_t          div32_addr;
    int               ip;
    uint16_t         *reloc_words;
    size_t           *reloc_word_count;
    uint16_t         *reloc_splits;
    size_t           *reloc_split_count;
    bool              is_apple2;
    uint8_t           exit_mode;    /* Copied from prog (0/1/2, see CxCProgram) */
    uint16_t          quit_addr;    /* ProDOS quit vector when exit_mode==2 */
    uint8_t           zp_eval_base;
    uint8_t           zp_reg_base;
    uint8_t           zp_ptr;
    uint8_t           zp_lomem;
    uint8_t           zp_sp;
    uint8_t           zp_himem;
    uint16_t          default_himem;
    uint16_t          cout_addr;
    bool              track_a;
    bool              has_a_zp;
    bool              has_a_imm;
    bool              a_nz_valid;
    bool              a_blocked;    /* forward-branch join: A knowledge unsound until barrier */
    uint8_t           a_imm_val;
    uint32_t          a_zp_arg;
    bool              use_win;
    bool              dry_run;
    bool              emit_to_buf;
    WinSlot           win[4];
    int               win_len;
    int16_t           pending_tpl_id;
    bool              pending_label_head;
    uint16_t          asm_addr;       /* EMIT_ASM only: assembler PC of next printed instr */
    bool              asm_addr_valid; /* EMIT_ASM only: asm_addr is synced to a stream entry */
    uint16_t          tpl_hits[64];
    uint16_t          tpl_len[64];
} CxCEmitter;

/* Promote Zero-Page opcodes to 16-bit Absolute opcodes when addressing resident RAM frame */
static uint8_t promote_zp_to_abs(uint8_t op) {
    if (op == 0x64) return 0x9C; /* STZ zp -> STZ abs */
    if (op == 0x74) return 0x9E; /* STZ zp,X -> STZ abs,X */
    const OpcodeInfo *info = &g_65_opcodes[op];
    if (info->mode == M65_AM_ZP || info->mode == M65_AM_ZP_X) {
        uint8_t promoted = (uint8_t)(op | 0x08u);
        if (g_65_opcodes[promoted].name != NULL && strcmp(g_65_opcodes[promoted].name, "???") != 0) {
            return promoted;
        }
    }
    return op;
}

static uint16_t resolve_arg_val(const CxCEmitter *e, uint32_t arg) {
    uint32_t tag = arg & ARG_TAG_MASK;
    uint32_t val = arg & 0xFFFFu; /* tags 0xFxxxxx carry bits 16-17; values are 16-bit */
    uint8_t eval_base = (e && e->zp_eval_base) ? e->zp_eval_base : 0x02;

    switch (tag) {
        case ARG_TAG_T_LO:   return (uint16_t)(eval_base + (val * 2));
        case ARG_TAG_T_HI:   return (uint16_t)(eval_base + (val * 2) + 1);
        case ARG_TAG_T32_B2: return (uint16_t)(0x08u + (val * 2));
        case ARG_TAG_T32_B3: return (uint16_t)(0x09u + (val * 2));
        case ARG_TAG_R_LO:   return (uint16_t)(eval_base + (val * 2));
        case ARG_TAG_R_HI:   return (uint16_t)(eval_base + (val * 2) + 1);
        case ARG_TAG_R_OFF:  return (uint16_t)((e ? e->pkt_base : 0) + val);
        case ARG_TAG_R_OFF_LO: {
            uint16_t addr = (uint16_t)((e ? e->pkt_base : 0) + val);
            return (uint16_t)(addr & 0xFF);
        }
        case ARG_TAG_R_OFF_HI: {
            uint16_t addr = (uint16_t)((e ? e->pkt_base : 0) + val);
            return (uint16_t)((addr >> 8) & 0xFF);
        }
        case ARG_TAG_IMM_LO: return (uint16_t)(val & 0xFF);
        case ARG_TAG_IMM_HI: return (uint16_t)((val >> 8) & 0xFF);
        case ARG_TAG_LABEL:
            if (e && e->label_addrs && val < CXC_MAX_CODE_SIZE) {
                return e->label_addrs[val];
            }
            return e ? e->code_load_addr : 0x0800;
        case ARG_TAG_TPL_HELPER: {
            uint32_t tid = arg & 0xFFFFu;
            return (tid < 64) ? s_tpl_addrs[tid] : (e ? e->code_load_addr : 0x0800);
        }
        case ARG_TAG_LABEL_LO: {
            uint16_t addr = (e && e->label_addrs && val < CXC_MAX_CODE_SIZE) ? e->label_addrs[val] : (e ? e->code_load_addr : 0x0800);
            return (uint16_t)(addr & 0xFF);
        }
        case ARG_TAG_LABEL_HI: {
            uint16_t addr = (e && e->label_addrs && val < CXC_MAX_CODE_SIZE) ? e->label_addrs[val] : (e ? e->code_load_addr : 0x0800);
            return (uint16_t)((addr >> 8) & 0xFF);
        }
        case ARG_TAG_STR_LO: {
            uint16_t addr = (e && e->str_offsets && val < CXC_MAX_STRINGS) ? e->str_offsets[val] : (e ? e->str_base : 0);
            return (uint16_t)(addr & 0xFF);
        }
        case ARG_TAG_STR_HI: {
            uint16_t addr = (e && e->str_offsets && val < CXC_MAX_STRINGS) ? e->str_offsets[val] : (e ? e->str_base : 0);
            return (uint16_t)((addr >> 8) & 0xFF);
        }
        case ARG_TAG_TBL: {
            uint32_t fi  = val & 0xFFu;
            uint32_t del = (val >> 8) & 0xFFu;
            uint16_t base = (e && e->tbl_addrs && fi < CXC_MAX_PACKET_FIELDS) ? e->tbl_addrs[fi] : (e ? e->pkt_base : 0);
            return (uint16_t)(base + del);
        }
        case ARG_TAG_SYS:
            switch (val) {
                case SYS_SP_SUB:     return e ? e->sp_sub_addr : 0;
                case SYS_SP_ADD:     return e ? e->sp_add_addr : 0;
                case SYS_SP_TMP:     return e ? e->sp_tmp_addr : 0;
                case SYS_PRINT_U16:  return e ? e->print_u16_addr : 0;
                case SYS_RTS_TRAMP:  return e ? e->rts_tramp_addr : 0;
                case SYS_DATA_BASE:  return e ? e->data_base : 0;
                case SYS_DATA_BASE1: return e ? (uint16_t)(e->data_base + 1) : 1;
                case SYS_ZP_PTR_LO:  return e ? e->zp_ptr : 0x00;
                case SYS_ZP_PTR_HI:  return e ? (uint16_t)(e->zp_ptr + 1) : 0x01;
                case SYS_PTMP_0:     return e ? e->print_tmp_addr : 0;
                case SYS_PTMP_1:     return e ? (uint16_t)(e->print_tmp_addr + 1) : 1;
                case SYS_PTMP_2:     return e ? (uint16_t)(e->print_tmp_addr + 2) : 2;
                case SYS_PTMP_3:     return e ? (uint16_t)(e->print_tmp_addr + 3) : 3;
                case SYS_MUL16:      return e ? e->mul16_addr : 0;
                case SYS_DIV16:      return e ? e->div16_addr : 0;
                case SYS_MUL32:      return e ? e->mul32_addr : 0;
                case SYS_DIV32:      return e ? e->div32_addr : 0;
                default: return 0;
            }
        default:
            return (uint16_t)(arg & 0xFFFF);
    }
}

static void resolve_arg_str(const CxCEmitter *e, uint32_t arg, char *buf, size_t sz, AddressingMode mode) {
    uint32_t tag = arg & ARG_TAG_MASK;
    uint32_t val = arg & 0xFFFFu; /* tags 0xFxxxxx carry bits 16-17; values are 16-bit */

    switch (tag) {
        case ARG_TAG_T_LO:
            snprintf(buf, sz, "t%u", val);
            break;
        case ARG_TAG_T_HI:
            snprintf(buf, sz, "t%uh", val);
            break;
        case ARG_TAG_T32_B2:
            snprintf(buf, sz, "$%02X", (uint8_t)(0x08u + val * 2));
            break;
        case ARG_TAG_T32_B3:
            snprintf(buf, sz, "$%02X", (uint8_t)(0x09u + val * 2));
            break;
        case ARG_TAG_R_LO:
            snprintf(buf, sz, "r%u", val);
            break;
        case ARG_TAG_R_HI:
            snprintf(buf, sz, "r%uh", val);
            break;
        case ARG_TAG_R_OFF:
            snprintf(buf, sz, "pkt_base + %u", val);
            break;
        case ARG_TAG_R_OFF_LO:
            snprintf(buf, sz, "#<pkt_base + %u", val);
            break;
        case ARG_TAG_R_OFF_HI:
            snprintf(buf, sz, "#>pkt_base + %u", val);
            break;
        case ARG_TAG_IMM_LO:
            snprintf(buf, sz, "#<%u", val);
            break;
        case ARG_TAG_IMM_HI:
            snprintf(buf, sz, "#>%u", val);
            break;
        case ARG_TAG_LABEL:
            snprintf(buf, sz, "L_%04X", val);
            break;
        case ARG_TAG_TPL_HELPER:
            snprintf(buf, sz, "_tpl_%03u", (unsigned)(arg & 0xFFFFu));
            break;
        case ARG_TAG_LABEL_LO:
            snprintf(buf, sz, "#<L_%04X", val);
            break;
        case ARG_TAG_LABEL_HI:
            snprintf(buf, sz, "#>L_%04X", val);
            break;
        case ARG_TAG_STR_LO:
            snprintf(buf, sz, "#<STR_%04X", val);
            break;
        case ARG_TAG_STR_HI:
            snprintf(buf, sz, "#>STR_%04X", val);
            break;
        case ARG_TAG_TBL: {
            uint32_t fi  = val & 0xFFu;
            uint32_t del = (val >> 8) & 0xFFu;
            const char *tname = (e && e->prog && fi < (uint32_t)e->prog->packet.field_count)
                                ? e->prog->packet.fields[fi].name : "tbl";
            if (del == 0) snprintf(buf, sz, "TBL_%s", tname);
            else snprintf(buf, sz, "TBL_%s + %u", tname, del);
            break;
        }
        case ARG_TAG_SYS:
            switch (val) {
                case SYS_SP_SUB:     snprintf(buf, sz, "sp_sub"); break;
                case SYS_SP_ADD:     snprintf(buf, sz, "sp_add"); break;
                case SYS_SP_TMP:     snprintf(buf, sz, "sp_tmp"); break;
                case SYS_PRINT_U16:  snprintf(buf, sz, "print_u16"); break;
                case SYS_RTS_TRAMP:  snprintf(buf, sz, "rts_tramp"); break;
                case SYS_DATA_BASE:  snprintf(buf, sz, "data_base"); break;
                case SYS_DATA_BASE1: snprintf(buf, sz, "data_base + 1"); break;
                case SYS_ZP_PTR_LO:  snprintf(buf, sz, "zp_ptr"); break;
                case SYS_ZP_PTR_HI:  snprintf(buf, sz, "zp_ptr_h"); break;
                case SYS_PTMP_0:     snprintf(buf, sz, "print_tmp"); break;
                case SYS_PTMP_1:     snprintf(buf, sz, "print_tmp + 1"); break;
                case SYS_PTMP_2:     snprintf(buf, sz, "print_tmp + 2"); break;
                case SYS_PTMP_3:     snprintf(buf, sz, "print_tmp + 3"); break;
                case SYS_MUL16:      snprintf(buf, sz, "__mul16"); break;
                case SYS_DIV16:      snprintf(buf, sz, "__udiv16"); break;
                case SYS_MUL32:      snprintf(buf, sz, "__mul32"); break;
                case SYS_DIV32:      snprintf(buf, sz, "__udiv32"); break;
                default:             snprintf(buf, sz, "$0000"); break;
            }
            break;
        default:
            if (mode == M65_AM_IMM) {
                snprintf(buf, sz, "#$%02X", (uint8_t)(arg & 0xFF));
            } else if (mode == M65_AM_ZP || mode == M65_AM_IND_Y) {
                snprintf(buf, sz, "$%02X", (uint8_t)(arg & 0xFF));
            } else if (mode == M65_AM_ABS || mode == M65_AM_ABS_X || mode == M65_AM_ABS_Y) {
                snprintf(buf, sz, "$%04X", (uint16_t)(arg & 0xFFFF));
            } else if (mode == M65_AM_REL) {
                if (e && e->asm_addr_valid) {
                    /* Plain REL args are raw offset bytes (correct for EMIT_BIN);
                       asm text must name the TARGET address: pc+2+disp. */
                    int disp = (arg & 0x80u) ? (int)(arg & 0xFFu) - 256 : (int)(arg & 0xFFu);
                    snprintf(buf, sz, "$%04X", (uint16_t)(e->asm_addr + 2 + disp));
                } else {
                    snprintf(buf, sz, "$%02X", (uint8_t)(arg & 0xFF));
                }
            } else {
                snprintf(buf, sz, "$%04X", (uint16_t)(arg & 0xFFFF));
            }
            break;
    }
}

/* Branch shrinking is NOT done in the sliding window. Emission always
   writes worst-case branch forms (B!cc +3 / JMP, JMP); the final
   resolve_branch_encodings() pass compacts them in one computed pass
   and recomputes every plain rel8 displacement, so no emission-time
   deletion can invalidate a baked branch displacement. */

static void emit_step(CxCEmitter *e, uint8_t op, uint32_t arg) {
    uint32_t tag = arg & ARG_TAG_MASK;
    uint32_t val = arg & 0xFFFFFu;
    if (tag == ARG_TAG_R_OFF || tag == ARG_TAG_TBL ||
        (tag == ARG_TAG_SYS && (val == SYS_SP_TMP || val == SYS_DATA_BASE ||
                                val == SYS_DATA_BASE1 || (val >= SYS_PTMP_0 && val <= SYS_PTMP_3)))) {
        op = promote_zp_to_abs(op);
    }
    const OpcodeInfo *info = &g_65_opcodes[op];
    uint8_t bytes = info->bytes ? info->bytes : 1;

    if (e->track_a) {
        if (e->pending_label_head) {
            e->has_a_zp = false; e->has_a_imm = false; e->a_nz_valid = false; e->a_blocked = false;
        }
        if ((op == 0xA5 || op == 0xAD) && e->has_a_zp && e->a_zp_arg == arg && e->a_nz_valid && !e->a_blocked) {
            return;
        }
        if (op == 0xA9 && (tag == 0 || tag == ARG_TAG_IMM_LO || tag == ARG_TAG_IMM_HI)) {
            uint8_t imm8 = (uint8_t)(resolve_arg_val(e, arg) & 0xFFu);
            if (e->has_a_imm && e->a_imm_val == imm8 && e->a_nz_valid && !e->a_blocked) {
                return;
            }
            e->has_a_imm = true;
            e->a_imm_val = imm8;
            e->has_a_zp  = false;
            e->a_nz_valid = true;
        } else if (op == 0xA9) {
            e->has_a_imm = false;
            e->has_a_zp  = false;
            e->a_nz_valid = true;
        } else if (op == 0xA5 || op == 0xAD) {
            e->has_a_zp  = true;
            e->a_zp_arg  = arg;
            e->has_a_imm = false;
            e->a_nz_valid = true;
        } else if (op == 0x85 || op == 0x8D) {
            e->has_a_zp  = true;
            e->a_zp_arg  = arg;
        } else if (op == 0x64 || op == 0x9C) {
            if (e->has_a_zp && e->a_zp_arg == arg) e->has_a_zp = false;
        } else if (op == 0xC8 || op == 0xE8 || op == 0x88 || op == 0xCA ||
                   op == 0xA0 || op == 0xA2 || op == 0xA4 || op == 0xA6) {
            e->a_nz_valid = false;
        } else if (op == 0xB1) {
            e->has_a_zp   = false;
            e->has_a_imm  = false;
            e->a_nz_valid = true;
        } else if (op == 0x18 || op == 0x38) {
            /* CLC / SEC preserve A and N/Z */
        } else if (op == 0x10 || op == 0x30 || op == 0x50 || op == 0x70 ||
                   op == 0x90 || op == 0xB0 || op == 0xD0 || op == 0xF0 || op == 0x80) {
            /* Forward branch: a later join point may arrive with the
               pre-branch A value, so linear A tracking is unsound for
               suppression until the next IR/label barrier. */
            if (tag == ARG_TAG_LABEL || (tag == 0 && (int8_t)(arg & 0xFFu) > 0)) e->a_blocked = true;
            e->has_a_zp  = false;
            e->has_a_imm = false;
            e->a_nz_valid = false;
        } else {
            e->has_a_zp  = false;
            e->has_a_imm = false;
            e->a_nz_valid = false;
        }
    }

    if (e->use_win) {
        if (e->win_len >= 4) {
            WinSlot w0 = e->win[0];
            for (int k = 0; k < 3; k++) e->win[k] = e->win[k + 1];
            e->win_len--;
            if (e->emit_to_buf && s_code_buf_len < MAX_ASM_OUT_BUF) {
                AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
                o->op = w0.op; o->bytes = w0.bytes; o->arg = w0.arg;
                o->ir_ip = w0.ir_ip; o->tpl_id = w0.tpl_id; o->flags = w0.flags;
                o->addr = (uint16_t)(e->code_load_addr + e->sz);
            }
            e->sz += w0.bytes;
        }
        WinSlot *nw = &e->win[e->win_len++];
        nw->op = op;
        nw->bytes = bytes;
        nw->arg = arg;
        nw->ir_ip = (int16_t)e->ip;
        nw->tpl_id = e->pending_tpl_id;
        nw->flags = e->pending_label_head ? AOF_LABEL_HEAD : 0;
        e->pending_tpl_id = -1;
        e->pending_label_head = false;

        /* Data-driven sliding-window ASM rules on e->win[0..win_len-1] */
        if (e->win_len >= 2) {
            WinSlot *a = &e->win[e->win_len - 2];
            WinSlot *b = &e->win[e->win_len - 1];
            if (!(b->flags & AOF_LABEL_HEAD)) {
                /* Rule 1: STA zp/abs followed by LDA zp/abs with same arg -> drop LDA */
                if (((a->op == 0x85 && b->op == 0xA5) || (a->op == 0x8D && b->op == 0xAD)) && a->arg == b->arg) {
                    e->win_len--;
                    return;
                }
                /* Rule 2: PHA (0x48) followed by PLA (0x68) -> drop both */
                if (a->op == 0x48 && b->op == 0x68) {
                    e->win_len -= 2;
                    return;
                }
                /* No branch shrinking here (was Rules 3/4): backward
                   B!cc+3;JMP and JMP forms stay worst-case; the final
                   resolve_branch_encodings() pass shrinks them. */
            }
        }
        return;
    }

    if (e->mode == EMIT_LEN) {
        e->sz += bytes;
        return;
    }

    if (e->mode == EMIT_ASM) {
        char operand_str[64];
        operand_str[0] = '\0';
        resolve_arg_str(e, arg, operand_str, sizeof(operand_str), info->mode);

        switch (info->mode) {
            case M65_AM_IMP:
                fprintf(e->fp, "        %s\n", info->name);
                break;
            case M65_AM_IMM:
                if (operand_str[0] == '#') {
                    fprintf(e->fp, "        %-7s %s\n", info->name, operand_str);
                } else {
                    fprintf(e->fp, "        %-7s #%s\n", info->name, operand_str);
                }
                break;
            case M65_AM_ZP:
            case M65_AM_ABS:
            case M65_AM_REL:
                fprintf(e->fp, "        %-7s %s\n", info->name, operand_str);
                break;
            case M65_AM_ZP_X:
                fprintf(e->fp, "        %-7s %s,X\n", info->name, operand_str);
                break;
            case M65_AM_ZP_Y:
                fprintf(e->fp, "        %-7s %s,Y\n", info->name, operand_str);
                break;
            case M65_AM_ABS_X:
                fprintf(e->fp, "        %-7s %s,X\n", info->name, operand_str);
                break;
            case M65_AM_ABS_Y:
                fprintf(e->fp, "        %-7s %s,Y\n", info->name, operand_str);
                break;
            case M65_AM_IND:
                fprintf(e->fp, "        %-7s (%s)\n", info->name, operand_str);
                break;
            case M65_AM_IND_X:
                fprintf(e->fp, "        %-7s (%s,X)\n", info->name, operand_str);
                break;
            case M65_AM_IND_Y:
                fprintf(e->fp, "        %-7s (%s),Y\n", info->name, operand_str);
                break;
            default:
                fprintf(e->fp, "        %-7s %s\n", info->name, operand_str);
                break;
        }
        if (e->asm_addr_valid) e->asm_addr = (uint16_t)(e->asm_addr + bytes);
    } else if (e->mode == EMIT_BIN) {
        if (e->cap && e->sz >= e->cap) { e->overflow = 1; return; }
        if (e->bin && !e->overflow) e->bin[e->sz] = op;
        e->sz++;
        if (bytes == 2) {
            if (tag == ARG_TAG_STR_LO || tag == ARG_TAG_LABEL_LO ||
                (tag == ARG_TAG_R_OFF_LO && e->prog && !e->prog->is_rom && e->prog->data_mode != CXC_DATA_EXT)) {
                if (e->prog && e->prog->is_reloc && e->reloc_splits && e->reloc_split_count) {
                    e->reloc_splits[(*e->reloc_split_count)++] = (uint16_t)e->sz;
                }
            }
            if (e->cap && e->sz >= e->cap) { e->overflow = 1; return; }
            uint8_t b1 = (uint8_t)(resolve_arg_val(e, arg) & 0xFF);
            if (e->bin && !e->overflow) e->bin[e->sz] = b1;
            e->sz++;
        } else if (bytes == 3) {
            bool is_reloc_word = (tag == ARG_TAG_LABEL || tag == ARG_TAG_TBL || tag == ARG_TAG_TPL_HELPER ||
                                  (tag == ARG_TAG_R_OFF && e->prog && !e->prog->is_rom && e->prog->data_mode != CXC_DATA_EXT) ||
                                  (tag == ARG_TAG_SYS && (val == SYS_SP_SUB || val == SYS_SP_ADD ||
                                                          val == SYS_PRINT_U16 || val == SYS_RTS_TRAMP ||
                                                          val == SYS_MUL16 || val == SYS_DIV16 ||
                                                          val == SYS_MUL32 || val == SYS_DIV32 ||
                                                          ((val == SYS_SP_TMP || val == SYS_DATA_BASE || val == SYS_DATA_BASE1 ||
                                                            (val >= SYS_PTMP_0 && val <= SYS_PTMP_3)) &&
                                                           e->prog && !e->prog->is_rom && e->prog->data_mode != CXC_DATA_EXT))));
            if (is_reloc_word && e->prog && e->prog->is_reloc && e->reloc_words && e->reloc_word_count) {
                e->reloc_words[(*e->reloc_word_count)++] = (uint16_t)e->sz;
            }
            if (e->cap && e->sz + 1 >= e->cap) { e->overflow = 1; return; }
            uint16_t rval = resolve_arg_val(e, arg);
            if (e->bin && !e->overflow) {
                e->bin[e->sz]     = (uint8_t)(rval & 0xFF);
                e->bin[e->sz + 1] = (uint8_t)((rval >> 8) & 0xFF);
            }
            e->sz += 2;
        }
    }
}

static void emit_zero_mem(CxCEmitter *e, uint32_t arg) {
    if (e && e->prog && e->prog->cpu_model == 1) {
        emit_step(e, 0xA9, 0);
        emit_step(e, 0x85, arg);
    } else {
        emit_step(e, 0x64, arg); /* STZ */
    }
}

/* =============================================================================
 * Compact Bit-Tagged Template Engine (tpl_code[] / tpl_idx[] / emit_tpl())
 * ============================================================================= */

#define TPL_OP_STZ    0xFEu
#define TPL_OP_END    0xFFu

#define TPL_ARG_NONE  0x00u
#define TPL_ARG_TLO   0x01u  /* arg_slot = sub (0=dst, 1=src) */
#define TPL_ARG_THI   0x02u
#define TPL_ARG_IMM8  0x03u  /* literal 8-bit in sub */
#define TPL_ARG_SIMM8 0x04u  /* args->imm[sub] & 0xFF */
#define TPL_ARG_SIMM  0x05u  /* args->imm[sub] */
#define TPL_ARG_ZP    0x06u  /* args->zp[sub] */
#define TPL_ARG_ZP1   0x07u  /* args->zp[sub] + 1 */
#define TPL_ARG_SYS     0x08u  /* ARG_TAG_SYS | sub */
#define TPL_ARG_BR      0x09u  /* conditional branch: 0=BRA,1=BEQ,2=BNE,3=BCC,4=BCS */
#define TPL_ARG_TLO_FIX 0x0Au  /* ARG_T_LO(sub) */
#define TPL_ARG_THI_FIX 0x0Bu  /* ARG_T_HI(sub) */
#define TPL_ARG_SSYS    0x0Cu  /* ARG_TAG_SYS | args->imm[sub] */
#define TPL_ARG_ZP_SP   0x0Du  /* e->zp_sp (stack-frame zp pointer) */

#define TPL_E(op, kind, sub) \
    (((uint32_t)(op) << 24) | (((uint32_t)(kind) & 0xFFu) << 16) | ((uint32_t)(sub) & 0xFFFFu))
#define TPL_END TPL_E(TPL_OP_END, 0, 0)

enum CxCTplId {
#define TPL_DEF(id, ol, b6502, b65c02) id,
#include "tpl_65xx.def"
#undef TPL_DEF
    TID_COUNT
};

static const uint8_t g_tpl_outline[TID_COUNT] = {
#define TPL_DEF(id, ol, b6502, b65c02) ol,
#include "tpl_65xx.def"
#undef TPL_DEF
};

typedef struct {
    uint8_t  reg[3]; /* 0=dst, 1=src, 2=res */
    uint8_t  zp[4];
    uint16_t imm[2];
} CxCTplArgs;

static const uint32_t tpl_6502[] = {
#define TPL_DEF(id, ol, b6502, b65c02) b6502 TPL_END,
#include "tpl_65xx.def"
#undef TPL_DEF
};

static const uint32_t tpl_65c02[] = {
#define TPL_DEF(id, ol, b6502, b65c02) b65c02 TPL_END,
#include "tpl_65xx.def"
#undef TPL_DEF
};

static uint16_t g_tpl_off_6502[TID_COUNT];
static uint16_t g_tpl_off_65c02[TID_COUNT];
static bool     g_tpl_off_ready = false;

static void init_tpl_offsets(void) {
    if (g_tpl_off_ready) return;
    uint16_t p0 = 0, p1 = 0;
    for (int id = 0; id < TID_COUNT; id++) {
        g_tpl_off_6502[id] = p0;
        while ((uint8_t)(tpl_6502[p0] >> 24) != TPL_OP_END) p0++;
        p0++;
        g_tpl_off_65c02[id] = p1;
        while ((uint8_t)(tpl_65c02[p1] >> 24) != TPL_OP_END) p1++;
        p1++;
    }
    g_tpl_off_ready = true;
}

static const uint8_t dec_lo[4] = { 16, 232, 100, 10 };
static const uint8_t dec_hi[4] = { 39, 3, 0, 0 };

static void win_flush(CxCEmitter *e) {
    if (!e || !e->use_win) return;
    for (int i = 0; i < e->win_len; i++) {
        WinSlot w = e->win[i];
        if (e->emit_to_buf && s_code_buf_len < MAX_ASM_OUT_BUF) {
            AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
            o->op = w.op; o->bytes = w.bytes; o->arg = w.arg;
            o->ir_ip = w.ir_ip; o->tpl_id = w.tpl_id; o->flags = w.flags;
            o->addr = (uint16_t)(e->code_load_addr + e->sz);
        }
        e->sz += w.bytes;
    }
    e->win_len = 0;
}

static void emit_tpl(CxCEmitter *e, int tid, const CxCTplArgs *args) {
    init_tpl_offsets();
    bool is_6502 = (e && e->prog && e->prog->cpu_model == 1);
    const uint32_t *active_tpl = is_6502 ? tpl_6502 : tpl_65c02;
    uint16_t pos = is_6502 ? g_tpl_off_6502[tid] : g_tpl_off_65c02[tid];

    bool canon_args = (args && args->reg[0] == 0 && args->reg[1] == 1 && args->reg[2] == 0 &&
                       args->zp[0] == 0 && args->imm[0] == 0 && args->imm[1] == 0);
    if (e && !e->dry_run && e->emit_to_buf && tid >= 0 && tid < 64 && s_tpl_outlined[tid] &&
        g_tpl_outline[tid] == TPL_OUTLINE_OK && canon_args) {
        emit_step(e, 0x20, ARG_TPL(tid));
        return;
    }

    size_t start_sz = e ? (e->sz + (size_t)e->win_len * 2) : 0;
    for (;;) {
        uint32_t ins = active_tpl[pos++];
        uint8_t  op  = (uint8_t)(ins >> 24);
        if (op == TPL_OP_END) break;
        uint8_t  kind = (uint8_t)((ins >> 16) & 0xFFu);
        uint16_t sub  = (uint16_t)(ins & 0xFFFFu);
        uint32_t arg  = 0;
        switch (kind) {
            case TPL_ARG_TLO:   arg = ARG_T_LO(args ? args->reg[sub] : 0); break;
            case TPL_ARG_THI:   arg = ARG_T_HI(args ? args->reg[sub] : 0); break;
            case TPL_ARG_IMM8:  arg = (uint32_t)(sub & 0xFFu); break;
            case TPL_ARG_SIMM8: arg = args ? (uint32_t)(args->imm[sub] & 0xFFu) : 0; break;
            case TPL_ARG_SIMM:  arg = args ? (uint32_t)args->imm[sub] : 0; break;
            case TPL_ARG_ZP:    arg = args ? (uint32_t)args->zp[sub] : 0; break;
            case TPL_ARG_ZP1:   arg = args ? (uint32_t)(uint8_t)(args->zp[sub] + 1) : 1; break;
            case TPL_ARG_ZP_SP: arg = e ? (uint32_t)e->zp_sp : 0x6Fu; break;
            case TPL_ARG_SYS:     arg = ARG_TAG_SYS | (uint32_t)sub; break;
            case TPL_ARG_TLO_FIX: arg = ARG_T_LO(sub); break;
            case TPL_ARG_THI_FIX: arg = ARG_T_HI(sub); break;
            case TPL_ARG_SSYS:    arg = ARG_TAG_SYS | (uint32_t)(args ? args->imm[sub] : 0); break;
            default: break;
        }
        if (op == TPL_OP_STZ) {
            emit_zero_mem(e, arg);
        } else {
            emit_step(e, op, arg);
        }
    }
    if (e && e->dry_run && tid >= 0 && tid < 64 && g_tpl_outline[tid] == TPL_OUTLINE_OK && canon_args) {
        size_t end_sz = e->sz + (size_t)e->win_len * 2;
        if (end_sz > start_sz) {
            e->tpl_hits[tid]++;
            e->tpl_len[tid] = (uint16_t)(end_sz - start_sz);
        }
    }
}

/* =============================================================================
 * Compact IR Micro-Step Handlers (OP_COUNT)
 * ============================================================================= */

static void ir_nop(CxCEmitter *e, const CxCInstr *in) {
    (void)in;
    emit_step(e, 0xEA, 0); // NOP
}

static int find_field_index_by_offset(const CxCProgram *prog, uint16_t offset, int *out_delta) {
    if (!prog) return -1;
    for (int i = 0; i < prog->packet.field_count; i++) {
        if (prog->packet.fields[i].offset == offset) {
            if (out_delta) *out_delta = 0;
            return i;
        }
    }
    for (int i = 0; i < prog->packet.field_count; i++) {
        const CxCPacketField *f = &prog->packet.fields[i];
        int size = f->is_table ? (f->elem_size * f->table_len)
                               : ((f->array_len > 0) ? (f->elem_size * f->array_len) : f->elem_size);
        if (size <= 0) size = 2;
        if (offset >= f->offset && offset < f->offset + size) {
            if (out_delta) *out_delta = (int)(offset - f->offset);
            return i;
        }
    }
    if (out_delta) *out_delta = 0;
    return -1;
}

static void ir_load_imm(CxCEmitter *e, const CxCInstr *in) {
    if (in->r_src == 1) {
        emit_step(e, 0xA9, ARG_LABEL_LO(in->imm_or_offset));
        emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        emit_step(e, 0xA9, ARG_LABEL_HI(in->imm_or_offset));
        emit_step(e, 0x85, ARG_T_HI(in->r_dst));
    } else if (in->r_src == 2) {
        emit_step(e, 0xA9, ARG_R_OFF_LO(in->imm_or_offset));
        emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        emit_step(e, 0xA9, ARG_R_OFF_HI(in->imm_or_offset));
        emit_step(e, 0x85, ARG_T_HI(in->r_dst));
    } else {
        uint8_t lo = (uint8_t)(in->imm_or_offset & 0xFFu);
        uint8_t hi = (uint8_t)((in->imm_or_offset >> 8) & 0xFFu);
        if (lo == 0) {
            emit_zero_mem(e, ARG_T_LO(in->r_dst));
        } else {
            emit_step(e, 0xA9, ARG_IMM_LO(in->imm_or_offset));
            emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        }
        if (hi == 0) {
            emit_zero_mem(e, ARG_T_HI(in->r_dst));
        } else {
            emit_step(e, 0xA9, ARG_IMM_HI(in->imm_or_offset));
            emit_step(e, 0x85, ARG_T_HI(in->r_dst));
        }
    }
}

static void ir_load_field(CxCEmitter *e, const CxCInstr *in) {
    uint16_t off = in->imm_or_offset;
    int delta = 0;
    int f_idx = find_field_index_by_offset(e ? e->prog : NULL, off, &delta);
    bool use_rom_tbl = (e && e->prog && e->prog->is_rom && f_idx >= 0 && e->prog->packet.fields[f_idx].is_table);
    uint32_t lo_arg = use_rom_tbl ? ARG_TBL(f_idx, delta) : ARG_R_OFF(off);
    uint32_t hi_arg = use_rom_tbl ? ARG_TBL(f_idx, delta + 1) : ARG_R_OFF(off + 1);

    emit_step(e, 0xA5, lo_arg);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    if (in->r_src == 1) {
        emit_zero_mem(e, ARG_T_HI(in->r_dst));
    } else {
        emit_step(e, 0xA5, hi_arg);
        emit_step(e, 0x85, ARG_T_HI(in->r_dst));
    }
}

static void ir_store_field(CxCEmitter *e, const CxCInstr *in) {
    uint16_t off = in->imm_or_offset;
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x85, ARG_R_OFF(off));
    if (in->r_src != 1) {
        emit_step(e, 0xA5, ARG_T_HI(in->r_dst));
        emit_step(e, 0x85, ARG_R_OFF(off + 1));
    }
}

static void ir_mov(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_MOV, &a);
}

static void ir_add(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_ADD, &a);
}

static void ir_sub(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_SUB, &a);
}

static void emit_rom_binop_safe(CxCEmitter *e, const CxCInstr *in, uint8_t sys_id, uint8_t res_reg) {
    uint8_t dst = in->r_dst;
    uint8_t src = in->r_src;
    if (dst != 0) {
        emit_step(e, 0xA5, ARG_T_LO(0)); emit_step(e, 0x48, 0);
        emit_step(e, 0xA5, ARG_T_HI(0)); emit_step(e, 0x48, 0);
    }
    if (dst != 1) {
        emit_step(e, 0xA5, ARG_T_LO(1)); emit_step(e, 0x48, 0);
        emit_step(e, 0xA5, ARG_T_HI(1)); emit_step(e, 0x48, 0);
    }
    if (dst == 1 && src == 0) {
        /* Swap t0 and t1 via hardware stack */
        emit_step(e, 0xA5, ARG_T_LO(0)); emit_step(e, 0x48, 0);
        emit_step(e, 0xA5, ARG_T_HI(0)); emit_step(e, 0x48, 0);
        emit_step(e, 0xA5, ARG_T_LO(1)); emit_step(e, 0x85, ARG_T_LO(0));
        emit_step(e, 0xA5, ARG_T_HI(1)); emit_step(e, 0x85, ARG_T_HI(0));
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_HI(1));
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_LO(1));
    } else {
        if (dst != 0) {
            emit_step(e, 0xA5, ARG_T_LO(dst)); emit_step(e, 0x85, ARG_T_LO(0));
            emit_step(e, 0xA5, ARG_T_HI(dst)); emit_step(e, 0x85, ARG_T_HI(0));
        }
        if (src != 1) {
            emit_step(e, 0xA5, ARG_T_LO(src)); emit_step(e, 0x85, ARG_T_LO(1));
            emit_step(e, 0xA5, ARG_T_HI(src)); emit_step(e, 0x85, ARG_T_HI(1));
        }
    }
    emit_step(e, 0x20, ARG_TAG_SYS | (uint32_t)sys_id);
    if (dst != res_reg) {
        emit_step(e, 0xA5, ARG_T_LO(res_reg)); emit_step(e, 0x85, ARG_T_LO(dst));
        emit_step(e, 0xA5, ARG_T_HI(res_reg)); emit_step(e, 0x85, ARG_T_HI(dst));
    }
    if (dst != 1) {
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_HI(1));
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_LO(1));
    }
    if (dst != 0) {
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_HI(0));
        emit_step(e, 0x68, 0); emit_step(e, 0x85, ARG_T_LO(0));
    }
}

static void ir_mul(CxCEmitter *e, const CxCInstr *in) { emit_rom_binop_safe(e, in, SYS_MUL16, 0); }
static void ir_div(CxCEmitter *e, const CxCInstr *in) { emit_rom_binop_safe(e, in, SYS_DIV16, 0); }
static void ir_mod(CxCEmitter *e, const CxCInstr *in) { emit_rom_binop_safe(e, in, SYS_DIV16, 2); }

static void ir_and(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_AND, &a);
}

static void ir_or(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_OR, &a);
}

static void ir_xor(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_XOR, &a);
}

static void ir_shl(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 1) {
        CxCTplArgs a = { .reg = { in->r_dst, 0 } };
        emit_tpl(e, TID_SHL, &a);
        return;
    }
    emit_step(e, 0xA6, ARG_T_LO(in->r_src)); /* LDX r_src_lo */
    emit_step(e, 0xF0, 0x07);               /* BEQ +7 */
    emit_step(e, 0x06, ARG_T_LO(in->r_dst)); /* ASL r_dst_lo */
    emit_step(e, 0x26, ARG_T_HI(in->r_dst)); /* ROL r_dst_hi */
    emit_step(e, 0xCA, 0);                  /* DEX */
    emit_step(e, 0xD0, 0xF9);               /* BNE -7 */
}

static void ir_shr(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 1) {
        CxCTplArgs a = { .reg = { in->r_dst, 0 } };
        emit_tpl(e, TID_SHR, &a);
        return;
    }
    emit_step(e, 0xA6, ARG_T_LO(in->r_src)); /* LDX r_src_lo */
    emit_step(e, 0xF0, 0x07);               /* BEQ +7 */
    emit_step(e, 0x46, ARG_T_HI(in->r_dst)); /* LSR r_dst_hi */
    emit_step(e, 0x66, ARG_T_LO(in->r_dst)); /* ROR r_dst_lo */
    emit_step(e, 0xCA, 0);                  /* DEX */
    emit_step(e, 0xD0, 0xF9);               /* BNE -7 */
}

static void ir_cmp_eq(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_CMP_EQ_16, &a);
}

static void ir_cmp_ne(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_CMP_NE_16, &a);
}

static void ir_cmp_lt(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_CMP_SBC_CC, &a);
}

static void ir_cmp_le(CxCEmitter *e, const CxCInstr *in) {
    /* r_dst <= r_src  <=>  r_src >= r_dst (BCS on r_src - r_dst) */
    CxCTplArgs a = { .reg = { in->r_src, in->r_dst } };
    emit_tpl(e, TID_CMP_SBC_CS, &a);
    if (in->r_dst != in->r_src) {
        emit_step(e, 0xA5, ARG_T_LO(in->r_src));
        emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        emit_zero_mem(e, ARG_T_HI(in->r_dst));
    }
}

static void ir_cmp_gt(CxCEmitter *e, const CxCInstr *in) {
    /* r_dst > r_src  <=>  r_src < r_dst (BCC on r_src - r_dst) */
    CxCTplArgs a = { .reg = { in->r_src, in->r_dst } };
    emit_tpl(e, TID_CMP_SBC_CC, &a);
    if (in->r_dst != in->r_src) {
        emit_step(e, 0xA5, ARG_T_LO(in->r_src));
        emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        emit_zero_mem(e, ARG_T_HI(in->r_dst));
    }
}

static void ir_cmp_ge(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, in->r_src } };
    emit_tpl(e, TID_CMP_SBC_CS, &a);
}

static void ir_cmp_sbc_signed(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint8_t out_reg, bool want_ge) {
    emit_step(e, 0x38, 0);
    emit_step(e, 0xA5, ARG_T_LO(lhs));
    emit_step(e, 0xE5, ARG_T_LO(rhs));
    emit_step(e, 0xA5, ARG_T_HI(lhs));
    emit_step(e, 0xE5, ARG_T_HI(rhs));
    emit_step(e, 0x50, 0x02);
    emit_step(e, 0x49, 0x80);
    emit_step(e, want_ge ? 0x10 : 0x30, 0x04);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xF0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, 0x85, ARG_T_LO(out_reg));
    emit_zero_mem(e, ARG_T_HI(out_reg));
}

static void ir_cmp_slt(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed(e, in->r_dst, in->r_src, in->r_dst, false); }
static void ir_cmp_sge(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed(e, in->r_dst, in->r_src, in->r_dst, true); }
static void ir_cmp_sle(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed(e, in->r_src, in->r_dst, in->r_dst, true); }
static void ir_cmp_sgt(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed(e, in->r_src, in->r_dst, in->r_dst, false); }

static void ir_not(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, 0 } };
    emit_tpl(e, TID_NOT, &a);
}

static void ir_jmp(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
}

static void ir_jz(CxCEmitter *e, const CxCInstr *in) {
    if (e->mode == EMIT_ASM) {
        fprintf(e->fp, "        LDA     t%d\n        ORA     t%dh\n", in->r_dst, in->r_dst);
        fprintf(e->fp, "        BEQ     L_%04X\n", in->imm_or_offset);
    } else {
        emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
        emit_step(e, 0x05, ARG_T_HI(in->r_dst));
        emit_step(e, 0xD0, 0x03);
        emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
    }
}

static void ir_jnz(CxCEmitter *e, const CxCInstr *in) {
    if (e->mode == EMIT_ASM) {
        fprintf(e->fp, "        LDA     t%d\n        ORA     t%dh\n", in->r_dst, in->r_dst);
        fprintf(e->fp, "        BNE     L_%04X\n", in->imm_or_offset);
    } else {
        emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
        emit_step(e, 0x05, ARG_T_HI(in->r_dst));
        emit_step(e, 0xF0, 0x03);
        emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
    }
}

static void emit_br_eq_ne(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint16_t tgt, bool is_eq) {
    emit_step(e, 0xA5, ARG_T_LO(lhs));
    emit_step(e, 0xC5, ARG_T_LO(rhs));
    emit_step(e, 0xD0, is_eq ? 0x09 : 0x06);
    emit_step(e, 0xA5, ARG_T_HI(lhs));
    emit_step(e, 0xC5, ARG_T_HI(rhs));
    emit_step(e, is_eq ? 0xD0 : 0xF0, 0x03);
    emit_step(e, 0x4C, ARG_LABEL(tgt));
}

static void emit_br_cs_cc(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint16_t tgt, bool want_cs) {
    emit_step(e, 0x38, 0);
    emit_step(e, 0xA5, ARG_T_LO(lhs));
    emit_step(e, 0xE5, ARG_T_LO(rhs));
    emit_step(e, 0xA5, ARG_T_HI(lhs));
    emit_step(e, 0xE5, ARG_T_HI(rhs));
    emit_step(e, want_cs ? 0x90 : 0xB0, 0x03);
    emit_step(e, 0x4C, ARG_LABEL(tgt));
}

static void emit_br_signed(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint16_t tgt, bool want_ge) {
    emit_step(e, 0x38, 0);
    emit_step(e, 0xA5, ARG_T_LO(lhs));
    emit_step(e, 0xE5, ARG_T_LO(rhs));
    emit_step(e, 0xA5, ARG_T_HI(lhs));
    emit_step(e, 0xE5, ARG_T_HI(rhs));
    emit_step(e, 0x50, 0x02);
    emit_step(e, 0x49, 0x80);
    /* Branch-over-JMP form: the conditional branch SKIPS the JMP, so its
       sense is the inverse of ir_cmp_sbc_signed's materialize form.
       want_ge must skip the JMP when LT (N^V=1, BMI); want_lt when GE (BPL). */
    emit_step(e, want_ge ? 0x30 : 0x10, 0x03);
    emit_step(e, 0x4C, ARG_LABEL(tgt));
}

static void ir_br_eq(CxCEmitter *e, const CxCInstr *in)  { emit_br_eq_ne(e, in->r_dst, in->r_src, in->imm_or_offset, true); }
static void ir_br_ne(CxCEmitter *e, const CxCInstr *in)  { emit_br_eq_ne(e, in->r_dst, in->r_src, in->imm_or_offset, false); }
static void ir_br_lt(CxCEmitter *e, const CxCInstr *in)  { emit_br_cs_cc(e, in->r_dst, in->r_src, in->imm_or_offset, false); }
static void ir_br_ge(CxCEmitter *e, const CxCInstr *in)  { emit_br_cs_cc(e, in->r_dst, in->r_src, in->imm_or_offset, true); }
static void ir_br_le(CxCEmitter *e, const CxCInstr *in)  { emit_br_cs_cc(e, in->r_src, in->r_dst, in->imm_or_offset, true); }
static void ir_br_gt(CxCEmitter *e, const CxCInstr *in)  { emit_br_cs_cc(e, in->r_src, in->r_dst, in->imm_or_offset, false); }
static void ir_br_slt(CxCEmitter *e, const CxCInstr *in) { emit_br_signed(e, in->r_dst, in->r_src, in->imm_or_offset, false); }
static void ir_br_sge(CxCEmitter *e, const CxCInstr *in) { emit_br_signed(e, in->r_dst, in->r_src, in->imm_or_offset, true); }
static void ir_br_sle(CxCEmitter *e, const CxCInstr *in) { emit_br_signed(e, in->r_src, in->r_dst, in->imm_or_offset, true); }
static void ir_br_sgt(CxCEmitter *e, const CxCInstr *in) { emit_br_signed(e, in->r_src, in->r_dst, in->imm_or_offset, false); }

static void ir_load_elem(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0xFFFFu) {
        /* Pointer dereference: *ptr (16-bit) */
        emit_step(e, 0xA0, 0x00);
        emit_step(e, 0xB1, ARG_T_LO(in->r_src));
        if (in->r_dst == in->r_src) {
            emit_step(e, 0x48, 0); /* PHA */
            emit_step(e, 0xC8, 0); /* INY */
            emit_step(e, 0xB1, ARG_T_LO(in->r_src));
            emit_step(e, 0x85, ARG_T_HI(in->r_dst));
            emit_step(e, 0x68, 0); /* PLA */
            emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        } else {
            emit_step(e, 0x85, ARG_T_LO(in->r_dst));
            emit_step(e, 0xC8, 0); /* INY */
            emit_step(e, 0xB1, ARG_T_LO(in->r_src));
            emit_step(e, 0x85, ARG_T_HI(in->r_dst));
        }
        return;
    }
    int delta = 0;
    int f_idx = find_field_index_by_offset(e ? e->prog : NULL, in->imm_or_offset, &delta);
    bool use_rom_tbl = (e && e->prog && e->prog->is_rom && f_idx >= 0 && e->prog->packet.fields[f_idx].is_table);
    uint32_t lo_arg = use_rom_tbl ? ARG_TBL(f_idx, delta) : ARG_R_OFF(in->imm_or_offset);
    uint32_t hi_arg = use_rom_tbl ? ARG_TBL(f_idx, delta + 1) : ARG_R_OFF(in->imm_or_offset + 1);
    emit_step(e, 0xA5, ARG_T_LO(in->r_src));
    emit_step(e, 0x0A, 0); // ASL A
    emit_step(e, 0xAA, 0); // TAX
    emit_step(e, 0xBD, lo_arg);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_step(e, 0xBD, hi_arg);
    emit_step(e, 0x85, ARG_T_HI(in->r_dst));
}

static void ir_store_elem(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0xFFFFu) {
        /* Pointer write: *ptr = val (r_dst is ptr, r_src is val, 16-bit) */
        emit_step(e, 0xA0, 0x00);
        emit_step(e, 0xA5, ARG_T_LO(in->r_src));
        emit_step(e, 0x91, ARG_T_LO(in->r_dst));
        emit_step(e, 0xC8, 0); /* INY */
        emit_step(e, 0xA5, ARG_T_HI(in->r_src));
        emit_step(e, 0x91, ARG_T_LO(in->r_dst));
        return;
    }
    emit_step(e, 0xA5, ARG_T_LO(in->r_src));
    emit_step(e, 0x0A, 0); // ASL A
    emit_step(e, 0xAA, 0); // TAX
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x9D, ARG_R_OFF(in->imm_or_offset));
    emit_step(e, 0xA5, ARG_T_HI(in->r_dst));
    emit_step(e, 0x9D, ARG_R_OFF(in->imm_or_offset + 1));
}

static void ir_load_elem_u8(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0xFFFFu) {
        emit_step(e, 0xA0, 0x00);
        emit_step(e, 0xB1, ARG_T_LO(in->r_src));
        emit_step(e, 0x85, ARG_T_LO(in->r_dst));
        emit_zero_mem(e, ARG_T_HI(in->r_dst));
        return;
    }
    int delta = 0;
    int f_idx = find_field_index_by_offset(e ? e->prog : NULL, in->imm_or_offset, &delta);
    bool use_rom_tbl = (e && e->prog && e->prog->is_rom && f_idx >= 0 && e->prog->packet.fields[f_idx].is_table);
    uint32_t lo_arg = use_rom_tbl ? ARG_TBL(f_idx, delta) : ARG_R_OFF(in->imm_or_offset);
    emit_step(e, 0xA6, ARG_T_LO(in->r_src));
    emit_step(e, 0xBD, lo_arg);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_zero_mem(e, ARG_T_HI(in->r_dst));
}

static void ir_store_elem_u8(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0xFFFFu) {
        emit_step(e, 0xA0, 0x00);
        emit_step(e, 0xA5, ARG_T_LO(in->r_src));
        emit_step(e, 0x91, ARG_T_LO(in->r_dst));
        return;
    }
    emit_step(e, 0xA6, ARG_T_LO(in->r_src));
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x9D, ARG_R_OFF(in->imm_or_offset));
}

static void ir_load_str(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA9, ARG_STR_LO(in->imm_or_offset));
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_step(e, 0xA9, ARG_STR_HI(in->imm_or_offset));
    emit_step(e, 0x85, ARG_T_HI(in->r_dst));
}

static void ir_call_internal(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0x20, ARG_LABEL(in->imm_or_offset));
}

static void ir_call_codex(CxCEmitter *e, const CxCInstr *in) {
    uint16_t vec = in->imm_or_offset;
    if (e && e->is_apple2) {
        if (vec == 0xFD8E || vec == 0x001A) {
            /* apple2 CROUT ($FD8E) */
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        JSR     $FD8E\n");
            } else {
                emit_step(e, 0x20, 0xFD8E);
            }
        } else if (vec == 0xFDED || vec == 0xD014 || vec == 0xD000) {
            /* apple2 putc / COUT ($FDED) */
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        LDA     t0\n");
                fprintf(e->fp, "        ORA     #$80\n");
                fprintf(e->fp, "        JSR     $FDED\n");
            } else {
                emit_step(e, 0xA5, ARG_T_LO(0));
                emit_step(e, 0x09, 0x80);
                emit_step(e, 0x20, 0xFDED);
            }
        } else if (vec == 0xD030) {
            /* apple2 sys_peek(addr in t0) -> t0 */
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        LDY     #$00\n");
                fprintf(e->fp, "        LDA     (t0),Y\n");
                fprintf(e->fp, "        STA     t0\n");
                fprintf(e->fp, "        LDA     #$00\n");
                fprintf(e->fp, "        STA     t0h\n");
            } else {
                emit_step(e, 0xA0, 0x00);
                emit_step(e, 0xB1, ARG_T_LO(0));
                emit_step(e, 0x85, ARG_T_LO(0));
                emit_step(e, 0xA9, 0x00);
                emit_step(e, 0x85, ARG_T_HI(0));
            }
        } else if (vec == 0xD034) {
            /* apple2 sys_poke(addr in t0, val in t1) */
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        LDY     #$00\n");
                fprintf(e->fp, "        LDA     t1\n");
                fprintf(e->fp, "        STA     (t0),Y\n");
            } else {
                emit_step(e, 0xA0, 0x00);
                emit_step(e, 0xA5, ARG_T_LO(1));
                emit_step(e, 0x91, ARG_T_LO(0));
            }
        } else if (vec == 0xD058) {
            /* apple2 prword_hex (val in t0, t0h) */
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        LDA     t0h\n");
                fprintf(e->fp, "        JSR     $FDDA\n");
                fprintf(e->fp, "        LDA     t0\n");
                fprintf(e->fp, "        JSR     $FDDA\n");
            } else {
                emit_step(e, 0xA5, ARG_T_HI(0));
                emit_step(e, 0x20, 0xFDDA);
                emit_step(e, 0xA5, ARG_T_LO(0));
                emit_step(e, 0x20, 0xFDDA);
            }
        } else if (vec == 0x0016 || vec == 0xD010) {
            /* Internal print-string should use the PRSTR template, not a raw
               JSR to $0016 (the codex id itself). */
            CxCTplArgs a = { .imm = { 0xD010, 0 } };
            emit_tpl(e, TID_PRSTR, &a);
        } else if (vec == 0x0017) {
            emit_tpl(e, TID_PRINT_U16, NULL);
        } else if (vec == 0x0018) {
            CxCTplArgs a = { .imm = { 0xD010, 0 } };
            emit_tpl(e, TID_PRSTR, &a);
            emit_step(e, 0xA9, 0x0A);
            emit_step(e, 0x20, 0xD014);
        } else if (vec == 0x0019) {
            emit_tpl(e, TID_PRINT_U16, NULL);
            emit_step(e, 0xA9, 0x8D);
            emit_step(e, 0x20, e->cout_addr ? e->cout_addr : 0xFDED);
        } else if (vec == 0xFD0C) {
            emit_step(e, 0x20, 0xFD0C);
            emit_step(e, 0x85, ARG_T_LO(0));
            emit_step(e, 0x64, ARG_T_HI(0));
        } else if (vec == 0xD01C || vec == 0xD004) {
            emit_step(e, 0x20, 0xD01C);
            emit_step(e, 0x85, ARG_T_LO(0));
            emit_step(e, 0x64, ARG_T_HI(0));
        } else if (vec == 0xD018 || vec == 0xD008) {
            CxCTplArgs a = { .imm = { 0xD018, 0 } };
            emit_tpl(e, TID_GETC, &a);
        } else if (vec == 0xFD8E || vec == 0xFDDA || vec == 0xFC58) {
            /* Direct Monitor ROM vectors: CROUT, PRBYTE, HOME */
            emit_step(e, 0x20, vec);
        } else {
            emit_step(e, 0x20, vec);
        }
        return;
    }

    if (vec == 0xFDED || vec == 0xFD8E || vec == 0xFDDA) {
        /* Apple II Monitor vectors: COUT, CROUT, PRBYTE */
        emit_step(e, 0xA5, ARG_T_LO(0));
        emit_step(e, 0x20, vec);
    } else if (vec == 0xFD0C) {
        /* Apple II RDKEY */
        emit_step(e, 0x20, 0xFD0C);
        emit_step(e, 0x85, ARG_T_LO(0));
        emit_step(e, 0x64, ARG_T_HI(0));
    } else if (vec == 0xD014 || vec == 0xD000) {
        /* IO_PUTC: LDA t0 ($02), JSR $D014 */
        emit_step(e, 0xA5, ARG_T_LO(0));
        emit_step(e, 0x20, vec == 0xD000 ? 0xD014 : vec);
    } else if (vec == 0xD01C || vec == 0xD004) {
        /* IO_KBHIT: JSR $D01C, STA t0, STZ t0h */
        emit_step(e, 0x20, 0xD01C);
        emit_step(e, 0x85, ARG_T_LO(0));
        emit_step(e, 0x64, ARG_T_HI(0));
    } else if (vec == 0xD018 || vec == 0xD008) {
        /* IO_GETC: JSR $D018, STA t0, STZ t0h */
        CxCTplArgs a = { .imm = { 0xD018, 0 } };
        emit_tpl(e, TID_GETC, &a);
    } else if (vec == 0xD010 || vec == 0x0016) {
        /* IO_PRSTR / Print string without newline: t0h -> $01, t0 -> $00, JSR $D010 */
        CxCTplArgs a = { .imm = { 0xD010, 0 } };
        emit_tpl(e, TID_PRSTR, &a);
    } else if (vec >= 0xD000) {
        /* Direct Resident ROM service */
        emit_step(e, 0x20, vec);
    } else if (vec == 0x0017) {
        /* Print number without newline: t0h -> data_base+1, t0 -> data_base, JSR print_u16 */
        emit_tpl(e, TID_PRINT_U16, NULL);
    } else if (vec == 0x0018) {
        /* Println string with newline: t0h -> $01, t0 -> $00, JSR $D010, JSR $D014 ('\n') */
        CxCTplArgs a = { .imm = { 0xD010, 0 } };
        emit_tpl(e, TID_PRSTR, &a);
        emit_step(e, 0xA9, 0x0A);
        emit_step(e, 0x20, 0xD014);
    } else if (vec == 0x0019) {
        /* Println number with newline: t0h -> data_base+1, t0 -> data_base, JSR print_u16, LDA #nl, JSR cout_addr */
        emit_tpl(e, TID_PRINT_U16, NULL);
        emit_step(e, 0xA9, e->is_apple2 ? 0x8Du : 0x0Au);
        emit_step(e, 0x20, e->cout_addr ? e->cout_addr : 0xFDEDu);
    } else if (vec == 0x001A) {
        /* Println newline only */
        emit_step(e, 0xA9, 0x0A);
        emit_step(e, 0x20, 0xD014);
    } else {
        /* Generic Codex MMIO Trigger */
        emit_step(e, 0xA9, ARG_IMM_LO(vec));
        emit_step(e, 0x8D, 0xC200); // STA MMIO_CX_COORD_L
        emit_step(e, 0xA9, ARG_IMM_HI(vec));
        emit_step(e, 0x8D, 0xC201); // STA MMIO_CX_COORD_H
        emit_step(e, 0xA9, 0x01);
        emit_step(e, 0x8D, 0xC202); // STA MMIO_CX_TRIGGER
        emit_step(e, 0xAD, 0xC203); // LDA MMIO_CX_RET_L
        emit_step(e, 0x85, ARG_T_LO(0));
        emit_step(e, 0xAD, 0xC204); // LDA MMIO_CX_RET_H
        emit_step(e, 0x85, ARG_T_HI(0));
    }
}

static void ir_ret(CxCEmitter *e, const CxCInstr *in) {
    (void)in;
    if (e->mode == EMIT_ASM) {
        fprintf(e->fp, "        RTS             ; Return from %s\n", (e->prog && e->prog->is_routine) ? "routine" : "func");
    } else {
        emit_step(e, 0x60, 0); // RTS
    }
}

static void ir_halt(CxCEmitter *e, const CxCInstr *in) {
    (void)in;
    if (e && e->exit_mode == 2) {
        /* Profile quit-vector exit (e.g. ProDOS JMP $E000); no return. */
        emit_step(e, 0x4C, e->quit_addr);
        return;
    }
    if (e && e->is_apple2) {
        if (!e->prog || !e->prog->is_routine) {
            uint16_t exit_addr = e->code_load_addr + 18;
            if (e->mode == EMIT_ASM) {
                fprintf(e->fp, "        JMP     _exit           ; Clean exit to Apple DOS 3.3\n");
            } else {
                emit_step(e, 0x4C, exit_addr); // JMP _exit
            }
            return;
        }
        emit_step(e, 0x60, 0); // RTS
    } else {
        emit_step(e, 0x00, 0); // BRK
    }
}

static void ir_stack_check(CxCEmitter *e, const CxCInstr *in) {
    (void)e; (void)in;
}

static void ir_push_arg(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { 0, in->r_src } };
    emit_tpl(e, TID_PUSH_ARG, &a);
}

static void ir_pop_args(CxCEmitter *e, const CxCInstr *in) {
    uint16_t bytes = in->imm_or_offset;
    if (bytes == 2) {
        emit_step(e, 0x68, 0);
        emit_step(e, 0x68, 0);
    } else if (bytes == 4) {
        emit_step(e, 0x68, 0);
        emit_step(e, 0x68, 0);
        emit_step(e, 0x68, 0);
        emit_step(e, 0x68, 0);
    } else if (bytes > 0) {
        emit_step(e, 0xBA, 0);
        emit_step(e, 0x8A, 0);
        emit_step(e, 0x18, 0);
        emit_step(e, 0x69, ARG_IMM_LO(bytes));
        emit_step(e, 0xAA, 0);
        emit_step(e, 0x9A, 0);
    }
}

static void ir_load_stack(CxCEmitter *e, const CxCInstr *in) {
    if (in->r_src != 1 && (in->r_dst == 0 || in->r_dst == 1) && in->imm_or_offset <= 254) {
        int sid = (in->r_dst == 0) ? TPL_STK_LOAD0 : TPL_STK_LOAD1;
        if (e && e->dry_run) {
            e->tpl_hits[sid]++;
            e->tpl_len[sid] = 11;
        } else if (e && e->emit_to_buf && s_tpl_outlined[sid]) {
            emit_step(e, 0xA0, (uint32_t)(in->imm_or_offset & 0xFFu));
            emit_step(e, 0x20, ARG_TPL(sid));
            return;
        }
    }
    CxCTplArgs a = {
        .reg = { in->r_dst, 0 },
        .zp  = { e ? e->zp_sp : 0x6Fu },
        .imm = { in->imm_or_offset, 0 }
    };
    emit_tpl(e, (in->r_src == 1) ? TID_LOAD_STK_U8 : TID_LOAD_STK_U16, &a);
}

static void ir_store_stack(CxCEmitter *e, const CxCInstr *in) {
    if (in->r_src != 1 && (in->r_dst == 0 || in->r_dst == 1) && in->imm_or_offset <= 254) {
        int sid = (in->r_dst == 0) ? TPL_STK_STORE0 : TPL_STK_STORE1;
        if (e && e->dry_run) {
            e->tpl_hits[sid]++;
            e->tpl_len[sid] = 11;
        } else if (e && e->emit_to_buf && s_tpl_outlined[sid]) {
            emit_step(e, 0xA0, (uint32_t)(in->imm_or_offset & 0xFFu));
            emit_step(e, 0x20, ARG_TPL(sid));
            return;
        }
    }
    CxCTplArgs a = {
        .reg = { in->r_dst, 0 },
        .zp  = { e ? e->zp_sp : 0x6Fu },
        .imm = { in->imm_or_offset, 0 }
    };
    emit_tpl(e, (in->r_src == 1) ? TID_STORE_STK_U8 : TID_STORE_STK_U16, &a);
}

static void ir_call_ind(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, 0 } };
    emit_tpl(e, TID_CALL_IND, &a);
}

static void ir_sp_sub(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0) return;
    emit_step(e, 0xA9, ARG_IMM_LO(in->imm_or_offset));
    emit_step(e, 0x20, ARG_SP_SUB);
}

static void ir_sp_add(CxCEmitter *e, const CxCInstr *in) {
    if (in->imm_or_offset == 0) return;
    emit_step(e, 0xA9, ARG_IMM_LO(in->imm_or_offset));
    emit_step(e, 0x20, ARG_SP_ADD);
}

static int find_opcode_by_mnem_mode(const char *mnem, AddressingMode mode) {
    for (int i = 0; i < 256; i++) {
        if (!g_op_disabled[i] && strcasecmp(g_65_opcodes[i].name, mnem) == 0 && g_65_opcodes[i].mode == mode) {
            return i;
        }
    }
    return -1;
}

static bool eval_asm_expr(const CxCEmitter *e, const char *expr,
                          const char lbl_names[64][64], const uint16_t lbl_offs[64], int lbl_cnt,
                          uint16_t block_base, uint16_t *out_val, bool *out_reloc) {
    while (*expr && isspace((unsigned char)*expr)) expr++;
    if (out_reloc) *out_reloc = false;

    /* Check local label */
    for (int i = 0; i < lbl_cnt; i++) {
        if (strcmp(lbl_names[i], expr) == 0) {
            *out_val = (uint16_t)(block_base + lbl_offs[i]);
            if (out_reloc) *out_reloc = true;
            return true;
        }
    }
    /* Check pkt_base [+ N] */
    if (strncmp(expr, "pkt_base", 8) == 0 && (expr[8] == '\0' || isspace((unsigned char)expr[8]) || expr[8] == '+')) {
        uint16_t add = 0;
        const char *p = expr + 8;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '+') add = (uint16_t)strtoul(p + 1, NULL, 0);
        *out_val = (uint16_t)((e ? e->pkt_base : 0) + add);
        if (out_reloc && e && e->prog && !e->prog->is_rom && e->prog->data_mode != CXC_DATA_EXT) {
            *out_reloc = true;
        }
        return true;
    }
    /* Check C function symbols */
    if (e && e->prog) {
        const CxCSymbol *cs = cxc_symbols_find((CxCSymbolTable *)&e->prog->symbols, expr);
        if (cs && cs->type == SYM_FUNC && cs->func_entry_ip >= 0 && cs->func_entry_ip < CXC_MAX_CODE_SIZE) {
            *out_val = e->label_addrs ? e->label_addrs[cs->func_entry_ip] : 0;
            if (out_reloc) *out_reloc = true;
            return true;
        }
        /* Check top-level #asm equates (COUT, RDKEY, etc.) */
        for (int i = 0; i < e->prog->asm_equ_count; i++) {
            if (strcmp(e->prog->asm_equs[i].name, expr) == 0) {
                *out_val = e->prog->asm_equs[i].value;
                return true;
            }
        }
    }
    /* Numeric literal ($hex, 0xhex, decimal) */
    if (*expr == '$') {
        *out_val = (uint16_t)strtoul(expr + 1, NULL, 16);
        return true;
    }
    if (isdigit((unsigned char)*expr)) {
        *out_val = (uint16_t)strtoul(expr, NULL, 0);
        return true;
    }
    *out_val = 0;
    return false;
}

static bool sa_is_65c02_only(const char *mnem, int mode, bool paren_ind);

static void assemble_raw_asm_block(CxCEmitter *e, const char *asm_str) {
    typedef struct {
        int      op;
        uint8_t  mode;
        uint8_t  bytes;
        char     operand[64];
        bool     is_hi;
        bool     is_lo;
    } AsmLine;
    AsmLine lines[128];
    int nlines = 0;
    char lbl_names[64][64];
    uint16_t lbl_offs[64];
    int lbl_cnt = 0;
    uint16_t cur_off = 0;

    const char *src = asm_str;
    while (*src && nlines < 128) {
        const char *ls = src;
        while (*src && *src != '\n') src++;
        size_t llen = (size_t)(src - ls);
        if (*src == '\n') src++;

        char line[256];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, ls, llen);
        line[llen] = '\0';
        char *semi = strchr(line, ';');
        if (semi) *semi = '\0';
        char *s = line;
        while (*s && isspace((unsigned char)*s)) s++;
        size_t slen = strlen(s);
        while (slen > 0 && isspace((unsigned char)s[slen - 1])) s[--slen] = '\0';
        if (!*s) continue;

        char *colon = strchr(s, ':');
        if (colon) {
            *colon = '\0';
            if (lbl_cnt < 64) {
                strncpy(lbl_names[lbl_cnt], s, 63);
                lbl_names[lbl_cnt][63] = '\0';
                lbl_offs[lbl_cnt] = cur_off;
                lbl_cnt++;
            }
            s = colon + 1;
            while (*s && isspace((unsigned char)*s)) s++;
            if (!*s) continue;
        }

        char mnem[16] = "";
        int mi = 0;
        while (*s && !isspace((unsigned char)*s) && mi < 15) mnem[mi++] = *s++;
        mnem[mi] = '\0';
        while (*s && isspace((unsigned char)*s)) s++;

        AsmLine *al = &lines[nlines];
        memset(al, 0, sizeof(*al));
        AddressingMode mode = M65_AM_IMP;

        if (*s == '\0' || strcasecmp(s, "A") == 0) {
            mode = M65_AM_IMP;
        } else if (*s == '#') {
            mode = M65_AM_IMM;
            const char *opnd = s + 1;
            if (*opnd == '<') { al->is_lo = true; opnd++; }
            else if (*opnd == '>') { al->is_hi = true; opnd++; }
            strncpy(al->operand, opnd, sizeof(al->operand) - 1);
        } else if (*s == '(') {
            char inner[64];
            strncpy(inner, s + 1, sizeof(inner) - 1);
            inner[sizeof(inner) - 1] = '\0';
            char *rp = strchr(inner, ')');
            if (rp) {
                if (strstr(inner, ",X") || strstr(inner, ",x")) {
                    char *cm = strchr(inner, ',');
                    if (cm) *cm = '\0';
                    mode = M65_AM_IND_X;
                } else if (rp[1] == ',' && (rp[2] == 'Y' || rp[2] == 'y')) {
                    *rp = '\0';
                    mode = M65_AM_IND_Y;
                } else {
                    *rp = '\0';
                    mode = M65_AM_IND;
                }
            }
            strncpy(al->operand, inner, sizeof(al->operand) - 1);
        } else {
            /* Check if branch (M65_AM_REL) */
            int rel_op = find_opcode_by_mnem_mode(mnem, M65_AM_REL);
            if (rel_op >= 0) {
                mode = M65_AM_REL;
                strncpy(al->operand, s, sizeof(al->operand) - 1);
            } else {
                char buf[64];
                strncpy(buf, s, sizeof(buf) - 1);
                buf[sizeof(buf) - 1] = '\0';
                char *cm = strchr(buf, ',');
                bool idx_x = false, idx_y = false;
                if (cm) {
                    *cm = '\0';
                    if (cm[1] == 'X' || cm[1] == 'x') idx_x = true;
                    else if (cm[1] == 'Y' || cm[1] == 'y') idx_y = true;
                }
                strncpy(al->operand, buf, sizeof(al->operand) - 1);
                uint16_t dummy = 0;
                bool is_num = (buf[0] == '$' || isdigit((unsigned char)buf[0]));
                if (is_num) {
                    eval_asm_expr(e, buf, lbl_names, lbl_offs, lbl_cnt, 0, &dummy, NULL);
                }
                bool is_zp = (is_num && dummy <= 0xFFu);
                if (idx_x) {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP_X) >= 0) ? M65_AM_ZP_X : M65_AM_ABS_X;
                } else if (idx_y) {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP_Y) >= 0) ? M65_AM_ZP_Y : M65_AM_ABS_Y;
                } else {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP) >= 0) ? M65_AM_ZP : M65_AM_ABS;
                }
            }
        }

        int op = find_opcode_by_mnem_mode(mnem, mode);
        bool was_ind = (mode == M65_AM_IND);
        if (op < 0 && mode == M65_AM_IND) {
            /* 65C02 (zp) indirect like ORA ($xx) encoded as M65_AM_ZP in g_65_opcodes */
            for (int i = 0; i < 256; i++) {
                if (!g_op_disabled[i] && strcasecmp(g_65_opcodes[i].name, mnem) == 0 && (i & 0x1F) == 0x12) {
                    op = i;
                    mode = M65_AM_ZP;
                    break;
                }
            }
        }
        if (op < 0 && cxc_mnem_disabled(mnem)) {
            fprintf(stderr, "[cxc 6502 error] Inline asm: '%s' is disabled on CPU '%s' (cpus.tini)\n", mnem, cxc_cpu_name());
            e->overflow = 1;
            return;
        }
        if (e->prog && e->prog->cpu_model == 1 && sa_is_65c02_only(mnem, mode, was_ind)) {
            fprintf(stderr, "[cxc 6502 error] Inline asm: '%s' is a 65C02-only instruction but target CPU is 6502\n", mnem);
            e->overflow = 1;
            return;
        }
        if (op >= 0) {
            al->op = op;
            al->mode = (uint8_t)mode;
            al->bytes = g_65_opcodes[op].bytes ? g_65_opcodes[op].bytes : 1;
            cur_off += al->bytes;
            nlines++;
        }
    }

    if (e->mode == EMIT_LEN) {
        e->sz += cur_off;
        return;
    }

    uint16_t block_base = (e->label_addrs && e->ip >= 0 && e->ip < CXC_MAX_CODE_SIZE) ? e->label_addrs[e->ip] : e->code_load_addr;
    uint16_t pc_off = 0;
    for (int i = 0; i < nlines; i++) {
        AsmLine *al = &lines[i];
        if (e->cap && e->sz >= e->cap) { e->overflow = 1; return; }
        if (e->bin && !e->overflow) e->bin[e->sz] = (uint8_t)al->op;
        e->sz++;
        if (al->bytes == 2) {
            uint16_t val = 0;
            bool is_reloc = false;
            eval_asm_expr(e, al->operand, lbl_names, lbl_offs, lbl_cnt, block_base, &val, &is_reloc);
            uint8_t b1 = 0;
            if (al->mode == M65_AM_REL) {
                int rel = (int)val - (int)(block_base + pc_off + 2);
                b1 = (uint8_t)(rel & 0xFF);
            } else if (al->is_hi) {
                b1 = (uint8_t)((val >> 8) & 0xFF);
            } else {
                if (al->is_lo && is_reloc && e->prog && e->prog->is_reloc && e->reloc_splits && e->reloc_split_count) {
                    e->reloc_splits[(*e->reloc_split_count)++] = (uint16_t)e->sz;
                }
                b1 = (uint8_t)(val & 0xFF);
            }
            if (e->cap && e->sz >= e->cap) { e->overflow = 1; return; }
            if (e->bin && !e->overflow) e->bin[e->sz] = b1;
            e->sz++;
        } else if (al->bytes == 3) {
            uint16_t val = 0;
            bool is_reloc = false;
            eval_asm_expr(e, al->operand, lbl_names, lbl_offs, lbl_cnt, block_base, &val, &is_reloc);
            if (is_reloc && e->prog && e->prog->is_reloc && e->reloc_words && e->reloc_word_count) {
                e->reloc_words[(*e->reloc_word_count)++] = (uint16_t)e->sz;
            }
            if (e->cap && e->sz + 1 >= e->cap) { e->overflow = 1; return; }
            if (e->bin && !e->overflow) {
                e->bin[e->sz]     = (uint8_t)(val & 0xFF);
                e->bin[e->sz + 1] = (uint8_t)((val >> 8) & 0xFF);
            }
            e->sz += 2;
        }
        pc_off += al->bytes;
    }
}

static void ir_raw_asm(CxCEmitter *e, const CxCInstr *in) {
    e->has_a_zp = false;
    e->has_a_imm = false;
    e->a_nz_valid = false;
    const char *asm_str = NULL;
    if (e->prog && in->imm_or_offset < (uint16_t)e->prog->asm_count) {
        asm_str = e->prog->asm_table[in->imm_or_offset];
    }
    if (!asm_str) return;

    if (e->use_win) {
        win_flush(e);
        size_t prev_sz = e->sz;
        uint8_t dummy[1024];
        CxCEmitter tmp = *e;
        tmp.mode = EMIT_LEN;
        tmp.use_win = false;
        tmp.emit_to_buf = false;
        tmp.bin = dummy;
        tmp.sz = 0;
        tmp.cap = sizeof(dummy);
        assemble_raw_asm_block(&tmp, asm_str);
        uint8_t rbytes = (uint8_t)(tmp.sz > 255 ? 255 : tmp.sz);
        if (e->emit_to_buf && s_code_buf_len < MAX_ASM_OUT_BUF) {
            AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
            o->op = 0xFF;
            o->bytes = rbytes;
            o->arg = in->imm_or_offset;
            o->ir_ip = (int16_t)e->ip;
            o->tpl_id = -1;
            o->flags = AOF_RAW_ASM | (e->pending_label_head ? AOF_LABEL_HEAD : 0);
            o->addr = (uint16_t)(e->code_load_addr + e->sz);
        }
        e->pending_label_head = false;
        e->sz = prev_sz + tmp.sz;
        return;
    }

    if (e->mode == EMIT_ASM) {
        fprintf(e->fp, "        ; --- Inline 6502 Assembly ---\n");
        char buf[2048];
        strncpy(buf, asm_str, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        char *line = strtok(buf, "\r\n");
        while (line) {
            while (*line == ' ' || *line == '\t') line++;
            if (*line) {
                if (strchr(line, ':')) {
                    fprintf(e->fp, "%s\n", line);
                } else {
                    fprintf(e->fp, "        %s\n", line);
                }
            }
            line = strtok(NULL, "\r\n");
        }
    } else {
        assemble_raw_asm_block(e, asm_str);
    }
}

static void ir_load_zp(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, 0 }, .zp = { (uint8_t)in->imm_or_offset } };
    emit_tpl(e, TID_LOAD_ZP_U16, &a);
}

static void ir_store_zp(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { 0, in->r_src }, .zp = { (uint8_t)in->imm_or_offset } };
    emit_tpl(e, TID_STORE_ZP_U16, &a);
}

static void ir_load_zp_u8(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { in->r_dst, 0 }, .zp = { (uint8_t)in->imm_or_offset } };
    emit_tpl(e, TID_LOAD_ZP_U8, &a);
}

static void ir_store_zp_u8(CxCEmitter *e, const CxCInstr *in) {
    CxCTplArgs a = { .reg = { 0, in->r_src }, .zp = { (uint8_t)in->imm_or_offset } };
    emit_tpl(e, TID_STORE_ZP_U8, &a);
}

static uint32_t t32_byte_arg(uint8_t reg, int byte_idx) {
    if (byte_idx == 0) return ARG_T_LO(reg);
    if (byte_idx == 1) return ARG_T_HI(reg);
    if (byte_idx == 2) return ARG_T32_B2(reg);
    return ARG_T32_B3(reg);
}

static void ir_load_imm32_hi(CxCEmitter *e, const CxCInstr *in) {
    uint8_t lo = (uint8_t)(in->imm_or_offset & 0xFFu);
    uint8_t hi = (uint8_t)((in->imm_or_offset >> 8) & 0xFFu);
    if (lo == 0) emit_zero_mem(e, ARG_T32_B2(in->r_dst));
    else { emit_step(e, 0xA9, ARG_IMM_LO(in->imm_or_offset)); emit_step(e, 0x85, ARG_T32_B2(in->r_dst)); }
    if (hi == 0) emit_zero_mem(e, ARG_T32_B3(in->r_dst));
    else { emit_step(e, 0xA9, ARG_IMM_HI(in->imm_or_offset)); emit_step(e, 0x85, ARG_T32_B3(in->r_dst)); }
}

static void ir_load_stack32(CxCEmitter *e, const CxCInstr *in) {
    uint8_t zp = e ? e->zp_sp : 0x6Fu;
    emit_step(e, 0xA0, (uint8_t)in->imm_or_offset);
    for (int b = 0; b < 4; b++) {
        if (b > 0) emit_step(e, 0xC8, 0);
        emit_step(e, 0xB1, zp);
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_store_stack32(CxCEmitter *e, const CxCInstr *in) {
    uint8_t zp = e ? e->zp_sp : 0x6Fu;
    emit_step(e, 0xA0, (uint8_t)in->imm_or_offset);
    for (int b = 0; b < 4; b++) {
        if (b > 0) emit_step(e, 0xC8, 0);
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x91, zp);
    }
}

static void ir_load_field32(CxCEmitter *e, const CxCInstr *in) {
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, ARG_R_OFF(in->imm_or_offset + b));
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_store_field32(CxCEmitter *e, const CxCInstr *in) {
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x85, ARG_R_OFF(in->imm_or_offset + b));
    }
}

static void ir_load_zp32(CxCEmitter *e, const CxCInstr *in) {
    uint8_t zp = (uint8_t)in->imm_or_offset;
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, (uint8_t)(zp + b));
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_store_zp32(CxCEmitter *e, const CxCInstr *in) {
    uint8_t zp = (uint8_t)in->imm_or_offset;
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x85, (uint8_t)(zp + b));
    }
}

static void ir_load_elem32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA0, 0x00);
    for (int b = 0; b < 4; b++) {
        if (b > 0) emit_step(e, 0xC8, 0);
        emit_step(e, 0xB1, ARG_T_LO(in->r_src));
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_store_elem32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA0, 0x00);
    for (int b = 0; b < 4; b++) {
        if (b > 0) emit_step(e, 0xC8, 0);
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x91, ARG_T_LO(in->r_src));
    }
}

static void ir_mov32(CxCEmitter *e, const CxCInstr *in) {
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_alu32_binop(CxCEmitter *e, const CxCInstr *in, uint8_t alu_op, int carry_mode) {
    if (carry_mode == 1) emit_step(e, 0x18, 0);
    else if (carry_mode == 2) emit_step(e, 0x38, 0);
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, alu_op, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x85, t32_byte_arg(in->r_dst, b));
    }
}

static void ir_add32(CxCEmitter *e, const CxCInstr *in) { ir_alu32_binop(e, in, 0x65, 1); }
static void ir_sub32(CxCEmitter *e, const CxCInstr *in) { ir_alu32_binop(e, in, 0xE5, 2); }
static void ir_and32(CxCEmitter *e, const CxCInstr *in) { ir_alu32_binop(e, in, 0x25, 0); }
static void ir_or32 (CxCEmitter *e, const CxCInstr *in) { ir_alu32_binop(e, in, 0x05, 0); }
static void ir_xor32(CxCEmitter *e, const CxCInstr *in) { ir_alu32_binop(e, in, 0x45, 0); }

static void ir_shl32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0x06, ARG_T_LO(in->r_dst));
    emit_step(e, 0x26, ARG_T_HI(in->r_dst));
    emit_step(e, 0x26, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x26, ARG_T32_B3(in->r_dst));
}

static void ir_shr32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0x46, ARG_T32_B3(in->r_dst));
    emit_step(e, 0x66, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x66, ARG_T_HI(in->r_dst));
    emit_step(e, 0x66, ARG_T_LO(in->r_dst));
}

static void ir_binop32_call(CxCEmitter *e, const CxCInstr *in, uint32_t sys_fn, uint8_t res_reg) {
    for (int b = 0; b < 4; b++) { emit_step(e, 0xA5, t32_byte_arg(0, b)); emit_step(e, 0x48, 0); }
    /* Stage operands into t0/t1 via sp_tmp park so any dst/src reg combo
       (including dst==1/src==0) survives the staging itself. */
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x85, ARG_SP_TMP);
        emit_step(e, 0xA5, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x85, t32_byte_arg(1, b));
        emit_step(e, 0xA5, ARG_SP_TMP);
        emit_step(e, 0x85, t32_byte_arg(0, b));
    }
    emit_step(e, 0x20, sys_fn);
    for (int b = 0; b < 4; b++) { emit_step(e, 0xA5, t32_byte_arg(res_reg, b)); emit_step(e, 0x85, t32_byte_arg(in->r_dst, b)); }
    if (in->r_dst == 0) {
        /* Result lives in t0 regs: discard saved t0 instead of restoring
           over it (restore previously clobbered div/mod/mul32 results). */
        for (int b = 0; b < 4; b++) emit_step(e, 0x68, 0);
    } else {
        for (int b = 3; b >= 0; b--) { emit_step(e, 0x68, 0); emit_step(e, 0x85, t32_byte_arg(0, b)); }
    }
}

static void ir_mul32(CxCEmitter *e, const CxCInstr *in) { ir_binop32_call(e, in, ARG_TAG_SYS | SYS_MUL32, 0); }
static void ir_div32(CxCEmitter *e, const CxCInstr *in) { ir_binop32_call(e, in, ARG_TAG_SYS | SYS_DIV32, 0); }
static void ir_mod32(CxCEmitter *e, const CxCInstr *in) { ir_binop32_call(e, in, ARG_TAG_SYS | SYS_DIV32, 2); }

static void ir_cmp_eq32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst)); emit_step(e, 0x45, ARG_T_LO(in->r_src)); emit_step(e, 0x85, ARG_SP_TMP);
    for (int b = 1; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x45, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x05, ARG_SP_TMP);
        if (b < 3) emit_step(e, 0x85, ARG_SP_TMP);
    }
    emit_step(e, 0xD0, 0x04);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xD0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_zero_mem(e, ARG_T_HI(in->r_dst));
}

static void ir_cmp_ne32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst)); emit_step(e, 0x45, ARG_T_LO(in->r_src)); emit_step(e, 0x85, ARG_SP_TMP);
    for (int b = 1; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(in->r_dst, b));
        emit_step(e, 0x45, t32_byte_arg(in->r_src, b));
        emit_step(e, 0x05, ARG_SP_TMP);
        if (b < 3) emit_step(e, 0x85, ARG_SP_TMP);
    }
    emit_step(e, 0xD0, 0x04);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xF0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_zero_mem(e, ARG_T_HI(in->r_dst));
}

static void ir_cmp_sbc32(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint8_t out_reg, bool want_cs) {
    emit_step(e, 0x38, 0);
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(lhs, b));
        emit_step(e, 0xE5, t32_byte_arg(rhs, b));
    }
    emit_step(e, want_cs ? 0xB0 : 0x90, 0x04);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xF0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, 0x85, ARG_T_LO(out_reg));
    emit_zero_mem(e, ARG_T_HI(out_reg));
}

static void ir_cmp_lt32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc32(e, in->r_dst, in->r_src, in->r_dst, false); }
static void ir_cmp_ge32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc32(e, in->r_dst, in->r_src, in->r_dst, true); }
static void ir_cmp_le32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc32(e, in->r_src, in->r_dst, in->r_dst, true); }
static void ir_cmp_gt32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc32(e, in->r_src, in->r_dst, in->r_dst, false); }

static void ir_cmp_sbc_signed32(CxCEmitter *e, uint8_t lhs, uint8_t rhs, uint8_t out_reg, bool want_ge) {
    for (int b = 0; b < 4; b++) {
        if (b == 0) emit_step(e, 0x38, 0);
        emit_step(e, 0xA5, t32_byte_arg(lhs, b));
        emit_step(e, 0xE5, t32_byte_arg(rhs, b));
    }
    emit_step(e, 0x50, 0x02);
    emit_step(e, 0x49, 0x80);
    emit_step(e, want_ge ? 0x10 : 0x30, 0x04);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xF0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, 0x85, ARG_T_LO(out_reg));
    emit_zero_mem(e, ARG_T_HI(out_reg));
}

static void ir_cmp_slt32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed32(e, in->r_dst, in->r_src, in->r_dst, false); }
static void ir_cmp_sge32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed32(e, in->r_dst, in->r_src, in->r_dst, true); }
static void ir_cmp_sle32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed32(e, in->r_src, in->r_dst, in->r_dst, true); }
static void ir_cmp_sgt32(CxCEmitter *e, const CxCInstr *in) { ir_cmp_sbc_signed32(e, in->r_src, in->r_dst, in->r_dst, false); }

static void ir_push_tmp(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x48, 0); /* PHA */
    emit_step(e, 0xA5, ARG_T_HI(in->r_dst));
    emit_step(e, 0x48, 0); /* PHA */
}

static void ir_pop_tmp(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0x68, 0); /* PLA */
    emit_step(e, 0x85, ARG_T_HI(in->r_dst));
    emit_step(e, 0x68, 0); /* PLA */
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
}

static void ir_not32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x05, ARG_T_HI(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B3(in->r_dst));
    emit_step(e, 0xF0, 0x04);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xF0 : 0x80, 0x02);
    emit_step(e, 0xA9, 0x01);
    emit_step(e, 0x85, ARG_T_LO(in->r_dst));
    emit_zero_mem(e, ARG_T_HI(in->r_dst));
}

static void ir_jz32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x05, ARG_T_HI(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B3(in->r_dst));
    emit_step(e, 0xD0, 0x03);
    emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
}

static void ir_jnz32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_LO(in->r_dst));
    emit_step(e, 0x05, ARG_T_HI(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x05, ARG_T32_B3(in->r_dst));
    emit_step(e, 0xF0, 0x03);
    emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
}

static void ir_zext16_32(CxCEmitter *e, const CxCInstr *in) {
    emit_zero_mem(e, ARG_T32_B2(in->r_dst));
    emit_zero_mem(e, ARG_T32_B3(in->r_dst));
}

static void ir_sext16_32(CxCEmitter *e, const CxCInstr *in) {
    emit_step(e, 0xA5, ARG_T_HI(in->r_dst));
    emit_step(e, 0x0A, 0x00);
    emit_step(e, 0xA9, 0x00);
    emit_step(e, 0x90, 0x02);
    emit_step(e, 0xA9, 0xFF);
    emit_step(e, 0x85, ARG_T32_B2(in->r_dst));
    emit_step(e, 0x85, ARG_T32_B3(in->r_dst));
}

typedef void (*IRHandler)(CxCEmitter *e, const CxCInstr *in);

static const IRHandler g_ir_handlers[OP_COUNT] = {
    [OP_NOP]           = ir_nop,
    [OP_LOAD_IMM]      = ir_load_imm,
    [OP_LOAD_FIELD]    = ir_load_field,
    [OP_STORE_FIELD]   = ir_store_field,
    [OP_MOV]           = ir_mov,
    [OP_ADD]           = ir_add,
    [OP_SUB]           = ir_sub,
    [OP_MUL]           = ir_mul,
    [OP_DIV]           = ir_div,
    [OP_MOD]           = ir_mod,
    [OP_AND]           = ir_and,
    [OP_OR]            = ir_or,
    [OP_XOR]           = ir_xor,
    [OP_SHL]           = ir_shl,
    [OP_SHR]           = ir_shr,
    [OP_CMP_EQ]        = ir_cmp_eq,
    [OP_CMP_NE]        = ir_cmp_ne,
    [OP_CMP_LT]        = ir_cmp_lt,
    [OP_CMP_LE]        = ir_cmp_le,
    [OP_CMP_GT]        = ir_cmp_gt,
    [OP_CMP_GE]        = ir_cmp_ge,
    [OP_NOT]           = ir_not,
    [OP_JMP]           = ir_jmp,
    [OP_JZ]            = ir_jz,
    [OP_JNZ]           = ir_jnz,
    [OP_LOAD_ELEM]     = ir_load_elem,
    [OP_STORE_ELEM]    = ir_store_elem,
    [OP_LOAD_ELEM_U8]  = ir_load_elem_u8,
    [OP_STORE_ELEM_U8] = ir_store_elem_u8,
    [OP_LOAD_STR]      = ir_load_str,
    [OP_CALL_INTERNAL] = ir_call_internal,
    [OP_CALL_CODEX]    = ir_call_codex,
    [OP_RET]           = ir_ret,
    [OP_HALT]          = ir_halt,
    [OP_STACK_CHECK]   = ir_stack_check,
    [OP_PUSH_ARG]      = ir_push_arg,
    [OP_POP_ARGS]      = ir_pop_args,
    [OP_LOAD_STACK]    = ir_load_stack,
    [OP_STORE_STACK]   = ir_store_stack,
    [OP_RAW_ASM]       = ir_raw_asm,
    [OP_LOAD_ZP]       = ir_load_zp,
    [OP_STORE_ZP]      = ir_store_zp,
    [OP_LOAD_ZP_U8]    = ir_load_zp_u8,
    [OP_STORE_ZP_U8]   = ir_store_zp_u8,
    [OP_CALL_IND]      = ir_call_ind,
    [OP_SP_SUB]        = ir_sp_sub,
    [OP_SP_ADD]        = ir_sp_add,
    [OP_LOAD_IMM32_HI] = ir_load_imm32_hi,
    [OP_LOAD_STACK32]  = ir_load_stack32,
    [OP_STORE_STACK32] = ir_store_stack32,
    [OP_LOAD_FIELD32]  = ir_load_field32,
    [OP_STORE_FIELD32] = ir_store_field32,
    [OP_LOAD_ZP32]     = ir_load_zp32,
    [OP_STORE_ZP32]    = ir_store_zp32,
    [OP_LOAD_ELEM32]   = ir_load_elem32,
    [OP_STORE_ELEM32]  = ir_store_elem32,
    [OP_MOV32]         = ir_mov32,
    [OP_ADD32]         = ir_add32,
    [OP_SUB32]         = ir_sub32,
    [OP_MUL32]         = ir_mul32,
    [OP_DIV32]         = ir_div32,
    [OP_MOD32]         = ir_mod32,
    [OP_AND32]         = ir_and32,
    [OP_OR32]          = ir_or32,
    [OP_XOR32]         = ir_xor32,
    [OP_SHL32]         = ir_shl32,
    [OP_SHR32]         = ir_shr32,
    [OP_CMP_EQ32]      = ir_cmp_eq32,
    [OP_CMP_NE32]      = ir_cmp_ne32,
    [OP_CMP_LT32]      = ir_cmp_lt32,
    [OP_CMP_LE32]      = ir_cmp_le32,
    [OP_CMP_GT32]      = ir_cmp_gt32,
    [OP_CMP_GE32]      = ir_cmp_ge32,
    [OP_NOT32]         = ir_not32,
    [OP_JZ32]          = ir_jz32,
    [OP_JNZ32]         = ir_jnz32,
    [OP_SEXT16_32]     = ir_sext16_32,
    [OP_ZEXT16_32]     = ir_zext16_32,
    [OP_CMP_SLT]       = ir_cmp_slt,
    [OP_CMP_SLE]       = ir_cmp_sle,
    [OP_CMP_SGT]       = ir_cmp_sgt,
    [OP_CMP_SGE]       = ir_cmp_sge,
    [OP_CMP_SLT32]     = ir_cmp_slt32,
    [OP_CMP_SLE32]     = ir_cmp_sle32,
    [OP_CMP_SGT32]     = ir_cmp_sgt32,
    [OP_CMP_SGE32]     = ir_cmp_sge32,
    [OP_PUSH_TMP]      = ir_push_tmp,
    [OP_POP_TMP]       = ir_pop_tmp,
    [OP_BR_EQ]         = ir_br_eq,
    [OP_BR_NE]         = ir_br_ne,
    [OP_BR_LT]         = ir_br_lt,
    [OP_BR_LE]         = ir_br_le,
    [OP_BR_GT]         = ir_br_gt,
    [OP_BR_GE]         = ir_br_ge,
    [OP_BR_SLT]        = ir_br_slt,
    [OP_BR_SLE]        = ir_br_sle,
    [OP_BR_SGT]        = ir_br_sgt,
    [OP_BR_SGE]        = ir_br_sge
};

/* =============================================================================
 * HIMEM/LOMEM Stack Helpers, Indirect Trampoline & print_u16 Runtime
 * ============================================================================= */

static void emit_sp_helpers(CxCEmitter *e, uint16_t *out_sub, uint16_t *out_add, uint16_t base_addr) {
    CxCTplArgs a = { .zp = { e->zp_sp } };
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- Downward Stack Helpers (sp_sub / sp_add) ---\nsp_sub:\n");
    if (out_sub) *out_sub = (uint16_t)(base_addr + e->sz);
    emit_tpl(e, TID_SP_SUB, &a);
    if (e->mode == EMIT_ASM) fprintf(e->fp, "sp_add:\n");
    if (out_add) *out_add = (uint16_t)(base_addr + e->sz);
    emit_tpl(e, TID_SP_ADD, &a);
}

static void emit_rts_tramp_helper(CxCEmitter *e, uint16_t *out_tramp, uint16_t base_addr) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- Indirect Call Trampoline (rts_tramp) ---\nrts_tramp:\n");
    if (out_tramp) *out_tramp = (uint16_t)(base_addr + e->sz);
    emit_tpl(e, TID_RTS_TRAMP, NULL);
}

static void emit_mul16_runtime(CxCEmitter *e) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- 16-bit Multiply (__mul16) ---\n__mul16:\n");
    emit_step(e, 0xA9, 0x00);
    emit_step(e, 0x85, ARG_T_LO(2));
    emit_step(e, 0x85, ARG_T_HI(2));
    emit_step(e, 0xA2, 0x10);
    emit_step(e, 0x46, ARG_T_HI(1));
    emit_step(e, 0x66, ARG_T_LO(1));
    emit_step(e, 0x90, 0x0D);
    emit_step(e, 0x18, 0x00);
    emit_step(e, 0xA5, ARG_T_LO(2));
    emit_step(e, 0x65, ARG_T_LO(0));
    emit_step(e, 0x85, ARG_T_LO(2));
    emit_step(e, 0xA5, ARG_T_HI(2));
    emit_step(e, 0x65, ARG_T_HI(0));
    emit_step(e, 0x85, ARG_T_HI(2));
    emit_step(e, 0x06, ARG_T_LO(0));
    emit_step(e, 0x26, ARG_T_HI(0));
    emit_step(e, 0xCA, 0x00);
    emit_step(e, 0xD0, 0xE6);
    emit_step(e, 0xA5, ARG_T_LO(2));
    emit_step(e, 0x85, ARG_T_LO(0));
    emit_step(e, 0xA5, ARG_T_HI(2));
    emit_step(e, 0x85, ARG_T_HI(0));
    emit_step(e, 0x60, 0x00);
}

static void emit_div32_runtime(CxCEmitter *e) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- 32-bit Unsigned Divide/Modulo (__udiv32) ---\n__udiv32:\n");
    emit_step(e, 0xA9, 0x00);
    for (int b = 0; b < 4; b++) emit_step(e, 0x85, t32_byte_arg(2, b));
    emit_step(e, 0xA2, 0x20);
    emit_step(e, 0x06, t32_byte_arg(0, 0));
    for (int b = 1; b < 4; b++) emit_step(e, 0x26, t32_byte_arg(0, b));
    for (int b = 0; b < 4; b++) emit_step(e, 0x26, t32_byte_arg(2, b));
    emit_step(e, 0x38, 0x00);
    emit_step(e, 0xA5, t32_byte_arg(2, 0)); emit_step(e, 0xE5, t32_byte_arg(1, 0)); emit_step(e, 0x85, 0x00);
    emit_step(e, 0xA5, t32_byte_arg(2, 1)); emit_step(e, 0xE5, t32_byte_arg(1, 1)); emit_step(e, 0x85, 0x01);
    emit_step(e, 0xA5, t32_byte_arg(2, 2)); emit_step(e, 0xE5, t32_byte_arg(1, 2)); emit_step(e, 0xA8, 0x00);
    emit_step(e, 0xA5, t32_byte_arg(2, 3)); emit_step(e, 0xE5, t32_byte_arg(1, 3));
    emit_step(e, 0x90, 0x0E);
    emit_step(e, 0x85, t32_byte_arg(2, 3));
    emit_step(e, 0x84, t32_byte_arg(2, 2));
    emit_step(e, 0xA5, 0x00); emit_step(e, 0x85, t32_byte_arg(2, 0));
    emit_step(e, 0xA5, 0x01); emit_step(e, 0x85, t32_byte_arg(2, 1));
    emit_step(e, 0xE6, t32_byte_arg(0, 0));
    emit_step(e, 0xCA, 0x00);
    emit_step(e, 0xD0, 0xC7);
    emit_step(e, 0x60, 0x00);
}

static void emit_mul32_runtime(CxCEmitter *e) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- 32-bit Multiply (__mul32) ---\n__mul32:\n");
    emit_step(e, 0xA9, 0x00);
    for (int b = 0; b < 4; b++) emit_step(e, 0x85, t32_byte_arg(2, b));
    emit_step(e, 0xA2, 0x20);
    emit_step(e, 0x46, t32_byte_arg(1, 3));
    for (int b = 2; b >= 0; b--) emit_step(e, 0x66, t32_byte_arg(1, b));
    emit_step(e, 0x90, 0x19);
    emit_step(e, 0x18, 0x00);
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(2, b));
        emit_step(e, 0x65, t32_byte_arg(0, b));
        emit_step(e, 0x85, t32_byte_arg(2, b));
    }
    emit_step(e, 0x06, t32_byte_arg(0, 0));
    for (int b = 1; b < 4; b++) emit_step(e, 0x26, t32_byte_arg(0, b));
    emit_step(e, 0xCA, 0x00);
    emit_step(e, 0xD0, 0xD2);
    for (int b = 0; b < 4; b++) {
        emit_step(e, 0xA5, t32_byte_arg(2, b));
        emit_step(e, 0x85, t32_byte_arg(0, b));
    }
    emit_step(e, 0x60, 0x00);
}

static void emit_div16_runtime(CxCEmitter *e) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- 16-bit Unsigned Divide/Modulo (__udiv16) ---\n__udiv16:\n");
    emit_step(e, 0xA9, 0x00);
    emit_step(e, 0x85, ARG_T_LO(2));
    emit_step(e, 0x85, ARG_T_HI(2));
    emit_step(e, 0xA2, 0x10);
    emit_step(e, 0x06, ARG_T_LO(0));
    emit_step(e, 0x26, ARG_T_HI(0));
    emit_step(e, 0x26, ARG_T_LO(2));
    emit_step(e, 0x26, ARG_T_HI(2));
    emit_step(e, 0x38, 0x00);
    emit_step(e, 0xA5, ARG_T_LO(2));
    emit_step(e, 0xE5, ARG_T_LO(1));
    emit_step(e, 0xA8, 0x00);
    emit_step(e, 0xA5, ARG_T_HI(2));
    emit_step(e, 0xE5, ARG_T_HI(1));
    emit_step(e, 0x90, 0x06);
    emit_step(e, 0x85, ARG_T_HI(2));
    emit_step(e, 0x84, ARG_T_LO(2));
    emit_step(e, 0xE6, ARG_T_LO(0));
    emit_step(e, 0xCA, 0x00);
    emit_step(e, 0xD0, 0xE3);
    emit_step(e, 0x60, 0x00);
}

static void emit_print_u16_runtime(CxCEmitter *e) {
    uint16_t cout = e->cout_addr ? e->cout_addr : 0xFDEDu;
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- Table-Driven Decimal Output (print_u16) ---\nprint_u16:\n");
    emit_step(e, 0xAD, ARG_DATA_BASE);
    emit_step(e, 0x8D, ARG_PTMP(0));
    emit_step(e, 0xAD, ARG_DATA_BASE1);
    emit_step(e, 0x8D, ARG_PTMP(1));
    emit_step(e, 0xA9, 0x00);
    emit_step(e, 0x8D, ARG_PTMP(3));
    emit_step(e, 0xAD, ARG_PTMP(0));
    emit_step(e, 0x0D, ARG_PTMP(1));
    emit_step(e, 0xD0, 0x06); /* BNE +6 (skip zero print + RTS) */
    emit_step(e, 0xA9, e->is_apple2 ? 0xB0u : 0x30u);
    emit_step(e, 0x20, cout);
    emit_step(e, 0x60, 0x00); /* RTS */

    for (int d = 0; d < 4; d++) {
        uint8_t lo = dec_lo[d];
        uint8_t hi = dec_hi[d];
        emit_step(e, 0xA9, 0x00);
        emit_step(e, 0x8D, ARG_PTMP(2));
        /* Subtraction loop (17B) + BCC +5 (2B) + INC (3B) + BRA -24 (2B) */
        emit_step(e, 0x38, 0x00);
        emit_step(e, 0xAD, ARG_PTMP(0));
        emit_step(e, 0xE9, lo);
        emit_step(e, 0x8D, ARG_PTMP(0));
        emit_step(e, 0xAD, ARG_PTMP(1));
        emit_step(e, 0xE9, hi);
        emit_step(e, 0x8D, ARG_PTMP(1));
        emit_step(e, 0x90, 0x05); /* BCC +5 */
        emit_step(e, 0xEE, ARG_PTMP(2));
        emit_step(e, (e && e->prog && e->prog->cpu_model == 1) ? 0xB0 : 0x80, 0xE8); /* BCS/BRA -24 */

        /* Restore remainder */
        emit_step(e, 0x18, 0x00);
        emit_step(e, 0xAD, ARG_PTMP(0));
        emit_step(e, 0x69, lo);
        emit_step(e, 0x8D, ARG_PTMP(0));
        emit_step(e, 0xAD, ARG_PTMP(1));
        emit_step(e, 0x69, hi);
        emit_step(e, 0x8D, ARG_PTMP(1));

        /* Print digit if non-zero or leading digit already printed */
        emit_step(e, 0xAD, ARG_PTMP(2));
        emit_step(e, 0x0D, ARG_PTMP(3));
        emit_step(e, 0xF0, e->is_apple2 ? 0x10u : 0x0Eu);
        emit_step(e, 0xA9, 0x01);
        emit_step(e, 0x8D, ARG_PTMP(3));
        emit_step(e, 0xAD, ARG_PTMP(2));
        emit_step(e, 0x18, 0x00);
        emit_step(e, 0x69, 0x30);
        if (e->is_apple2) emit_step(e, 0x09, 0x80);
        emit_step(e, 0x20, cout);
    }

    emit_step(e, 0xAD, ARG_PTMP(0));
    emit_step(e, 0x18, 0x00);
    emit_step(e, 0x69, 0x30);
    if (e->is_apple2) emit_step(e, 0x09, 0x80);
    emit_step(e, 0x20, cout);
    emit_step(e, 0x60, 0x00);
}

static void emit_main_startup(CxCEmitter *e, uint8_t lomem_hi, size_t *out_lomem_split_off) {
    if (e->mode == EMIT_ASM) fprintf(e->fp, "\n; --- _main Startup (LOMEM/HIMEM/SP ABI) ---\n_main:\n");
    if (e->is_apple2 && e->exit_mode == 1) {
        /* Save ZP ($00..$FF) to $0900 and zero $0800 */
        emit_step(e, 0xA2, 0x00);
        emit_step(e, 0xB5, 0x00);
        emit_step(e, 0x9D, 0x0900);
        emit_step(e, 0xE8, 0x00);
        emit_step(e, 0xD0, 0xF8);
        emit_step(e, 0xA9, 0x00);
        emit_step(e, 0x8D, 0x0800);
    }
    /* LOMEM = (prog_end + $FF) & $FF00 */
    if (e->mode == EMIT_ASM && e->prog && e->prog->is_reloc)
        fprintf(e->fp, "        .reloc_split\n");
    emit_step(e, 0xA9, 0x00);
    if (e->mode == EMIT_BIN && out_lomem_split_off && e->prog && e->prog->is_reloc) {
        *out_lomem_split_off = e->sz - 1;
    }
    emit_step(e, 0x85, e->zp_lomem);
    emit_step(e, 0xA9, lomem_hi);
    emit_step(e, 0x85, (uint8_t)(e->zp_lomem + 1));

    /* Initialize HIMEM to default_himem if zero */
    emit_step(e, 0xA5, e->zp_himem);
    emit_step(e, 0x05, (uint8_t)(e->zp_himem + 1));
    emit_step(e, 0xD0, 0x08);
    emit_step(e, 0xA9, ARG_IMM_LO(e->default_himem));
    emit_step(e, 0x85, e->zp_himem);
    emit_step(e, 0xA9, ARG_IMM_HI(e->default_himem));
    emit_step(e, 0x85, (uint8_t)(e->zp_himem + 1));

    /* SP = HIMEM */
    emit_step(e, 0xA5, e->zp_himem);
    emit_step(e, 0x85, e->zp_sp);
    emit_step(e, 0xA5, (uint8_t)(e->zp_himem + 1));
    emit_step(e, 0x85, (uint8_t)(e->zp_sp + 1));

    /* ROM/EXT: packet scalars live in RAM and have no image bytes;
       apply scalar initializers here (FRONT/END bake them into the image). */
    if (e->prog && (e->prog->is_rom || e->prog->data_mode == CXC_DATA_EXT)) {
        bool init_commented = false;
        for (int i = 0; i < e->prog->packet.field_count; i++) {
            const CxCPacketField *f = &e->prog->packet.fields[i];
            if (f->is_table || !f->has_init) continue;
            if (!init_commented) {
                if (e->mode == EMIT_ASM) fprintf(e->fp, "; --- Scalar initializers (ROM/EXT RAM packet) ---\n");
                init_commented = true;
            }
            uint16_t addr = (uint16_t)(e->pkt_base + f->offset);
            int nb = (f->elem_size == 1) ? 1 : (f->elem_size == 4) ? 4 : 2;
            uint32_t v = (uint32_t)f->init_value;
            for (int b = 0; b < nb; b++) {
                emit_step(e, 0xA9, (v >> (8 * b)) & 0xFFu);
                emit_step(e, 0x8D, (uint16_t)(addr + b));
            }
        }
    }

    /* JSR main */
    emit_step(e, 0x20, ARG_LABEL(e->prog ? (uint32_t)e->prog->entry_ip : 0u));

    if (e->is_apple2 && e->exit_mode == 1) {
        if (e->mode == EMIT_ASM) fprintf(e->fp, "_exit:\n");
        emit_step(e, 0x48, 0x00);
        emit_step(e, 0x8A, 0x00);
        emit_step(e, 0x48, 0x00);
        emit_step(e, 0xA9, 0x00);
        emit_step(e, 0x8D, 0x0800);
        emit_step(e, 0xA2, 0x00);
        emit_step(e, 0xBD, 0x0900);
        emit_step(e, 0x95, 0x00);
        emit_step(e, 0xE8, 0x00);
        emit_step(e, 0xD0, 0xF8);
        emit_step(e, 0x68, 0x00);
        emit_step(e, 0xAA, 0x00);
        emit_step(e, 0x68, 0x00);
    } else if (e->exit_mode == 2) {
        /* ProDOS quit: JMP $E000 (never returns; trailing RTS unreachable) */
        emit_step(e, 0x4C, e->quit_addr);
    }
    emit_step(e, 0x60, 0x00);
}

/* =============================================================================
 * O(1) Branch-Target Cache & 6502 Backend Multi-Instruction Fusions
 * ============================================================================= */

static const CxCProgram *s_bt_prog = NULL;
static int s_bt_len = -1;
static uint8_t s_bt_map[CXC_MAX_CODE_SIZE];

static void invalidate_branch_target_cache(void) {
    s_bt_prog = NULL;
    s_bt_len = -1;
}

static bool is_branch_target_6502(const CxCProgram *prog, int target_ip) {
    if (!prog || target_ip < 0 || target_ip >= prog->code_len) return false;
    if (s_bt_prog != prog || s_bt_len != prog->code_len) {
        memset(s_bt_map, 0, (size_t)prog->code_len);
        if (prog->entry_ip >= 0 && prog->entry_ip < prog->code_len)
            s_bt_map[prog->entry_ip] = 1;
        for (int s = 0; s < prog->symbols.count; s++) {
            if (prog->symbols.symbols[s].type == SYM_FUNC) {
                int f_ip = prog->symbols.symbols[s].func_entry_ip;
                if (f_ip >= 0 && f_ip < prog->code_len)
                    s_bt_map[f_ip] = 1;
            }
        }
        for (int i = 0; i < prog->code_len; i++) {
            const CxCInstr *in = &prog->code[i];
            if (in->opcode == OP_JMP || in->opcode == OP_JZ || in->opcode == OP_JNZ ||
                in->opcode == OP_JZ32 || in->opcode == OP_JNZ32 ||
                (in->opcode >= OP_BR_EQ && in->opcode <= OP_BR_SGE) ||
                in->opcode == OP_CALL_INTERNAL ||
                (in->opcode == OP_LOAD_IMM && in->r_src == 1)) {
                if ((int)in->imm_or_offset < prog->code_len)
                    s_bt_map[in->imm_or_offset] = 1;
            }
        }
        s_bt_prog = prog;
        s_bt_len = prog->code_len;
    }
    return s_bt_map[target_ip] != 0;
}

static bool is_ram_scalar_field(const CxCProgram *prog, uint16_t offset) {
    int delta = 0;
    int f_idx = find_field_index_by_offset(prog, offset, &delta);
    return (f_idx < 0 || !prog->packet.fields[f_idx].is_table);
}

static bool is_cmp_imm_jz_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 3 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1) ||
        is_branch_target_6502(prog, base_ip + 2) ||
        is_branch_target_6502(prog, base_ip + 3)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    const CxCInstr *i2 = &prog->code[base_ip + 2];
    const CxCInstr *i3 = &prog->code[base_ip + 3];
    if (i0->opcode != OP_LOAD_FIELD || (i0->r_src != 0 && i0->r_src != 1)) return false;
    if (!is_ram_scalar_field(prog, i0->imm_or_offset)) return false;
    if (i1->opcode != OP_LOAD_IMM || i1->r_src != 0) return false;
    if (i2->opcode != OP_CMP_EQ && i2->opcode != OP_CMP_NE) return false;
    if (i3->opcode != OP_JZ) return false;
    if (i2->r_dst != i0->r_dst || i2->r_src != i1->r_dst || i3->r_dst != i0->r_dst) return false;
    return true;
}

static bool is_var_incdec_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 3 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1) ||
        is_branch_target_6502(prog, base_ip + 2) ||
        is_branch_target_6502(prog, base_ip + 3)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    const CxCInstr *i2 = &prog->code[base_ip + 2];
    const CxCInstr *i3 = &prog->code[base_ip + 3];
    if (i0->opcode != OP_LOAD_FIELD || (i0->r_src != 0 && i0->r_src != 1)) return false;
    if (!is_ram_scalar_field(prog, i0->imm_or_offset)) return false;
    if (i1->opcode != OP_LOAD_IMM || i1->r_src != 0 || i1->imm_or_offset != 1) return false;
    if (i2->opcode != OP_ADD && i2->opcode != OP_SUB) return false;
    if (i3->opcode != OP_STORE_FIELD) return false;
    if (i0->imm_or_offset != i3->imm_or_offset || i0->r_src != i3->r_src) return false;
    if (i2->r_dst != i0->r_dst || i2->r_src != i1->r_dst || i3->r_dst != i0->r_dst) return false;
    return true;
}

static bool is_var_addsub_imm_store_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 3 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1) ||
        is_branch_target_6502(prog, base_ip + 2) ||
        is_branch_target_6502(prog, base_ip + 3)) return false;
    if (is_cmp_imm_jz_seq(prog, base_ip) || is_var_incdec_seq(prog, base_ip)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    const CxCInstr *i2 = &prog->code[base_ip + 2];
    const CxCInstr *i3 = &prog->code[base_ip + 3];
    if (i0->opcode != OP_LOAD_FIELD || (i0->r_src != 0 && i0->r_src != 1)) return false;
    if (!is_ram_scalar_field(prog, i0->imm_or_offset)) return false;
    if (i1->opcode != OP_LOAD_IMM || i1->r_src != 0) return false;
    if (i2->opcode != OP_ADD && i2->opcode != OP_SUB) return false;
    if (i3->opcode != OP_STORE_FIELD) return false;
    if (!is_ram_scalar_field(prog, i3->imm_or_offset)) return false;
    if (i2->r_dst != i0->r_dst || i2->r_src != i1->r_dst ||
        i2->r_dst == i2->r_src || i3->r_dst != i0->r_dst) return false;
    return true;
}

static bool is_absorbed_by_4instr(const CxCProgram *prog, int ip) {
    for (int d = 0; d <= 3; d++) {
        int b = ip - d;
        if (is_cmp_imm_jz_seq(prog, b) || is_var_incdec_seq(prog, b) ||
            is_var_addsub_imm_store_seq(prog, b))
            return true;
    }
    return false;
}

static bool is_u8_cmp_imm_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 2 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1) ||
        is_branch_target_6502(prog, base_ip + 2)) return false;
    if (is_absorbed_by_4instr(prog, base_ip) ||
        is_absorbed_by_4instr(prog, base_ip + 1) ||
        is_absorbed_by_4instr(prog, base_ip + 2)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    const CxCInstr *i2 = &prog->code[base_ip + 2];
    if (i0->opcode != OP_LOAD_FIELD || i0->r_src != 1) return false;
    if (!is_ram_scalar_field(prog, i0->imm_or_offset)) return false;
    if (i1->opcode != OP_LOAD_IMM || i1->r_src != 0 || i1->imm_or_offset >= 256) return false;
    if (i2->opcode < OP_CMP_EQ || i2->opcode > OP_CMP_GE) return false;
    if (i2->r_dst != i0->r_dst || i2->r_src != i1->r_dst || i2->r_dst == i2->r_src) return false;
    return true;
}

static bool is_absorbed_by_3or4instr(const CxCProgram *prog, int ip) {
    if (is_absorbed_by_4instr(prog, ip)) return true;
    for (int d = 0; d <= 2; d++) {
        if (is_u8_cmp_imm_seq(prog, ip - d)) return true;
    }
    return false;
}

static bool is_direct_store_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 1 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1)) return false;
    if (is_absorbed_by_3or4instr(prog, base_ip) ||
        is_absorbed_by_3or4instr(prog, base_ip + 1)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    if (i1->opcode != OP_STORE_FIELD) return false;
    if (!is_ram_scalar_field(prog, i1->imm_or_offset)) return false;
    if (i0->opcode == OP_LOAD_IMM) {
        if (prog->is_reloc && i0->r_src == 1) return false;
        return (i0->r_dst == i1->r_dst);
    }
    if (i0->opcode == OP_LOAD_STR) {
        if (prog->is_reloc) return false;
        return (i0->r_dst == i1->r_dst);
    }
    if (i0->opcode == OP_LOAD_FIELD && (i0->r_src == 0 || i0->r_src == 1) &&
        is_ram_scalar_field(prog, i0->imm_or_offset)) {
        return (i0->r_dst == i1->r_dst);
    }
    return false;
}

static bool is_imm_op_seq(const CxCProgram *prog, int base_ip) {
    if (!prog || base_ip < 0 || base_ip + 1 >= prog->code_len) return false;
    if (is_branch_target_6502(prog, base_ip + 1)) return false;
    if (is_absorbed_by_3or4instr(prog, base_ip) ||
        is_absorbed_by_3or4instr(prog, base_ip + 1)) return false;
    if (is_direct_store_seq(prog, base_ip)) return false;
    const CxCInstr *i0 = &prog->code[base_ip];
    const CxCInstr *i1 = &prog->code[base_ip + 1];
    if (i0->opcode != OP_LOAD_IMM || i0->r_src != 0) return false;
    if (i1->r_src != i0->r_dst || i1->r_dst == i0->r_dst) return false;
    switch (i1->opcode) {
        case OP_ADD: case OP_SUB: case OP_AND: case OP_OR: case OP_XOR:
        case OP_SHL: case OP_SHR:
            return (i1->imm_or_offset != 1);
        case OP_CMP_EQ: case OP_CMP_NE: case OP_CMP_LT: case OP_CMP_LE:
        case OP_CMP_GT: case OP_CMP_GE:
            return true;
        default:
            return false;
    }
}

static void emit_ir_instruction(CxCEmitter *e, const CxCProgram *prog, int ip) {
    const CxCInstr *in = &prog->code[ip];

    if (ip == 0 || is_branch_target_6502(prog, ip)) {
        e->has_a_zp = false;
        e->has_a_imm = false;
        e->a_nz_valid = false;
        e->a_blocked = false;
    }

    /* 0. Fused 4-instruction LOAD_FIELD + LOAD_IMM + CMP_EQ/NE + JZ */
    if (is_cmp_imm_jz_seq(prog, ip) ||
        (ip >= 1 && is_cmp_imm_jz_seq(prog, ip - 1)) ||
        (ip >= 2 && is_cmp_imm_jz_seq(prog, ip - 2))) {
        return;
    }
    if (ip >= 3 && is_cmp_imm_jz_seq(prog, ip - 3)) {
        const CxCInstr *i0 = &prog->code[ip - 3];
        const CxCInstr *i1 = &prog->code[ip - 2];
        const CxCInstr *i2 = &prog->code[ip - 1];
        uint16_t off = i0->imm_or_offset;
        uint16_t imm = i1->imm_or_offset;
        bool is_u8 = (i0->r_src == 1);
        bool is_eq = (i2->opcode == OP_CMP_EQ);

        emit_step(e, 0xA5, ARG_R_OFF(off));
        emit_step(e, 0xC9, ARG_IMM_LO(imm));
        if (is_u8) {
            emit_step(e, is_eq ? 0xF0 : 0xD0, 0x03);
            emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
        } else if (is_eq) {
            emit_step(e, 0xD0, 0x07);
            emit_step(e, 0xA5, ARG_R_OFF(off + 1));
            emit_step(e, 0xC9, ARG_IMM_HI(imm));
            emit_step(e, 0xF0, 0x03);
            emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
        } else {
            emit_step(e, 0xD0, 0x0A);
            emit_step(e, 0xA5, ARG_R_OFF(off + 1));
            emit_step(e, 0xC9, ARG_IMM_HI(imm));
            emit_step(e, 0xD0, 0x03);
            emit_step(e, 0x4C, ARG_LABEL(in->imm_or_offset));
        }
        return;
    }

    /* 1. Fused 4-instruction in-place var ++ / -- */
    if (is_var_incdec_seq(prog, ip) ||
        (ip >= 1 && is_var_incdec_seq(prog, ip - 1)) ||
        (ip >= 2 && is_var_incdec_seq(prog, ip - 2))) {
        return;
    }
    if (ip >= 3 && is_var_incdec_seq(prog, ip - 3)) {
        bool is_sub = (prog->code[ip - 1].opcode == OP_SUB);
        uint16_t off = in->imm_or_offset;
        if (in->r_src == 1) {
            emit_step(e, is_sub ? 0xC6 : 0xE6, ARG_R_OFF(off));
        } else if (!is_sub) {
            emit_step(e, 0xE6, ARG_R_OFF(off));
            emit_step(e, 0xD0, 0x03);
            emit_step(e, 0xE6, ARG_R_OFF(off + 1));
        } else {
            emit_step(e, 0xA5, ARG_R_OFF(off));
            emit_step(e, 0xD0, 0x03);
            emit_step(e, 0xC6, ARG_R_OFF(off + 1));
            emit_step(e, 0xC6, ARG_R_OFF(off));
        }
        return;
    }

    /* 1b. Fused 4-instruction direct var = src +/- imm */
    if (is_var_addsub_imm_store_seq(prog, ip) ||
        (ip >= 1 && is_var_addsub_imm_store_seq(prog, ip - 1)) ||
        (ip >= 2 && is_var_addsub_imm_store_seq(prog, ip - 2))) {
        return;
    }
    if (ip >= 3 && is_var_addsub_imm_store_seq(prog, ip - 3)) {
        const CxCInstr *i0 = &prog->code[ip - 3];
        const CxCInstr *i1 = &prog->code[ip - 2];
        const CxCInstr *i2 = &prog->code[ip - 1];
        uint16_t src_off = i0->imm_or_offset;
        uint16_t dst_off = in->imm_or_offset;
        uint16_t imm = i1->imm_or_offset;
        bool src_u8 = (i0->r_src == 1);
        bool dst_u8 = (in->r_src == 1);
        bool is_add = (i2->opcode == OP_ADD);

        emit_step(e, is_add ? 0x18 : 0x38, 0);
        emit_step(e, 0xA5, ARG_R_OFF(src_off));
        emit_step(e, is_add ? 0x69 : 0xE9, ARG_IMM_LO(imm));
        emit_step(e, 0x85, ARG_R_OFF(dst_off));
        if (!dst_u8) {
            if (src_u8) {
                emit_step(e, 0xA9, 0x00);
            } else {
                emit_step(e, 0xA5, ARG_R_OFF(src_off + 1));
            }
            emit_step(e, is_add ? 0x69 : 0xE9, ARG_IMM_HI(imm));
            emit_step(e, 0x85, ARG_R_OFF(dst_off + 1));
        }
        return;
    }

    /* 1c. Fused 3-instruction 8-bit field vs imm8 comparison */
    if (is_u8_cmp_imm_seq(prog, ip) ||
        (ip >= 1 && is_u8_cmp_imm_seq(prog, ip - 1))) {
        return;
    }
    if (ip >= 2 && is_u8_cmp_imm_seq(prog, ip - 2)) {
        const CxCInstr *i0 = &prog->code[ip - 2];
        const CxCInstr *i1 = &prog->code[ip - 1];
        uint16_t off = i0->imm_or_offset;
        uint16_t imm = i1->imm_or_offset;
        uint8_t dst = i0->r_dst;
        uint8_t branch_true = (prog->cpu_model == 1) ? 0xF0 : 0x80;
        uint8_t branch_false = (prog->cpu_model == 1) ? 0xD0 : 0x80;

        if (in->opcode == OP_CMP_GT || in->opcode == OP_CMP_LE) {
            emit_step(e, 0xA9, ARG_IMM_LO(imm));
            emit_step(e, 0xC5, ARG_R_OFF(off));
            emit_step(e, (in->opcode == OP_CMP_GT) ? 0x90 : 0xB0, 0x04);
            emit_step(e, 0xA9, 0x00);
            emit_step(e, branch_true, 0x02);
            emit_step(e, 0xA9, 0x01);
        } else if (in->opcode == OP_CMP_EQ) {
            emit_step(e, 0xA5, ARG_R_OFF(off));
            emit_step(e, 0xC9, ARG_IMM_LO(imm));
            emit_step(e, 0xD0, 0x04);
            emit_step(e, 0xA9, 0x01);
            emit_step(e, branch_false, 0x02);
            emit_step(e, 0xA9, 0x00);
        } else {
            uint8_t br = 0xD0;
            if (in->opcode == OP_CMP_LT) br = 0x90;
            else if (in->opcode == OP_CMP_GE) br = 0xB0;
            emit_step(e, 0xA5, ARG_R_OFF(off));
            emit_step(e, 0xC9, ARG_IMM_LO(imm));
            emit_step(e, br, 0x04);
            emit_step(e, 0xA9, 0x00);
            emit_step(e, branch_true, 0x02);
            emit_step(e, 0xA9, 0x01);
        }
        emit_step(e, 0x85, ARG_T_LO(dst));
        emit_zero_mem(e, ARG_T_HI(dst));
        return;
    }

    /* 2. Fused 2-instruction direct store */
    if (is_direct_store_seq(prog, ip)) {
        return;
    }
    if (ip >= 1 && is_direct_store_seq(prog, ip - 1)) {
        const CxCInstr *prev = &prog->code[ip - 1];
        uint16_t off = in->imm_or_offset;
        bool is_u8 = (in->r_src == 1);

        if (prev->opcode == OP_LOAD_IMM) {
            if (prev->r_src == 1) {
                emit_step(e, 0xA9, ARG_LABEL_LO(prev->imm_or_offset));
                emit_step(e, 0x85, ARG_R_OFF(off));
                if (!is_u8) {
                    emit_step(e, 0xA9, ARG_LABEL_HI(prev->imm_or_offset));
                    emit_step(e, 0x85, ARG_R_OFF(off + 1));
                }
                return;
            }
            uint8_t lo = (uint8_t)(prev->imm_or_offset & 0xFFu);
            uint8_t hi = (uint8_t)((prev->imm_or_offset >> 8) & 0xFFu);
            if (lo == 0) {
                emit_zero_mem(e, ARG_R_OFF(off));
            } else {
                emit_step(e, 0xA9, ARG_IMM_LO(prev->imm_or_offset));
                emit_step(e, 0x85, ARG_R_OFF(off));
            }
            if (!is_u8) {
                if (hi == 0) {
                    emit_zero_mem(e, ARG_R_OFF(off + 1));
                } else if (hi == lo) {
                    emit_step(e, 0x85, ARG_R_OFF(off + 1));
                } else {
                    emit_step(e, 0xA9, ARG_IMM_HI(prev->imm_or_offset));
                    emit_step(e, 0x85, ARG_R_OFF(off + 1));
                }
            }
            return;
        }

        if (prev->opcode == OP_LOAD_STR) {
            emit_step(e, 0xA9, ARG_STR_LO(prev->imm_or_offset));
            emit_step(e, 0x85, ARG_R_OFF(off));
            if (!is_u8) {
                emit_step(e, 0xA9, ARG_STR_HI(prev->imm_or_offset));
                emit_step(e, 0x85, ARG_R_OFF(off + 1));
            }
            return;
        }

        if (prev->opcode == OP_LOAD_FIELD) {
            emit_step(e, 0xA5, ARG_R_OFF(prev->imm_or_offset));
            emit_step(e, 0x85, ARG_R_OFF(off));
            if (!is_u8) {
                if (prev->r_src == 1) {
                    emit_zero_mem(e, ARG_R_OFF(off + 1));
                } else {
                    emit_step(e, 0xA5, ARG_R_OFF(prev->imm_or_offset + 1));
                    emit_step(e, 0x85, ARG_R_OFF(off + 1));
                }
            }
            return;
        }
    }

    /* 3. Fused 2-instruction immediate ALU / shift / compare */
    if (is_imm_op_seq(prog, ip)) {
        return;
    }
    if (ip >= 1 && is_imm_op_seq(prog, ip - 1)) {
        const CxCInstr *prev = &prog->code[ip - 1];
        uint16_t val = prev->imm_or_offset;
        uint8_t dst = in->r_dst;
        uint8_t branch_true = (prog->cpu_model == 1) ? 0xF0 : 0x80;
        uint8_t branch_false = (prog->cpu_model == 1) ? 0xD0 : 0x80;

        switch (in->opcode) {
            case OP_AND: {
                uint8_t lo = (uint8_t)(val & 0xFFu);
                uint8_t hi = (uint8_t)((val >> 8) & 0xFFu);
                if (lo == 0) {
                    emit_zero_mem(e, ARG_T_LO(dst));
                } else if (lo != 0xFF) {
                    emit_step(e, 0xA5, ARG_T_LO(dst));
                    emit_step(e, 0x29, ARG_IMM_LO(val));
                    emit_step(e, 0x85, ARG_T_LO(dst));
                }
                if (hi == 0) {
                    emit_zero_mem(e, ARG_T_HI(dst));
                } else if (hi != 0xFF) {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    emit_step(e, 0x29, ARG_IMM_HI(val));
                    emit_step(e, 0x85, ARG_T_HI(dst));
                }
                return;
            }
            case OP_OR:
                if ((val & 0xFFu) != 0) {
                    emit_step(e, 0xA5, ARG_T_LO(dst));
                    emit_step(e, 0x09, ARG_IMM_LO(val));
                    emit_step(e, 0x85, ARG_T_LO(dst));
                }
                if (((val >> 8) & 0xFFu) != 0) {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    emit_step(e, 0x09, ARG_IMM_HI(val));
                    emit_step(e, 0x85, ARG_T_HI(dst));
                }
                return;
            case OP_XOR:
                if ((val & 0xFFu) != 0) {
                    emit_step(e, 0xA5, ARG_T_LO(dst));
                    emit_step(e, 0x49, ARG_IMM_LO(val));
                    emit_step(e, 0x85, ARG_T_LO(dst));
                }
                if (((val >> 8) & 0xFFu) != 0) {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    emit_step(e, 0x49, ARG_IMM_HI(val));
                    emit_step(e, 0x85, ARG_T_HI(dst));
                }
                return;
            case OP_ADD:
                emit_step(e, 0x18, 0);
                emit_step(e, 0xA5, ARG_T_LO(dst));
                emit_step(e, 0x69, ARG_IMM_LO(val));
                emit_step(e, 0x85, ARG_T_LO(dst));
                if ((val >> 8) == 0) {
                    emit_step(e, 0x90, 0x02);
                    emit_step(e, 0xE6, ARG_T_HI(dst));
                } else {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    emit_step(e, 0x69, ARG_IMM_HI(val));
                    emit_step(e, 0x85, ARG_T_HI(dst));
                }
                return;
            case OP_SUB:
                emit_step(e, 0x38, 0);
                emit_step(e, 0xA5, ARG_T_LO(dst));
                emit_step(e, 0xE9, ARG_IMM_LO(val));
                emit_step(e, 0x85, ARG_T_LO(dst));
                if ((val >> 8) == 0) {
                    emit_step(e, 0xB0, 0x02);
                    emit_step(e, 0xC6, ARG_T_HI(dst));
                } else {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    emit_step(e, 0xE9, ARG_IMM_HI(val));
                    emit_step(e, 0x85, ARG_T_HI(dst));
                }
                return;
            case OP_SHR: {
                uint8_t n = (uint8_t)(val & 0x0Fu);
                if (n == 0) return;
                if (n >= 8) {
                    emit_step(e, 0xA5, ARG_T_HI(dst));
                    for (uint8_t k = 8; k < n; k++) emit_step(e, 0x4A, 0);
                    emit_step(e, 0x85, ARG_T_LO(dst));
                    emit_zero_mem(e, ARG_T_HI(dst));
                } else if (n <= 3) {
                    for (uint8_t k = 0; k < n; k++) {
                        emit_step(e, 0x46, ARG_T_HI(dst));
                        emit_step(e, 0x66, ARG_T_LO(dst));
                    }
                } else {
                    emit_step(e, 0xA2, n);
                    emit_step(e, 0x46, ARG_T_HI(dst));
                    emit_step(e, 0x66, ARG_T_LO(dst));
                    emit_step(e, 0xCA, 0);
                    emit_step(e, 0xD0, 0xF9);
                }
                return;
            }
            case OP_SHL: {
                uint8_t n = (uint8_t)(val & 0x0Fu);
                if (n == 0) return;
                if (n >= 8) {
                    emit_step(e, 0xA5, ARG_T_LO(dst));
                    for (uint8_t k = 8; k < n; k++) emit_step(e, 0x0A, 0);
                    emit_step(e, 0x85, ARG_T_HI(dst));
                    emit_zero_mem(e, ARG_T_LO(dst));
                } else if (n <= 3) {
                    for (uint8_t k = 0; k < n; k++) {
                        emit_step(e, 0x06, ARG_T_LO(dst));
                        emit_step(e, 0x26, ARG_T_HI(dst));
                    }
                } else {
                    emit_step(e, 0xA2, n);
                    emit_step(e, 0x06, ARG_T_LO(dst));
                    emit_step(e, 0x26, ARG_T_HI(dst));
                    emit_step(e, 0xCA, 0);
                    emit_step(e, 0xD0, 0xF9);
                }
                return;
            }
            case OP_CMP_EQ:
                emit_step(e, 0xA5, ARG_T_LO(dst));
                emit_step(e, 0xC9, ARG_IMM_LO(val));
                emit_step(e, 0xD0, 0x0A);
                emit_step(e, 0xA5, ARG_T_HI(dst));
                emit_step(e, 0xC9, ARG_IMM_HI(val));
                emit_step(e, 0xD0, 0x04);
                emit_step(e, 0xA9, 0x01);
                emit_step(e, branch_false, 0x02);
                emit_step(e, 0xA9, 0x00);
                emit_step(e, 0x85, ARG_T_LO(dst));
                emit_zero_mem(e, ARG_T_HI(dst));
                return;
            case OP_CMP_NE:
                emit_step(e, 0xA5, ARG_T_LO(dst));
                emit_step(e, 0xC9, ARG_IMM_LO(val));
                emit_step(e, 0xD0, 0x0A);
                emit_step(e, 0xA5, ARG_T_HI(dst));
                emit_step(e, 0xC9, ARG_IMM_HI(val));
                emit_step(e, 0xD0, 0x04);
                emit_step(e, 0xA9, 0x00);
                emit_step(e, branch_true, 0x02);
                emit_step(e, 0xA9, 0x01);
                emit_step(e, 0x85, ARG_T_LO(dst));
                emit_zero_mem(e, ARG_T_HI(dst));
                return;
            case OP_CMP_LT:
            case OP_CMP_GE:
                emit_step(e, 0x38, 0);
                emit_step(e, 0xA5, ARG_T_LO(dst));
                emit_step(e, 0xE9, ARG_IMM_LO(val));
                emit_step(e, 0xA5, ARG_T_HI(dst));
                emit_step(e, 0xE9, ARG_IMM_HI(val));
                emit_step(e, (in->opcode == OP_CMP_LT) ? 0x90 : 0xB0, 0x04);
                emit_step(e, 0xA9, 0x00);
                emit_step(e, branch_true, 0x02);
                emit_step(e, 0xA9, 0x01);
                emit_step(e, 0x85, ARG_T_LO(dst));
                emit_zero_mem(e, ARG_T_HI(dst));
                return;
            case OP_CMP_GT:
            case OP_CMP_LE:
                emit_step(e, 0x38, 0);
                emit_step(e, 0xA9, ARG_IMM_LO(val));
                emit_step(e, 0xE5, ARG_T_LO(dst));
                emit_step(e, 0xA9, ARG_IMM_HI(val));
                emit_step(e, 0xE5, ARG_T_HI(dst));
                emit_step(e, (in->opcode == OP_CMP_GT) ? 0x90 : 0xB0, 0x04);
                emit_step(e, 0xA9, 0x00);
                emit_step(e, branch_true, 0x02);
                emit_step(e, 0xA9, 0x01);
                emit_step(e, 0x85, ARG_T_LO(dst));
                emit_zero_mem(e, ARG_T_HI(dst));
                return;
            default:
                break;
        }
    }

    if (in->opcode < OP_COUNT && g_ir_handlers[in->opcode]) {
        g_ir_handlers[in->opcode](e, in);
    } else {
        emit_step(e, 0xEA, 0);
    }
}

static uint16_t resolve_table_word(const CxCProgram *prog, const uint16_t *label_addrs, int32_t raw_val) {
    uint32_t uv = (uint32_t)raw_val;
    if (uv & CXC_TBL_FUNC_TAG) {
        int ip = (int)(uv & 0xFFFFu);
        if (label_addrs && prog && ip >= 0 && ip < prog->code_len) {
            return label_addrs[ip];
        }
        return prog ? (prog->org ? prog->org : 0x0800u) : 0x0800u;
    }
    if (uv & CXC_TBL_STR_TAG) {
        uint32_t sidx = uv & 0xFFFFu;
        if (sidx < CXC_MAX_STRINGS) return s_str_offsets[sidx];
        return 0;
    }
    return (uint16_t)(uv & 0xFFFFu);
}

/* =============================================================================
 * Self-Relocating Binary Preamble Builder ($02..$0E ZP Helper + Delta Adjuster)
 * ============================================================================= */

static size_t build_reloc_preamble(uint8_t *dest, uint16_t base_org, uint16_t table_off, uint16_t payload_off) {
    size_t p = 0;
    /* 00 */ dest[p++] = 0x78; /* SEI */

    /* Install ZP helper at $02..$0E (13 bytes):
     *   $02: PLA; STA $10; PLA; STA $11; LDA $11; PHA; LDA $10; PHA; RTS
     */
    static const uint8_t zp_helper[] = {
        0x68,        /* PLA */
        0x85, 0x10,  /* STA $10 */
        0x68,        /* PLA */
        0x85, 0x11,  /* STA $11 */
        0xA5, 0x11,  /* LDA $11 */
        0x48,        /* PHA */
        0xA5, 0x10,  /* LDA $10 */
        0x48,        /* PHA */
        0x60         /* RTS */
    };
    for (size_t i = 0; i < sizeof(zp_helper); i++) {
        dest[p++] = 0xA9; dest[p++] = zp_helper[i];        /* LDA #imm */
        dest[p++] = 0x85; dest[p++] = (uint8_t)(0x02 + i); /* STA $02+i */
    }

    /* JSR $0002 */
    dest[p++] = 0x20; dest[p++] = 0x02; dest[p++] = 0x00;

    /* Subtract $37 (offset of last JSR byte) to get actual load address */
    dest[p++] = 0x38; /* SEC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0xE9; dest[p++] = 0x37; /* SBC #$37 */
    dest[p++] = 0x85; dest[p++] = 0x10; /* STA $10 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0xE9; dest[p++] = 0x00; /* SBC #0 */
    dest[p++] = 0x85; dest[p++] = 0x11; /* STA $11 */

    /* Compute delta ($12/$13) = actual_load_addr ($10/$11) - base_org */
    dest[p++] = 0x38; /* SEC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0xE9; dest[p++] = (uint8_t)(base_org & 0xFF); /* SBC #<base_org */
    dest[p++] = 0x85; dest[p++] = 0x12; /* STA $12 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0xE9; dest[p++] = (uint8_t)((base_org >> 8) & 0xFF); /* SBC #>base_org */
    dest[p++] = 0x85; dest[p++] = 0x13; /* STA $13 */

    /* If delta == 0, jump to run_code */
    dest[p++] = 0x05; dest[p++] = 0x12; /* ORA $12 */
    size_t beq_run1_idx = p;
    dest[p++] = 0xF0; dest[p++] = 0x00; /* BEQ run_code (placeholder) */

    /* Set table ptr $14/$15 = actual_load_addr ($10/$11) + table_off */
    dest[p++] = 0x18; /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0x69; dest[p++] = (uint8_t)(table_off & 0xFF); /* ADC #<table_off */
    dest[p++] = 0x85; dest[p++] = 0x14; /* STA $14 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0x69; dest[p++] = (uint8_t)((table_off >> 8) & 0xFF); /* ADC #>table_off */
    dest[p++] = 0x85; dest[p++] = 0x15; /* STA $15 */

    /* Read word_count into $16/$17 */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x16; /* STA $16 */
    dest[p++] = 0xC8;                   /* INY */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x17; /* STA $17 */
    /* Advance table ptr by 2 */
    dest[p++] = 0x18; /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x14; /* LDA $14 */
    dest[p++] = 0x69; dest[p++] = 0x02; /* ADC #2 */
    dest[p++] = 0x85; dest[p++] = 0x14; /* STA $14 */
    dest[p++] = 0x90; dest[p++] = 0x02; /* BCC +2 */
    dest[p++] = 0xE6; dest[p++] = 0x15; /* INC $15 */

    /* word_loop */
    size_t word_loop_start = p;
    dest[p++] = 0xA5; dest[p++] = 0x16; /* LDA $16 */
    dest[p++] = 0x05; dest[p++] = 0x17; /* ORA $17 */
    size_t beq_split_idx = p;
    dest[p++] = 0xF0; dest[p++] = 0x00; /* BEQ split_start (placeholder) */
    dest[p++] = 0xA5; dest[p++] = 0x16; /* LDA $16 */
    dest[p++] = 0xD0; dest[p++] = 0x02; /* BNE +2 */
    dest[p++] = 0xC6; dest[p++] = 0x17; /* DEC $17 */
    dest[p++] = 0xC6; dest[p++] = 0x16; /* DEC $16 */
    /* Read offset into $02/$03 */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x02; /* STA $02 */
    dest[p++] = 0xC8;                   /* INY */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x03; /* STA $03 */
    /* Advance table ptr by 2 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x14; /* LDA $14 */
    dest[p++] = 0x69; dest[p++] = 0x02; /* ADC #2 */
    dest[p++] = 0x85; dest[p++] = 0x14; /* STA $14 */
    dest[p++] = 0x90; dest[p++] = 0x02; /* BCC +2 */
    dest[p++] = 0xE6; dest[p++] = 0x15; /* INC $15 */
    /* Target ptr $04/$05 = $10/$11 + $02/$03 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0x65; dest[p++] = 0x02; /* ADC $02 */
    dest[p++] = 0x85; dest[p++] = 0x04; /* STA $04 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0x65; dest[p++] = 0x03; /* ADC $03 */
    dest[p++] = 0x85; dest[p++] = 0x05; /* STA $05 */
    /* Patch word at ($04/$05): add delta ($12/$13) */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x04; /* LDA ($04),Y */
    dest[p++] = 0x65; dest[p++] = 0x12; /* ADC $12 */
    dest[p++] = 0x91; dest[p++] = 0x04; /* STA ($04),Y */
    dest[p++] = 0xC8;                   /* INY */
    dest[p++] = 0xB1; dest[p++] = 0x04; /* LDA ($04),Y */
    dest[p++] = 0x65; dest[p++] = 0x13; /* ADC $13 */
    dest[p++] = 0x91; dest[p++] = 0x04; /* STA ($04),Y */
    /* Loop back to word_loop.  Use CLC+BCC (always taken) instead of BRA
       ($80), which does not exist on the NMOS 6502. */
    dest[p++] = 0x18;                   /* CLC */
    intptr_t word_diff = (intptr_t)word_loop_start - (intptr_t)(p + 2);
    dest[p++] = 0x90; dest[p++] = (uint8_t)word_diff; /* BCC word_loop */

    /* Section 3: run_code */
    size_t run_code_start = p;
    dest[p++] = 0x58; /* CLI */
    dest[p++] = 0x18; /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0x69; dest[p++] = (uint8_t)(payload_off & 0xFF); /* ADC #<payload_off */
    dest[p++] = 0x85; dest[p++] = 0x10; /* STA $10 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0x69; dest[p++] = (uint8_t)((payload_off >> 8) & 0xFF); /* ADC #>payload_off */
    dest[p++] = 0x85; dest[p++] = 0x11; /* STA $11 */
    dest[p++] = 0x6C; dest[p++] = 0x10; dest[p++] = 0x00; /* JMP ($0010) */

    /* Section 4: split_start */
    size_t split_start = p;
    /* Read split_count into $16/$17 */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x16; /* STA $16 */
    dest[p++] = 0xC8;                   /* INY */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x17; /* STA $17 */
    /* Advance table ptr by 2 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x14; /* LDA $14 */
    dest[p++] = 0x69; dest[p++] = 0x02; /* ADC #2 */
    dest[p++] = 0x85; dest[p++] = 0x14; /* STA $14 */
    dest[p++] = 0x90; dest[p++] = 0x02; /* BCC +2 */
    dest[p++] = 0xE6; dest[p++] = 0x15; /* INC $15 */

    /* split_loop */
    size_t split_loop_start = p;
    dest[p++] = 0xA5; dest[p++] = 0x16; /* LDA $16 */
    dest[p++] = 0x05; dest[p++] = 0x17; /* ORA $17 */
    intptr_t beq_run2_diff = (intptr_t)run_code_start - (intptr_t)(p + 2);
    dest[p++] = 0xF0; dest[p++] = (uint8_t)beq_run2_diff; /* BEQ run_code */
    dest[p++] = 0xA5; dest[p++] = 0x16; /* LDA $16 */
    dest[p++] = 0xD0; dest[p++] = 0x02; /* BNE +2 */
    dest[p++] = 0xC6; dest[p++] = 0x17; /* DEC $17 */
    dest[p++] = 0xC6; dest[p++] = 0x16; /* DEC $16 */
    /* Read split offset into $02/$03 */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x02; /* STA $02 */
    dest[p++] = 0xC8;                   /* INY */
    dest[p++] = 0xB1; dest[p++] = 0x14; /* LDA ($14),Y */
    dest[p++] = 0x85; dest[p++] = 0x03; /* STA $03 */
    /* Advance table ptr by 2 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x14; /* LDA $14 */
    dest[p++] = 0x69; dest[p++] = 0x02; /* ADC #2 */
    dest[p++] = 0x85; dest[p++] = 0x14; /* STA $14 */
    dest[p++] = 0x90; dest[p++] = 0x02; /* BCC +2 */
    dest[p++] = 0xE6; dest[p++] = 0x15; /* INC $15 */
    /* Target ptr lo $04/$05 = $10/$11 + $02/$03 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x10; /* LDA $10 */
    dest[p++] = 0x65; dest[p++] = 0x02; /* ADC $02 */
    dest[p++] = 0x85; dest[p++] = 0x04; /* STA $04 */
    dest[p++] = 0xA5; dest[p++] = 0x11; /* LDA $11 */
    dest[p++] = 0x65; dest[p++] = 0x03; /* ADC $03 */
    dest[p++] = 0x85; dest[p++] = 0x05; /* STA $05 */
    /* Target ptr hi $06/$07 = $04/$05 + 4 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x04; /* LDA $04 */
    dest[p++] = 0x69; dest[p++] = 0x04; /* ADC #4 */
    dest[p++] = 0x85; dest[p++] = 0x06; /* STA $06 */
    dest[p++] = 0xA5; dest[p++] = 0x05; /* LDA $05 */
    dest[p++] = 0x69; dest[p++] = 0x00; /* ADC #0 */
    dest[p++] = 0x85; dest[p++] = 0x07; /* STA $07 */
    /* Read 16-bit split value ($02/$03) = byte($04/$05) | (byte($06/$07) << 8) */
    dest[p++] = 0xA0; dest[p++] = 0x00; /* LDY #0 */
    dest[p++] = 0xB1; dest[p++] = 0x04; /* LDA ($04),Y */
    dest[p++] = 0x85; dest[p++] = 0x02; /* STA $02 */
    dest[p++] = 0xB1; dest[p++] = 0x06; /* LDA ($06),Y */
    dest[p++] = 0x85; dest[p++] = 0x03; /* STA $03 */
    /* Add delta ($12/$13) to $02/$03 */
    dest[p++] = 0x18;                   /* CLC */
    dest[p++] = 0xA5; dest[p++] = 0x02; /* LDA $02 */
    dest[p++] = 0x65; dest[p++] = 0x12; /* ADC $12 */
    dest[p++] = 0x85; dest[p++] = 0x02; /* STA $02 */
    dest[p++] = 0xA5; dest[p++] = 0x03; /* LDA $03 */
    dest[p++] = 0x65; dest[p++] = 0x13; /* ADC $13 */
    dest[p++] = 0x85; dest[p++] = 0x03; /* STA $03 */
    /* Write patched split bytes back */
    dest[p++] = 0xA5; dest[p++] = 0x02; /* LDA $02 */
    dest[p++] = 0x91; dest[p++] = 0x04; /* STA ($04),Y */
    dest[p++] = 0xA5; dest[p++] = 0x03; /* LDA $03 */
    dest[p++] = 0x91; dest[p++] = 0x06; /* STA ($06),Y */
    /* Loop back to split_loop (CLC+BCC instead of 65C02-only BRA). */
    dest[p++] = 0x18;                   /* CLC */
    intptr_t split_diff = (intptr_t)split_loop_start - (intptr_t)(p + 2);
    dest[p++] = 0x90; dest[p++] = (uint8_t)split_diff; /* BCC split_loop */

    /* Backpatch placeholders */
    intptr_t beq_run1_diff = (intptr_t)run_code_start - (intptr_t)(beq_run1_idx + 2);
    dest[beq_run1_idx + 1] = (uint8_t)beq_run1_diff;

    intptr_t beq_split_diff = (intptr_t)split_start - (intptr_t)(beq_split_idx + 2);
    dest[beq_split_idx + 1] = (uint8_t)beq_split_diff;

    return p;
}

/* =============================================================================
 * Emission Functions
 * ============================================================================= */

typedef struct {
    uint16_t payload_off;
    uint16_t code_load_addr;
    uint16_t preamble_len;
    uint16_t data_base;
    uint16_t sp_tmp_addr;
    uint16_t print_tmp_addr;
    uint16_t pkt_base;
    uint16_t pkt_size;
    uint16_t data_hdr_sz;
    uint16_t str_base;
    uint16_t code_base;
    uint16_t sp_sub_addr;
    uint16_t sp_add_addr;
    uint16_t rts_tramp_addr;
    uint16_t main_addr;
    uint16_t print_u16_addr;
    uint16_t mul16_addr;
    uint16_t div16_addr;
    uint16_t mul32_addr;
    uint16_t div32_addr;
    uint32_t prog_end;
    uint8_t  lomem_hi;
    bool     use_sp;
    bool     use_print;
    bool     use_mul16;
    bool     use_div16;
    bool     use_mul32;
    bool     use_div32;
    bool     has_call_ind;
} Layout6502;

static uint16_t s_label_addrs[CXC_MAX_CODE_SIZE];
static uint16_t s_tbl_addrs[CXC_MAX_PACKET_FIELDS];
static uint16_t s_instr_lens[CXC_MAX_CODE_SIZE];

static void init_emitter_from_layout(CxCEmitter *e, const CxCProgram *prog, const Layout6502 *L, bool is_apple2) {
    e->prog           = prog;
    e->label_addrs    = s_label_addrs;
    e->str_offsets    = s_str_offsets;
    e->tbl_addrs      = s_tbl_addrs;
    e->code_load_addr = L->code_load_addr;
    e->str_base       = L->str_base;
    e->data_base      = L->data_base;
    e->pkt_base       = L->pkt_base;
    e->sp_tmp_addr    = L->sp_tmp_addr;
    e->print_tmp_addr = L->print_tmp_addr;
    e->sp_sub_addr    = L->sp_sub_addr;
    e->sp_add_addr    = L->sp_add_addr;
    e->rts_tramp_addr = L->rts_tramp_addr;
    e->print_u16_addr = L->print_u16_addr;
    e->mul16_addr     = L->mul16_addr;
    e->div16_addr     = L->div16_addr;
    e->mul32_addr     = L->mul32_addr;
    e->div32_addr     = L->div32_addr;
    e->is_apple2      = is_apple2;
    e->exit_mode      = prog->exit_mode ? prog->exit_mode : (is_apple2 ? 1 : 0); /* legacy apple2 => DOS zp-restore */
    e->a_blocked      = false;
    e->quit_addr      = prog->quit_addr ? prog->quit_addr : 0xE000u;
    e->zp_eval_base   = 0x02;
    e->zp_reg_base    = 0x02;
    e->zp_ptr         = 0x00;
    e->zp_lomem       = prog->zp_lomem ? prog->zp_lomem : 0x69;
    e->zp_sp          = prog->zp_sp ? prog->zp_sp : 0x6F;
    e->zp_himem       = prog->zp_himem ? prog->zp_himem : 0x73;
    e->default_himem  = prog->default_himem ? prog->default_himem : 0x9600u;
    e->cout_addr      = prog->cout_addr ? prog->cout_addr : 0xFDEDu;
}

static size_t str_encoded_len(const char *s, bool hb) {
    size_t len = strlen(s);
    if (hb) return len > 0 ? len : 1u;
    return len + 1u;
}

static size_t write_encoded_str(uint8_t *dst, const char *s, bool hb) {
    size_t len = strlen(s);
    if (hb) {
        if (len == 0) {
            dst[0] = 0x80u;
            return 1u;
        }
        memcpy(dst, s, len);
        dst[len - 1] |= 0x80u;
        return len;
    }
    memcpy(dst, s, len + 1u);
    return len + 1u;
}

static uint32_t recalc_code_buf_addrs(const CxCProgram *prog, uint16_t code_base) {
    uint32_t cur = code_base;
    int last_ip = -1;
    for (int i = 0; i < s_code_buf_len; i++) {
        AsmOutInstr *o = &s_code_buf[i];
        o->addr = (uint16_t)cur;
        if (o->ir_ip >= 0 && o->ir_ip < CXC_MAX_CODE_SIZE && o->ir_ip != last_ip) {
            for (int fill = last_ip + 1; fill <= o->ir_ip; fill++) {
                s_label_addrs[fill] = (uint16_t)cur;
            }
            last_ip = o->ir_ip;
        }
        if (o->tpl_id >= 0 && o->tpl_id < 64) {
            s_tpl_addrs[o->tpl_id] = (uint16_t)cur;
        }
        cur += o->bytes;
    }
    if (prog) {
        for (int fill = last_ip + 1; fill <= prog->code_len; fill++) {
            s_label_addrs[fill] = (uint16_t)cur;
        }
    }
    return cur - code_base;
}

static bool is_branch_op(uint8_t op) {
    return (op == 0x10 || op == 0x30 || op == 0x50 || op == 0x70 ||
            op == 0x90 || op == 0xB0 || op == 0xD0 || op == 0xF0 || op == 0x80);
}

/* Plain relative branches (arg tag 0) carry baked imm8 displacements that
   are NOT recomputed after compress_code_buf deletions.  Deleting bytes
   between such a branch and its target (or deleting its target) corrupts
   it.  Return true if deleting entries [del_idx, del_idx+del_count) would
   break any plain branch (excluding exclude_idx, whose branch is being
   rewritten to a LABEL arg by the caller). */
static bool deletion_crosses_plain_branch(int del_idx, int del_count, int exclude_idx) {
    uint32_t del_bytes = 0;
    for (int k = del_idx; k < del_idx + del_count && k < s_code_buf_len; k++)
        del_bytes += s_code_buf[k].bytes;
    int32_t d0 = (int32_t)s_code_buf[del_idx].addr;
    int32_t d1 = d0 + (int32_t)del_bytes;
    for (int j = 0; j < s_code_buf_len; j++) {
        if (j == exclude_idx || (j >= del_idx && j < del_idx + del_count)) continue;
        AsmOutInstr *o = &s_code_buf[j];
        if ((o->flags & AOF_RAW_ASM) || !is_branch_op(o->op)) continue;
        if ((o->arg & ARG_TAG_MASK) != 0) continue; /* LABEL args are recomputed */
        int32_t b = o->addr;
        int32_t t = b + 2 + (int32_t)(int8_t)(o->arg & 0xFFu);
        if (t > b && b < d0 && t >= d0) return true;  /* forward across/into deletion */
        if (t < b && b >= d1 && t < d1) return true;  /* backward across/into deletion */
    }
    return false;
}

static uint32_t compress_code_buf(const CxCProgram *prog, uint16_t code_base) {
    for (int pass = 0; pass < 16; pass++) {
        recalc_code_buf_addrs(prog, code_base);
        int changes = 0;

        /* Mark label-target addresses for dead-code / cross-boundary safety */
        for (int i = 0; i < s_code_buf_len; i++) {
            AsmOutInstr *o = &s_code_buf[i];
            if (o->ir_ip >= 0 && is_branch_target_6502(prog, o->ir_ip) &&
                (i == 0 || s_code_buf[i - 1].ir_ip != o->ir_ip)) {
                o->flags |= AOF_LABEL_HEAD;
            }
            if (o->tpl_id >= 0) o->flags |= AOF_LABEL_HEAD;
        }

        for (int i = 0; i < s_code_buf_len; i++) {
            AsmOutInstr *o = &s_code_buf[i];
            if (o->flags & AOF_RAW_ASM) continue;

            /* 1. Redundant NOP removal */
            if (o->op == 0xEA && !(o->flags & AOF_LABEL_HEAD) &&
                !deletion_crosses_plain_branch(i, 1, -1)) {
                for (int k = i; k + 1 < s_code_buf_len; k++) s_code_buf[k] = s_code_buf[k + 1];
                s_code_buf_len--;
                i--;
                changes++;
                continue;
            }

            /* Pattern 2 (B!cc +3/JMP -> Bcc rel8) moved to the final
               resolve_branch_encodings() pass. */

            /* 3. Fallthrough JMP / BRA removal (targets immediately following instruction) */
            if ((o->op == 0x4C || o->op == 0x80) && (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL && i + 1 < s_code_buf_len &&
                !deletion_crosses_plain_branch(i, 1, -1)) {
                uint32_t tgt = o->arg & 0xFFFFFu;
                if (s_label_addrs[tgt] == s_code_buf[i + 1].addr && !(o->flags & AOF_LABEL_HEAD)) {
                    for (int k = i; k + 1 < s_code_buf_len; k++) s_code_buf[k] = s_code_buf[k + 1];
                    s_code_buf_len--;
                    i--;
                    changes++;
                    continue;
                }
            }

            /* Pattern 4 (JMP -> BRA rel8 on 65C02) moved to the final
               resolve_branch_encodings() pass. */

            /* 5. Jump threading: JMP/Bcc -> L1 where L1 starts with JMP/BRA L2 */
            if ((o->op == 0x4C || is_branch_op(o->op)) && (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
                uint32_t tgt = o->arg & 0xFFFFFu;
                uint16_t taddr = s_label_addrs[tgt];
                for (int j = 0; j < s_code_buf_len; j++) {
                    if (s_code_buf[j].addr == taddr && !(s_code_buf[j].flags & AOF_RAW_ASM) &&
                        (s_code_buf[j].op == 0x4C || s_code_buf[j].op == 0x80) &&
                        (s_code_buf[j].arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
                        uint32_t tgt2 = s_code_buf[j].arg & 0xFFFFFu;
                        if (tgt2 != tgt) {
                            if (o->op == 0x4C) {
                                o->arg = s_code_buf[j].arg;
                                changes++;
                            } else {
                                int disp2 = (int)s_label_addrs[tgt2] - (int)(o->addr + 2);
                                if (disp2 >= -128 && disp2 <= 127) {
                                    o->arg = s_code_buf[j].arg;
                                    changes++;
                                }
                            }
                        }
                        break;
                    }
                }
            }

            /* 6. Unreachable instructions after unconditional JMP / BRA / RTS until next label head */
            bool is_cond_skip = (i > 0 && is_branch_op(s_code_buf[i - 1].op) && s_code_buf[i - 1].op != 0x80 &&
                                 (s_code_buf[i - 1].arg & ARG_TAG_MASK) == 0 && (s_code_buf[i - 1].arg & 0xFFu) == 3);
            bool is_uncond_end = (((o->op == 0x4C || o->op == 0x80) && (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) ||
                                  o->op == 0x60);
            if (is_uncond_end && !is_cond_skip &&
                i + 1 < s_code_buf_len && !(s_code_buf[i + 1].flags & AOF_LABEL_HEAD) &&
                !(s_code_buf[i + 1].flags & AOF_RAW_ASM) &&
                !deletion_crosses_plain_branch(i + 1, 1, -1)) {
                for (int k = i + 1; k + 1 < s_code_buf_len; k++) s_code_buf[k] = s_code_buf[k + 1];
                s_code_buf_len--;
                changes++;
                continue;
            }
        }
        if (changes == 0) break;
    }
    return recalc_code_buf_addrs(prog, code_base);
}

/* Final branch-encoding resolution (replaces compress patterns 2/4 and
   the old window Rules 3/4). Emission writes worst-case forms only:
   conditional = B!cc +3 / JMP abs16 (5 bytes), unconditional = JMP (3).
   This pass decides each shrink ONCE from pre-compaction addresses
   (conservative: compaction only shortens branch-to-target distances,
   so an in-range decision stays in range), compacts the buffer, then
   recomputes every plain rel8 displacement from surviving-address
   mapping -- a plain branch that targeted a deleted pair-JMP is
   retargeted to that JMP's label; one targeting a surviving entry
   maps to its new address. Any out-of-range result restores the
   pre-pass buffer (worst-case forms are always correct). */
static uint32_t resolve_branch_encodings(const CxCProgram *prog, uint16_t code_base) {
    bool is_65c02 = !(prog && prog->cpu_model == 1);
    uint32_t orig_len = recalc_code_buf_addrs(prog, code_base);
    int n = s_code_buf_len;
    if (n <= 0) return orig_len;

    AsmOutInstr *backup = (AsmOutInstr *)malloc((size_t)n * sizeof(AsmOutInstr));
    uint16_t *old_addr = (uint16_t *)malloc((size_t)n * sizeof(uint16_t));
    uint8_t *old_byt = (uint8_t *)malloc((size_t)n * sizeof(uint8_t));
    int *map_idx = (int *)malloc((size_t)n * sizeof(int));
    int *inv_old = (int *)malloc((size_t)n * sizeof(int));
    uint32_t *drop_label = (uint32_t *)malloc((size_t)n * sizeof(uint32_t));
    uint8_t *flip = (uint8_t *)calloc((size_t)n, sizeof(uint8_t));
    uint8_t *drop = (uint8_t *)calloc((size_t)n, sizeof(uint8_t));
    uint8_t *bra = (uint8_t *)calloc((size_t)n, sizeof(uint8_t));
    if (!backup || !old_addr || !old_byt || !map_idx || !inv_old || !drop_label || !flip || !drop || !bra) {
        free(backup); free(old_addr); free(old_byt); free(map_idx); free(inv_old);
        free(drop_label); free(flip); free(drop); free(bra);
        return orig_len; /* worst-case forms are correct as-is */
    }
    memcpy(backup, s_code_buf, (size_t)n * sizeof(AsmOutInstr));
    for (int i = 0; i < n; i++) { old_addr[i] = s_code_buf[i].addr; old_byt[i] = s_code_buf[i].bytes; }

    /* Decisions on pre-compaction addresses. */
    for (int i = 0; i < n; i++) {
        AsmOutInstr *o = &s_code_buf[i];
        if (o->flags & AOF_RAW_ASM) continue;
        if (is_branch_op(o->op) && o->op != 0x80 && o->bytes == 2 &&
            (o->arg & ARG_TAG_MASK) == 0 && (o->arg & 0xFFu) == 3 && i + 1 < n) {
            AsmOutInstr *nxt = &s_code_buf[i + 1];
            if (!(nxt->flags & AOF_RAW_ASM) && !(nxt->flags & AOF_LABEL_HEAD) &&
                nxt->op == 0x4C && (nxt->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
                uint32_t tgt = nxt->arg & 0xFFFFFu;
                int disp = (int)s_label_addrs[tgt] - (int)(o->addr + 2);
                if (disp >= -128 && disp <= 127) {
                    /* A plain branch landing on this JMP (e.g. the lo-byte
                       skip in emit_br_eq_ne) retargets to the label; refuse
                       the shrink if it cannot reach it. */
                    bool ok = true;
                    int32_t ja = nxt->addr, jb = ja + nxt->bytes;
                    for (int j = 0; j < n && ok; j++) {
                        AsmOutInstr *p = &s_code_buf[j];
                        if (j == i || (p->flags & AOF_RAW_ASM) || !is_branch_op(p->op)) continue;
                        if ((p->arg & ARG_TAG_MASK) != 0) continue;
                        int32_t t = (int32_t)p->addr + 2 + (int32_t)(int8_t)(p->arg & 0xFFu);
                        if (t >= ja && t < jb) {
                            int nd = (int)s_label_addrs[tgt] - (int)(p->addr + 2);
                            if (nd < -128 || nd > 127) ok = false;
                        }
                    }
                    if (ok) { flip[i] = 1; drop[i + 1] = 1; drop_label[i + 1] = tgt; }
                }
            }
        }
        if (is_65c02 && o->op == 0x4C && !drop[i] &&
            (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
            uint32_t tgt = o->arg & 0xFFFFFu;
            int disp = (int)s_label_addrs[tgt] - (int)(o->addr + 2);
            if (disp >= -128 && disp <= 127) bra[i] = 1;
        }
    }

    /* Compact in place (new index <= old index). */
    int newlen = 0;
    for (int i = 0; i < n; i++) {
        if (drop[i]) { map_idx[i] = -1; continue; }
        uint32_t nxt_arg = (flip[i] && i + 1 < n) ? s_code_buf[i + 1].arg : 0;
        map_idx[i] = newlen;
        inv_old[newlen] = i;
        if (newlen != i) s_code_buf[newlen] = s_code_buf[i];
        AsmOutInstr *o = &s_code_buf[newlen];
        if (flip[i]) { o->op = (uint8_t)(o->op ^ 0x20u); o->arg = nxt_arg; }
        if (bra[i]) { o->op = 0x80; o->bytes = 2; }
        newlen++;
    }
    s_code_buf_len = newlen;
    uint32_t new_len = recalc_code_buf_addrs(prog, code_base);
    int32_t end_old = (int32_t)old_addr[n - 1] + old_byt[n - 1];
    int32_t end_new = (int32_t)code_base + (int32_t)new_len;
    bool bad = false;

    /* Verify shrunk LABEL branches in range; recompute plain rel8. */
    for (int k = 0; k < newlen && !bad; k++) {
        AsmOutInstr *o = &s_code_buf[k];
        if (o->flags & AOF_RAW_ASM) continue;
        int oi = inv_old[k];
        if ((flip[oi] || bra[oi]) && (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
            uint32_t tgt = o->arg & 0xFFFFFu;
            int disp = (int)s_label_addrs[tgt] - (int)(o->addr + 2);
            if (disp < -128 || disp > 127) bad = true;
            continue;
        }
        if (!is_branch_op(o->op) || (o->arg & ARG_TAG_MASK) != 0) continue;
        int32_t old_tgt = (int32_t)old_addr[oi] + 2 + (int32_t)(int8_t)(o->arg & 0xFFu);
        int32_t new_tgt;
        if (old_tgt >= end_old) {
            new_tgt = end_new;
        } else {
            int lo = 0, hi = n - 1, e = 0;
            while (lo <= hi) {
                int mid = (lo + hi) / 2;
                if ((int32_t)old_addr[mid] <= old_tgt) { e = mid; lo = mid + 1; } else hi = mid - 1;
            }
            if (drop[e]) new_tgt = (int32_t)s_label_addrs[drop_label[e]];
            else new_tgt = (int32_t)s_code_buf[map_idx[e]].addr;
        }
        int nd = (int)(new_tgt - ((int32_t)o->addr + 2));
        if (nd < -128 || nd > 127) { bad = true; break; }
        o->arg = (uint32_t)(uint8_t)nd;
    }

    if (bad) {
        memcpy(s_code_buf, backup, (size_t)n * sizeof(AsmOutInstr));
        s_code_buf_len = n;
        new_len = recalc_code_buf_addrs(prog, code_base);
    }
    free(backup); free(old_addr); free(old_byt); free(map_idx); free(inv_old);
    free(drop_label); free(flip); free(drop); free(bra);
    return new_len;
}

static void compute_6502_layout(const CxCProgram *prog, uint16_t load_addr, bool is_apple2, Layout6502 *L) {
    invalidate_branch_target_cache();
    memset(L, 0, sizeof(*L));
    memset(s_label_addrs, 0, sizeof(s_label_addrs));
    memset(s_str_offsets, 0, sizeof(s_str_offsets));
    memset(s_tbl_addrs, 0, sizeof(s_tbl_addrs));
    memset(s_instr_lens, 0, sizeof(s_instr_lens));

    L->use_sp    = false;
    L->use_print = false;
    L->use_mul16 = false;
    L->use_div16 = false;
    L->use_mul32 = false;
    L->use_div32 = false;
    for (int ip = 0; ip < prog->code_len; ip++) {
        CxCOpcode op = prog->code[ip].opcode;
        if (op == OP_CALL_IND) L->has_call_ind = true;
        if ((op == OP_SP_SUB || op == OP_SP_ADD) && prog->code[ip].imm_or_offset != 0) L->use_sp = true;
        if (op == OP_MUL) L->use_mul16 = true;
        if (op == OP_DIV || op == OP_MOD) L->use_div16 = true;
        if (op == OP_MUL32) L->use_mul32 = true;
        if (op == OP_DIV32 || op == OP_MOD32) L->use_div32 = true;
        if (op == OP_CALL_CODEX && (prog->code[ip].imm_or_offset == 0x0017 || prog->code[ip].imm_or_offset == 0x0019)) {
            L->use_print = true;
        }
    }

    uint8_t data_mode = prog->data_mode;
    uint16_t data_addr = prog->data_addr;
    /* Measure the real preamble size instead of trusting the hardcoded
       CXC_RELOC_PREAMBLE_SIZE (306), which had drifted 16 bytes short of the
       322 bytes build_reloc_preamble() actually emits.  run_code jumps to
       load_addr+payload_off, so a short value lands inside the split loop. */
    if (prog->is_reloc) {
        static uint8_t preamble_measure_buf[1024];
        L->payload_off = (uint16_t)build_reloc_preamble(preamble_measure_buf, load_addr, 0, 0);
    } else {
        L->payload_off = 0;
    }
    L->code_load_addr = (uint16_t)(load_addr + L->payload_off);
    L->preamble_len = prog->is_routine ? ((prog->entry_ip > 0 || data_mode == CXC_DATA_FRONT) ? 3 : 0) : 3;

    L->pkt_size = prog->packet.total_size;
    if (L->pkt_size & 1) L->pkt_size++;
    L->data_hdr_sz = L->use_print ? 7u : 3u;

    uint32_t cur_addr = (uint32_t)L->code_load_addr + L->preamble_len;

    if (!prog->is_rom && data_mode == CXC_DATA_FRONT) {
        L->data_base      = (uint16_t)cur_addr;
        L->sp_tmp_addr    = (uint16_t)(L->data_base + 2);
        L->print_tmp_addr = (uint16_t)(L->data_base + 3);
        cur_addr += L->data_hdr_sz;
        L->pkt_base       = (uint16_t)cur_addr;
        for (int i = 0; i < prog->packet.field_count; i++) {
            if (prog->packet.fields[i].is_table) {
                s_tbl_addrs[i] = (uint16_t)(L->pkt_base + prog->packet.fields[i].offset);
            }
        }
        cur_addr += L->pkt_size;
        L->str_base = (uint16_t)cur_addr;
        for (int i = 0; i < prog->str_count; i++) {
            s_str_offsets[i] = (uint16_t)cur_addr;
            cur_addr += (uint32_t)str_encoded_len(prog->str_table[i], prog->string_hb);
        }
    }

    CxCEmitter elen;
    memset(&elen, 0, sizeof(elen));
    elen.mode = EMIT_LEN;
    init_emitter_from_layout(&elen, prog, L, is_apple2);

    if (L->use_sp) {
        size_t prev = elen.sz;
        L->sp_sub_addr = (uint16_t)cur_addr;
        emit_sp_helpers(&elen, NULL, NULL, (uint16_t)cur_addr);
        L->sp_add_addr = (uint16_t)(L->sp_sub_addr + 16u);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (L->has_call_ind) {
        size_t prev = elen.sz;
        L->rts_tramp_addr = (uint16_t)cur_addr;
        emit_rts_tramp_helper(&elen, NULL, (uint16_t)cur_addr);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (!prog->is_routine) {
        size_t prev = elen.sz;
        L->main_addr = (uint16_t)cur_addr;
        emit_main_startup(&elen, 0, NULL);
        cur_addr += (uint32_t)(elen.sz - prev);
    }

    if (data_mode == CXC_DATA_LEGACY && !prog->is_rom) {
        uint32_t aligned = ((uint32_t)L->code_load_addr + 0x0400u) & ~0x03FFu;
        if (aligned > cur_addr) cur_addr = aligned;
    }

    L->code_base = (uint16_t)cur_addr;
    memset(s_tpl_outlined, 0, sizeof(s_tpl_outlined));
    memset(s_tpl_addrs, 0, sizeof(s_tpl_addrs));
    s_code_buf_len = 0;

    /* Pass 1: Dry-run with sliding-window ASM optimizer + post-window tpl_hits[] */
    elen.code_load_addr = L->code_base;
    elen.sz = 0;
    elen.use_win = true;
    elen.dry_run = true;
    elen.emit_to_buf = false;
    elen.track_a = true;
    elen.has_a_zp = false;
    elen.has_a_imm = false;
    elen.a_nz_valid = false;
    elen.pending_tpl_id = -1;
    uint32_t pass1_cur = cur_addr;
    for (int ip = 0; ip < prog->code_len; ip++) {
        elen.ip = ip;
        if (is_branch_target_6502(prog, ip)) {
            win_flush(&elen);
            elen.has_a_zp = false;
            elen.has_a_imm = false;
            elen.a_nz_valid = false;
            elen.pending_label_head = true;
        }
        s_label_addrs[ip] = (uint16_t)(L->code_base + elen.sz + (size_t)elen.win_len * 2);
        emit_ir_instruction(&elen, prog, ip);
    }
    win_flush(&elen);
    elen.track_a = false;
    (void)pass1_cur;

    /* Step 3: Automatic template outlining profitability: (h - 1)L > 3h + 1 */
    for (int tid = 0; tid < TID_COUNT && tid < 64; tid++) {
        if (g_tpl_outline[tid] == TPL_OUTLINE_OK && elen.tpl_hits[tid] > 1 && elen.tpl_len[tid] > 0) {
            int h = (int)elen.tpl_hits[tid];
            int len = (int)elen.tpl_len[tid];
            if ((h - 1) * len > 3 * h + 1) {
                s_tpl_outlined[tid] = true;
            }
        }
    }
    /* Stack-frame 16-bit load/store outlining: (h - 1)*11 > 5*h + 10 => h >= 4 */
    for (int sid = TPL_STK_LOAD0; sid <= TPL_STK_STORE1; sid++) {
        int h = (int)elen.tpl_hits[sid];
        if (h > 2 && (h - 1) * 11 > 5 * h + 10) {
            s_tpl_outlined[sid] = true;
        }
    }

    /* Pass 2: Emit into s_code_buf with live sliding-window + outlining substitution */
    CxCEmitter ebuf;
    memset(&ebuf, 0, sizeof(ebuf));
    ebuf.mode = EMIT_LEN;
    init_emitter_from_layout(&ebuf, prog, L, is_apple2);
    ebuf.code_load_addr = L->code_base;
    ebuf.use_win = true;
    ebuf.dry_run = false;
    ebuf.emit_to_buf = true;
    ebuf.track_a = true;
    ebuf.pending_tpl_id = -1;
    for (int ip = 0; ip < prog->code_len; ip++) {
        ebuf.ip = ip;
        if (is_branch_target_6502(prog, ip)) {
            win_flush(&ebuf);
            ebuf.has_a_zp = false;
            ebuf.has_a_imm = false;
            ebuf.a_nz_valid = false;
            ebuf.pending_label_head = true;
        }
        s_label_addrs[ip] = (uint16_t)(L->code_base + ebuf.sz);
        emit_ir_instruction(&ebuf, prog, ip);
    }
    win_flush(&ebuf);
    ebuf.track_a = false;

    /* Emit outlined _tpl_NNN helpers + RTS at end of s_code_buf */
    ebuf.use_win = false;
    for (int tid = 0; tid < TID_COUNT && tid < 64; tid++) {
        if (!s_tpl_outlined[tid]) continue;
        s_tpl_addrs[tid] = (uint16_t)(L->code_base + ebuf.sz);
        ebuf.ip = -1;
        bool is_6502 = (prog->cpu_model == 1);
        const uint32_t *active_tpl = is_6502 ? tpl_6502 : tpl_65c02;
        uint16_t pos = is_6502 ? g_tpl_off_6502[tid] : g_tpl_off_65c02[tid];
        bool first_ins = true;
        for (;;) {
            uint32_t ins = active_tpl[pos++];
            uint8_t  op  = (uint8_t)(ins >> 24);
            if (op == TPL_OP_END) break;
            uint8_t  kind = (uint8_t)((ins >> 16) & 0xFFu);
            uint16_t sub  = (uint16_t)(ins & 0xFFFFu);
            uint32_t arg  = 0;
            switch (kind) {
                case TPL_ARG_TLO:   arg = ARG_T_LO(sub == 0 ? 0 : 1); break;
                case TPL_ARG_THI:   arg = ARG_T_HI(sub == 0 ? 0 : 1); break;
                case TPL_ARG_IMM8:  arg = (uint32_t)(sub & 0xFFu); break;
                case TPL_ARG_ZP:    arg = 0; break;
                case TPL_ARG_ZP1:   arg = 1; break;
                case TPL_ARG_ZP_SP: arg = ebuf.zp_sp; break;
                case TPL_ARG_SYS:   arg = ARG_TAG_SYS | (uint32_t)sub; break;
                case TPL_ARG_TLO_FIX: arg = ARG_T_LO(sub); break;
                case TPL_ARG_THI_FIX: arg = ARG_T_HI(sub); break;
                default: break;
            }
            if (op == TPL_OP_STZ) {
                if (is_6502) {
                    if (s_code_buf_len < MAX_ASM_OUT_BUF) {
                        AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
                        o->op = 0xA9; o->bytes = 2; o->arg = 0; o->ir_ip = -1;
                        o->tpl_id = first_ins ? (int16_t)tid : -1;
                        o->flags = first_ins ? AOF_LABEL_HEAD : 0;
                        o->addr = (uint16_t)(L->code_base + ebuf.sz);
                    }
                    ebuf.sz += 2;
                    first_ins = false;
                    op = 0x85;
                } else {
                    op = 0x64;
                }
            }
            uint32_t tag = arg & ARG_TAG_MASK;
            uint32_t val = arg & 0xFFFFFu;
            if (tag == ARG_TAG_R_OFF || tag == ARG_TAG_TBL ||
                (tag == ARG_TAG_SYS && (val == SYS_SP_TMP || val == SYS_DATA_BASE || val == SYS_DATA_BASE1))) {
                op = promote_zp_to_abs(op);
            }
            uint8_t b = g_65_opcodes[op].bytes ? g_65_opcodes[op].bytes : 1;
            if (s_code_buf_len < MAX_ASM_OUT_BUF) {
                AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
                o->op = op; o->bytes = b; o->arg = arg; o->ir_ip = -1;
                o->tpl_id = first_ins ? (int16_t)tid : -1;
                o->flags = first_ins ? AOF_LABEL_HEAD : 0;
                o->addr = (uint16_t)(L->code_base + ebuf.sz);
            }
            ebuf.sz += b;
            first_ins = false;
        }
        if (s_code_buf_len < MAX_ASM_OUT_BUF) {
            AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
            o->op = 0x60; o->bytes = 1; o->arg = 0; o->ir_ip = -1;
            o->tpl_id = -1; o->flags = 0;
            o->addr = (uint16_t)(L->code_base + ebuf.sz);
        }
        ebuf.sz += 1;
    }

    /* Emit outlined stack-frame load/store helpers (_tpl_048.._tpl_051) */
    for (int sid = TPL_STK_LOAD0; sid <= TPL_STK_STORE1; sid++) {
        if (!s_tpl_outlined[sid]) continue;
        s_tpl_addrs[sid] = (uint16_t)(L->code_base + ebuf.sz);
        bool is_store = (sid >= TPL_STK_STORE0);
        uint8_t reg = (sid == TPL_STK_LOAD1 || sid == TPL_STK_STORE1) ? 1 : 0;
        uint8_t seq_ops[6] = {
            is_store ? (uint8_t)0xA5 : (uint8_t)0xB1,
            is_store ? (uint8_t)0x91 : (uint8_t)0x85,
            0xC8, /* INY */
            is_store ? (uint8_t)0xA5 : (uint8_t)0xB1,
            is_store ? (uint8_t)0x91 : (uint8_t)0x85,
            0x60  /* RTS */
        };
        uint32_t seq_args[6] = {
            is_store ? ARG_T_LO(reg) : (uint32_t)ebuf.zp_sp,
            is_store ? (uint32_t)ebuf.zp_sp : ARG_T_LO(reg),
            0,
            is_store ? ARG_T_HI(reg) : (uint32_t)ebuf.zp_sp,
            is_store ? (uint32_t)ebuf.zp_sp : ARG_T_HI(reg),
            0
        };
        for (int k = 0; k < 6; k++) {
            uint8_t b = g_65_opcodes[seq_ops[k]].bytes ? g_65_opcodes[seq_ops[k]].bytes : 1;
            if (s_code_buf_len < MAX_ASM_OUT_BUF) {
                AsmOutInstr *o = &s_code_buf[s_code_buf_len++];
                o->op = seq_ops[k]; o->bytes = b; o->arg = seq_args[k]; o->ir_ip = -1;
                o->tpl_id = (k == 0) ? (int16_t)sid : -1;
                o->flags = (k == 0) ? AOF_LABEL_HEAD : 0;
                o->addr = (uint16_t)(L->code_base + ebuf.sz);
            }
            ebuf.sz += b;
        }
    }

    /* Step 5: Whole-output compression pass until fixpoint */
    uint32_t final_code_len = compress_code_buf(prog, L->code_base);
    /* Step 6: branch-encoding resolution (worst-case -> compact forms) */
    final_code_len = resolve_branch_encodings(prog, L->code_base);
    cur_addr += final_code_len;
    elen.sz = ebuf.sz;

    /* Runtime helpers below are measured with the plain (non-windowed)
       emitter, exactly as the final BIN emitter emits them.  Pass 1 left
       elen.use_win set, which buffers trailing instructions and undercounts
       elen.sz on flush boundaries, shifting mul16/div16/... addresses low. */
    win_flush(&elen);
    elen.use_win = false;

    if (L->use_print) {
        size_t prev = elen.sz;
        L->print_u16_addr = (uint16_t)cur_addr;
        emit_print_u16_runtime(&elen);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (L->use_mul16) {
        size_t prev = elen.sz;
        L->mul16_addr = (uint16_t)cur_addr;
        emit_mul16_runtime(&elen);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (L->use_div16) {
        size_t prev = elen.sz;
        L->div16_addr = (uint16_t)cur_addr;
        emit_div16_runtime(&elen);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (L->use_mul32) {
        size_t prev = elen.sz;
        L->mul32_addr = (uint16_t)cur_addr;
        emit_mul32_runtime(&elen);
        cur_addr += (uint32_t)(elen.sz - prev);
    }
    if (L->use_div32) {
        size_t prev = elen.sz;
        L->div32_addr = (uint16_t)cur_addr;
        emit_div32_runtime(&elen);
        cur_addr += (uint32_t)(elen.sz - prev);
    }

    if (prog->is_rom || data_mode != CXC_DATA_FRONT) {
        if (!prog->is_rom && data_mode == CXC_DATA_EXT) {
            uint16_t ext_cur = data_addr ? data_addr : 0x6000u;
            L->data_base      = ext_cur;
            L->sp_tmp_addr    = (uint16_t)(L->data_base + 2);
            L->print_tmp_addr = (uint16_t)(L->data_base + 3);
            L->pkt_base       = (uint16_t)(L->data_base + L->data_hdr_sz);
            uint16_t str_cur  = (uint16_t)(L->pkt_base + L->pkt_size);
            L->str_base = str_cur;
            for (int i = 0; i < prog->str_count; i++) {
                s_str_offsets[i] = str_cur;
                str_cur += (uint16_t)str_encoded_len(prog->str_table[i], prog->string_hb);
            }
            for (int i = 0; i < prog->packet.field_count; i++) {
                if (prog->packet.fields[i].is_table) {
                    s_tbl_addrs[i] = (uint16_t)(L->pkt_base + prog->packet.fields[i].offset);
                }
            }
        } else {
            L->str_base = (uint16_t)cur_addr;
            for (int i = 0; i < prog->str_count; i++) {
                s_str_offsets[i] = (uint16_t)cur_addr;
                cur_addr += (uint32_t)str_encoded_len(prog->str_table[i], prog->string_hb);
            }
            if (prog->is_rom) {
                for (int i = 0; i < prog->packet.field_count; i++) {
                    const CxCPacketField *f = &prog->packet.fields[i];
                    if (f->is_table && f->table_len > 0) {
                        s_tbl_addrs[i] = (uint16_t)cur_addr;
                        cur_addr += (uint32_t)(f->table_len * f->elem_size);
                    }
                }
                L->data_base      = data_addr ? data_addr : 0x0600u;
                L->sp_tmp_addr    = (uint16_t)(L->data_base + 2);
                L->print_tmp_addr = (uint16_t)(L->data_base + 3);
                L->pkt_base       = (uint16_t)(L->data_base + L->data_hdr_sz);
            } else {
                L->data_base      = (uint16_t)cur_addr;
                L->sp_tmp_addr    = (uint16_t)(L->data_base + 2);
                L->print_tmp_addr = (uint16_t)(L->data_base + 3);
                cur_addr += L->data_hdr_sz;
                L->pkt_base       = (uint16_t)cur_addr;
                for (int i = 0; i < prog->packet.field_count; i++) {
                    if (prog->packet.fields[i].is_table) {
                        s_tbl_addrs[i] = (uint16_t)(L->pkt_base + prog->packet.fields[i].offset);
                    }
                }
                cur_addr += L->pkt_size;
            }
        }
    }

    L->prog_end = cur_addr;
    L->lomem_hi = (uint8_t)(((cur_addr + 255u) >> 8) & 0xFFu);
}

/* Print a string literal body with the escape subset every target assembler
   accepts (\" \\ \n \r \t); other bytes go out raw. Without this a '\n' in a
   C string became a literal newline inside .asciiz, which no assembler parses. */
static void asm_print_escaped_str(FILE *fp, const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
            case '"':  fputs("\\\"", fp); break;
            case '\\': fputs("\\\\", fp); break;
            case '\n': fputs("\\n", fp); break;
            case '\r': fputs("\\r", fp); break;
            case '\t': fputs("\\t", fp); break;
            default:   fputc(*p, fp); break;
        }
    }
}

static int emit_6502_assembly(const CxCProgram *prog, const char *output_path, const char *target_inc) {
    bool to_stdout = (output_path && strcmp(output_path, "-") == 0);
    FILE *fp = to_stdout ? stdout : fopen(output_path, "w");
    if (!fp) return 0;

    if (!target_inc) {
        if (strstr(prog->module_name, "Apple") || strstr(prog->module_name, "Loader0800")) {
            target_inc = "targets/target_apple2.inc";
        }
    }
    bool is_apple2 = (target_inc != NULL && strstr(target_inc, "apple2") != NULL) || prog->exit_mode != 0;
    uint32_t rom_sz = prog->rom_size ? prog->rom_size : 12288u;
    uint16_t load_addr = prog->org ? prog->org : (prog->is_rom ? (uint16_t)(0x10000u - rom_sz) : (is_apple2 ? 0x0A00u : 0x0800u));

    Layout6502 L;
    compute_6502_layout(prog, load_addr, is_apple2, &L);

    fprintf(fp, "; =============================================================================\n");
    fprintf(fp, "; %s.s -- MOS 65C02 Assembly generated by CxC (Sexy) v%s\n", prog->module_name, CXC_VERSION);
    fprintf(fp, "; Target: MOS 65C02 (%s)\n", target_inc ? target_inc : "MOS 6502/65C02");
    if (prog->is_rom) {
        fprintf(fp, "; Profile: ROM Image (%u bytes, Vectors at $%04X..$FFFF)\n", rom_sz, (uint16_t)(load_addr + rom_sz - 6));
    } else if (prog->is_routine) {
        fprintf(fp, "; Profile: Callable Subroutine (RTS Exit, No Startup STP)\n");
    } else if (prog->is_reloc) {
        fprintf(fp, "; Profile: Self-Relocatable Executable Package\n");
    }
    fprintf(fp, "; =============================================================================\n\n");

    fprintf(fp, "        .setcpu \"%s\"\n", (prog && prog->cpu_model == 1) ? "6502" : "65C02");
    fprintf(fp, "        .org    $%04X\n\n", load_addr);

    FILE *inc_f = target_inc ? fopen(target_inc, "r") : NULL;
    if (inc_f) {
        char line_buf[256];
        while (fgets(line_buf, sizeof(line_buf), inc_f)) {
            fputs(line_buf, fp);
        }
        fclose(inc_f);
        fprintf(fp, "\n");
    } else {
        fprintf(fp, "; -----------------------------------------------------------------------------\n");
        fprintf(fp, "; Zero-Page ABI & Evaluation Scratchpad\n");
        fprintf(fp, "; -----------------------------------------------------------------------------\n");
        fprintf(fp, "zp_ptr     = $00\n");
        fprintf(fp, "zp_ptr_h   = $01\n");
        for (int r = 0; r < 8; r++) {
            fprintf(fp, "t%d         = $%02X\n", r, 0x02 + r * 2);
            fprintf(fp, "t%dh        = $%02X\n", r, 0x03 + r * 2);
        }
        fprintf(fp, "zp_lomem   = $%02X\n", prog->zp_lomem ? prog->zp_lomem : 0x69);
        fprintf(fp, "zp_sp      = $%02X\n", prog->zp_sp ? prog->zp_sp : 0x6F);
        fprintf(fp, "zp_himem   = $%02X\n\n", prog->zp_himem ? prog->zp_himem : 0x73);
    }

    if (prog->asm_equ_count > 0) {
        fprintf(fp, "; --- Machine Profile Equates ---\n");
        for (int i = 0; i < prog->asm_equ_count; i++) {
            fprintf(fp, "%-10s = $%04X\n", prog->asm_equs[i].name, prog->asm_equs[i].value);
        }
        fprintf(fp, "\n");
    }

    /* Profile output header block ([output/asm/header] in the machine
     * tINI): raw asm emitted after the equates (so it may reference them)
     * and directly before the compiled code. */
    if (g_asm_header) {
        size_t hl = strlen(g_asm_header);
        fprintf(fp, "; --- Profile Output Header (tINI [output/asm/header]) ---\n");
        fputs(g_asm_header, fp);
        if (hl == 0 || g_asm_header[hl - 1] != '\n') fputc('\n', fp);
        fputc('\n', fp);
    }

    fprintf(fp, "; -----------------------------------------------------------------------------\n");
    fprintf(fp, "; Program Entry Point & Header (2-Pass HIMEM/LOMEM Stack ABI)\n");
    fprintf(fp, "; -----------------------------------------------------------------------------\n");
    fprintf(fp, "        .export _start\n");
    fprintf(fp, "        .org    $%04X\n", load_addr);
    fprintf(fp, "_start:\n");
    if (prog->is_routine) {
        if (L.preamble_len == 3) {
            fprintf(fp, "        JMP     L_%04X\n\n", prog->entry_ip);
        }
    } else {
        fprintf(fp, "        JMP     _main\n\n");
    }

    if (!prog->is_rom && prog->data_mode == CXC_DATA_FRONT) {
        fprintf(fp, "; --- Inline <data> Section ---\n");
        fprintf(fp, "data_base:\n        .res    2       ; Return / scratch cell\n");
        fprintf(fp, "sp_tmp:\n        .res    1\n");
        if (L.use_print) {
            fprintf(fp, "print_tmp:\n        .res    4\n");
        }
        if (L.pkt_size > 0) {
            fprintf(fp, "pkt_base:\n");
            uint16_t pcur = 0;
            for (int i = 0; i < prog->packet.field_count; i++) {
                const CxCPacketField *f = &prog->packet.fields[i];
                if (f->is_table && f->table_len > 0 && f->offset >= pcur) {
                    if (f->offset > pcur) {
                        fprintf(fp, "        .res    %u\n", (unsigned)(f->offset - pcur));
                    }
                    fprintf(fp, "tbl_%s:\n", f->name);
                    for (int t = 0; t < f->table_len; t++) {
                        uint32_t uv = (uint32_t)f->table_data[t];
                        if (f->elem_size == 1) {
                            fprintf(fp, "        .byte   $%02X\n", (unsigned)(uv & 0xFFu));
                        } else if (uv & CXC_TBL_STR_TAG) {
                            fprintf(fp, "        .word   STR_%04X\n", (unsigned)(uv & 0xFFFFu));
                        } else if (uv & CXC_TBL_FUNC_TAG) {
                            fprintf(fp, "        .word   L_%04X\n", (unsigned)(uv & 0xFFFFu));
                        } else {
                            fprintf(fp, "        .word   $%04X\n", (unsigned)(uv & 0xFFFFu));
                        }
                    }
                    pcur = (uint16_t)(f->offset + (uint16_t)(f->table_len * f->elem_size));
                } else if (f->has_init && !f->is_table && f->offset >= pcur) {
                    if (f->offset > pcur) {
                        fprintf(fp, "        .res    %u\n", (unsigned)(f->offset - pcur));
                    }
                    if (f->elem_size == 1) {
                        fprintf(fp, "        .byte   $%02X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFu), f->name);
                    } else if (f->elem_size == 4) {
                        fprintf(fp, "        .word   $%04X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFFFu), f->name);
                        fprintf(fp, "        .word   $%04X\n", (unsigned)(((uint32_t)f->init_value >> 16) & 0xFFFFu));
                    } else {
                        fprintf(fp, "        .word   $%04X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFFFu), f->name);
                    }
                    pcur = (uint16_t)(f->offset + f->elem_size);
                }
            }
            if (pcur < L.pkt_size) {
                fprintf(fp, "        .res    %u\n", (unsigned)(L.pkt_size - pcur));
            }
        }
        if (prog->str_count > 0) {
            const char *dir = prog->string_hb ? ".asciihb" : ".asciiz";
            for (int i = 0; i < prog->str_count; i++) {
                fprintf(fp, "STR_%04X:\n        %s \"", i, dir);
                asm_print_escaped_str(fp, prog->str_table[i]);
                fprintf(fp, "\"\n");
            }
        }
        fprintf(fp, "\n");
    }

    CxCEmitter emit;
    memset(&emit, 0, sizeof(emit));
    emit.mode = EMIT_ASM;
    emit.fp   = fp;
    init_emitter_from_layout(&emit, prog, &L, is_apple2);

    /* Keep emit.asm_addr tracking the assembler's PC: re-sync at each stream
       entry from the layout addresses; emit_step advances it per printed instr. */
    if (L.use_sp) { emit.asm_addr = L.sp_sub_addr; emit.asm_addr_valid = true; emit_sp_helpers(&emit, NULL, NULL, 0); }
    if (L.has_call_ind) { emit.asm_addr = L.rts_tramp_addr; emit.asm_addr_valid = true; emit_rts_tramp_helper(&emit, NULL, 0); }
    if (!prog->is_routine) { emit.asm_addr = L.main_addr; emit.asm_addr_valid = true; emit_main_startup(&emit, L.lomem_hi, NULL); }

    int prev_ip = -1;
    for (int i = 0; i < s_code_buf_len; i++) {
        const AsmOutInstr *o = &s_code_buf[i];
        if (o->ir_ip >= 0 && o->ir_ip != prev_ip) {
            for (int ip = prev_ip + 1; ip <= o->ir_ip; ip++) {
                for (int s = 0; s < prog->symbols.count; s++) {
                    if (prog->symbols.symbols[s].type == SYM_FUNC &&
                        prog->symbols.symbols[s].offset == ip) {
                        fprintf(fp, "\n; --- Function: %s ---\n", prog->symbols.symbols[s].name);
                        fprintf(fp, "%s:\n", prog->symbols.symbols[s].name);
                    }
                }
                if (is_branch_target_6502(prog, ip)) {
                    fprintf(fp, "L_%04X:\n", ip);
                }
            }
            prev_ip = o->ir_ip;
        }
        if (o->tpl_id >= 0) {
            fprintf(fp, "\n_tpl_%03d:\n", o->tpl_id);
        }
        if (o->flags & AOF_RAW_ASM) {
            CxCInstr raw_in = {0};
            raw_in.opcode = OP_RAW_ASM;
            raw_in.imm_or_offset = (uint16_t)o->arg;
            ir_raw_asm(&emit, &raw_in);
            if (emit.asm_addr_valid) emit.asm_addr = (uint16_t)(emit.asm_addr + o->bytes);
        } else {
            if (!emit.asm_addr_valid) { emit.asm_addr = o->addr; emit.asm_addr_valid = true; }
            emit.ip = o->ir_ip;
            emit_step(&emit, o->op, o->arg);
        }
    }

    if (L.use_print) {
        emit.asm_addr = L.print_u16_addr; emit.asm_addr_valid = true;
        emit_print_u16_runtime(&emit);
    }
    if (L.use_mul16) {
        emit.asm_addr = L.mul16_addr; emit.asm_addr_valid = true;
        emit_mul16_runtime(&emit);
    }
    if (L.use_div16) {
        emit.asm_addr = L.div16_addr; emit.asm_addr_valid = true;
        emit_div16_runtime(&emit);
    }
    if (L.use_mul32) {
        emit.asm_addr = L.mul32_addr; emit.asm_addr_valid = true;
        emit_mul32_runtime(&emit);
    }
    if (L.use_div32) {
        emit.asm_addr = L.div32_addr; emit.asm_addr_valid = true;
        emit_div32_runtime(&emit);
    }

    if (prog->is_rom || prog->data_mode != CXC_DATA_FRONT) {
        if (prog->str_count > 0) {
            const char *dir = prog->string_hb ? ".asciihb" : ".asciiz";
            fprintf(fp, "\n; --- String Constants Table ---\n");
            for (int i = 0; i < prog->str_count; i++) {
                fprintf(fp, "STR_%04X:\n        %s \"", i, dir);
                asm_print_escaped_str(fp, prog->str_table[i]);
                fprintf(fp, "\"\n");
            }
        }
    }

    /* END mode packet image: contiguous hdr+pkt bytes at data_base, mirroring
       the BIN tail layout (strings precede it; tables/scalars overlaid). */
    if (!prog->is_rom && prog->data_mode != CXC_DATA_FRONT && prog->data_mode != CXC_DATA_EXT && prog->packet.field_count > 0) {
        fprintf(fp, "\n; --- Packet Data Image (END) ---\n");
        fprintf(fp, "        .res    %u       ; data header scratch\n", (unsigned)L.data_hdr_sz);
        uint16_t pcur = 0;
        for (int i = 0; i < prog->packet.field_count; i++) {
            const CxCPacketField *f = &prog->packet.fields[i];
            if (f->is_table && f->table_len > 0 && f->offset >= pcur) {
                if (f->offset > pcur) {
                    fprintf(fp, "        .res    %u\n", (unsigned)(f->offset - pcur));
                }
                fprintf(fp, "tbl_%s:\n", f->name);
                for (int t = 0; t < f->table_len; t++) {
                    uint32_t uv = (uint32_t)f->table_data[t];
                    if (f->elem_size == 1) {
                        fprintf(fp, "        .byte   $%02X\n", (unsigned)(uv & 0xFFu));
                    } else if (uv & CXC_TBL_STR_TAG) {
                        fprintf(fp, "        .word   STR_%04X\n", (unsigned)(uv & 0xFFFFu));
                    } else if (uv & CXC_TBL_FUNC_TAG) {
                        fprintf(fp, "        .word   L_%04X\n", (unsigned)(uv & 0xFFFFu));
                    } else {
                        fprintf(fp, "        .word   $%04X\n", (unsigned)(uv & 0xFFFFu));
                    }
                }
                pcur = (uint16_t)(f->offset + (uint16_t)(f->table_len * f->elem_size));
            } else if (f->has_init && !f->is_table && f->offset >= pcur) {
                if (f->offset > pcur) {
                    fprintf(fp, "        .res    %u\n", (unsigned)(f->offset - pcur));
                }
                if (f->elem_size == 1) {
                    fprintf(fp, "        .byte   $%02X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFu), f->name);
                } else if (f->elem_size == 4) {
                    fprintf(fp, "        .word   $%04X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFFFu), f->name);
                    fprintf(fp, "        .word   $%04X\n", (unsigned)(((uint32_t)f->init_value >> 16) & 0xFFFFu));
                } else {
                    fprintf(fp, "        .word   $%04X       ; %s init\n", (unsigned)((uint32_t)f->init_value & 0xFFFFu), f->name);
                }
                pcur = (uint16_t)(f->offset + f->elem_size);
            }
        }
        if (pcur < L.pkt_size) {
            fprintf(fp, "        .res    %u\n", (unsigned)(L.pkt_size - pcur));
        }
    }

    /* In FRONT (non-ROM) mode the tables are already emitted in the inline
       <data> section; printing them again here would duplicate packet data. */
    if (prog->is_rom && prog->packet.field_count > 0) {
        bool has_tables = false;
        for (int i = 0; i < prog->packet.field_count; i++) {
            if (prog->packet.fields[i].is_table) { has_tables = true; break; }
        }
        if (has_tables) {
            fprintf(fp, "\n; --- Initialized Data Tables ---\n");
            for (int i = 0; i < prog->packet.field_count; i++) {
                const CxCPacketField *f = &prog->packet.fields[i];
                if (f->is_table && f->table_len > 0) {
                    fprintf(fp, "TBL_%s:\n", f->name);
                    for (int t = 0; t < f->table_len; t++) {
                        if (f->elem_size == 1) {
                            fprintf(fp, "        .byte   $%02X\n", (uint8_t)f->table_data[t]);
                        } else {
                            uint16_t w = resolve_table_word(prog, s_label_addrs, f->table_data[t]);
                            fprintf(fp, "        .word   $%04X\n", w);
                        }
                    }
                }
            }
        }
    }

    if (prog->is_rom || prog->data_mode != CXC_DATA_FRONT) {
        fprintf(fp, "\n; --- RAM Heap (LOMEM/Data Base: $%04X) ---\n", L.data_base);
        fprintf(fp, "data_base = $%04X\n", L.data_base);
        fprintf(fp, "sp_tmp    = $%04X\n", L.sp_tmp_addr);
        if (L.use_print) fprintf(fp, "print_tmp = $%04X\n", L.print_tmp_addr);
        if (L.pkt_size > 0) fprintf(fp, "pkt_base  = $%04X\n", L.pkt_base);
    }

    if (prog->is_rom) {
        uint16_t vec_addr = (uint16_t)(load_addr + rom_sz - 6);
        fprintf(fp, "\n; -----------------------------------------------------------------------------\n");
        fprintf(fp, "; 6502 Hardware Vectors (ROM Size: %u bytes)\n", rom_sz);
        fprintf(fp, "; -----------------------------------------------------------------------------\n");
        /* Pad explicitly with $FF (the direct-bin ROM fill). A .org jump would
           leave assembler-specific fill (0x00 own sa / 0xEA cx65 NOPs); neither
           assembler honors a .res fill operand, so emit real $FF bytes. */
        if (vec_addr > L.prog_end) {
            uint32_t pad = (uint32_t)vec_addr - L.prog_end;
            while (pad > 0) {
                uint32_t chunk = pad > 16 ? 16 : pad;
                fprintf(fp, "        .byte   ");
                for (uint32_t k = 0; k < chunk; k++) fprintf(fp, "%s$FF", k ? "," : "");
                fprintf(fp, "\n");
                pad -= chunk;
            }
        }
        fprintf(fp, "        .word   _start          ; NMI   ($FFFA)\n");
        fprintf(fp, "        .word   _start          ; RESET ($FFFC)\n");
        fprintf(fp, "        .word   _start          ; IRQ   ($FFFE)\n");
    }

    /* Profile output footer block ([output/asm/footer]): raw asm after all
     * compiled code/data (e.g. .org $FFFA vector tables). Not emitted for
     * ROM images, which already carry hardware vectors above. */
    if (g_asm_footer && !prog->is_rom) {
        size_t fl = strlen(g_asm_footer);
        fprintf(fp, "; --- Profile Output Footer (tINI [output/asm/footer]) ---\n");
        fputs(g_asm_footer, fp);
        if (fl == 0 || g_asm_footer[fl - 1] != '\n') fputc('\n', fp);
    }

    close_output_file(fp, to_stdout);
    return 1;
}

static int emit_6502_container(const CxCProgram *prog, const char *output_path, uint16_t load_addr, int format_type, bool is_apple2) {
    if (!prog || !output_path) return 0;

    uint32_t rom_sz = prog->rom_size ? prog->rom_size : 12288u;
    if (prog->is_rom && prog->org == 0) {
        load_addr = (uint16_t)(0x10000u - rom_sz);
    }

    Layout6502 L;
    compute_6502_layout(prog, load_addr, is_apple2, &L);

    uint32_t need = L.prog_end - (uint32_t)load_addr;
    if (need > 65536u) {
        fprintf(stderr, "[cxc 6502 error] Binary image (%u bytes) exceeds 64KB buffer!\n", need);
        return 0;
    }
    if (!prog->is_rom && (uint32_t)load_addr + need > 0x10000u) {
        fprintf(stderr, "[cxc 6502 error] Binary footprint ($%04X..$%04X, %u bytes) exceeds 64KB address space!\n",
                load_addr, (uint16_t)(load_addr + need - 1), need);
        return 0;
    }

    static uint8_t bin[65536];
    size_t sz = 0;

    static uint16_t reloc_words[8192];
    size_t reloc_word_count = 0;
    static uint16_t reloc_splits[8192];
    size_t reloc_split_count = 0;

    if (prog->is_reloc) {
        sz = build_reloc_preamble(bin, load_addr, 0, L.payload_off);
    }

    uint16_t entry_addr = (prog->entry_ip >= 0 && prog->entry_ip < prog->code_len) ? s_label_addrs[prog->entry_ip] : L.code_base;
    uint16_t boot_target = prog->is_routine ? entry_addr : L.main_addr;

    if (L.preamble_len == 3) {
        bin[sz++] = 0x4C; /* JMP _main (or entry_addr for --routine) */
        if (prog->is_reloc) reloc_words[reloc_word_count++] = (uint16_t)sz;
        bin[sz++] = (uint8_t)(boot_target & 0xFF);
        bin[sz++] = (uint8_t)((boot_target >> 8) & 0xFF);
    }

    if (!prog->is_rom && prog->data_mode == CXC_DATA_FRONT) {
        /* Inline <data>: [data_base..+2/6] + zeroed pkt_base + overlaid tables + strings */
        memset(&bin[sz], 0, (size_t)L.data_hdr_sz + L.pkt_size);
        size_t pkt_off_in_bin = sz + L.data_hdr_sz;
        for (int i = 0; i < prog->packet.field_count; i++) {
            const CxCPacketField *f = &prog->packet.fields[i];
            if (f->is_table && f->table_len > 0) {
                size_t toff = pkt_off_in_bin + f->offset;
                for (int t = 0; t < f->table_len; t++) {
                    if (f->elem_size == 1) {
                        bin[toff++] = (uint8_t)(f->table_data[t] & 0xFF);
                    } else {
                        uint16_t wval = resolve_table_word(prog, s_label_addrs, f->table_data[t]);
                        if (prog->is_reloc && ((uint32_t)f->table_data[t] & (CXC_TBL_FUNC_TAG | CXC_TBL_STR_TAG))) {
                            reloc_words[reloc_word_count++] = (uint16_t)toff;
                        }
                        bin[toff++] = (uint8_t)(wval & 0xFF);
                        bin[toff++] = (uint8_t)((wval >> 8) & 0xFF);
                    }
                }
            } else if (f->has_init && !f->is_table) {
                size_t toff = pkt_off_in_bin + f->offset;
                if (f->elem_size == 1) {
                    bin[toff] = (uint8_t)(f->init_value & 0xFF);
                } else if (f->elem_size == 4) {
                    uint32_t uv = (uint32_t)f->init_value;
                    bin[toff]     = (uint8_t)(uv & 0xFF);
                    bin[toff + 1] = (uint8_t)((uv >> 8) & 0xFF);
                    bin[toff + 2] = (uint8_t)((uv >> 16) & 0xFF);
                    bin[toff + 3] = (uint8_t)((uv >> 24) & 0xFF);
                } else {
                    bin[toff]     = (uint8_t)(f->init_value & 0xFF);
                    bin[toff + 1] = (uint8_t)((f->init_value >> 8) & 0xFF);
                }
            }
        }
        sz += (size_t)L.data_hdr_sz + L.pkt_size;
        for (int i = 0; i < prog->str_count; i++) {
            const char *s = prog->str_table[i];
            size_t slen = str_encoded_len(s, prog->string_hb);
            if (sz + slen > sizeof(bin)) break;
            write_encoded_str(&bin[sz], s, prog->string_hb);
            sz += slen;
        }
    }

    CxCEmitter emit;
    memset(&emit, 0, sizeof(emit));
    emit.mode = EMIT_BIN;
    emit.bin  = bin;
    emit.sz   = sz;
    emit.cap  = sizeof(bin);
    emit.reloc_words       = reloc_words;
    emit.reloc_word_count  = &reloc_word_count;
    emit.reloc_splits      = reloc_splits;
    emit.reloc_split_count = &reloc_split_count;
    init_emitter_from_layout(&emit, prog, &L, is_apple2);

    if (L.use_sp) emit_sp_helpers(&emit, NULL, NULL, 0);
    if (L.has_call_ind) emit_rts_tramp_helper(&emit, NULL, 0);
    if (!prog->is_routine) {
        size_t lomem_split = 0;
        emit_main_startup(&emit, L.lomem_hi, &lomem_split);
        if (prog->is_reloc && lomem_split > 0) {
            reloc_splits[reloc_split_count++] = (uint16_t)lomem_split;
        }
    }

    if (prog->data_mode == CXC_DATA_LEGACY && !prog->is_rom) {
        while (emit.sz < (size_t)(L.code_base - load_addr)) {
            bin[emit.sz++] = 0x00;
        }
    }

    for (int i = 0; i < s_code_buf_len; i++) {
        const AsmOutInstr *o = &s_code_buf[i];
        if (o->flags & AOF_RAW_ASM) {
            CxCInstr raw_in = {0};
            raw_in.opcode = OP_RAW_ASM;
            raw_in.imm_or_offset = (uint16_t)o->arg;
            emit.ip = o->ir_ip;
            ir_raw_asm(&emit, &raw_in);
        } else if (g_65_opcodes[o->op].mode == M65_AM_REL && (o->arg & ARG_TAG_MASK) == ARG_TAG_LABEL) {
            uint32_t tgt = o->arg & 0xFFFFFu;
            int disp = (int)s_label_addrs[tgt] - (int)(o->addr + 2);
            emit_step(&emit, o->op, (uint32_t)(uint8_t)(disp & 0xFF));
        } else {
            emit.ip = o->ir_ip;
            emit_step(&emit, o->op, o->arg);
        }
    }

    if (L.use_print) {
        emit_print_u16_runtime(&emit);
    }
    if (L.use_mul16) {
        emit_mul16_runtime(&emit);
    }
    if (L.use_div16) {
        emit_div16_runtime(&emit);
    }
    if (L.use_mul32) {
        emit_mul32_runtime(&emit);
    }
    if (L.use_div32) {
        emit_div32_runtime(&emit);
    }
    sz = emit.sz;

    if (prog->is_rom || prog->data_mode != CXC_DATA_FRONT) {
        if (prog->is_rom || prog->data_mode != CXC_DATA_EXT) {
            for (int i = 0; i < prog->str_count; i++) {
                const char *s = prog->str_table[i];
                size_t slen = str_encoded_len(s, prog->string_hb);
                if (sz + slen > sizeof(bin)) { emit.overflow = 1; break; }
                write_encoded_str(&bin[sz], s, prog->string_hb);
                sz += slen;
            }
            if (prog->is_rom) {
                for (int i = 0; i < prog->packet.field_count; i++) {
                    const CxCPacketField *f = &prog->packet.fields[i];
                    if (f->is_table && f->table_len > 0) {
                        for (int t = 0; t < f->table_len; t++) {
                            if (f->elem_size == 1) {
                                if (sz >= sizeof(bin)) { emit.overflow = 1; break; }
                                bin[sz++] = (uint8_t)(f->table_data[t] & 0xFF);
                            } else {
                                if (sz + 1 >= sizeof(bin)) { emit.overflow = 1; break; }
                                uint16_t wval = resolve_table_word(prog, s_label_addrs, f->table_data[t]);
                                bin[sz++] = (uint8_t)(wval & 0xFF);
                                bin[sz++] = (uint8_t)((wval >> 8) & 0xFF);
                            }
                        }
                    }
                }
            } else {
                size_t tail_sz = (size_t)L.data_hdr_sz + L.pkt_size;
                if (sz + tail_sz > sizeof(bin)) {
                    emit.overflow = 1;
                } else {
                    memset(&bin[sz], 0, tail_sz);
                    size_t pkt_off = sz + L.data_hdr_sz;
                    for (int i = 0; i < prog->packet.field_count; i++) {
                        const CxCPacketField *f = &prog->packet.fields[i];
                        if (f->is_table && f->table_len > 0) {
                            size_t toff = pkt_off + f->offset;
                            for (int t = 0; t < f->table_len; t++) {
                                if (f->elem_size == 1) {
                                    bin[toff++] = (uint8_t)(f->table_data[t] & 0xFF);
                                } else {
                                    uint16_t wval = resolve_table_word(prog, s_label_addrs, f->table_data[t]);
                                    if (prog->is_reloc && ((uint32_t)f->table_data[t] & (CXC_TBL_FUNC_TAG | CXC_TBL_STR_TAG))) {
                                        reloc_words[reloc_word_count++] = (uint16_t)toff;
                                    }
                                    bin[toff++] = (uint8_t)(wval & 0xFF);
                                    bin[toff++] = (uint8_t)((wval >> 8) & 0xFF);
                                }
                            }
                        } else if (f->has_init && !f->is_table) {
                            size_t toff = pkt_off + f->offset;
                            if (f->elem_size == 1) {
                                bin[toff] = (uint8_t)(f->init_value & 0xFF);
                            } else if (f->elem_size == 4) {
                                uint32_t uv = (uint32_t)f->init_value;
                                bin[toff]     = (uint8_t)(uv & 0xFF);
                                bin[toff + 1] = (uint8_t)((uv >> 8) & 0xFF);
                                bin[toff + 2] = (uint8_t)((uv >> 16) & 0xFF);
                                bin[toff + 3] = (uint8_t)((uv >> 24) & 0xFF);
                            } else {
                                bin[toff]     = (uint8_t)(f->init_value & 0xFF);
                                bin[toff + 1] = (uint8_t)((f->init_value >> 8) & 0xFF);
                            }
                        }
                    }
                    sz += tail_sz;
                }
            }
        }
    }

    if (emit.overflow || sz > sizeof(bin)) {
        fprintf(stderr, "[cxc 6502 error] Pass-2 emission (%zu bytes) overran 64KB buffer!\n", sz);
        return 0;
    }

    /* Append Relocation Table if in relocatable mode */
    if (prog->is_reloc) {
        uint16_t table_off = (uint16_t)sz;
        bin[0x5A] = (uint8_t)(table_off & 0xFF);
        bin[0x60] = (uint8_t)((table_off >> 8) & 0xFF);

        bin[sz++] = (uint8_t)(reloc_word_count & 0xFF);
        bin[sz++] = (uint8_t)((reloc_word_count >> 8) & 0xFF);
        for (size_t i = 0; i < reloc_word_count; i++) {
            bin[sz++] = (uint8_t)(reloc_words[i] & 0xFF);
            bin[sz++] = (uint8_t)((reloc_words[i] >> 8) & 0xFF);
        }
        bin[sz++] = (uint8_t)(reloc_split_count & 0xFF);
        bin[sz++] = (uint8_t)((reloc_split_count >> 8) & 0xFF);
        for (size_t i = 0; i < reloc_split_count; i++) {
            bin[sz++] = (uint8_t)(reloc_splits[i] & 0xFF);
            bin[sz++] = (uint8_t)((reloc_splits[i] >> 8) & 0xFF);
        }
    }

    bool to_stdout = (output_path && strcmp(output_path, "-") == 0);
    FILE *fp;
    if (to_stdout) {
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        fp = stdout;
    } else {
        fp = fopen(output_path, "wb");
        if (!fp) return 0;
    }

    if (prog->is_rom) {
        if (sz > rom_sz) {
            fprintf(stderr, "[cxc 6502 error] Binary footprint (%zu bytes) exceeds ROM size (%u bytes)!\n", sz, rom_sz);
            close_output_file(fp, to_stdout);
            return 0;
        }
        static uint8_t rom_buf[65536];
        memset(rom_buf, 0xFF, rom_sz);
        memcpy(rom_buf, bin, sz);

        rom_buf[rom_sz - 6] = (uint8_t)(load_addr & 0xFF);
        rom_buf[rom_sz - 5] = (uint8_t)((load_addr >> 8) & 0xFF);
        rom_buf[rom_sz - 4] = (uint8_t)(load_addr & 0xFF);
        rom_buf[rom_sz - 3] = (uint8_t)((load_addr >> 8) & 0xFF);
        rom_buf[rom_sz - 2] = (uint8_t)(load_addr & 0xFF);
        rom_buf[rom_sz - 1] = (uint8_t)((load_addr >> 8) & 0xFF);

        if (fwrite(rom_buf, 1, rom_sz, fp) != rom_sz) {
            close_output_file(fp, to_stdout);
            return 0;
        }
    } else if (format_type == 2) {
        uint16_t ceil = prog->ceiling ? prog->ceiling : APPLE2_DOS33_LIMIT_ADDR;
        uint16_t hwarn = prog->default_himem ? prog->default_himem : APPLE2_DOS33_HIMEM_DEFAULT;
        if (load_addr + sz >= ceil) {
            fprintf(stderr, "[cxc 6502 error] Footprint ($%04X..$%04X) exceeds profile ceiling ($%04X)!\n",
                    load_addr, (uint16_t)(load_addr + sz), ceil);
        } else if (load_addr + sz >= hwarn) {
            fprintf(stderr, "[cxc 6502 warning] Footprint ($%04X..$%04X) exceeds profile HIMEM ($%04X).\n",
                    load_addr, (uint16_t)(load_addr + sz), hwarn);
        }
        uint8_t hdr[4];
        hdr[0] = (uint8_t)(load_addr & 0xFF);
        hdr[1] = (uint8_t)((load_addr >> 8) & 0xFF);
        hdr[2] = (uint8_t)(sz & 0xFF);
        hdr[3] = (uint8_t)((sz >> 8) & 0xFF);
        if (fwrite(hdr, 1, 4, fp) != 4 || fwrite(bin, 1, sz, fp) != sz) {
            close_output_file(fp, to_stdout);
            return 0;
        }
    } else {
        if (fwrite(bin, 1, sz, fp) != sz) {
            close_output_file(fp, to_stdout);
            return 0;
        }
    }

    close_output_file(fp, to_stdout);
    return 1;
}

int cxc_target_6502_emit(const CxCProgram *prog, const char *format, const char *out_path, bool is_apple2) {
    if (!prog || !format || !out_path) return 0;

    const char *target_inc = NULL;
    if (is_apple2 || strcasecmp(format, "dos33") == 0 || strcasecmp(format, "b") == 0 || strcasecmp(format, "apple2") == 0 || strcasecmp(format, "prodos") == 0) {
        is_apple2 = true;
        target_inc = "targets/target_apple2.inc";
    } else if (strcasecmp(format, "c64") == 0) {
        target_inc = "targets/target_c64.inc";
    }

    uint32_t rom_sz = prog->rom_size ? prog->rom_size : 12288u;
    uint16_t load_addr = prog->org ? prog->org : (prog->is_rom ? (uint16_t)(0x10000u - rom_sz) : (is_apple2 ? 0x0A00u : 0x0800u));

    if (strcasecmp(format, "asm") == 0 || strcasecmp(format, "s") == 0) {
        return emit_6502_assembly(prog, out_path, target_inc);
    }
    if (strcasecmp(format, "dos33") == 0 || strcasecmp(format, "b") == 0 || strcasecmp(format, "apple2") == 0) {
        return emit_6502_container(prog, out_path, load_addr, 2, true);
    }
    if (strcasecmp(format, "bin") == 0 || strcasecmp(format, "cx65") == 0 || strcasecmp(format, "prodos") == 0) {
        return emit_6502_container(prog, out_path, load_addr, 1, is_apple2);
    }
    return 0;
}

/* ========================================================================= */
/* Standalone 2-Pass 6502/65C02 Mini-Assembler (.s / .asm CLI mode)          */
/* ========================================================================= */

typedef enum {
    SA_INSN = 0,
    SA_DATA,
    SA_SPLIT   /* .reloc_split: record next instruction's operand byte
                  as a reloc split (no bytes emitted) */,
    SA_ORG      /* .org marker (absolute target in org_val); pass 2 pads
                   forward to it, so .opt deletions before a .org stay aligned */
} SAItemKind;

typedef struct {
    SAItemKind kind;
    int        op;
    uint8_t    mode;
    uint8_t    bytes;
    char       operand[96];
    bool       is_hi;
    bool       is_lo;
    uint8_t   *data;
    uint16_t   data_len;
    /* For .word expressions that must be resolved in Pass 2 */
    char     (*word_exprs)[96];
    int        word_count;
    uint16_t   org_val;      /* SA_ORG: absolute .org target */
} SAAsmItem;

static char *sa_strip_comment(char *line) {
    bool in_q = false;
    bool in_sq = false;
    for (char *p = line; *p; p++) {
        if (*p == '"' && !in_sq && (p == line || p[-1] != '\\')) in_q = !in_q;
        else if (*p == '\'' && !in_q && (p == line || p[-1] != '\\')) in_sq = !in_sq;
        else if (*p == ';' && !in_q && !in_sq) { *p = '\0'; break; }
    }
    char *s = line;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static bool sa_eval_atom(const char *tok,
                         char (*lbl_names)[64], const uint16_t *lbl_offs, int lbl_cnt,
                         char (*equ_names)[64], const uint16_t *equ_vals, int equ_cnt,
                         uint16_t base_addr, uint16_t *out_val, bool *out_reloc) {
    while (*tok && isspace((unsigned char)*tok)) tok++;
    if (!*tok) return false;
    if (tok[0] == '\'' && tok[1] && tok[2] == '\'') {
        *out_val = (uint8_t)tok[1];
        return true;
    }
    if (tok[0] == '$') {
        char *end = NULL;
        unsigned long v = strtoul(tok + 1, &end, 16);
        if (end != tok + 1) { *out_val = (uint16_t)v; return true; }
        return false;
    }
    if (tok[0] == '%') {
        unsigned long v = 0;
        const char *p = tok + 1;
        if (*p != '0' && *p != '1') return false;
        while (*p == '0' || *p == '1') { v = (v << 1) | (unsigned long)(*p - '0'); p++; }
        *out_val = (uint16_t)v;
        return true;
    }
    if (isdigit((unsigned char)tok[0])) {
        *out_val = (uint16_t)strtoul(tok, NULL, 0);
        return true;
    }
    for (int i = 0; i < equ_cnt; i++) {
        if (strcmp(equ_names[i], tok) == 0) {
            *out_val = equ_vals[i];
            return true;
        }
    }
    for (int i = 0; i < lbl_cnt; i++) {
        if (strcmp(lbl_names[i], tok) == 0) {
            *out_val = (uint16_t)(base_addr + lbl_offs[i]);
            if (out_reloc) *out_reloc = true;
            return true;
        }
    }
    return false;
}

static bool sa_eval_expr(const char *expr,
                         char (*lbl_names)[64], const uint16_t *lbl_offs, int lbl_cnt,
                         char (*equ_names)[64], const uint16_t *equ_vals, int equ_cnt,
                         uint16_t base_addr, uint16_t *out_val, bool *out_reloc) {
    if (out_reloc) *out_reloc = false;
    char buf[128];
    strncpy(buf, expr, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *s = buf;
    while (*s && isspace((unsigned char)*s)) s++;

    /* Support simple binary + or - outside quotes */
    char *op = NULL;
    char op_ch = 0;
    bool in_sq = false;
    for (char *p = s; *p; p++) {
        if (*p == '\'') in_sq = !in_sq;
        else if (!in_sq && (*p == '+' || *p == '-') && p > s) {
            op = p;
            op_ch = *p;
            break;
        }
    }
    if (op) {
        *op = '\0';
        char *lhs = s;
        size_t ln = strlen(lhs);
        while (ln > 0 && isspace((unsigned char)lhs[ln - 1])) lhs[--ln] = '\0';
        char *rhs = op + 1;
        while (*rhs && isspace((unsigned char)*rhs)) rhs++;
        uint16_t lv = 0, rv = 0;
        bool lr = false, rr = false;
        if (!sa_eval_atom(lhs, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, base_addr, &lv, &lr))
            return false;
        if (!sa_eval_atom(rhs, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, base_addr, &rv, &rr))
            return false;
        if (out_reloc) *out_reloc = (lr || rr);
        *out_val = (op_ch == '+') ? (uint16_t)(lv + rv) : (uint16_t)(lv - rv);
        return true;
    }
    return sa_eval_atom(s, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, base_addr, out_val, out_reloc);
}

static size_t sa_unescape_str(const char *src, size_t slen, uint8_t *dst) {
    size_t out = 0;
    for (size_t i = 0; i < slen; i++) {
        uint8_t ch = (uint8_t)src[i];
        if (ch == '\\' && i + 1 < slen) {
            i++;
            switch (src[i]) {
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case '0': ch = '\0'; break;
                case '\\': ch = '\\'; break;
                case '"': ch = '"'; break;
                case 'x': {
                    if (i + 2 < slen) {
                        char hx[3] = { src[i + 1], src[i + 2], '\0' };
                        ch = (uint8_t)strtoul(hx, NULL, 16);
                        i += 2;
                    }
                    break;
                }
                default: ch = (uint8_t)src[i]; break;
            }
        }
        if (dst) dst[out] = ch;
        out++;
    }
    return out;
}

/* Parse a .setcpu operand: "6502" -> *out_cpu=1, "65C02" -> *out_cpu=0.
 * Quotes are optional; anything else (incl. empty) is rejected. */
static bool sa_parse_setcpu(const char *s, uint8_t *out_cpu) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) { s++; n -= 2; }
    while (n > 0 && isspace((unsigned char)*s)) { s++; n--; }
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    char buf[16];
    if (n >= sizeof(buf)) return false;
    memcpy(buf, s, n);
    buf[n] = '\0';
    if (strcasecmp(buf, "6502") == 0) { *out_cpu = 1; return true; }
    if (strcasecmp(buf, "65c02") == 0) { *out_cpu = 0; return true; }
    return false;
}

/* True if this instruction form exists only on the 65C02. paren_ind marks
 * the (zp) indirect form (mode may already have been folded to ZP). */
static bool sa_is_65c02_only(const char *mnem, int mode, bool paren_ind) {
    static const char *const c02_mnem[] = {
        "BRA", "PHX", "PHY", "PLX", "PLY", "STZ", "TRB", "TSB", "WAI", "STP",
    };
    for (size_t i = 0; i < sizeof(c02_mnem) / sizeof(c02_mnem[0]); i++) {
        if (strcasecmp(mnem, c02_mnem[i]) == 0) return true;
    }
    if ((strncasecmp(mnem, "BBR", 3) == 0 || strncasecmp(mnem, "BBS", 3) == 0 ||
         strncasecmp(mnem, "RMB", 3) == 0 || strncasecmp(mnem, "SMB", 3) == 0) &&
        isdigit((unsigned char)mnem[3]) && mnem[4] == '\0') {
        return true;
    }
    if (paren_ind && strcasecmp(mnem, "JMP") != 0) return true;       /* (zp) indirect */
    if (mode == M65_AM_IND_X && strcasecmp(mnem, "JMP") == 0) return true; /* JMP (abs,X) */
    if (strcasecmp(mnem, "BIT") == 0 &&
        (mode == M65_AM_IMM || mode == M65_AM_ZP_X || mode == M65_AM_ABS_X)) return true;
    if ((strcasecmp(mnem, "INC") == 0 || strcasecmp(mnem, "DEC") == 0) &&
        mode == M65_AM_IMP) return true;                              /* INC/DEC A */
    return false;
}

/* ------------------------------------------------------------------ */
/* .opt item-list transforms (standalone assembler)                    */
/*                                                                     */
/* Level is a whole-file bitmask (last .opt wins, default 0=literal):  */
/*   1 = peephole: STA/LDA-family same-operand reload elimination,     */
/*       PHA/PLA pair cancellation (window-optimizer equivalents).     */
/*   2 = shrink: Bcc-over-JMP collapse, JMP-to-next-item deletion      */
/*       (compress_code_buf equivalents).                              */
/* Labels bind to item indices (lbl_item), never to the item being     */
/* deleted; data/.org/.reloc_split items break adjacency, so header/   */
/* footer data blocks are never transformed or crossed.                */
/* ------------------------------------------------------------------ */

static bool sa_item_labelled(const int *lbl_item, int lbl_cnt, int idx) {
    for (int j = 0; j < lbl_cnt; j++) if (lbl_item[j] == idx) return true;
    return false;
}

static int sa_label_index(const char (*names)[64], int cnt, const char *name) {
    for (int j = 0; j < cnt; j++) if (strcmp(names[j], name) == 0) return j;
    return -1;
}

static void sa_delete_item(SAAsmItem *items, int *pnitems, int idx, int *lbl_item, int lbl_cnt) {
    /* Only SA_INSN items are ever deleted (data==NULL), so no free needed. */
    memmove(&items[idx], &items[idx + 1], (size_t)(*pnitems - idx - 1) * sizeof(SAAsmItem));
    (*pnitems)--;
    for (int j = 0; j < lbl_cnt; j++) if (lbl_item[j] > idx) lbl_item[j]--;
}

static void sa_apply_opt(SAAsmItem *items, int *pnitems, const char (*lbl_names)[64],
                         int *lbl_item, int lbl_cnt, int level) {
    if (!level) return;
    bool changed = true;
    int guard = *pnitems + 2;
    while (changed && guard-- > 0) {
        changed = false;
        for (int i = 0; i + 1 < *pnitems && !changed; i++) {
            SAAsmItem *a = &items[i], *b = &items[i + 1];
            if (a->kind != SA_INSN || b->kind != SA_INSN) continue;
            if (a->op < 0 || a->op > 255 || b->op < 0 || b->op > 255) continue;
            const char *an = g_65_opcodes[a->op].name;
            const char *bn = g_65_opcodes[b->op].name;
            if (level & 1) {
                bool pair = (strcasecmp(an, "STA") == 0 && strcasecmp(bn, "LDA") == 0) ||
                            (strcasecmp(an, "STX") == 0 && strcasecmp(bn, "LDX") == 0) ||
                            (strcasecmp(an, "STY") == 0 && strcasecmp(bn, "LDY") == 0);
                if (pair && a->mode == b->mode && strcmp(a->operand, b->operand) == 0 &&
                    !sa_item_labelled(lbl_item, lbl_cnt, i + 1)) {
                    sa_delete_item(items, pnitems, i + 1, lbl_item, lbl_cnt);  /* redundant reload */
                    changed = true; break;
                }
                if (strcasecmp(an, "PHA") == 0 && strcasecmp(bn, "PLA") == 0 &&
                    !sa_item_labelled(lbl_item, lbl_cnt, i) && !sa_item_labelled(lbl_item, lbl_cnt, i + 1)) {
                    sa_delete_item(items, pnitems, i + 1, lbl_item, lbl_cnt);
                    sa_delete_item(items, pnitems, i, lbl_item, lbl_cnt);
                    changed = true; break;
                }
            }
            if (level & 2) {
                /* Bcc-over-JMP collapse: "Bcc Lnext; JMP L2" where Lnext is
                 * the item right after the JMP. Not-taken originally falls
                 * into the JMP, so the collapsed form branches on the
                 * INVERSE condition to L2 and falls through to Lnext. */
                static const struct { const char *pos, *neg; } inv[] = {
                    { "BPL", "BMI" }, { "BMI", "BPL" }, { "BVC", "BVS" },
                    { "BVS", "BVC" }, { "BCC", "BCS" }, { "BCS", "BCC" },
                    { "BNE", "BEQ" }, { "BEQ", "BNE" },
                };
                const char *invname = NULL;
                for (size_t k = 0; k < sizeof(inv) / sizeof(inv[0]); k++)
                    if (strcasecmp(an, inv[k].pos) == 0) { invname = inv[k].neg; break; }
                if (invname && a->mode == M65_AM_REL &&
                    strcasecmp(bn, "JMP") == 0 && b->mode == M65_AM_ABS &&
                    !sa_item_labelled(lbl_item, lbl_cnt, i + 1)) {
                    int li = sa_label_index(lbl_names, lbl_cnt, a->operand);
                    int iop = (li >= 0 && lbl_item[li] == i + 2) ? find_opcode_by_mnem_mode(invname, M65_AM_REL) : -1;
                    if (iop >= 0) {
                        a->op = iop;
                        strncpy(a->operand, b->operand, sizeof(a->operand) - 1);
                        a->operand[sizeof(a->operand) - 1] = '\0';
                        sa_delete_item(items, pnitems, i + 1, lbl_item, lbl_cnt);
                        changed = true; break;
                    }
                }
                if (strcasecmp(an, "JMP") == 0 && a->mode == M65_AM_ABS &&
                    !sa_item_labelled(lbl_item, lbl_cnt, i)) {
                    int li = sa_label_index(lbl_names, lbl_cnt, a->operand);
                    if (li >= 0 && lbl_item[li] == i + 1) {
                        sa_delete_item(items, pnitems, i, lbl_item, lbl_cnt);
                        changed = true; break;
                    }
                }
            }
        }
    }
}

int cxc_assemble_6502_source(const char *asm_src, uint16_t org, const char *format,
                             const char *out_path, uint8_t cpu_model, bool cpu_explicit,
                             bool string_hb, bool is_reloc) {
    if (!asm_src || !out_path) return 0;
    if (!format) format = "bin";

    enum { SA_MAX_ITEMS = 32768, SA_MAX_LBLS = 1024, SA_MAX_EQUS = 512 };
    SAAsmItem *items = (SAAsmItem *)calloc(SA_MAX_ITEMS, sizeof(SAAsmItem));
    char (*lbl_names)[64] = calloc(SA_MAX_LBLS, 64);
    uint16_t *lbl_offs = (uint16_t *)calloc(SA_MAX_LBLS, sizeof(uint16_t));
    int *lbl_item = (int *)calloc(SA_MAX_LBLS, sizeof(int));  /* label -> item index */
    char (*equ_names)[64] = calloc(SA_MAX_EQUS, 64);
    uint16_t *equ_vals = (uint16_t *)calloc(SA_MAX_EQUS, sizeof(uint16_t));
    uint8_t *bin = (uint8_t *)calloc(65536, 1);
    uint16_t *reloc_words = (uint16_t *)calloc(4096, sizeof(uint16_t));
    uint16_t *reloc_splits = (uint16_t *)calloc(4096, sizeof(uint16_t));
    if (!items || !lbl_names || !lbl_offs || !lbl_item || !equ_names || !equ_vals || !bin || !reloc_words || !reloc_splits) {
        free(items); free(lbl_names); free(lbl_offs); free(lbl_item); free(equ_names); free(equ_vals);
        free(bin); free(reloc_words); free(reloc_splits);
        return 0;
    }

    int nitems = 0, lbl_cnt = 0, equ_cnt = 0;
    uint16_t load_addr = org ? org : 0x0800u;
    uint16_t cur_off = 0;
    /* Effective ISA: .setcpu may change it unless --cpu locked it. */
    uint8_t eff_cpu = cpu_model ? 1 : 0;
    bool cpu_locked = cpu_explicit;
    int sa_opt = 0;             /* .opt bitmask: 1=peephole, 2=shrink (whole-file) */
    int line_no = 0;
    bool err = false;

    /* Pass 1: parse directives, equates, labels, instructions, and compute offsets */
    const char *src = asm_src;
    while (*src && !err) {
        const char *ls = src;
        while (*src && *src != '\n') src++;
        size_t llen = (size_t)(src - ls);
        if (*src == '\n') src++;
        line_no++;

        char raw[512];
        if (llen >= sizeof(raw)) llen = sizeof(raw) - 1;
        memcpy(raw, ls, llen);
        raw[llen] = '\0';
        char *s = sa_strip_comment(raw);
        if (!*s) continue;

        /* Check for SYM = EXPR equate before label colon check.
         * Separators inside a quoted string (e.g. ':' in .asciiz "a: b")
         * are not label/equate syntax. */
        char *eq_pos = strchr(s, '=');
        char *colon = strchr(s, ':');
        char *quote_pos = strchr(s, '"');
        if (quote_pos && eq_pos && eq_pos > quote_pos) eq_pos = NULL;
        if (quote_pos && colon && colon > quote_pos) colon = NULL;
        if (eq_pos && (!colon || eq_pos < colon)) {
            *eq_pos = '\0';
            char *lhs = s;
            size_t ln = strlen(lhs);
            while (ln > 0 && isspace((unsigned char)lhs[ln - 1])) lhs[--ln] = '\0';
            char *rhs = eq_pos + 1;
            while (*rhs && isspace((unsigned char)*rhs)) rhs++;
            uint16_t val = 0;
            if (!sa_eval_expr(rhs, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, load_addr, &val, NULL)) {
                fprintf(stderr, "[cxc asm error] line %d: unresolved equate '%s = %s'\n", line_no, lhs, rhs);
                err = true; break;
            }
            if (equ_cnt < SA_MAX_EQUS) {
                strncpy(equ_names[equ_cnt], lhs, 63);
                equ_names[equ_cnt][63] = '\0';
                equ_vals[equ_cnt] = val;
                equ_cnt++;
            }
            continue;
        }

        if (colon) {
            *colon = '\0';
            char *lbl = s;
            size_t ln = strlen(lbl);
            while (ln > 0 && isspace((unsigned char)lbl[ln - 1])) lbl[--ln] = '\0';
            if (lbl_cnt < SA_MAX_LBLS) {
                strncpy(lbl_names[lbl_cnt], lbl, 63);
                lbl_names[lbl_cnt][63] = '\0';
                lbl_offs[lbl_cnt] = cur_off;
                lbl_item[lbl_cnt] = nitems;
                lbl_cnt++;
            }
            s = colon + 1;
            while (*s && isspace((unsigned char)*s)) s++;
            if (!*s) continue;
        }

        char mnem[32] = "";
        int mi = 0;
        while (*s && !isspace((unsigned char)*s) && mi < 31) mnem[mi++] = *s++;
        mnem[mi] = '\0';
        while (*s && isspace((unsigned char)*s)) s++;

        if (mnem[0] == '.') {
            if (strcasecmp(mnem, ".reloc_split") == 0) {
                /* Marker emitted by the compiler's reloc ASM output for
                 * bytes (e.g. the LOMEM placeholder) whose value the
                 * reloc preamble patches at runtime but which are not
                 * label-derived. Records the NEXT instruction's operand
                 * byte (sz+1) in the split table; emits no bytes. */
                if (nitems < SA_MAX_ITEMS) {
                    SAAsmItem *it = &items[nitems++];
                    it->kind = SA_SPLIT;
                }
            } else if (strcasecmp(mnem, ".org") == 0) {
                uint16_t val = 0;
                if (!sa_eval_expr(s, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, load_addr, &val, NULL)) {
                    fprintf(stderr, "[cxc asm error] line %d: bad .org '%s'\n", line_no, s);
                    err = true; break;
                }
                if (cur_off == 0) {
                    load_addr = val;
                } else if (val > (uint16_t)(load_addr + cur_off)) {
                    uint16_t pad = (uint16_t)(val - (load_addr + cur_off));
                    if (nitems < SA_MAX_ITEMS) {
                        SAAsmItem *it = &items[nitems++];
                        it->kind = SA_ORG;
                        it->org_val = val;
                    }
                    cur_off += pad;
                }
            } else if (strcasecmp(mnem, ".equ") == 0) {
                char *cm = strchr(s, ',');
                char *lhs = s;
                char *rhs = NULL;
                if (cm) {
                    *cm = '\0';
                    rhs = cm + 1;
                } else {
                    rhs = s;
                    while (*rhs && !isspace((unsigned char)*rhs)) rhs++;
                    if (*rhs) { *rhs++ = '\0'; }
                }
                size_t ln = strlen(lhs);
                while (ln > 0 && isspace((unsigned char)lhs[ln - 1])) lhs[--ln] = '\0';
                while (*rhs && isspace((unsigned char)*rhs)) rhs++;
                uint16_t val = 0;
                if (!sa_eval_expr(rhs, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, load_addr, &val, NULL)) {
                    fprintf(stderr, "[cxc asm error] line %d: bad .equ '%s'\n", line_no, lhs);
                    err = true; break;
                }
                if (equ_cnt < SA_MAX_EQUS) {
                    strncpy(equ_names[equ_cnt], lhs, 63);
                    equ_names[equ_cnt][63] = '\0';
                    equ_vals[equ_cnt] = val;
                    equ_cnt++;
                }
            } else if (strcasecmp(mnem, ".setcpu") == 0) {
                uint8_t want = 0;
                if (!sa_parse_setcpu(s, &want)) {
                    fprintf(stderr, "[cxc asm error] line %d: bad .setcpu '%s' (expected \"6502\" or \"65C02\")\n", line_no, s);
                    err = true; break;
                }
                if (!cpu_locked) {
                    eff_cpu = want;
                    (void)cxc_cpu_apply(want ? "6502" : "65c02", g_cpu_doc);
                }
            } else if (strcasecmp(mnem, ".opt") == 0) {
                char *opt_end = NULL;
                long opt_v = strtol(s, &opt_end, 10);
                while (opt_end && *opt_end && isspace((unsigned char)*opt_end)) opt_end++;
                if (!opt_end || opt_end == s || *opt_end || opt_v < 0 || opt_v > 3) {
                    fprintf(stderr, "[cxc asm error] line %d: bad .opt '%s' (expected 0..3 bitmask: 1=peephole, 2=shrink)\n", line_no, s);
                    err = true; break;
                }
                sa_opt = (int)opt_v;   /* whole-file: applied after pass 1, last wins */
            } else if (strcasecmp(mnem, ".export") == 0 ||
                       strcasecmp(mnem, ".import") == 0 || strcasecmp(mnem, ".segment") == 0) {
                /* Accepted metadata directives */
            } else if (strcasecmp(mnem, ".res") == 0) {
                uint16_t cnt = 0;
                if (!sa_eval_expr(s, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, load_addr, &cnt, NULL)) {
                    fprintf(stderr, "[cxc asm error] line %d: bad .res '%s'\n", line_no, s);
                    err = true; break;
                }
                if (nitems < SA_MAX_ITEMS) {
                    SAAsmItem *it = &items[nitems++];
                    it->kind = SA_DATA;
                    it->data = (uint8_t *)calloc(cnt ? cnt : 1, 1);
                    it->data_len = cnt;
                }
                cur_off += cnt;
            } else if (strcasecmp(mnem, ".asciiz") == 0 || strcasecmp(mnem, ".asciihb") == 0 || strcasecmp(mnem, ".ascii") == 0) {
                bool is_z = (strcasecmp(mnem, ".asciiz") == 0);
                bool is_hb = (strcasecmp(mnem, ".asciihb") == 0) || (is_z && string_hb);
                if (*s != '"') {
                    fprintf(stderr, "[cxc asm error] line %d: expected quoted string for %s\n", line_no, mnem);
                    err = true; break;
                }
                s++;
                const char *endq = s;
                while (*endq && !(*endq == '"' && endq[-1] != '\\')) endq++;
                size_t rawlen = (size_t)(endq - s);
                size_t decoded = sa_unescape_str(s, rawlen, NULL);
                uint16_t total = (uint16_t)(decoded + (is_z && !is_hb ? 1 : 0));
                if (nitems < SA_MAX_ITEMS) {
                    SAAsmItem *it = &items[nitems++];
                    it->kind = SA_DATA;
                    it->data = (uint8_t *)calloc(total ? total : 1, 1);
                    sa_unescape_str(s, rawlen, it->data);
                    if (is_hb && decoded > 0) it->data[decoded - 1] |= 0x80u;
                    it->data_len = total;
                }
                cur_off += total;
            } else if (strcasecmp(mnem, ".byte") == 0) {
                uint8_t tmp[512];
                uint16_t tlen = 0;
                char *p = s;
                while (*p && tlen < sizeof(tmp)) {
                    while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
                    if (!*p) break;
                    if (*p == '"') {
                        p++;
                        const char *eq = p;
                        while (*eq && !(*eq == '"' && eq[-1] != '\\')) eq++;
                        size_t dlen = sa_unescape_str(p, (size_t)(eq - p), NULL);
                        if (tlen + dlen <= sizeof(tmp)) {
                            sa_unescape_str(p, (size_t)(eq - p), tmp + tlen);
                            tlen += (uint16_t)dlen;
                        }
                        p = (*eq == '"') ? (char *)(eq + 1) : (char *)eq;
                    } else {
                        char tok[64];
                        int ti = 0;
                        while (*p && *p != ',' && ti < 63) tok[ti++] = *p++;
                        tok[ti] = '\0';
                        uint16_t v = 0;
                        if (!sa_eval_expr(tok, lbl_names, lbl_offs, lbl_cnt, equ_names, equ_vals, equ_cnt, load_addr, &v, NULL)) {
                            fprintf(stderr, "[cxc asm error] line %d: bad .byte '%s'\n", line_no, tok);
                            err = true; break;
                        }
                        tmp[tlen++] = (uint8_t)(v & 0xFF);
                    }
                }
                if (!err && nitems < SA_MAX_ITEMS) {
                    SAAsmItem *it = &items[nitems++];
                    it->kind = SA_DATA;
                    it->data = (uint8_t *)malloc(tlen ? tlen : 1);
                    if (tlen) memcpy(it->data, tmp, tlen);
                    it->data_len = tlen;
                }
                cur_off += tlen;
            } else if (strcasecmp(mnem, ".word") == 0) {
                char exprs[64][96];
                int wc = 0;
                char *p = s;
                while (*p && wc < 64) {
                    while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
                    if (!*p) break;
                    int ti = 0;
                    while (*p && *p != ',' && ti < 95) exprs[wc][ti++] = *p++;
                    exprs[wc][ti] = '\0';
                    while (ti > 0 && isspace((unsigned char)exprs[wc][ti - 1])) exprs[wc][--ti] = '\0';
                    wc++;
                }
                if (nitems < SA_MAX_ITEMS) {
                    SAAsmItem *it = &items[nitems++];
                    it->kind = SA_DATA;
                    it->word_exprs = (char (*)[96])calloc((size_t)(wc ? wc : 1), 96);
                    for (int i = 0; i < wc; i++) strcpy(it->word_exprs[i], exprs[i]);
                    it->word_count = wc;
                    it->data_len = (uint16_t)(wc * 2);
                }
                cur_off += (uint16_t)(wc * 2);
            } else {
                fprintf(stderr, "[cxc asm error] line %d: unknown directive '%s'\n", line_no, mnem);
                err = true; break;
            }
            continue;
        }

        if (nitems >= SA_MAX_ITEMS) {
            fprintf(stderr, "[cxc asm error] too many instructions (> %d)\n", SA_MAX_ITEMS);
            err = true; break;
        }

        SAAsmItem *al = &items[nitems];
        memset(al, 0, sizeof(*al));
        al->kind = SA_INSN;
        AddressingMode mode = M65_AM_IMP;

        if (*s == '\0' || strcasecmp(s, "A") == 0) {
            mode = M65_AM_IMP;
        } else if (*s == '#') {
            mode = M65_AM_IMM;
            const char *opnd = s + 1;
            if (*opnd == '<') { al->is_lo = true; opnd++; }
            else if (*opnd == '>') { al->is_hi = true; opnd++; }
            strncpy(al->operand, opnd, sizeof(al->operand) - 1);
        } else if (*s == '(') {
            char inner[96];
            strncpy(inner, s + 1, sizeof(inner) - 1);
            inner[sizeof(inner) - 1] = '\0';
            char *rp = strchr(inner, ')');
            if (rp) {
                if (strstr(inner, ",X") || strstr(inner, ",x")) {
                    char *cm = strchr(inner, ',');
                    if (cm) *cm = '\0';
                    mode = M65_AM_IND_X;
                } else if (rp[1] == ',' && (rp[2] == 'Y' || rp[2] == 'y')) {
                    *rp = '\0';
                    mode = M65_AM_IND_Y;
                } else {
                    *rp = '\0';
                    mode = M65_AM_IND;
                }
            }
            strncpy(al->operand, inner, sizeof(al->operand) - 1);
        } else {
            int rel_op = find_opcode_by_mnem_mode(mnem, M65_AM_REL);
            if (rel_op >= 0) {
                mode = M65_AM_REL;
                strncpy(al->operand, s, sizeof(al->operand) - 1);
            } else {
                char buf[96];
                strncpy(buf, s, sizeof(buf) - 1);
                buf[sizeof(buf) - 1] = '\0';
                char *cm = strchr(buf, ',');
                bool idx_x = false, idx_y = false;
                if (cm) {
                    *cm = '\0';
                    if (cm[1] == 'X' || cm[1] == 'x') idx_x = true;
                    else if (cm[1] == 'Y' || cm[1] == 'y') idx_y = true;
                }
                strncpy(al->operand, buf, sizeof(al->operand) - 1);
                uint16_t dummy = 0;
                bool is_known_const = sa_eval_expr(buf, lbl_names, lbl_offs, lbl_cnt,
                                                   equ_names, equ_vals, equ_cnt, load_addr, &dummy, NULL);
                bool is_zp = (is_known_const && dummy <= 0xFFu);
                if (idx_x) {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP_X) >= 0) ? M65_AM_ZP_X : M65_AM_ABS_X;
                } else if (idx_y) {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP_Y) >= 0) ? M65_AM_ZP_Y : M65_AM_ABS_Y;
                } else {
                    mode = (is_zp && find_opcode_by_mnem_mode(mnem, M65_AM_ZP) >= 0) ? M65_AM_ZP : M65_AM_ABS;
                }
            }
        }

        int op = find_opcode_by_mnem_mode(mnem, mode);
        bool paren_ind = (mode == M65_AM_IND);
        if (op < 0 && mode == M65_AM_IND) {
            for (int i = 0; i < 256; i++) {
                if (!g_op_disabled[i] && strcasecmp(g_65_opcodes[i].name, mnem) == 0 && (i & 0x1F) == 0x12) {
                    op = i;
                    mode = M65_AM_ZP;
                    break;
                }
            }
        }
        if (op < 0) {
            if (cxc_mnem_disabled(mnem)) {
                fprintf(stderr, "[cxc asm error] line %d: '%s' is disabled on CPU '%s' (cpus.tini)\n", line_no, mnem, cxc_cpu_name());
            } else {
                fprintf(stderr, "[cxc asm error] line %d: invalid mnemonic/addressing '%s %s'\n", line_no, mnem, s);
            }
            err = true; break;
        }
        if (eff_cpu == 1 && sa_is_65c02_only(mnem, mode, paren_ind)) {
            fprintf(stderr, "[cxc asm error] line %d: '%s' is a 65C02-only instruction but target CPU is 6502 (.setcpu/--cpu)\n", line_no, mnem);
            err = true; break;
        }
        al->op = op;
        al->mode = (uint8_t)mode;
        al->bytes = g_65_opcodes[op].bytes ? g_65_opcodes[op].bytes : 1;
        cur_off += al->bytes;
        nitems++;
    }

    /* .opt transforms + label offset recompute: the item list is the
     * source of truth now; parse-time lbl_offs are pre-transform. */
    if (!err) {
        uint16_t *item_off = (uint16_t *)calloc((size_t)nitems + 1, sizeof(uint16_t));
        if (item_off) {
            sa_apply_opt(items, &nitems, lbl_names, lbl_item, lbl_cnt, sa_opt);
            uint16_t off = 0;
            for (int i = 0; i < nitems; i++) {
                SAAsmItem *it = &items[i];
                item_off[i] = off;
                if (it->kind == SA_ORG) {
                    uint16_t tgt = (uint16_t)(it->org_val - load_addr);
                    if (tgt > off) off = tgt;
                } else if (it->kind == SA_INSN) {
                    off = (uint16_t)(off + it->bytes);
                } else if (it->kind == SA_DATA) {
                    off = (uint16_t)(off + it->data_len);
                }
            }
            item_off[nitems] = off;
            for (int j = 0; j < lbl_cnt; j++) {
                int li = lbl_item[j];
                lbl_offs[j] = item_off[(li >= 0 && li <= nitems) ? li : nitems];
            }
            free(item_off);
        }
    }

    /* Pass 2: encode machine code and resolve symbol references */
    uint16_t sz = 0;
    uint16_t rw_cnt = 0, rs_cnt = 0;
    /* Measure the real preamble size (was hardcoded 19, but
       build_reloc_preamble emits 324 bytes, so the payload overwrote the
       preamble). */
    uint16_t preamble_sz = 0;
    if (is_reloc) {
        static uint8_t preamble_measure_buf[1024];
        preamble_sz = (uint16_t)build_reloc_preamble(preamble_measure_buf, load_addr, 0, 0);
    }
    uint16_t code_base = (uint16_t)(load_addr + preamble_sz);

    for (int i = 0; i < nitems && !err; i++) {
        SAAsmItem *it = &items[i];
        if (it->kind == SA_SPLIT) {
            if (is_reloc && rs_cnt < 4096) reloc_splits[rs_cnt++] = (uint16_t)(preamble_sz + sz + 1);
            continue;
        }
        if (it->kind == SA_ORG) {
            uint16_t tgt = (uint16_t)(it->org_val - load_addr);
            if (tgt > sz) sz = tgt;   /* bin[] is zero-filled: the gap reads as $00 */
            continue;
        }
        if (it->kind == SA_DATA) {
            if (it->word_exprs) {
                for (int w = 0; w < it->word_count; w++) {
                    uint16_t val = 0;
                    bool rel = false;
                    if (!sa_eval_expr(it->word_exprs[w], lbl_names, lbl_offs, lbl_cnt,
                                      equ_names, equ_vals, equ_cnt, code_base, &val, &rel)) {
                        fprintf(stderr, "[cxc asm error] unresolved .word symbol '%s'\n", it->word_exprs[w]);
                        err = true; break;
                    }
                    if (is_reloc && rel && rw_cnt < 4096) reloc_words[rw_cnt++] = (uint16_t)(preamble_sz + sz);
                    bin[preamble_sz + sz]     = (uint8_t)(val & 0xFF);
                    bin[preamble_sz + sz + 1] = (uint8_t)((val >> 8) & 0xFF);
                    sz += 2;
                }
            } else {
                if (it->data && it->data_len) memcpy(bin + preamble_sz + sz, it->data, it->data_len);
                sz += it->data_len;
            }
            continue;
        }

        bin[preamble_sz + sz] = (uint8_t)it->op;
        if (it->bytes == 2) {
            uint16_t val = 0;
            bool rel = false;
            if (!sa_eval_expr(it->operand, lbl_names, lbl_offs, lbl_cnt,
                              equ_names, equ_vals, equ_cnt, code_base, &val, &rel)) {
                fprintf(stderr, "[cxc asm error] unresolved operand '%s'\n", it->operand);
                err = true; break;
            }
            uint8_t b1 = 0;
            if (it->mode == M65_AM_REL) {
                int disp = (int)val - (int)(code_base + sz + 2);
                if (disp < -128 || disp > 127) {
                    fprintf(stderr, "[cxc asm error] branch out of range (%d) to '%s'\n", disp, it->operand);
                    err = true; break;
                }
                b1 = (uint8_t)(disp & 0xFF);
            } else if (it->is_hi) {
                b1 = (uint8_t)((val >> 8) & 0xFF);
            } else {
                if (is_reloc && it->is_lo && rel && rs_cnt < 4096) reloc_splits[rs_cnt++] = (uint16_t)(preamble_sz + sz + 1);
                b1 = (uint8_t)(val & 0xFF);
            }
            bin[preamble_sz + sz + 1] = b1;
        } else if (it->bytes == 3) {
            uint16_t val = 0;
            bool rel = false;
            if (!sa_eval_expr(it->operand, lbl_names, lbl_offs, lbl_cnt,
                              equ_names, equ_vals, equ_cnt, code_base, &val, &rel)) {
                fprintf(stderr, "[cxc asm error] unresolved operand '%s'\n", it->operand);
                err = true; break;
            }
            if (is_reloc && rel && rw_cnt < 4096) reloc_words[rw_cnt++] = (uint16_t)(preamble_sz + sz + 1);
            bin[preamble_sz + sz + 1] = (uint8_t)(val & 0xFF);
            bin[preamble_sz + sz + 2] = (uint8_t)((val >> 8) & 0xFF);
        }
        sz += it->bytes;
    }

    size_t total_sz = (size_t)preamble_sz + (size_t)sz;
    if (!err && is_reloc) {
        uint16_t table_off = (uint16_t)total_sz;
        build_reloc_preamble(bin, load_addr, table_off, preamble_sz);
        /* Table format must match the runtime preamble reader (and the C
           path): [word_count u16][words...][split_count u16][splits...].
           Previously entries were written bare with 0xFFFF terminators,
           which the count-based reader misinterprets. */
        bin[total_sz++] = (uint8_t)(rw_cnt & 0xFF);
        bin[total_sz++] = (uint8_t)((rw_cnt >> 8) & 0xFF);
        for (uint16_t i = 0; i < rw_cnt; i++) {
            bin[total_sz++] = (uint8_t)(reloc_words[i] & 0xFF);
            bin[total_sz++] = (uint8_t)((reloc_words[i] >> 8) & 0xFF);
        }
        bin[total_sz++] = (uint8_t)(rs_cnt & 0xFF);
        bin[total_sz++] = (uint8_t)((rs_cnt >> 8) & 0xFF);
        for (uint16_t i = 0; i < rs_cnt; i++) {
            bin[total_sz++] = (uint8_t)(reloc_splits[i] & 0xFF);
            bin[total_sz++] = (uint8_t)((reloc_splits[i] >> 8) & 0xFF);
        }
    }

    int ok = 0;
    if (!err) {
        bool to_stdout = (strcmp(out_path, "-") == 0);
        FILE *fp = NULL;
        if (to_stdout) {
#ifdef _WIN32
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            fp = stdout;
        } else {
            fp = fopen(out_path, "wb");
        }
        if (fp) {
            if (strcasecmp(format, "dos33") == 0 || strcasecmp(format, "b") == 0 || strcasecmp(format, "apple2") == 0) {
                uint8_t hdr[4] = {
                    (uint8_t)(load_addr & 0xFF),
                    (uint8_t)((load_addr >> 8) & 0xFF),
                    (uint8_t)(total_sz & 0xFF),
                    (uint8_t)((total_sz >> 8) & 0xFF)
                };
                if (fwrite(hdr, 1, 4, fp) == 4 && fwrite(bin, 1, total_sz, fp) == total_sz) ok = 1;
            } else {
                if (fwrite(bin, 1, total_sz, fp) == total_sz) ok = 1;
            }
            close_output_file(fp, to_stdout);
        }
    }

    for (int i = 0; i < nitems; i++) {
        free(items[i].data);
        free(items[i].word_exprs);
    }
    free(items); free(lbl_names); free(lbl_offs); free(lbl_item); free(equ_names); free(equ_vals);
    free(bin); free(reloc_words); free(reloc_splits);
    return ok;
}
