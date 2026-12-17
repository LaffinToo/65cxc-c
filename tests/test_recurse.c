int sum(int n) {
    if (n <= 1) {
        return 1;
    }
    return n + sum(n - 1);
}

int main() {
    int s = 0;
    s = sum(5);
    print(s);
    return s;
}
