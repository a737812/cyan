int main() {
    string s = "";
    int i = 0;
    while (i < 1000) { str_append(s, "x"); i = i + 1; }
    print_int(str_len(s));
    string a = "abc";
    str_append(a, "d");
    print_str(a);
    string t = str_append(a, "e");
    print_str(t);
    print_str(a);
    print_str("abc");
    return 0;
}
