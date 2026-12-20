// tests/test_fallback.c - Tests fallback include (<math.h>) resolved via inc_cxcc/math.h (header includes libsrc/math.c)
#include <math.h>

int main(void) {
    int s = square(5);
    print("square(5) = ");
    println(s);
    return 0;
}
