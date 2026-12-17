int fib(int n) {
    int a = 0;
    int b = 1;
    int i = 0;
    int next_val = 0;

    if (n <= 0) {
        return 0;
    }
    if (n == 1) {
        return 1;
    }

    for (i = 2; i <= n; i = i + 1) {
        next_val = a + b;
        a = b;
        b = next_val;
    }
    return b;
}

int main() {
    int num = 10;
    int result = 0;

    print("Fibonacci of ");
    print(num);
    print(" is: ");

    result = fib(num);
    println(result);

    return result;
}
