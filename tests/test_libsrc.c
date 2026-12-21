/* libsrc execution exercise: stdio/string/stdlib/ctype/math on CPU. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

int main(void) {
    char buf[32];
    char buf2[32];
    char nb[16];
    unsigned int umax = 65535;
    long lv = -123456L;
    unsigned long uv = 123456L;
    int i;
    int sum;

    /* --- stdio: putchar/puts/fputs --- */
    putchar('A');
    puts("bc");
    fputs("de");
    putchar('\n');

    /* --- printf family --- */
    printf("%d %i %u %x %c %%\n", -42, 7, 40000, 171, 'Z');
    printf("%s=%d\n", "x", -1);
    printf("%ld %lu %lx\n", lv, uv, uv);
    printi("%d-%s\n", 9, "io");
    printfs("%s!\n", "hi");
    printl("%ld\n", lv);
    putd(0 - 32767 - 1);
    putchar('|');
    putu(umax);
    putchar('|');
    puthex8(171);
    putchar('|');
    puthex16(171);
    putchar('|');
    putul(uv);
    putchar('|');
    putl(lv);
    putchar('|');
    puthex32(uv);
    putchar('\n');

    /* --- string --- */
    printf("%d\n", strcpy(buf, "hello") == buf);
    printf("%d\n", strlen("hello world"));
    printf("%d %d %d\n", strcmp("abc", "abc"), strcmp("abc", "abd"), strcmp("b", "a"));
    memset(buf2, 'x', 4);
    buf2[4] = 0;
    puts(buf2);
    memcpy(buf2, "yz", 3);
    puts(buf2);

    /* --- stdlib: abs/atoi/itoa/utoa --- */
    printf("%d %d %d\n", abs(0 - 5), abs(5), abs(0));
    printf("%d %d %d\n", atoi("  -123x"), atoi("+42"), atoi("007"));
    printf("%s ", itoa(0 - 12345, nb));
    printf("%s ", itoa(0, nb));
    printf("%s\n", utoa(umax, nb));

    /* --- rand/srand deterministic LCG --- */
    srand(42);
    printf("%u %u %u\n", rand(), rand(), rand());

    /* --- malloc/free --- */
    {
        char *p = (char *)malloc(10);
        char *q = (char *)malloc(20);
        char *r;
        if (p == 0 || q == 0) {
            puts("mallocfail");
        } else {
            memset(p, 'A', 10);
            memset(q, 'B', 20);
            sum = 0;
            for (i = 0; i < 10; i++) sum += p[i];
            for (i = 0; i < 20; i++) sum += q[i];
            printf("%d\n", sum);
            free(p);
            free(q);
            r = (char *)malloc(5);
            printf("%d %d\n", r == q, malloc(0) == 0);
            free(r);
        }
    }

    /* --- ctype --- */
    printf("%d%d%d%d%d\n", isdigit('5'), isalpha('z'), isupper('A'), islower('a'), isspace('\t'));
    printf("%c%c\n", toupper('a'), tolower('Z'));

    /* --- math --- */
    printf("%d %d\n", square(7), cube(3));

    /* --- getchar (harness RDKEY shim returns 0) --- */
    printf("gc=%d\n", getchar());

    return 0;
}
