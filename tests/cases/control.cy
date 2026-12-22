int main() {
    int sum = 0;
    int i = 0;
    while (i < 100) {
        i++;
        if (i % 3 == 0) continue;
        if (i > 20) break;
        sum += i;
    }
    print(sum);
    int n = 0;
    do { n += 2; } while (n < 7);
    print(n);
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) {
            if (b == 1) continue;
            if (a == 2) break;
            print(a * 10 + b);
        }
    return 0;
}
