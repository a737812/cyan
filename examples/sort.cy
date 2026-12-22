int main() {
    int a[10];
    a[0] = 42; a[1] = 7; a[2] = 19; a[3] = 3; a[4] = 88;
    a[5] = 1; a[6] = 55; a[7] = 23; a[8] = 64; a[9] = 12;
    int n = arr_len(a);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n - 1 - i; j++)
            if (a[j] > a[j + 1]) {
                int t = a[j];
                a[j] = a[j + 1];
                a[j + 1] = t;
            }
    for (int i = 0; i < n; i++) puts(to_str(a[i]) + " ");
    print("");
    return 0;
}
