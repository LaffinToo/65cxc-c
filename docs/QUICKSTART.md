# 65cxc-c Quickstart

`65cxc-c` is a C99-subset cross-compiler targeting MOS 6502 and WDC 65C02 systems (Apple II, C64, BBC Micro, and bare-metal targets).

---

## 1. Build & Verify

```powershell
mingw32-make
mingw32-make test
```

The compiler binary is built at `build/bin/cxc-c.exe`.

---

## 2. Your First Program

Create `hello.c`:

```c
#include <stdio.h>

int main(void) {
    printf("Hello 65C02!\n");
    return 0;
}
```

Compile for **Apple II** (65C02, `COUT = $FDED`, high-bit output):

```powershell
.\build\bin\cxc-c.exe hello.c -I inc_cxcc --profile apple2 -O2 --format dos33 -o hello.b
```

Compile for **Commodore 64** (NMOS 6502, `CHROUT = $FFD2`):

```powershell
.\build\bin\cxc-c.exe hello.c -I inc_cxcc --profile c64 -O2 --format bin -o hello.bin
```

Inspect generated **6502/65C02 assembly**:

```powershell
.\build\bin\cxc-c.exe hello.c -I inc_cxcc --profile apple2 -O2 --format asm -o hello.s
```

---

## 3. Multi-File & Library Compilation

Pass multiple `.c` files on the command line — `65cxc-c` composes them into one pipeline so reachability-seeded DCE prunes unused functions across all units:

Target library headers in `inc_cxcc/` include their implementations from `inc_cxcc/libsrc/*.c` (e.g. `<stdio.h>`, `<math.h>`), so including the header is sufficient — no separate library file to pass:

```powershell
.\build\bin\cxc-c.exe main.c math_helpers.c -I inc_cxcc --profile apple2 -O2 --format bin -o app.bin
```

---

## 4. Inline 6502/65C02 Assembly (`#asm` / `#endasm`)

Use `#asm` ... `#endasm` for raw 6502/65C02 code with automatic C parameter, local, Zero-Page, global, and `.local` label resolution:

```c
void out_char(char c) {
    #asm
    lda c
    jsr COUT
    #endasm
}
```

---

## 5. Standalone Mini-Assembler (`.s` / `.asm`)

You can also assemble standalone 6502/65C02 `.s` or `.asm` files directly into `.bin` or Apple II `dos33` (`.b`) binaries:

```powershell
.\build\bin\cxc-c.exe prog.s --format bin -o prog.bin
.\build\bin\cxc-c.exe prog.s --format dos33 -o prog.b
```

Supports `.org`, `.equ` / `SYM = $XXXX`, `.byte`, `.word`, `.res`, `.asciiz`, `.asciihb`, labels, `+`/`-` expressions, `#<` / `#>` byte-split operators, and `--reloc`.

---

## 6. Useful Flags

| Flag | Purpose |
| :--- | :--- |
| `-O2` | Full IR + sliding-window ASM + compression + template outlining |
| `--assemble` | Assemble standalone `.s`/`.asm` source directly (auto-enabled for `.s`/`.asm`) |
| `--profile <name>` | `apple2` (default), `c64`, `bbc`, `raw` |
| `--cpu <6502\|65c02>` | Override target CPU ISA |
| `--string-hb` | High-bit-terminated strings (`.asciihb`, `_CXC_C_STRING=1`) |
| `--org 0x2000` | Set load address |
| `--reloc` | Self-relocating binary |
| `--rom --rom-size 12k` | EPROM image with `$FFFA..$FFFF` vectors |
| `--routine` | Standalone callable subroutine (`RTS` exit) |
| `-I <dir>` | Add include directory (use `-I inc_cxcc` for standard headers) |

See [MANUAL.md](file:///c:/Users/Laffin/Documents/Projects/clcl/65cxc-c/docs/MANUAL.md) for the full language and ABI reference.
