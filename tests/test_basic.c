int compute(int a, int b) {
    int sum = a + b;
    int scaled = sum * 2;
    return scaled;
}

int main() {
    int x = 15;
    int y = 25;
    int res = compute(x, y);
    print("Result is: ");
    println(res);
    return res;
}
