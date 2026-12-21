/* test_global_init.c - scalar global initializers across data modes.
   Exercises FRONT/END/EXT/ROM initializer handling for int, char, and
   32-bit long scalars plus a long array. Compile-gated in Makefile
   step 9 (asm round-trip cmp per mode); execution-verified in the
   wasm harness (FRONT/END/EXT run; ROM image executed at $D000). */
int gi = 300;
char gc = 65;
long gl = 70000L;
long gln = -1L;
long ga[3];

int main(void) {
    int r = gi + gc + (int)(gl % 100000L) + (gl == 70000L ? 1 : 0);
    r += (gln == -1L) ? 2 : 0;
    ga[1] = 123456L;
    r += (int)(ga[1] % 1000L);
    return r;
}
