#!/bin/sh
# run_bench.sh - build bench/*.c with every available 6502 C compiler and
# print a whole-binary size table. Missing compilers are skipped.
#
# Usage (laptop with cc65 / llvm-mos / Oscar64 / SDCC installed):
#   sh bench/run_bench.sh
# Optional overrides:
#   CXC=/path/to/cxc-c sh bench/run_bench.sh
#
# cxc-c reference numbers (65C02 sizes + NMOS cycle counts) live in
# bench/RESULTS-cxc.txt. Compare whole-bin sizes only with care: each
# toolchain's startup/lib overhead and target config differ (cc65
# apple2 starts at $0800 with its runtime; Oscar64 targets C64).
set -u
cd "$(dirname "$0")/.." || exit 1
mkdir -p bench/out

CXC=${CXC:-./build/bin/cxc-c}
[ -x "$CXC" ] || CXC=$(command -v cxc-c || true)
CL65=$(command -v cl65 || true)
MOS=$(command -v mos-clang || true)
OSCAR=$(command -v oscar64 || true)
SDCC=$(command -v sdcc || true)

size_of() {
    if [ -f "$1" ]; then wc -c < "$1" | tr -d ' '; else printf '-'; fi
}

printf '%-16s %10s %10s %10s %10s %10s %10s\n' "test" "cxc-O0" "cxc-O2" "cc65-O" "llvm-mos" "oscar64" "sdcc"
for src in bench/01_hello.c bench/02_fmt_int.c bench/03_sieve.c bench/04_struct_idx.c bench/05_str_sort.c; do
    name=$(basename "$src" .c)
    rm -f "bench/out/$name".*.bin "bench/out/$name".*.prg 2>/dev/null

    if [ -n "$CXC" ]; then
        "$CXC" "$src" --format bin --cpu 65c02 -o "bench/out/$name.cxc_o0.bin" >/dev/null 2>&1
        "$CXC" "$src" --format bin --cpu 65c02 -O2 -o "bench/out/$name.cxc_o2.bin" >/dev/null 2>&1
    fi
    if [ -n "$CL65" ]; then
        cl65 -t apple2 --cpu 65C02 -O -o "bench/out/$name.cc65.bin" "$src" >/dev/null 2>&1
    fi
    if [ -n "$MOS" ]; then
        # llvm-mos: mos-clang links an ELF by default; objcopy to raw binary.
        if mos-clang -Os -o "bench/out/$name.mos.elf" "$src" >/dev/null 2>&1; then
            if command -v llvm-objcopy >/dev/null 2>&1; then
                llvm-objcopy -O binary "bench/out/$name.mos.elf" "bench/out/$name.mos.bin" 2>/dev/null
            else
                cp "bench/out/$name.mos.elf" "bench/out/$name.mos.bin"
            fi
        fi
    fi
    if [ -n "$OSCAR" ]; then
        oscar64 "-o=bench/out/$name.oscar.prg" "$src" >/dev/null 2>&1
    fi
    if [ -n "$SDCC" ]; then
        # SDCC mos6502 port (newer SDCC): hex output; size = .ihx payload is
        # not a raw bin, so this column is indicative only where supported.
        sdcc -mmos6502 --model-large -o "bench/out/$name.sdcc.ihx" "$src" >/dev/null 2>&1
        [ -f "bench/out/$name.sdcc.ihx" ] && cp "bench/out/$name.sdcc.ihx" "bench/out/$name.sdcc.bin"
    fi

    printf '%-16s %10s %10s %10s %10s %10s %10s\n' "$name" \
        "$(size_of bench/out/$name.cxc_o0.bin)" \
        "$(size_of bench/out/$name.cxc_o2.bin)" \
        "$(size_of bench/out/$name.cc65.bin)" \
        "$(size_of bench/out/$name.mos.bin)" \
        "$(size_of bench/out/$name.oscar.prg)" \
        "$(size_of bench/out/$name.sdcc.bin)"
done
