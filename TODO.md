# 65cxc-c TODO

All planned `1.11.0` items are complete:

- [x] **1. Compound Expressions, Postfix Chaining & Comma Operator** (`|=`, `&=`, `^=`, `<<=`, `>>=`, `*=`, `/=`, `%=`, `arr[i].member`, `(expr)->member`, `long_arr[i] = val`, comma `,`, multi-var declarations)
- [x] **2. HIMEM Local Stack Arrays & LOMEM Heap (`malloc`/`free`)** (local arrays on `(zp_sp),Y`; `malloc`/`free` on `zp_lomem` in `inc_cxcc/stdlib.h`)
- [x] **3. Decouple `printl` / 32-bit `long` Helpers from `printi` in `inc_cxcc/stdio.h`** (`printi` has zero 32-bit dependencies; pruned by DCE)
- [x] **4. Multi-File `.c` & `.clib` Compilation** (multiple `.c` / `.clib` CLI inputs composed into the unified preprocessing/DCE pipeline)
- [x] **5. Function-Like Preprocessor Macros & `stdarg.h`** (`#define F(a, b) ...` + `va_start`/`va_end` in `inc_cxcc/stdarg.h`)
- [x] **6. Complete `sizeof(...)` & `static` Locals** (`sizeof(struct/long/typedef)` and persistent `static` locals)
- [x] **7. Remove Legacy Built-In Header Skip Fallback in `c_preprocessor.c`** (removed silent skip for `stdint.h`/`stdbool.h`/`stddef.h`)
