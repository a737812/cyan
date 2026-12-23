int main() {
    int a[10000];
    for (int i = 0; i < 10000; i++) a[i] = i * 3;
    int s = 0;
    for (int r = 0; r < 1000; r++)
        for (int i = 0; i < 10000; i++) s += a[i];
    print_int(s);
    return 0;
}
