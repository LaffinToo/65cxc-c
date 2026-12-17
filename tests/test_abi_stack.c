// tests/test_abi_stack.c -- HIMEM/LOMEM Stack ABI, Recursion, Multi-Param & char/int Promotion

int mul(int x, int y) {
    int acc = 0;
    int i = 0;
    while (i < y) {
        acc = acc + x;
        i++;
    }
    return acc;
}

int fact(int n) {
    if (n <= 1) {
        return 1;
    }
    return mul(n, fact(n - 1));
}

int sum5(int a, char b, int c, char d, int e) {
    int t = a + b;
    t = t + c;
    t = t + d;
    return t + e;
}

int main() {
    char c1 = 200;
    char c2 = 100;
    char s8 = c1 + c2;    // 8-bit: 44
    int s16 = c1 + c2;    // 16-bit: 300
    int f5 = fact(5);     // 120
    int hexv = $000A;     // 10
    int tot = sum5(f5, s8, s16, hexv, 1); // 120 + 44 + 300 + 10 + 1 = 475

    if (tot == 475 && s16 != 44 && s8 < 100 && s16 >= 300 && s16 > 299) {
        println(tot);
    } else {
        println(0);
    }
    return tot;
}
