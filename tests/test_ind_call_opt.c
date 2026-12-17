// tests/test_ind_call_opt.c -- OP_CALL_IND Jump Tables, Optimizer Identities & 6502 Fusions

int add_ten(int x);
int sub_one(int x);

int g_a = 10;
int g_b = 0;
char g_ch = 0;

int fn_a() { return 11; }
int fn_b() { return 22; }

int op_vec[2] = { fn_a, fn_b };

int main() {
    int idx = 1;
    int r1 = op_vec[idx]();  // 22

    int p = &fn_a;
    int r2 = p();            // 11

    // Algebraic identities & (& 255) before 8-bit store
    int v = (g_a & 65535) | 0;
    v = (v ^ 0) << 0;
    v = v >> 0;
    g_ch = (v + 300) & 255;  // 310 & 255 = 54

    // Multi-bit shifts
    int s1 = (0x1234 >> 8);  // 0x12 = 18
    int s2 = (0x0003 << 8);  // 0x0300 = 768
    int s3 = (64 >> 2);      // 16
    int s4 = (1 << 5);       // 32

    // 6502 fusions: var = src +/- imm, dst = src, u8 < imm8, var++
    g_b = g_a + 5;           // 15
    g_a = g_b;               // 15
    g_a++;                   // 16
    if (g_ch < 100) {
        g_a = g_a + r1;      // 38
    }

    int res = g_a + g_ch + s1 + s3 + s4; // 38 + 54 + 18 + 16 + 32 = 158
    println(res);
    return res;
}
