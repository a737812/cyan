int sum(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int s = 0;
    for (int i = 0; i < n; i++) s += va_arg(ap, int);
    va_end(ap);
    return s;
}
int sum2(...) {
    int s = 0;
    int n = va_count();
    for (int i = 0; i < n; i++) s += va_arg(i);
    return s;
}
double avg(int n, ...) {
    va_list ap;
    va_start(ap, n);
    double t = 0.0;
    for (int i = 0; i < n; i++) t += va_arg(ap, double);
    return t / to_double(n);
}
string join(int n, ...) {
    va_list ap;
    va_start(ap, n);
    string s = "";
    for (int i = 0; i < n; i++) s += va_arg(ap, string);
    return s;
}
int main() {
    print(sum(4, 1, 2, 3, 4));
    print(sum(0));
    print(sum2(10, 20, 30));
    print(avg(3, 1.5, 2.5, 3.0));
    print(join(3, "a", "b", "c"));
    int x = 10;
    int add(int a, int b) { return a + b; }
    int bump(int d) { x += d; return x; }
    int fact(int n) { if (n < 2) return 1; return n * fact(n - 1); }
    print(add(2, 3));
    print(x);
    print(bump(5));
    print(x);
    print(fact(5));
    return 0;
}
