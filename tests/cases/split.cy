int main() {
    strings ws = str_split("the quick brown fox", " ");
    print(arr_len(ws));
    for (int i = 0; i < arr_len(ws); i++) print(to_str(i) + ":" + ws[i]);
    strings cs = str_split("abc", "");
    print(arr_len(cs)); print(cs[0] + cs[2]);
    strings es = str_split("", ",");
    print(arr_len(es)); print("[" + es[0] + "]");
    strings x = str_split("a,,b", ",");
    print(arr_len(x)); print("[" + x[1] + "]");
    return 0;
}
