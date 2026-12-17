int calc(int x, int y) {
    int sum = x + y;
    int prod = sum * 3;
    return prod;
}

int main() {
    int a = 10;
    int b = 20;
    int res = calc(a, b);
    print("Reloc result: ");
    println(res);
    return res;
}
