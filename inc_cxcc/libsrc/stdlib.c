#ifndef _CXCC_STDLIB_C
#define _CXCC_STDLIB_C

static unsigned int _rand_seed = 1;
static unsigned int _heap_free = 0;

int abs(int x) {
    if (x < 0) return 0 - x;
    return x;
}

int atoi(char *s) {
    int res = 0;
    int neg = 0;
    int i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (s[i] == '-') {
        neg = 1;
        i++;
    } else if (s[i] == '+') {
        i++;
    }
    while (s[i] >= '0' && s[i] <= '9') {
        res = res * 10 + (s[i] - '0');
        i++;
    }
    if (neg) return 0 - res;
    return res;
}

char *utoa(unsigned int n, char *buf) {
    char tmp[8];
    int i = 0;
    int j = 0;
    if (n == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return buf;
    }
    while (n > 0) {
        tmp[i] = (char)('0' + (n % 10));
        n = n / 10;
        i++;
    }
    while (i > 0) {
        i--;
        buf[j] = tmp[i];
        j++;
    }
    buf[j] = 0;
    return buf;
}

char *itoa(int n, char *buf) {
    if (n < 0) {
        buf[0] = '-';
        utoa((unsigned int)(0 - n), buf + 1);
        return buf;
    }
    return utoa((unsigned int)n, buf);
}

void srand(unsigned int seed) {
    _rand_seed = seed;
}

unsigned int rand(void) {
    _rand_seed = _rand_seed * 25173 + 13849;
    return _rand_seed;
}

void *malloc(unsigned int size) {
    unsigned int need;
    unsigned int prev;
    unsigned int cur;
    unsigned int bsz;
    unsigned int nxt;
    unsigned int brk;
    unsigned int spv;
    if (size == 0) return (void *)0;
    need = (size < 2) ? 2 : size;
    prev = 0;
    cur = _heap_free;
    while (cur != 0) {
        bsz = *(unsigned int *)cur;
        nxt = *(unsigned int *)(cur + 2);
        if (bsz >= need) {
            if (prev == 0) {
                _heap_free = nxt;
            } else {
                *(unsigned int *)(prev + 2) = nxt;
            }
            return (void *)(cur + 2);
        }
        prev = cur;
        cur = nxt;
    }
    #asm
    lda zp_lomem
    sta brk
    lda zp_lomem+1
    sta brk+1
    lda zp_sp
    sta spv
    lda zp_sp+1
    sta spv+1
    #endasm
    if (brk + need + 2 >= spv) return (void *)0;
    *(unsigned int *)brk = need;
    nxt = brk + need + 2;
    #asm
    lda nxt
    sta zp_lomem
    lda nxt+1
    sta zp_lomem+1
    #endasm
    return (void *)(brk + 2);
}

void free(void *ptr) {
    unsigned int blk;
    if (ptr == (void *)0) return;
    blk = (unsigned int)ptr - 2;
    *(unsigned int *)(blk + 2) = _heap_free;
    _heap_free = blk;
}

#endif
