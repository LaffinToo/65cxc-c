// tests/test_missing_header.c - Tests failure when include is not found in local, -I, or -L
#include <nonexistent.h>

int main(void) {
    return 0;
}
