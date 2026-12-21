/* 03_sieve.c - Sieve of Eratosthenes, primes below 100. Returns 25. */
char flags[100];

static int count_primes(int max_val)
{
    int i;
    int p;
    int k;
    int count = 0;
    for (i = 0; i < max_val; i = i + 1)
        flags[i] = 1;
    for (p = 2; p < max_val; p = p + 1) {
        if (flags[p] == 1) {
            count = count + 1;
            for (k = p * 2; k < max_val; k = k + p)
                flags[k] = 0;
        }
    }
    return count;
}

int main(void)
{
    return count_primes(100);
}
