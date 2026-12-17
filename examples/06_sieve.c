// =============================================================================
// 06_sieve.c -- Sieve of Eratosthenes Prime Number Benchmark
// =============================================================================

char flags[100];

int count_primes(int max_val) {
    for (int i = 0; i < max_val; i = i + 1) {
        flags[i] = 1;
    }

    int count = 0;
    for (int p = 2; p < max_val; p = p + 1) {
        if (flags[p] == 1) {
            count = count + 1;
            for (int k = p * 2; k < max_val; k = k + p) {
                flags[k] = 0;
            }
        }
    }
    return count;
}

int main() {
    print("Computing prime numbers up to 100...\n");
    int primes = count_primes(100);
    print("Total prime numbers found: ");
    println(primes);
    return primes;
}
