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
    print("??");          /* the literal itself must stay untouched */
    string k = "KEY";
    k += "-mut";
    k += "-2";
    print("KEY");         /* untouched ... */
    print(k);             /* ... and the variable is mutable after the first copy */
    return 0;
}
