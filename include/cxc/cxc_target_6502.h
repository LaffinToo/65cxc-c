#ifndef CXC_TARGET_6502_H
#define CXC_TARGET_6502_H

#include <stdint.h>
#include <stdbool.h>
#include "cxc_parser.h"
#include "clcl/tini.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Emit MOS 6502 / Apple II target output:
 *   format: "asm" / "s"    -> 6502 assembly source
 *           "bin" / "cx65" -> Raw 6502 binary
 *           "dos33" / "b"  -> Apple II DOS 3.3 binary with 4-byte header [load_addr, len]
 */
int cxc_target_6502_emit(const CxCProgram *prog, const char *format, const char *out_path, bool is_apple2);

/* Standalone 2-pass 6502/65C02 mini-assembler for .s/.asm inputs.
 * cpu_model: 0 = 65C02, 1 = 6502 (default when no .setcpu is present).
 * cpu_explicit: true when --cpu was given explicitly; locks the ISA so
 * .setcpu directives are validated but cannot change it. */
int cxc_assemble_6502_source(const char *asm_src, uint16_t org, const char *format,
                             const char *out_path, uint8_t cpu_model, bool cpu_explicit,
                             bool string_hb, bool is_reloc);

/* CPU variants (cpus.tini): apply [cpu/<name>] disable= flips (base= chain)
 * to the opcode mask; disabled mnemonics are rejected at lookup in both the
 * standalone assembler and inline #asm. Built-in names "6502"/"65c02" always
 * resolve (empty flips when no [cpu/...] entry exists). Returns false on
 * unknown CPU name or unknown disable= mnemonic. */
bool cxc_cpu_apply(const char *name, const TiniDoc *doc);
/* 0 = 65C02 family, 1 = 6502 family (walks base= chain), -1 = unknown. */
int cxc_cpu_model_of(const char *name, const TiniDoc *doc);
const char *cxc_cpu_name(void);
bool cxc_mnem_disabled(const char *mnem);

/* Raw asm blocks from a machine profile ([output/<format>/header|footer]
 * $text), emitted before/after the compiled code in --format asm output.
 * Strings are duplicated; pass NULL to clear. */
void cxc_set_asm_output_blocks(const char *header, const char *footer);

#ifdef __cplusplus
}
#endif

#endif /* CXC_TARGET_6502_H */
