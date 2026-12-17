int scores[5];

int sum_array(int count) {
    int total = 0;
    int k = 0;
    for (k = 0; k < count; k = k + 1) {
        total = total + scores[k];
    }
    return total;
}

int main() {
    int s = 0;
    scores[0] = 10;
    scores[1] = 20;
    scores[2] = 30;
    scores[3] = 40;
    scores[4] = 50;

    print("Sum of array elements: ");
    s = sum_array(5);
    println(s);

    return s;
}
