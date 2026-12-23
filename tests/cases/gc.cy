int main() {
    string keep = "alive";
    string last = "";
    for (int i = 0; i < 50000; i++) {
        string t = "item-" + to_str(i);
        last = t;
    }
    print_str(keep);
    print_str(last);
    print_int(gc() > 0);

    /* arrays (and strings stored inside them) survive GC while rooted */
    int a[8];
    for (int i = 0; i < 8; i++) a[i] = i * i;
    strings parts = str_split("aa,bb,cc", ",");
    for (int j = 0; j < 20000; j++) {
        int tmp[32];
        tmp[0] = j;
        string junk = to_str(j) + "-" + to_str(j + 1);
    }
    int g = gc();
    print_int(g >= 0);
    int sum = 0;
    for (int i = 0; i < 8; i++) sum += a[i];
    print_int(sum);
    print_int(arr_len(parts));
    print_str(parts[1]);
    return 0;
}
