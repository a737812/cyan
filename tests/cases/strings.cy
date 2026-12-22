int main() {
    string s = "Hello";
    print(s + ", " + "World");
    print(str_len(s));
    print(str_eq(s, "Hello")); print(str_eq(s, "hello"));
    print(str_cmp("abc", "abd")); print(str_cmp("b", "a")); print(str_cmp("x", "x"));
    print(str_sub(s, 1, 3));
    print(str_find("banana", "na")); print(str_find("banana", "z"));
    print(str_upper(s)); print(str_lower("HeLLo"));
    print(str_replace("a-b-c", "-", "::"));
    print("[" + str_trim("  hi there \n") + "]");
    print(char_at(s, 0)); print(char_at(s, 99));
    print(chr(67) + chr(89) + chr(65) + chr(78));
    print(to_int("1234") + 1);
    print(to_str(99) + "!");
    string g = "a" + "b" + "c";
    g += "d"; print(g);
    return 0;
}
