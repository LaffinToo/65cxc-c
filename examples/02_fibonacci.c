// =============================================================================
// 02_fibonacci.c -- Iterative & Recursive Fibonacci Calculation
// =============================================================================

int fib_iter(int n) {
    int a = 0;
    int b = 1;
    int next_val = 0;

    if (n <= 0) return 0;
    if (n == 1) return 1;

    for (int i = 2; i <= n; i = i + 1) {
        next_val = a + b;
        a = b;
        b = next_val;
    }
    return b;
}

int fib_recur(int n) {
    if (n <= 0) return 0;
    if (n == 1) return 1;
    return fib_recur(n - 1) + fib_recur(n - 2);
}

int main() {
    print("Fibonacci(10) Iterative: ");
    println(fib_iter(10));

    print("Fibonacci(10) Recursive: ");
    println(fib_recur(10));

    return 0;
}
