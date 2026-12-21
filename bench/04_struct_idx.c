/* 04_struct_idx.c - struct value use + indexed array access.
   Corpus targets the portable subset (no struct arrays). Returns 450. */
struct Pt {
    int x;
    int y;
};

int ax[10];
int ay[10];

int main(void)
{
    int i;
    int s = 0;
    struct Pt p;
    for (i = 0; i < 10; i = i + 1) {
        p.x = i * 3 + 1;
        p.y = i * i + 2;
        ax[i] = p.x;
        ay[i] = p.y;
    }
    for (i = 0; i < 10; i = i + 1)
        s = s + ax[i] + ay[i];
    return s;
}
