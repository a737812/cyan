int main() {
    string a = "x";
    string b = a;
    a += "y";
    print(b);
    string c = str_copy(a);
    a += "z";
    print(a);
    print(c);
    string d = "q" + "w";
    d += d;
    print(d);
    print(str_append("??", "!"));
    return 0;
}
