int sum(int a, int n) {
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s;
}
int main() {
    int a[6];
    for (int i = 0; i < 6; i++) a[i] = i * i;
    print(sum(a, 6));
    print(arr_len(a));
    int b[100]; b[99] = 7; print(b[99]); print(b[0]);
    string names[3];
    names[0] = "ann"; names[1] = "bob"; names[2] = "cy";
    print(names[1] + "+" + names[2]);
    print(arr_len(names));
    return 0;
}
