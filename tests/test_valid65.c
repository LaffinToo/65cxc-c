/* test_valid65.c - 65C02 execution validation checksum (see Makefile valid65).
   Computes the same values as test_basic/test_fib/test_pointers/test_struct/
   test_zp plus a prime count, formats them into one buffer and prints it as
   a single string. Numeric println() output goes through COUT to the cx65
   emulated screen (not host stdout), so the single-string print is what the
   Makefile grep-checks under cx65. Expected console: V65OK 80 55 150 100 52 25 */
char buf[64];
int pos;
int scores[5];

/* Global array + helper: the test_pointers shape. */
static int sum_scores(int n)
{
    int t = 0;
    int k = 0;
    for (k = 0; k < n; k = k + 1) t = t + scores[k];
    return t;
}

static void app_str(char *s)
{
    int i = 0;
    while (s[i] != 0) {
        buf[pos] = s[i];
        pos = pos + 1;
        i = i + 1;
    }
}

static void app_u16(int v)
{
    char rev[8];
    int n = 0;
    if (v == 0) {
        buf[pos] = '0';
        pos = pos + 1;
        return;
    }
    while (v > 0) {
        rev[n] = (char)('0' + (v % 10));
        n = n + 1;
        v = v / 10;
    }
    while (n > 0) {
        n = n - 1;
        buf[pos] = rev[n];
        pos = pos + 1;
    }
}

static int fib_n(int n)
{
    int a = 0;
    int b = 1;
    int i = 0;
    int nx = 0;
    for (i = 2; i <= n; i = i + 1) {
        nx = a + b;
        a = b;
        b = nx;
    }
    return b;
}

static int prime_count(int max_v)
{
    int cnt = 0;
    int i = 0;
    int j = 0;
    int isp = 0;
    for (i = 2; i < max_v; i = i + 1) {
        isp = 1;
        for (j = 2; j * j <= i; j = j + 1) {
            if (i % j == 0) isp = 0;
        }
        if (isp) cnt = cnt + 1;
    }
    return cnt;
}

struct Point { int x; int y; };
__zp(0x80) int screen_ptr;
uint8_t strobe __at(0x82);
__zp int auto_counter;

int main()
{
    __zp(0x84) int local_zp;
    struct Point p;

    scores[0] = 10; scores[1] = 20; scores[2] = 30; scores[3] = 40; scores[4] = 50;

    p.x = 40; p.y = 60;

    screen_ptr = 0x0400;
    strobe = 0x55;
    auto_counter = 10;
    local_zp = 42;
    screen_ptr += 40;
    strobe = strobe + 1;
    auto_counter = auto_counter + local_zp;

    pos = 0;
    app_str("V65OK ");
    app_u16((15 + 25) * 2);
    buf[pos] = ' '; pos = pos + 1;
    app_u16(fib_n(10));
    buf[pos] = ' '; pos = pos + 1;
    app_u16(sum_scores(5));
    buf[pos] = ' '; pos = pos + 1;
    app_u16(p.x + p.y);
    buf[pos] = ' '; pos = pos + 1;
    app_u16(auto_counter);
    buf[pos] = ' '; pos = pos + 1;
    app_u16(prime_count(100));
    buf[pos] = 0;

    print(buf);
    return 0;
}
