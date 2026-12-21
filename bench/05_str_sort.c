/* 05_str_sort.c - bubble sort of 8 string literals (own compare).
   Returns first*256 + last + mid[1] char codes = 97*256 + 112 + 97. */
char *words[8];

static int cmp_str(char *a, char *b)
{
    int i = 0;
    while (a[i] != 0 && b[i] != 0 && a[i] == b[i])
        i = i + 1;
    return a[i] - b[i];
}

int main(void)
{
    int i;
    int j;
    char *tmp;
    char *wf;
    char *wl;
    char *wm;
    words[0] = "pear";
    words[1] = "apple";
    words[2] = "kiwi";
    words[3] = "banana";
    words[4] = "fig";
    words[5] = "cherry";
    words[6] = "date";
    words[7] = "grape";
    for (i = 0; i < 8; i = i + 1) {
        for (j = 0; j + 1 < 8 - i; j = j + 1) {
            if (cmp_str(words[j], words[j + 1]) > 0) {
                tmp = words[j];
                words[j] = words[j + 1];
                words[j + 1] = tmp;
            }
        }
    }
    /* sorted: apple banana cherry date fig grape kiwi pear */
    wf = words[0];
    wl = words[7];
    wm = words[3];
    return wf[0] * 256 + wl[0] + wm[1];
}
