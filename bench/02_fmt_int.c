/* 02_fmt_int.c - hand-rolled decimal integer formatting (no printf).
   Returns checksum of the formatted strings for 12345 and -727.
   Note: int is 16-bit on all target compilers here; values stay in range. */
char buf[16];

static int fmt_int(int v, char *out)
{
    char rev[10];
    int n = 0;
    int len = 0;
    int neg = 0;
    if (v < 0) {
        neg = 1;
        v = -v;
    }
    if (v == 0)
        rev[n++] = '0';
    while (v > 0) {
        rev[n++] = (char)('0' + (v % 10));
        v = v / 10;
    }
    if (neg)
        out[len++] = '-';
    while (n > 0)
        out[len++] = rev[--n];
    out[len] = 0;
    return len;
}

static int checksum(char *s)
{
    int sum = 0;
    int i;
    for (i = 0; s[i] != 0; i = i + 1)
        sum = sum + s[i];
    return sum;
}

int main(void)
{
    int a = fmt_int(12345, buf);
    int ca = checksum(buf);
    int b = fmt_int(-727, buf);
    int cb = checksum(buf);
    return ca + cb; /* 255 + 205 = 460 (lengths a=5, b=4) */
}
