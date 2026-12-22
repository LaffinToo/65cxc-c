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
# bench/RESULTS-cxc.txt; laptop runs in bench/RESULTS-laptop.txt.
# Compare whole-bin sizes only with care: each
# toolchain's startup/lib overhead and target config differ (cc65
# apple2 starts at $0800 with its runtime; Oscar64 targets C64).
# Detection also knows the laptop names/layouts from cx.vs.others:
# ../oscar64/bin/oscar64 -tm=c64 -tf=bin -Os -n -i=<inc>,
# /opt/llvm-mos/bin/clang --config mos-apple2.cfg -Os -flto,
# sdcc -mmos65c02 --opt-code-size --code-loc 0x0800 --data-loc 0x0200
# (size = sum of .ihx data-record bytes), cl65 -t apple2 -Osir.
set -u
cd "$(dirname "$0")/.." || exit 1
mkdir -p bench/out

CXC=${CXC:-./build/bin/cxc-c}
[ -x "$CXC" ] || CXC=$(command -v cxc-c || true)
[ -n "$CXC" ] || CXC=./build/bin/cxc-c
[ -x "$CXC" ] || { [ -x "$CXC.exe" ] && CXC="$CXC.exe"; }
CL65=$(command -v cl65 || true)
[ -n "$CL65" ] || { [ -x "$HOME/Documents/Projects/cc65/bin/cl65" ] && CL65="$HOME/Documents/Projects/cc65/bin/cl65"; }
[ -n "$CL65" ] || { [ -x ../cc65/bin/cl65 ] && CL65=../cc65/bin/cl65; }
SDCC=$(command -v sdcc || true)
MOS=""
MOS_CFG=""
if p=$(command -v mos-clang 2>/dev/null) && [ -n "$p" ]; then
    MOS=$p
elif [ -x /opt/llvm-mos/bin/clang ] && [ -f /opt/llvm-mos/bin/mos-apple2.cfg ]; then
    MOS=/opt/llvm-mos/bin/clang; MOS_CFG=/opt/llvm-mos/bin/mos-apple2.cfg
elif [ -x ../llvm-mos/bin/clang ] && [ -f ../llvm-mos/bin/mos-apple2.cfg ]; then
    MOS=../llvm-mos/bin/clang; MOS_CFG=../llvm-mos/bin/mos-apple2.cfg
fi
OSCAR=""
if [ -x ../oscar64/bin/oscar64 ]; then
    OSCAR=../oscar64/bin/oscar64
else
    for c in oscar64 oscar64-tm-c64-tf-bin; do
        p=$(command -v "$c" 2>/dev/null || true)
        if [ -n "$p" ]; then OSCAR=$p; break; fi
    done
    [ -z "$OSCAR" ] && [ -x ../oscar64/bin/oscar64-tm-c64-tf-bin ] && OSCAR=../oscar64/bin/oscar64-tm-c64-tf-bin
    [ -z "$OSCAR" ] && [ -x ../../oscar64/bin/oscar64-tm-c64-tf-bin ] && OSCAR=../../oscar64/bin/oscar64-tm-c64-tf-bin
fi
OSCAR_INC=""
case "$OSCAR" in
    */bin/*) OSCAR_INC="$(dirname "$OSCAR")/../include" ;;
esac
# SDCC putchar stub (cx.vs.others form); bench corpus needs no stdio,
# but linking the stub matches that harness exactly.
if [ -n "$SDCC" ]; then
    printf 'int putchar(int c) { return c; }\n' > bench/out/sdcc_putchar.c
    sdcc -mmos65c02 --opt-code-size -c bench/out/sdcc_putchar.c -o bench/out/sdcc_putchar.rel >/dev/null 2>&1 || true
fi

size_of() {
    if [ -f "$1" ]; then wc -c < "$1" | tr -d ' '; else printf '-'; fi
}

# SDCC column = sum of Intel HEX data-record (type 00) byte counts,
# matching cx.vs.others audit. Portable awk (no strtonum dependence).
size_of_ihx() {
    if [ -f "$1" ]; then
        awk 'function h2(s,   v,i,c){v=0; s=tolower(s); for(i=1;i<=length(s);i++){c=substr(s,i,1); v=v*16+((c>="0"&&c<="9")?c+0:index("abcdef",c)+9)} return v} /^:/{if(h2(substr($0,8,2))==0) s+=h2(substr($0,2,2))} END{print s+0}' "$1"
    else
        printf '-'
    fi
}

printf '%-16s %10s %10s %10s %10s %10s %10s\n' "test" "cxc-O0" "cxc-O2" "cc65-O" "llvm-mos" "oscar64" "sdcc"
for src in bench/01_hello.c bench/02_fmt_int.c bench/03_sieve.c bench/04_struct_idx.c bench/05_str_sort.c; do
    name=$(basename "$src" .c)
    rm -f "bench/out/$name".*.bin "bench/out/$name".*.prg "bench/out/$name".*.ihx "bench/out/$name".*.elf 2>/dev/null

    if [ -n "$CXC" ]; then
        "$CXC" "$src" --format bin --cpu 65c02 -o "bench/out/$name.cxc_o0.bin" >/dev/null 2>&1
        "$CXC" "$src" --format bin --cpu 65c02 -O2 -o "bench/out/$name.cxc_o2.bin" >/dev/null 2>&1
    fi
    if [ -n "$CL65" ]; then
        # cx.vs.others form: cl65 -t apple2 -Osir
        "$CL65" -t apple2 -Osir -o "bench/out/$name.cc65.bin" "$src" >/dev/null 2>&1
    fi
    if [ -n "$MOS" ]; then
        # llvm-mos: clang --config mos-apple2.cfg -Os -flto outputs a flat
        # .bin directly (cx.vs.others form). Plain mos-clang links an ELF;
        # objcopy that to raw binary.
        if [ -n "$MOS_CFG" ]; then
            "$MOS" --config "$MOS_CFG" -Os -flto -o "bench/out/$name.mos.bin" "$src" >/dev/null 2>&1
        elif "$MOS" -Os -flto -o "bench/out/$name.mos.elf" "$src" >/dev/null 2>&1; then
            if command -v llvm-objcopy >/dev/null 2>&1; then
                llvm-objcopy -O binary "bench/out/$name.mos.elf" "bench/out/$name.mos.bin" 2>/dev/null || cp "bench/out/$name.mos.elf" "bench/out/$name.mos.bin"
            else
                cp "bench/out/$name.mos.elf" "bench/out/$name.mos.bin"
            fi
        fi
    fi
    if [ -n "$OSCAR" ]; then
        # cx.vs.others form: oscar64 -tm=c64 -tf=bin -Os -n -i=<inc> -o=<out>
        if [ -n "$OSCAR_INC" ]; then
            "$OSCAR" -tm=c64 -tf=bin -Os -n "-i=$OSCAR_INC" "-o=bench/out/$name.oscar.bin" "$src" >/dev/null 2>&1 || \
            "$OSCAR" "-o=bench/out/$name.oscar.bin" "$src" >/dev/null 2>&1
        else
            "$OSCAR" "-o=bench/out/$name.oscar.bin" "$src" >/dev/null 2>&1
        fi
    fi
    if [ -n "$SDCC" ]; then
        # cx.vs.others form first, with putchar stub; fallback for older SDCC.
        # Column size = .ihx data-record payload bytes (size_of_ihx).
        if ! sdcc -mmos65c02 --opt-code-size --code-loc 0x0800 --data-loc 0x0200 "$src" bench/out/sdcc_putchar.rel -o "bench/out/$name.sdcc.ihx" >/dev/null 2>&1; then
            sdcc -mmos6502 --model-large -o "bench/out/$name.sdcc.ihx" "$src" >/dev/null 2>&1
        fi
    fi

    printf '%-16s %10s %10s %10s %10s %10s %10s\n' "$name" \
        "$(size_of bench/out/$name.cxc_o0.bin)" \
        "$(size_of bench/out/$name.cxc_o2.bin)" \
        "$(size_of bench/out/$name.cc65.bin)" \
        "$(size_of bench/out/$name.mos.bin)" \
        "$(size_of bench/out/$name.oscar.bin)" \
        "$(size_of_ihx bench/out/$name.sdcc.ihx)"
done
