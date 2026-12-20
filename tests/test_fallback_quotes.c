// tests/test_fallback_quotes.c - Tests quoted fallback include ("math.h") resolved via inc_cxcc/math.h
#include "math.h"

int main(void) {
    int res = square(7);
    print("square(7) = ");
    println(res);
    return 0;
}
