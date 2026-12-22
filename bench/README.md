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

This is NOT `cx.vs.others` (`make audit` there). The in-tree bench lives
in the 65cxc-c project root (the folder containing `bench/`). On the
laptop (MSYS2/UCRT64 shell, paths like `/c/Users/Laffin/...`):

```sh
cd /c/Users/Laffin/Documents/Projects/clcl/65cxc-c
make -j4                                  # builds build/bin/cxc-c.exe if needed
export PATH="/c/Users/Laffin/Documents/Projects/cc65/bin:$PATH"
CXC=./build/bin/cxc-c.exe sh bench/run_bench.sh
```

`CXC=` points at your built cxc-c (omit it if `./build/bin/cxc-c`
already works). Paste the printed size table back.

Requires per column: cxc-c (`$CXC`, default `./build/bin/cxc-c` or
`cxc-c` on PATH), `cl65` (cc65), `mos-clang` (llvm-mos), `oscar64`,
`sdcc`. Missing tools are skipped (`-` in the table). The script also
detects the laptop forms directly (per `cx.vs.others` Makefile):
`../oscar64/bin/oscar64 -tm=c64 -tf=bin -Os -n -i=<inc>`,
`clang --config /opt/llvm-mos/bin/mos-apple2.cfg -Os -flto`,
`cl65 -t apple2 -Osir`, and SDCC `-mmos65c02 --opt-code-size
--code-loc 0x0800 --data-loc 0x0200` + putchar stub (falling back
to `-mmos6502 --model-large`). Caveats: cc65 builds
for the `apple2` target at $0800; Oscar64 targets the C64; llvm-mos
(with the apple2 config) outputs a flat binary directly. Whole-bin sizes therefore
include each toolchain's startup/lib overhead under its own config.
SDCC column is sum of `.ihx` data-record payload bytes (matching
`cx.vs.others` audit).

Cycle counts: cxc-c columns in `RESULTS-cxc.txt` were measured on an
NMOS 6502 core harness (`--cpu 6502` builds; corpus is NMOS-clean).
On the laptop, run each `$0800` binary on cx65 (copy to a local
`_emu.bin` name first — cx65's dispatch matches `.c` substrings in
absolute cache paths) and compare runtimes/cycles from the emulator.

## cxc-c reference numbers

See `RESULTS-cxc.txt` (65C02 whole-bin sizes at -O0/-O2 plus NMOS
cycle counts at -O0/-O2). Laptop runs against this corpus are in
`RESULTS-laptop.txt` (run 1: cxc-c/cc65/SDCC measured, cxc-c matching
`RESULTS-cxc.txt` exactly; run 2 with exact `cx.vs.others` invocations:
cc65 `-Osir`, llvm-mos/Oscar64/SDCC-payload filled except Oscar64 on
`05_str_sort`, error pending). The
`## Benchmarks` tables in the top-level `README.md` are from the
separate external `cx.vs.others` corpus.
