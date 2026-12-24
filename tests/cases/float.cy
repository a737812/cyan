struct Vec { double x; double y; };
double g = -2.5;
double gexp = 1e3;

double scale(double a, double b) {
    return a * b;
}

double mix(double a, double b) {
    double r = a;
    r += b;
    r *= 2.0;
    r -= 0.5;
    r /= 3.0;
    return r;
}

int main() {
    double a = 1.5;
    double b = -0.25;
    print(a + b);
    print(a - b);
    print(a * b);
    print(a / b);
    print(-a);
    print(a > b);
    print(a < b);
    print(a >= 1.5);
    print(a <= 1.5);
    print(a == 1.5);
    print(a != 1.5);
    print_double(a);
    print(to_double(7));
    print(double_to_int(3.9));
    print(double_to_int(-3.9));
    print(g);
    print(gexp);
    double c = 0.1 + 0.2;
    print(c == 0.3);
    print(c);
    Vec v;
    v.x = 2.0;
    v.y = 3.5;
    print(v.x + v.y);
    v.y += 0.5;
    print(v.y);
    print(scale(2.5, 4.0));
    print(mix(2.0, 1.0));
    double arr = 1.25e-2;
    print(arr);
    double *dp = &a;
    *dp = *dp * 2.0;
    print(a);
    return 0;
}
