int main() {
    string s = "\x41BC";
    print_int(str_len(s));
    print_str(s);
    print_int(char_at(s, 0));
    print_int(char_at(s, 1));
    string t = "a\rb";
    print_int(str_len(t));
    print_int(char_at(t, 1));
    string u = "q\'w\"e\\r";
    print_int(str_len(u));
    print_str(u);
    return 0;
}
