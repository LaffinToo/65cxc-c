/* 01_hello.c - build "Hello, World!" in a buffer, return char checksum.
   Portable C89 subset: no stdio, no compiler-specific extensions. */
char buf[32];

int main(void)
{
    const char *s = "Hello, World!";
    int i = 0;
    int sum = 0;
    while (s[i] != 0) {
        buf[i] = s[i];
        i = i + 1;
    }
    buf[i] = 0;
    for (i = 0; buf[i] != 0; i = i + 1)
        sum = sum + buf[i];
    return sum; /* 1129 */
}
