int sum(int a[], int n) {
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s;
}
int ends(int a[4]) { return a[0] * 10 + a[3]; }
int twice(string v[]) { return str_len(v[0]) + str_len(v[1]); }
int noparams(void) { return 7; }
int main() {
    int x[4];
    x[0] = 1; x[1] = 2; x[2] = 3; x[3] = 4;
    print(sum(x, 4));
    print(ends(x));
    string w[2];
    w[0] = "abc"; w[1] = "de";
    print(twice(w));
    print(noparams());
    return 0;
}
