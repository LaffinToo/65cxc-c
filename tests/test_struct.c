struct Point {
    int x;
    int y;
};

int main() {
    struct Point p;
    p.x = 40;
    p.y = 60;
    print(p.x + p.y);
    return p.x + p.y;
}
