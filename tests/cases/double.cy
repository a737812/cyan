struct Vec { double x; double y; };
double g = 2.5;
double avg(double a, double b) { return (a + b) / 2.0; }
int main() {
    double x = 1.5;
    double y = 2.25;
    print_double(x + y);
    print_double(x - y);
    print_double(x * y);
    print_double(y / x);
    print_double(-x);
    print(x);
    print(y);
    print_int(x < y);
    print_int(x <= y);
    print_int(x > y);
    print_int(x >= x);
    print_int(x == 1.5);
    print_int(x != 2.0);
    print_double(avg(3.0, 4.0));
    print_int(to_double(7) == 7.0);
    print_int(double_to_int(3.9));
    print_double(g * 2.0);
    x += 0.5;
    for (int i = 0; i < 3; i++) x = x * 2.0;
    print_double(x);
    print_double(1.0e3 + 2.5e-1);

    Vec v;
    v.x = 0.5;
    v.y = 1.25;
    v.x += 0.25;
    print_double(v.x);
    print_double(v.y);
    double *pd = &v.y;
    *pd = 3.5;
    print_double(v.y);
    return 0;
}
