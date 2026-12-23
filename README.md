# cxc-c (Community Edition)

*Rusty on 6502, fluent in C. Built an HLA, and it snowballed into a C compiler.*

A lightweight, standalone C compiler targeting the MOS 6502/65C02 microprocessor and Apple II (DOS 3.3/ProDOS).

`cxc-c` is a 2-pass compiler engine with a built-in multi-pass IR optimizer and a compact table-driven 6502/65C02 backend. It compiles a practical subset of C directly to 6502 assembly, raw binaries, or Apple II DOS 3.3/ProDOS binaries without external runtime dependencies.

---

## History & Why `cxc-c` Exists

It had been a while since I last coded in 6502 assembly, though I was still comfortable in C. That's what kicked off **`65cxc`** (`CxC`)—a high-level assembler with C-like syntax and very little abstraction, built to emit native 6502/65C02 opcodes directly.

Since it already shared the same 256-entry opcode table as my **`cx65`** emulator — one table generation feeding both the assembler and, eventually, the compiler backend — the next thought was simple: *why not try implementing a small subset of C99 on top of it too?*

The early versions were tiny and light on features, mostly serving as a sanity check to see if `CxC` was expressive enough to write a compiler in itself (`cxc-c.cxc`). Once the answer turned out to be **yes**, development expanded into the host-side **`cxc-c`** compiler—keeping the same radical simplicity all the way through: no linker, no `.o` files, no intermediate artifacts, and standard library routines included directly as source in the headers (`#include "libsrc/stdio.c"` style). From there, the natural next question was how it stacks up against the established 6502 C toolchains—which led to the benchmarks below.

---

## Features

- **Direct Targets**:
  - MOS 6502 / 65C02 assembly source (`.s`)
  - Raw binary (`.bin`)
  - Apple II DOS 3.3 binary (`.b`) with standard header and entry vectors (apple2 profile)
  - Apple II ProDOS SYS binary (`--format prodos`, apple2 profile only)
- **Built-in Optimizer (`-O`, `-O1`, `-O2`) & Multi-CPU Template Backend (`tpl_65xx.def`)**:
  - Unconditional reachability-seeded DCE (runs even at `-O0`) with an O(1) branch-target map
  - Declarative `#fnlower <name> ... #endfnlower` call-tier lowering (e.g., `printf` -> `fputs`/`printfs`/`printi`/`printl` in `inc_cxcc/stdio.h` under `__CXC_C__`)
  - Data-driven IR template fusion (`OP_BR_EQ..OP_BR_SGE` compare-branch elimination, `NOT` inversion, ALU identity folding), constant folding, and power-of-two strength reduction
  - Single-source X-macro multi-CPU manifest (`tpl_65xx.def` for `6502` and `65c02`), sliding-window ASM optimizer (`STA/LDA` and `PHA/PLA` elimination), fixpoint dead-code/fallthrough compression (`compress_code_buf`), a final worst-case branch-encoding resolution pass (`resolve_branch_encodings`: `Bcc`/`BRA` compaction with plain-rel8 recomputation), and automatic template + `(zp_sp),Y` stack-frame outlining
- **HIMEM/LOMEM Downward Stack ABI & Language Capabilities**:
  - Configurable `HIMEM`/`LOMEM` downward-growing `(zp_sp),Y` stack frames supporting local arrays, arbitrary parameters, and full recursion, plus `LOMEM` `malloc`/`free`
  - Types: `char` (8-bit), `int` (16-bit), `long` (32-bit), `typedef`, `enum`, `static` locals, pointers, arrays, `struct`, `sizeof`
  - Control flow & expressions: `break`, `continue`, `switch`/`case`/`default`, `do...while`, ternary `?:`, comma `,`, compound assignments (`*=`, `/=`, `%=`, `<<=`, `>>=`, etc.), signed/unsigned 16-bit and 32-bit comparisons
  - Indirect function calls (`fp()`) and function jump tables (`op_vec[idx]()`) via `OP_CALL_IND` and `rts_tramp`
  - Zero-page binding: `__zp`, `__at(addr)`, `$`-prefixed hex literals (`$0C00`)
  - `++`/`--` and inline assembly (`asm("...")`, `__asm__("...")`, `#asm`/`#endasm`)
  - Standard preprocessor: `#include`, `#define` (object-like and function-like macros), `#undef`, `#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif`, `#asm`/`#endasm`, `#fnlower`/`#endfnlower`
  - Machine profiles: `--profile <apple2[/raw|dos33|prodos]|c64|bbc|raw>` (`inc_cxcc/profiles/*.tini`; `machine/*.h` kept for explicit `#include <machine/name.h>` sources), `--cpu <6502|65c02>`, and `--string-hb` (`.asciihb`, `_CXC_C_STRING=1`)
  - Granular standard headers in `inc_cxcc/` (`stdio.h`, `string.h`, `stdlib.h`, `ctype.h`, `math.h` backed by `inc_cxcc/libsrc/*.c`, plus `stdint.h`, `stdbool.h`, `stddef.h`, `limits.h`, `errno.h`, `stdarg.h`)
  - Standalone 2-pass 6502/65C02 mini-assembler (`--assemble` or `.s`/`.asm` inputs) and multi-file `.c` CLI compilation
  - Relocatable code: `--reloc` runtime delta relocation
  - ROM generation: `--rom`, `--rom-size` with hardware vectors ($FFFA..$FFFF)
  - Subroutine mode: `--routine` (callable routine with RTS)
  - Packet data placement: `--data front|end|ext` with `--data-addr` for external data

---

## Directory Layout

```
65cxc-c/
├── inc_cxcc/          # Target C standard headers + libsrc (headers-include-src), profiles/*.tini, machine/*.h
├── include/           # Host C99 compiler headers (clcl/, sys/, cxc/)
├── src/               # Host compiler implementation (Pure C99)
├── tests/             # Test suite covering language features and targets
└── Makefile           # Build system for GCC and TCC
```

---

## Building

### Prerequisites
- Any C99 compiler (GCC, Clang, or TCC)
- GNU Make

### Compilation
```bash
make
```

### Running Tests
```bash
make test
```

### 65C02 Execution Validation (cx65 oracle)
```bash
make valid65
```
Compiles selected tests + the `bench/` corpus with `--cpu 65c02` and
executes them on cx65 (65C02 core; ROM at `$D000+`). Computed values
are validated by `test_valid65`'s single-string `V65OK 80 55 150 100
52 25` print (numeric `println` output goes through COUT to cx65's
emulated screen, not host stdout); other printing tests check their
string prefixes + exit code, and `bench/` programs are exit-code
smoke runs. `test_libsrc` is compile/round-trip only (its
`getchar()` would block the emulator). Without cx65/ROM it degrades
to the same compile + round-trip checks.

---

## Command-Line Usage

```
cxc-c <input.c|input.s> [extra.c ...] [options]

Modes:
  --assemble           Assemble standalone 6502/65C02 .s/.asm source (auto-detected)
                       (default mode: compile .c input(s) to the selected format)

Machine Profiles & Target:
  --profile <name>     Machine profile (tINI): apple2[/raw|dos33|prodos] (default), c64, bbc, raw
                       Format availability is profile-scoped: only apple2 defines
                       dos33/prodos subsections; c64, bbc, and raw are raw-only.
  --cpu <isa>          Target CPU (6502, 65c02, or a cpus.tini variant such as 2a03; overrides profile cpu=)
  --string-hb          Emit high-bit-terminated strings (.asciihb, _CXC_C_STRING=1)

Output Formats:
  --format asm         Emit MOS 6502/65C02 assembly (.s)
  --format bin         Emit raw binary (.bin)
  --format dos33       Emit Apple II DOS 3.3 binary (.b) (apple2 profile only)
  --format prodos      Emit Apple II ProDOS SYS binary (apple2 profile only)
  -o, --out <path>     Output file path

Optimization:
  -O0                  Disable IR/ASM optimizations (unconditional DCE still runs)
  -O, -O1              Basic constant folding & optimization passes
  -O2                  Full multi-pass IR + ASM + compression + outlining pipeline

Configuration:
  --org <addr>         Origin load address (default: 0x0800)
  --zp-lomem <addr>    Zero-page LOMEM pointer (default: 0x69)
  --zp-sp <addr>       Zero-page stack pointer (default: 0x6F)
  --zp-himem <addr>    Zero-page HIMEM pointer (default: 0x73)
  --himem <addr>       Default HIMEM stack top (default: 0x9600)
  --rom                Generate EPROM image with hardware vectors ($FFFA..$FFFF)
  --data <mode>        Packet data placement: front (default) | end | ext
  --data-addr <addr>   External data address for --data ext
  --rom-size <size>    ROM size: 4k, 8k, 12k, 16k, 32k
  --routine            Emit callable subroutine without STP
  --reloc              Emit self-relocating binary
  -I <dir>             Add include search directory
```

---

## Benchmarks (`cx.vs.others`, 65C02 `--format bin`)

### Output Size

| Test (65c02) | `cxc-c` (`-O0`) | `cxc-c` (`-O2`) | Oscar64 | llvm-mos | SDCC | cc65 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `01_hello` | **162 B** | **162 B** | 4203 B | 215 B | 2730 B | 3107 B |
| `02_fmt_int` | 2757 B | **2163 B** | 4204 B | 3957 B | 2775 B | 3183 B |
| `03_sieve` | 3206 B | **2537 B** | 4259 B | 4205 B | 2903 B | 3364 B |
| `04_struct_idx` | 3364 B | **2717 B** | 4299 B | 4103 B | 3078 B | 3581 B |
| `05_str_sort` | 1396 B | 1172 B | **478 B** | 571 B | 744 B | 1893 B |

### Compile Time (avg of 5 runs, `CPU=65c02`)

| Test (65c02) | `cxc-c` (`-O2`) | Oscar64 | llvm-mos | SDCC | cc65 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `01_hello` | **319.6 ms** | 2867.2 ms | 1240.2 ms | 567.4 ms | 484.4 ms |
| `02_fmt_int` | **484.5 ms** | 2441.3 ms | 1293.0 ms | 587.8 ms | 497.6 ms |
| `03_sieve` | 533.8 ms | 2452.6 ms | 1315.6 ms | 823.8 ms | **481.3 ms** |
| `04_struct_idx` | 502.6 ms | 2435.8 ms | 1625.6 ms | 1150.2 ms | **483.3 ms** |
| `05_str_sort` | 453.8 ms | **356.6 ms** | 1349.4 ms | 1053.7 ms | 483.0 ms |

### Reproducible in-tree corpus (`bench/`)

Portable C89-subset corpus in `bench/` (pure compute, no stdio) builds under cxc-c / cc65 / llvm-mos / Oscar64 / SDCC. cxc-c reference sizes/cycles: `bench/RESULTS-cxc.txt`. On a machine with the other toolchains installed, `sh bench/run_bench.sh` prints the comparison size table. See `bench/README.md`.
### Toolchain Footprint (Minimal 6502 Target Install)

| Compiler | Binary / Tools | Headers & Libs | Total Size |
| :--- | :--- | :--- | :--- |
| `65cxc-c` (stripped) | **234.5 KB** (`240,128 B`) | **17.4 KB** | **~252 KB** |
| `65cxc-c` (unstripped) | 373.2 KB | 17.4 KB | 390.6 KB |
| SDCC (6502) | 8.68 MB | 3.72 MB | 12.40 MB |
| Oscar64 | 18.53 MB | 447.0 KB | 18.96 MB |
| cc65 | 5.78 MB | 80.30 MB | 86.09 MB |
| llvm-mos | 876.72 MB | 13.33 MB | 890.04 MB |

---

## Documentation

- [Quickstart Guide](docs/QUICKSTART.md)
- [Compiler & Language Reference Manual](docs/MANUAL.md)
- [Changelog](CHANGELOG.md)

---

## License

MIT License. Copyright (c) 2026 Luis Espinoza.
