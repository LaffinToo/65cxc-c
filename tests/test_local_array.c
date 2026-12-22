/* test_local_array.c - regression for the -O2 immediate-shift constant-fold
   miscompile: LOAD_IMM idx,val + SHL-imm was folded as idx << (val & 15),
   deleting the value load (local stack array stores landed at bogus
   offsets with stale zero values -> sum 0). Also covers the algebraic
   x<<0 identity guard via the arr[3]=0 store. Expected: prints 150, ret 150. */
int arr[5];

int main()
{
    int scores[5];
    int s = 0;
    int k = 0;
    scores[0] = 10; scores[1] = 20; scores[2] = 30; scores[3] = 40; scores[4] = 50;
    for (k = 0; k < 5; k = k + 1) s = s + scores[k];
    arr[3] = 77;
    arr[3] = 0;
    print(s);
    return s + arr[3];
}
