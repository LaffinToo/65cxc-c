// =============================================================================
// 05_recurse.c -- Recursive Sum & Call Stack Demonstration
// =============================================================================

int sum(int n) {
    if (n <= 1) {
        return 1;
    }
    return n + sum(n - 1);
}

int main() {
    print("Computing recursive sum of 1..5: ");
    int s = sum(5);
    println(s);
    return s;
}
