/* test_index_incdec.c - regression: ++/-- inside a subscript index.
   parse_assignment's speculative lvalue parse emitted the index IR,
   backtracked only the lexer, and the real parse re-emitted it, so
   side effects fired twice (a[--n] read a[n-2], a[n--] read a[n-1]).
   Expected return 1605: four reads of a[4]=40, final n=5. */
int a[8];

int main(void)
{
    int i;
    int n = 5;
    int s = 0;
    for (i = 0; i < 8; i = i + 1) a[i] = i * 10;
    s = s + a[--n]; /* a[4]=40, n=4 */
    s = s + a[n--]; /* a[4]=40, n=3 */
    s = s + a[++n]; /* a[4]=40, n=4 */
    s = s + a[n++]; /* a[4]=40, n=5 */
    return s * 10 + n;
}
