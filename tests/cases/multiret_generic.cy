(int, int) divmod(int a, int b) {
    return (a / b, a % b);
}
double, int scaler(int x) {
    return (to_double(x) * 1.5, x + 1);
}
int classify(int x) {
    return _Generic(x, int: 1, double: 2, string: 3, default: 0);
}
int main() {
    int q, r;
    q, r = divmod(17, 5);
    print(q);
    print(r);
    (q, r) = divmod(100, 7);
    print(q * 100 + r);
    double d;
    int n;
    (d, n) = scaler(4);
    print(d);
    print(n);
    tuple t = divmod(9, 4);
    int a, b;
    (a, b) = t;
    print(a * 10 + b);
    print(classify(5));
    print(_Generic(2.5, int: 10, double: 20, default: 30));
    print(_Generic("x", int: 10, string: 40, default: 30));
    double dv = 1.5;
    print(_Generic(dv, int: 10, double: 20, default: 30));
    return 0;
}
