# Benchmark corpus (`bench/`)

Portable 6502 C corpus for size/cycle comparison against cc65, llvm-mos,
Oscar64, and SDCC. Programs are pure compute (no stdio, no I/O), so a
binary's whole size is startup + runtime lib + code, and cycle counts
are reproducible on any 6502 emulator by running to `main`'s return.

| File | Work | Expected `main` return |
| :--- | :--- | :--- |
| `01_hello.c` | build `"Hello, World!"`, checksum chars | 1129 |
| `02_fmt_int.c` | hand-rolled decimal formatting of 12345, -727 | 460 |
| `03_sieve.c` | sieve of Eratosthenes below 100 | 25 |
| `04_struct_idx.c` | struct values + indexed arrays | 450 |
| `05_str_sort.c` | bubble sort of 8 string literals | 25041 |

Dialect notes (common denominator across compilers):

- C89-style declarations; `int` is 16-bit everywhere here, so values
  stay in range (no `123456` literals).
- No `printf`/`puts` (runtime lib cost would dominate); formatting and
  string compare are hand-rolled.
- No struct arrays or double subscripts (`words[0][0]`): cxc-c's parser
  does not accept those forms (`tests/test_struct.c` covers the subset
  it does accept). Corpus code uses temporaries instead.

## Running on a laptop

```sh
sh bench/run_bench.sh   # builds with every compiler found, prints sizes
```

Requires per column: cxc-c (`./build/bin/cxc-c` or `$CXC`), `cl65`
(cc65), `mos-clang` (llvm-mos), `oscar64`, `sdcc`. Missing tools are
skipped (`-` in the table). Caveats: cc65 builds for the `apple2`
target at $0800; Oscar64 targets the C64; llvm-mos output is
objcopy'd from ELF to raw binary. Whole-bin sizes therefore include
each toolchain's startup/lib overhead under its own config.

Cycle counts: cxc-c columns in `RESULTS-cxc.txt` were measured on an
NMOS 6502 core harness (`--cpu 6502` builds; corpus is NMOS-clean).
On the laptop, run each `$0800` binary on cx65 (copy to a local
`_emu.bin` name first — cx65's dispatch matches `.c` substrings in
absolute cache paths) and compare runtimes/cycles from the emulator.

## cxc-c reference numbers

See `RESULTS-cxc.txt` (65C02 whole-bin sizes at -O0/-O2 plus NMOS
cycle counts at -O0/-O2). The `## Benchmarks` tables in the top-level
`README.md` are from the separate external `cx.vs.others` corpus and
are left as-is until laptop numbers for this corpus are collected.
