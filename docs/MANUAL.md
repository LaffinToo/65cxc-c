# `cxc-c` Compiler & Language Reference Manual

**Version:** 1.11.0 (`CXC_VERSION` 2.11.9)  
**Targets:** MOS 6502, WDC 65C02, Apple II (`--profile apple2`), C64 (`--profile c64`), BBC Micro (`--profile bbc`), Bare-Metal (`--profile raw`), Raw Binary, ROM (`--rom`)

`cxc-c` is a 2-pass optimizing C compiler targeting 6502/65C02 systems without external runtime dependencies. It emits native 6502/65C02 assembly (`.s`), raw binaries (`.bin`), or Apple II DOS 3.3 binaries (`.b`) using a configurable `HIMEM`/`LOMEM` downward-growing stack ABI, a multi-pass IR optimizer, and a compact bit-tagged table-driven code emitter (`emit_tpl`).

---

## 1. 2-Pass Architecture & Memory Layout

1. **Pass 1 (`c_scan_symbols` — Scoped Discovery):**
   - Scans C source with lexical scope tracking (`cur_scope`).
   - Registers globals, `struct` definitions/members, function prototypes, and function signatures (`arg_size` and `local_size`).
   - Shifts parameter offsets above local variables (`local_size + param_off`) so each function's stack frame layout is known before code emission.
2. **Pass 2 (`cxc_target_6502` — Layout & Table-Driven Emission):**
   - **`[org + 0..2]`**: `JMP _main` (`$4C lo hi`).
   - **`[data_base ..]`**: Inline `<data>` segment (return cell, `sp_tmp`, globals, string literals, function jump tables, and optional `print_tmp`).
   - **Runtime Helpers**: `sp_sub`, `sp_add` (emitted when stack frames are used), `rts_tramp` (`JMP (zp_ptr)` trampoline for indirect calls), and post-DCE math helpers (`__mul16`, `__udiv16`) emitted only when surviving IR references `*`, `/`, or `%`.
   - **`_main` Startup**: Initializes `LOMEM` to the next 256-byte page after `prog_end`, sets `HIMEM` to `default_himem` if zero, initializes `SP` from `HIMEM` (with Apple II Zero-Page save/restore wrapper in `dos33` format), calls `JSR main`, and exits cleanly.
   - **Functions & Runtime Helpers**: Emitted using the compact bit-tagged template emitter (`emit_tpl()`) across length-measurement, assembly, and binary passes.

### Compiler Capacity & Safety Bounds
| Constant | Value | Purpose |
| :--- | :--- | :--- |
| `CXC_MAX_PACKET_FIELDS` | `256` | Maximum packet/data fields |
| `CXC_MAX_SYMBOLS` | `1024` | Maximum IR/global/function symbols |
| `CXC_MAX_CODE_SIZE` | `16384` | Maximum IR instruction count |
| Output Binary Guard | `65536` bytes | 32-bit `cur_addr` tracking with 64 KB `bin[]` overflow checks |

---

## 2. `HIMEM`/`LOMEM` Downward Stack ABI

Parameters and local variables live on a downward-growing software stack rather than Page 1 (`$0100..$01FF`) or fixed Zero-Page slots, enabling arbitrary parameter counts and deep recursion without Zero-Page exhaustion.

### Configurable Zero-Page & System Addresses
| Pointer / Address | Default | CLI Flag | Purpose |
| :--- | :--- | :--- | :--- |
| `zp_lomem` | `$69` | `--zp-lomem <addr>` | 16-bit `LOMEM` pointer (page after `prog_end`) |
| `zp_sp` | `$6F` | `--zp-sp <addr>` | 16-bit downward software stack pointer (`SP`) |
| `zp_himem` | `$73` | `--zp-himem <addr>` | 16-bit `HIMEM` pointer |
| `default_himem` | `$9600` | `--himem <addr>` | Fallback `HIMEM` when `(*zp_himem) == 0` |
| `COUT` / `RDKEY` | `$FDED` / `$FD0C` | `--profile <name>` | Machine I/O vectors in `inc_cxcc/profiles/<name>.tini` `[io]` (apple2/c64/bbc; raw defines neither) |

### Frame Layout & `sp_bias`
- **Caller:** Subtracts `arg_size` from `zp_sp` (`sp_sub`), evaluates arguments into `(zp_sp),Y` while `sp_bias` transparently shifts reads of caller locals/args (supporting nested calls like `fact(n - 1)`), emits `JSR fn` (or `OP_CALL_IND`), and restores `zp_sp += arg_size` (`sp_add`).
- **Callee:** Prologue subtracts `local_size` (`sp_sub`); `return` / epilogue restores `local_size` (`sp_add`) and executes `RTS`.
- **Offsets inside Callee:** Locals reside at `(zp_sp)+0 .. local_size-1`; parameters reside at `(zp_sp)+local_size .. local_size+arg_size-1`.

---

## 3. Language Reference

### Types & Promotion Rules
- **`char` (8-bit)**, **`int` (16-bit)**, **`long` (32-bit)**, **`const`** (accepted as a syntax qualifier; not enforced read-only), **`typedef`**, **`enum`**, **`static`** locals, pointers (`void *`, `char *`, `int *`, `long *`, `struct Tag *`), arrays (local arrays on the `HIMEM` `(zp_sp),Y` stack; global arrays in `pkt_base`), and `struct` types (`sizeof(...)`, `(type)expr` casts, `arr[i].member`, and `p->member` / `(expr)->member` access/assignment).
- 32-bit `long` values use 4-byte stack/packet/ZP slots and `$08/$09` (`t0_hi`), `$0A/$0B` (`t1_hi`), `$0C/$0D` (`t2_hi`) high-word ZP pairs; `__mul32` / `__udiv32` are emitted only when surviving post-DCE IR uses 32-bit `*`, `/`, or `%`.
- Type-driven width promotion (`r_src` width flag: `1` = 8-bit `char`, `0` = 16-bit `int`):
  - `char = char + char` stays 8-bit.
  - `int = char + char`, `int = int + char`, and `int = int + int` promote to 16-bit arithmetic.
  - Assigning an `int` expression to `char` truncates to the low 8 bits.

### Literals, Hardware Binding & Inline Assembly
- **Numeric Literals:** Decimal (`42`), `0x` hex (`0x0C00`), and `$`-prefixed hex (`$0C00`, `$FF`).
- **Zero-Page & Fixed-Address Binding:** `__zp` and `__at(addr)` bind variables directly to Zero-Page or memory-mapped hardware registers.
- **Inline Assembly (`asm`, `__asm__`, `#asm` / `#endasm`):**
  - `asm("...")` / `__asm__("...")` and block-level `#asm` ... `#endasm` emit raw 6502/65C02 instructions, assembled in 2 passes for `bin`/`dos33` output (with `--reloc` fixup tracking).
  - Top-level `#asm` blocks define assembler equates (`COUT = $FDED`, `RDKEY = $FD0C`).
  - Function-body `#asm` blocks resolve C parameter/local names to `(zp_sp),Y` frame offsets, `__zp` variables to Zero-Page addresses, globals to `pkt_base`, and `.local` labels to per-function mangled names (`_<fn>__<lbl>`).
- **Predefined Compiler Macros:** `_CXC_C` (`1`), `__CXC_C__` (`1`), and `_CXC_C_STRING` (`0` for `.asciiz` NUL-terminated, `1` for `.asciihb` high-bit-terminated via `--string-hb`).

### Operators & Control Flow
- Arithmetic & bitwise: `+`, `-`, `*`, `/`, `%`, `&`, `|`, `^`, `<<`, `>>`, `++`, `--` (prefix and postfix), `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`, and the comma operator `,`.
- Comparisons: `==` / `!=` (lowered via `EOR` + `ORA`), signed 16-bit/32-bit `<` / `<=` / `>` / `>=` (lowered via `SBC` + `BVC`/`EOR #$80`/`BMI`/`BPL`), and unsigned `<` / `<=` / `>` / `>=` for `unsigned`, `char`, and pointer types.
- Pointer arithmetic: `ptr + n` and `ptr - n` scale `n` by `sizeof(*ptr)` for `int *` (2), `long *` (4), and `struct *` (total struct size), while `char *` and `void *` remain 1-byte unscaled.
- Ternary & control flow: `cond ? a : b`, `if` / `else`, `while`, `do ... while`, `for`, `switch` / `case` / `default` (with fallthrough), `break`, `continue`, and `return`.
- Standard output: `printf` / `puts` / `fputs` / `putchar` via `inc_cxcc/stdio.h` (with `#fnlower` tier selection).
- Preprocessor: `#include`, `#define` (object-like and function-like macros), `#undef`, `#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif`, `#asm`/`#endasm`, `#fnlower`/`#endfnlower` declarative call-tier lowering, `-I <dir>` search paths (including `inc_cxcc/`), and multi-file `.c` CLI inputs.
- Standard Headers (`inc_cxcc/`): clean prototype headers (`stdio.h`, `string.h`, `stdlib.h`, `ctype.h`, `math.h`) backed by `inc_cxcc/libsrc/*.c` (pruned automatically by unconditional DCE), plus `stdint.h`, `stdbool.h`, `stddef.h`, `limits.h`, `errno.h`, `stdarg.h`, and `machine/{apple2,c64,bbc,raw}.h`. Multi-byte non-power-of-two `arr[i]` indexing (`0..255`) lowers automatically to `array_indexer()` when declared in scope.

---

## 4. Functions, Pointers & Jump Tables

- **Forward Declarations & Variadic Functions:** Supported (`int foo(int a);`, `void printf(char *fmt, ...);`); unreferenced functions are pruned by reachability-seeded DCE.
- **Address-Of (`&var`):** Supports globals (`pkt_base + offset`), `__zp` variables, and stack locals/parameters (`zp_sp + offset`).
- **Indirect Function Calls (`OP_CALL_IND`):**
  - Scalar function pointers: `int (*fp)(int) = &my_fn; fp(x);` (or `a:fn` call syntax).
  - Function jump tables: `int (*ops[])(int) = { add1, sub1 }; ops[idx](x);`, tagged via `CXC_TBL_FUNC_TAG` (`0x40000000`) and dispatched through `rts_tramp`.

---

## 5. Optimizer (`-O`, `-O1`, `-O2`) & Multi-CPU Template Backend

- **IR Optimizer (`cxc_optimizer.c`) & Declarative Call Lowering (`#fnlower`):**
  - Unconditional reachability-seeded DCE runs even at `-O0` (including `jsr`/`jmp` edges inside `#asm` blocks), pruning unused `inc_cxcc/libsrc/*.c` routines automatically.
  - Declarative `#fnlower <name>` ... `#endfnlower` blocks (e.g., `printl:long,printi:int,printfs:str,fputs` in `inc_cxcc/stdio.h`) rewrite calls at parse time based on `argc` and widest argument type (`byte` -> `str` -> `int` -> `long` -> `float`).
  - Data-driven IR template table (`g_ir_opt_rules[]`): compare + conditional branch fusion (`OP_BR_EQ..OP_BR_SGE`, eliminating 16-bit `0`/`1` boolean materialization), compare-to-zero + branch fusion, `NOT` + branch inversion, and zero-identity/zero-absorbing ALU folding.
  - Constant folding (`is_ir_target()`-guarded), power-of-two `*`/`/`/`%` strength reduction (`<<`, `>>`, `&`), `STORE_STACK`/`LOAD_STACK` and `STORE_ZP`/`LOAD_ZP` forwarding, `SP_ADD`/`SP_SUB` cancellation & combining, jump threading, and branch-over-jump inversion.
- **Multi-CPU Template Backend (`tpl_65xx.def` + `cxc_target_6502.c`):**
  - Single-source X-macro manifest (`include/cxc/tpl_65xx.def`) generating `tpl_6502[]` (NMOS 6502) and `tpl_65c02[]` (65C02 `STZ`/`BRA`), selected via `--cpu <name>` (6502/65c02 families, `cpus.tini` variants) or `--profile`.
  - **Pass 1 (dry-run) + Sliding-Window ASM Optimizer:** buffers emitted instructions, eliminates `STA/LDA` and `PHA/PLA` pairs, and counts post-window `tpl_hits[]`. Branches are always emitted in worst-case form (`B!cc +3 / JMP`, `JMP`) — no shrinking during emission (regression test `tests/test_eq_branch.c`).
  - **Automatic Template & Stack-Frame Outlining:** `OUTLINE_OK` canonical templates satisfying `(h - 1)L > 3h + 1` outline to `_tpl_NNN` helpers, and 16-bit `(zp_sp),Y` stack loads/stores outline via 5-byte `LDY #off / JSR _tpl_048..051`.
  - **Pass 2 + Compression (`compress_code_buf` + `resolve_branch_encodings`):** emits into a unified `s_code_buf`, then fixpoint-removes fallthrough jumps, `NOP`s, unreachable code, and threads jumps. A final single-pass resolution then compacts worst-case branches to `Bcc rel8` / `BRA rel8` where in range (decided on pre-compaction addresses) and recomputes every plain rel8 displacement from the surviving-address mapping; any out-of-range result restores the worst-case forms.
  - **Static `.word` Tables & On-Demand Math:** constant global pointer/string-array initializers emit directly as `.word` tables in `<data>`, and `__mul16`/`__udiv16`/`__mul32`/`__udiv32` emit only if surviving post-DCE IR references them.

---

## 6. CLI Reference & Output Targets

```bash
cxc-c <input.c|input.s> [extra.c ...] [options]
```

| Option | Description |
| :--- | :--- |
| `-o, --out <file>` | Output file path (or `-` for stdout) |
| `--format <fmt>` | Output format: `asm` (`.s`), `bin` (`.bin`), `dos33` (`.b`), `prodos` (raw SYS `.bin`) |
| `--profile <name>[/<format>]` | Machine profile (`apple2[/raw\|dos33\|prodos]`, `c64`, `bbc`, `raw`; default: `apple2`). Loads `inc_cxcc/profiles/<name>.tini` (shared `[machine]/[io]/[zp]` + `[format/<name>]` subsections driving org/HIMEM/ceiling/ZP/COUT/CPU/exit; CLI flags win). `machine/*.h` headers remain for explicit `#include <machine/<name>.h>` sources, which skip profile injection. Example dos33 asm: `--format asm --profile apple2/dos33` |
| `--cpu <name>` | Target CPU (`6502`, `65c02`, or any `[cpu/<name>]` variant in `inc_cxcc/cpus.tini` such as `2a03`; overrides the profile's `cpu=`). Default: from profile (`65c02` for `apple2`/`raw`, `6502` for `c64`/`bbc`). Unknown names are an error. See CPU Variants below |
| `--string-hb` | Emit high-bit-terminated strings (`.asciihb`, `_CXC_C_STRING=1`) |
| `-O0`, `-O`, `-O1`, `-O2` | Optimization level (`-O2` enables full multi-pass pipeline) |
| `--org <addr>` | Origin load address (default: `0x0800`, or `0x0A00` for `dos33`) |
| `--zp-lomem <addr>` | Zero-Page `LOMEM` pointer (default: `0x69`) |
| `--zp-sp <addr>` | Zero-Page stack pointer (default: `0x6F`) |
| `--zp-himem <addr>` | Zero-Page `HIMEM` pointer (default: `0x73`) |
| `--himem <addr>` | Default `HIMEM` stack top (default: `0x9600`) |
| `--reloc` | Emit self-relocating binary with runtime delta fixup |
| `--assemble` | Assemble standalone 6502/65C02 `.s`/`.asm` input directly (auto-enabled for `.s`/`.asm`) |
| `--rom` | Emit EPROM image with hardware vectors (`$FFFA..$FFFF`) |
| `--rom-size <size>` | ROM size (`4k`, `8k`, `12k`, `16k`, `32k`) |
| `--routine` | Emit callable subroutine binary exiting via `RTS` |
| `--data front\|end\|ext` | Packet data placement (default `front`): `front` = data image inline at load (`JMP` over data); `end` = code first, data image packed at end; `ext` = external RAM segment at `--data-addr`, no data payload in the binary |
| `--data-addr <addr>` | External data address for `--data ext` (packet + strings live there) |
| `-I <dir>` | Add include search directory |
| `-q`, `--quiet` | Suppress compiler banners/logs |

Scalar global initializers (`char`/`int`/`long` = value, including negative) are honored in every data mode and in ROM binaries: `front`/`end` bake the values into the data image, while `ext` and ROM mode emit initialization stores in the `_main` startup so the RAM packet segment starts with the declared values. Uninitialized scalar globals are zero in `front`/`end` images; in `ext`/ROM mode only declared initializers are stored at startup (remaining packet RAM is not zeroed).

Companion tool: `cxc-loader --batch <file.c>` (`$0300` interactive loader host).

### Standalone 6502/65C02 Mini-Assembler (`.s` / `.asm` / `--assemble`)
Passing a `.s` or `.asm` file (or `--assemble` for `-` / custom extensions) invokes the built-in 2-pass 6502/65C02 assembler directly and outputs `bin` (default) or `dos33` (`.b`):
```bash
cxc-c prog.s --format bin -o prog.bin
cxc-c prog.s --format dos33 --org 0x0800 -o prog.b
```
Supported directives: `.org <addr>`, `SYM = <expr>` / `.equ SYM, <expr>`, `.byte` (bytes, `'c'`, `"str"`), `.word` (16-bit expressions, `+`/`-` offsets, `--reloc` fixups), `.res <count>`, `.asciiz "..."`, `.asciihb "..."`, `.ascii "..."`, `.setcpu "6502"|"65C02"` (sets ISA, quotes optional; unknown value is an error; explicit `--cpu` overrides it; 65C02-only opcodes are rejected under 6502), `.opt <0..3>` (assembler optimization bitmask, whole-file: `1` = peephole — same-operand `STA`/`LDA`-family reload elimination and `PHA`/`PLA` pair cancellation; `2` = shrink — `Bcc`-over-`JMP` collapse with condition inversion and `JMP`-to-next-item deletion; `3` = both; default `0` = literal encoding; applied after pass 1 over the item list, never touching or crossing data/`.org` items; invalid values are an error; see `tests/test_opt.s`), `.reloc_split` (records the next instruction's operand byte as a reloc split when assembling with `--reloc`; emitted by the compiler's reloc ASM output), `.export`, `.import`, `.segment`, labels (`loop:`), and all 6502/65C02 addressing modes (`#imm`, `#<expr`, `#>expr`, `zp`, `zp,X`, `zp,Y`, `abs`, `abs,X`, `abs,Y`, `(zp,X)`, `(zp),Y`, `(zp)`, `(abs)`, `rel`, `A`).

### CPU Variants (`inc_cxcc/cpus.tini`)
Machine profiles select a CPU by name (`cpu=` in `[machine]`); `--cpu <name>` overrides it. `cpus.tini` entries are named after **chip variants** (never systems — systems live in the machine profiles): the chip with the fullest instruction set is the root/default (every mnemonic enabled), and each variant defines `base=<other>` (inherit that set, chains allowed, depth ≤ 8) plus `disable=<MNEM,...>` for the instructions it **drops**. Shipped chips: `rockwell` (R65C02 full CMOS set incl. bit ops — the default), `65c02` (same full set), `6502` (drops all CMOS-only mnemonics), and `2a03` (6502 with `disable=SED,CLD` — no decimal mode). The `6502`↔`65C02` *form* delta (`INC A`, `BIT #$imm`, `(zp)` indirect, `JMP (abs,X)`, …) remains enforced by the assembler based on the resolved family (walked from `base=` to `6502`/`65c02`); `disable=` adds mnemonic-level flips on top. Unknown CPU names and unknown `disable=` mnemonics are hard errors. Precedence: CLI `--cpu` > profile `cpu=` > `.setcpu` (explicit `--cpu` also locks `.setcpu`). See `tests/test_cpus.s`.

### Profile Output Header/Footer Blocks
A machine profile may carry raw asm blocks under `[output/<format>/header]` and `[output/<format>/footer]` (the tINI parser captures these sections verbatim as a `$text` value). For `--format asm` the header is emitted after the machine equates and directly before the compiled code, and the footer after all code/data — e.g. `inc_cxcc/profiles/nes.tini` wraps output in a 16-byte iNES header plus `.org $8000` code and `$FFFA` vectors (`.word _start` resolves in the assembled output). Blocks are currently emitted for `asm` output only (a warning is printed if a profile defines them for another format and they would be ignored); direct `bin` container support is planned. `--rom` images never receive the footer (hardware vectors are emitted instead).

---

## 7. Examples

### Recursion & Multi-Parameter Frames
```c
#include <stdio.h>

int fact(int n) {
    if (n <= 1) return 1;
    return n * fact(n - 1);
}

int sum3(int a, int b, int c) {
    return a + b + c;
}

int main() {
    printf("%d\n", sum3(fact(5), 10, 20));
    return 0;
}
```

### Indirect Jump Table (`OP_CALL_IND`)
```c
int add1(int x) { return x + 1; }
int sub1(int x) { return x - 1; }

int main() {
    int (*ops[2])(int) = { add1, sub1 };
    return ops[0](41); // returns 42
}
```
