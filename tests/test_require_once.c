// tests/test_require_once.c - Tests that duplicate #include is handled like require_once
#include <math.h>
#include <math.h>

int main(void) {
    int res = square(9);
    print("square(9) = ");
    println(res);
    return 0;
}
