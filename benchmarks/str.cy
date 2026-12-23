int main() {
    string s = "";
    for (int i = 0; i < 200000; i++) s += "ab";
    print_int(str_len(s));
    return 0;
}
