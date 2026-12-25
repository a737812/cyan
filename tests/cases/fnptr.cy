int add(int a, int b) { return a + b; }
int mul(int a, int b) { return a * b; }
double half(double x) { return x / 2.0; }
string greet(string s) { return str_concat("hi ", s); }
int apply(int (*f)(int, int), int a, int b) { return f(a, b); }
void show(int x) { print(x); }
int (*gfp)(int, int) = add;
int main() {
    int (*fp)(int, int) = add;
    print(fp(3, 4));
    fp = &mul;
    print(fp(3, 4));
    print(apply(add, 10, 20));
    print(apply(mul, 10, 20));
    double (*dfp)(double) = half;
    print(dfp(9.0));
    string (*sfp)(string) = greet;
    print(sfp("cyan"));
    print(gfp(20, 22));
    print(gfp == add);
    gfp = mul;
    print(gfp(6, 7));
    static int (*statfp)(int, int) = mul;
    print(statfp(3, 9));
    void (*vp)(int) = show;
    vp(55);
    void (*vp2)(int) = &show;
    vp2(66);
    return 0;
}
