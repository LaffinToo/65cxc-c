// tests/test_fallback.c - Tests fallback include (<math.h>) and companion library inference (lib/math.clib)
#include <math.h>

int main(void) {
    int s = square(5);
    print("square(5) = ");
    println(s);
    return 0;
}
