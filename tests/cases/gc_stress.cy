string shared = "";

string pad(int n) {
    string s = to_str(n % 10) + ":";
    for (int i = 0; i < n; i++) s += "ab";
    return s;
}

int walk(int d) {
    string keep = pad(d);
    int arr[4];
    for (int i = 0; i < 4; i++) arr[i] = d + i;
    if (d > 0) {
        if (walk(d - 1) != 1) return 0;
    }
    string junk = "";
    for (int i = 0; i < 5000; i++) junk = to_str(i) + pad(8);
    if (str_len(keep) != 2 + 2 * d) return 0;
    int s = 0;
    for (int i = 0; i < 4; i++) s += arr[i];
    if (s != 4 * d + 6) return 0;
    return 1;
}

int main() {
    shared = pad(64);
    print_int(walk(30));
    print_int(str_len(shared));
    strings parts = str_split(shared, "b");
    print_int(arr_len(parts));
    print_str(parts[0]);
    print_int(gc() >= 0);
    return 0;
}
