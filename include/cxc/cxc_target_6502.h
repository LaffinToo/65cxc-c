#ifndef CXC_TARGET_6502_H
#define CXC_TARGET_6502_H

#include <stdint.h>
#include <stdbool.h>
#include "cxc_parser.h"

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

#ifdef __cplusplus
}
#endif

#endif /* CXC_TARGET_6502_H */
