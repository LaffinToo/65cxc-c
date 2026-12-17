# Changelog

All notable changes to `65cxc-c` are documented in this file.

## [1.11.0] - 2026-12-16

### Added
- **Declarative `#fnlower` / `#endfnlower` Call-Tier Lowering**:
  - Added `#fnlower <name> ... #endfnlower` in `c_preprocessor.c`, `c_lexer.c`, and `c_parser.c` (used in `inc_cxcc/stdio.h` under `#ifdef __CXC_C__` for `printl:long,printi:int,printfs:str,fputs`), replacing hardcoded `printf` format-string parsing and working unconditionally at `-O0` and `-O2`.
- **Unconditional DCE, `OP_BR_*` Fusion & Stack Outlining**:
  - Made reachability-seeded DCE unconditional at `-O0`, added 20 `OP_CMP_* + OP_JZ/JNZ` -> `OP_BR_*` rules in `cxc_optimizer.c` (eliminating 16-bit `0`/`1` materialization), and outlined 16-bit `(zp_sp),Y` stack loads/stores via `LDY #off / JSR _tpl_048..051`.
- **Header / Library Split (`inc_cxcc/libsrc/`)**:
  - Split `inc_cxcc/{stdio,string,stdlib,ctype}.h` into clean prototype headers + `inc_cxcc/libsrc/*.c` implementations and removed stale `.clib`/`.idx` comments.
- **Standalone 6502/65C02 Mini-Assembler (`--assemble` / `.s`, `.asm`)**:
  - Added `cxc_assemble_6502_source()` in `cxc_target_6502.c` and `--assemble` / `.s` / `.asm` CLI auto-detection in `main.c`, supporting `.org`, `.equ` / `=`, `.byte`, `.word`, `.res`, `.asciiz`, `.asciihb`, `.ascii`, labels, `+`/`-` expressions, `#<`/`#>`, `--reloc`, `bin`, and `dos33`.
- **Signed Comparisons (16-bit & 32-bit)**:
  - Added `OP_CMP_SLT`/`SLE`/`SGT`/`SGE` and `OP_CMP_SLT32`/`SLE32`/`SGT32`/`SGE32` using `SEC; SBC; BVC +2; EOR #$80; BMI/BPL` for signed `int` and `long`, preserving unsigned `BCC`/`BCS` for `unsigned`, `char`, and pointer types.
- **C99 Control Flow & Expressions**:
  - Added `break`, `continue`, `switch`/`case`/`default` (with fallthrough), `do { ... } while (...);`, ternary `cond ? a : b`, comma operator `,`, and full compound assignments (`*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`).
- **Types, Structs, HIMEM/LOMEM & Multi-File**:
  - Added `typedef`, `enum`, `static` locals, multi-variable declarations, `sizeof(struct/long/typedef)`, `p->member` / `(expr)->member`, `arr[i].member`, 32-bit `long_arr[i]` read/write, and `ptr + n` / `ptr - n` scaling.
  - Moved local arrays (`char buf[N];`, `Point pts[N];`) onto the `HIMEM` `(zp_sp),Y` stack frame and added `LOMEM` (`zp_lomem`) `malloc`/`free` in `inc_cxcc/stdlib.h`.
  - Added function-like preprocessor macros (`#define F(a, b) ...`), `inc_cxcc/{stdint,stdbool,stddef,limits,errno,stdarg}.h`, and multi-file `.c` CLI compilation.

### Fixed
- Fixed 16-bit pointer dereference (`*ptr` and `*ptr = val`) in `cxc_target_6502.c` (`ir_load_elem` / `ir_store_elem`), `emit_rom_binop_safe` register preservation when `r_dst == 0` or `r_dst == 1`, `ir_shl` / `ir_shr` variable shift counts vs shift-by-1 fusion guard, and `OP_STORE_ELEM` operand order.
- Invalidated `reg_is_const[r_src]` in `cxc_optimizer.c` across `OP_ADD`/`SUB`/`AND`/`OR`/`XOR` so target peephole immediate fusion never leaves a subsequent instruction reading an uninitialized register.
- Removed the legacy built-in `<stdint.h>`/`<stdbool.h>`/`<stddef.h>` skip fallback in `c_preprocessor.c`.

## [1.10.0] - 2026-12-15

### Added
- **Modular Machine Profiles & `--profile <name>`**:
  - Added `inc_cxcc/machine/{apple2,c64,bbc,raw}.h` defining `COUT`, `RDKEY`, `MACHINE_HIGHBIT`, and `MACHINE_NEWLINE`.
  - Replaced legacy `--apple2`, `--dos33`, `--target`, and `--cout` flags with `--profile <name>` (defaulting to `apple2` or inferred from `#include <machine/*.h>`).
- **`#asm` / `#endasm` Inline Blocks & Compact 2-Pass Assembler**:
  - Added `#define`/`#undef`, `#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif`, macro expansion, and `#asm`...`#endasm` support in `c_preprocessor.c`.
  - Added top-level equate parsing (`COUT = $FDED`), function-body frame/ZP/global/local-label resolution, and a 2-pass 65C02 mini-assembler in `cxc_target_6502.c` (`EMIT_LEN` / `EMIT_BIN` + `--reloc`).
- **Predefined Compiler Macros & High-Bit String Mode (`--string-hb`)**:
  - Pre-defined `_CXC_C=1`, `__CXC_C__=1`, and `_CXC_C_STRING=0|1`.
  - Added `--string-hb` CLI flag and `.asciihb` emission (`last_char |= 0x80`).
- **Granular Standard Headers (`inc_cxcc/`)**:
  - Added `inc_cxcc/stdio.h`, `inc_cxcc/string.h`, `inc_cxcc/stdlib.h`, and `inc_cxcc/ctype.h` using native 65C02 `#asm` leaf routines and `#if _CXC_C_STRING` gating.
- **Unified `array_indexer` & Lowering**:
  - Added `array_indexer(array, idx, size, cmp)` supporting fixed-stride (`size > 0`), delimiter-scan (`size == 0, cmp >= 0`), and high-bit-terminated (`size == 0, cmp < 0`) scans, plus automatic parser lowering for non-power-of-two `elem_size > 1`.
- **Pass-Ordered Optimizer, Peepholes & Math Pruning**:
  - Added pre-DCE static `printf` lowering (`puts`/`fputs`, `printfs`, `printi`, `printl`, `printf`), `#asm` `jsr`/`jmp` DCE edges, and post-DCE on-demand software `__mul16` / `__udiv16` / `__mul32` / `__udiv32` emission.
- **32-bit `long` / `unsigned long` Support**:
  - Added `C_TYPE_LONG` (4-byte locals, params, globals, `__zp`, `long *`, `sizeof(long) == 4`, `L`/`UL` 32-bit literals, and automatic 16->32 promotion) with `t0_hi`/`t1_hi`/`t2_hi` (`$08..$0D`) and 32-bit `putul`/`putl`/`puthex32`/`printl` in `inc_cxcc/stdio.h` (pruned when only `char`/`int` are used).
  - Added `-O2` basic-block `next_active_instr` barrier traversal, `STORE_STACK`/`LOAD_STACK` & `STORE_ZP`/`LOAD_ZP` forwarding, `SP_ADD`/`SP_SUB` cancellation & combining, fallthrough branch/jump removal, jump threading, 65C02 `STZ` zeroing, and deterministic accumulator (`A`) reload elision.
  - Suppressed unreferenced `L_xxxx:` labels and pruned `SYM_FUNC` labels in `.s` output.

## [1.9.1] - 2026-12-14

### Fixed
- **Strict C99 Desktop Linux (`glibc`) Portability**:
  - Added `-D_DEFAULT_SOURCE` and `$(EXTRA_CFLAGS)` passthrough to `CFLAGS` in `Makefile` so POSIX/BSD prototypes (`strcasecmp`, `fileno`, `isatty`) remain visible under `-std=c99` on desktop Linux distributions.
  - Added `#include <strings.h>` (guarded by `#ifndef _MSC_VER`) in `src/main.c` and `src/cxc_target_6502.c`.

## [1.9.0] - 2026-12-09

### Added
- **Configurable `HIMEM`/`LOMEM` Downward-Growing Stack ABI**:
  - Added configurable Zero-Page pointers (`zp_lomem = $69`, `zp_sp = $6F`, `zp_himem = $73`), `default_himem = $9600`, and `cout_addr = $FDED`.
  - Added CLI options `--zp-lomem`, `--zp-sp`, `--zp-himem`, `--himem`, and `--cout`.
  - Added 2-pass program layout (`JMP _main`, inline `<data>`, `sp_sub`/`sp_add`/`rts_tramp` helpers, `_main` runtime initialization of `LOMEM`/`HIMEM`/`SP` with Apple II ZP save/restore wrapper, and `emit_print_u16_runtime`).
- **Scoped Pass 1 Discovery & Arbitrary Stack Frames**:
  - Added Pass 1 symbol/frame discovery (`c_scan_symbols`) computing `arg_size` and `local_size` with parameter offsets shifted above locals.
  - Added downward `(zp_sp),Y` + `sp_bias` stack frames (`OP_LOAD_STACK`, `OP_STORE_STACK`, `OP_SP_SUB`, `OP_SP_ADD`) supporting arbitrary parameter counts and full recursion without Zero-Page frame exhaustion.
- **Language & Lexer Enhancements**:
  - Added `$`-prefixed hexadecimal literal support (`$0C00`, `$FF`) in `c_lexer.c`.
  - Added indirect function dispatch (`OP_CALL_IND`) for scalar function pointers (`fp()`) and jump tables (`op_vec[idx]()`) via `CXC_TBL_FUNC_TAG` and `rts_tramp`.
- **Compact Table-Driven Code Emitter**:
  - Ported bit-tagged template emission (`tpl_code[]`, `tpl_idx[]`, `emit_tpl()`, `dec_lo`/`dec_hi`) unified across `EMIT_LEN`, `EMIT_ASM`, and `EMIT_BIN`.
- **Upstream `65cxc` v2.11.8–v2.11.9 Optimizer & 6502 Backend Upgrades**:
  - Algebraic identity no-op elimination (`& 65535`, `| 0`, `^ 0`, `<< 0`, `>> 0`) and redundant `& 255` mask removal ahead of 8-bit stores.
  - Reachability-seeded DCE (`is_referenced`, `CXC_TBL_FUNC_TAG`, `OP_LOAD_IMM` with `r_src == 1`) and NOP-compaction remapping.
  - 6502 multi-instruction fusions (`var = src +/- imm`, `u8_var <op> imm8`, direct `dst = src` variable copy, immediate ALU/shift/compare sequences, and fixed multi-bit immediate shifts: `>> 8` byte move, `1..3` unrolled, `4..7` loop).
  - $O(1)$ branch-target cache (`is_branch_target_6502`), `EOR`+`ORA` `==`/`!=`, and `SBC` unsigned relational comparisons.
  - Expanded limits (`CXC_MAX_PACKET_FIELDS = 256`, `CXC_MAX_SYMBOLS = 1024`, `CXC_MAX_CODE_SIZE = 16384`) and 32-bit `cur_addr` / 64 KB `bin[]` overflow checks.
- **Tests**:
  - Added `tests/test_abi_stack.c` and `tests/test_ind_call_opt.c` and verified execution under `cx65`.

### Changed
- Replaced legacy `$D020 stack_spill` runtime with the `HIMEM`/`LOMEM` downward stack ABI.
- Aligned `r_src` width flag (`1` = 8-bit `char`, `0` = 16-bit `int`) across stack/field loads/stores, struct members, `+=`/`-=`, and prefix/postfix `++`/`--`.
- Bumped `CXC_VERSION` to `2.11.9` and project CLCL version to `1.9.0`.

## [1.8.0] - 2026-11-28

### Added
- Initial Community Edition release of `65cxc-c` (`cxc-c`, `cxc-oc`, and `$0300` interactive loader `cxc-loader`).
- RFC-10613 dual-tarball `dist-dev` and `dist-prod` packaging targets in `Makefile`.
- 6-byte Zero-Page core (`zp_ptr`, `t0`, `t1`) with `pkt_base` resident frame.
