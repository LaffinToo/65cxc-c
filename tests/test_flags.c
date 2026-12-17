// tests/test_flags.c - Test Status Flag and Bit Branch Optimization
int test_status_flags(char flags) {
    if (flags & 0x01) {
        return 1;
    }
    if (!(flags & 0x80)) {
        return 2;
    }
    return 0;
}

int main() {
    int res = test_status_flags(0x81);
    print(res);
    return res;
}
