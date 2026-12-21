/* test_eq_branch.c - regression: indexed ==1 counting under -O1/-O2.
   Window Rule 3 (Bcc +3;JMP -> Bcc rel8) deleted the JMP that the
   lo-byte BNE of a fused BR_NE (emit_br_eq_ne) targeted, landing it
   on the body instead of the loop increment - every element counted.
   Expected return 22 (2 char-array flags + 2 int-array flags). */
char flags[4];
int iflags[4];

int main() {
    flags[0] = 1; flags[1] = 0; flags[2] = 1; flags[3] = 0;
    iflags[0] = 1; iflags[1] = 0; iflags[2] = 1; iflags[3] = 0;
    int c = 0;
    for (int i = 0; i < 4; i = i + 1) if (flags[i] == 1) c = c + 1;
    int d = 0;
    for (int i = 0; i < 4; i = i + 1) if (iflags[i] == 1) d = d + 1;
    return c * 10 + d;
}
