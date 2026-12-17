char op_chars[10] = { 43, 45, 42, 47, 59, 40, 41, 123, 125, 44 };
int  op_toks[10]  = { 20, 21, 22, 23, 44, 40, 41, 42, 43, 45 };

int check_tok(char ch) {
    int i = 0;
    while (i < 10) {
        if (ch == op_chars[i]) {
            return op_toks[i];
        }
        i = i + 1;
    }
    return 0;
}

int main() {
    int t = check_tok(43);
    println(t);
    return t;
}
