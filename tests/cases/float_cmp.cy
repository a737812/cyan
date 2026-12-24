int main() {
    double a = 1.5;
    double b = 2.25;
    print(a < b); print(a <= b); print(a > b); print(a >= b); print(a == b); print(a != b);
    print(b < a); print(b <= a); print(b > a); print(b >= a); print(b == a); print(b != a);
    print(a < a); print(a <= a); print(a > a); print(a >= a); print(a == a); print(a != a);
    double nan = 0.0 / 0.0;
    print(nan < a); print(nan <= a); print(nan > a); print(nan >= a); print(nan == a); print(nan != a);
    print(nan < nan); print(nan <= nan); print(nan > nan); print(nan >= nan); print(nan == nan); print(nan != nan);
    print(-a); print(-(-a)); print(-0.0); print(1.0 / 0.0); print(-1.0 / 0.0);
    print(to_double(7)); print(to_double(-7)); print(double_to_int(3.9)); print(double_to_int(-3.9));
    print(double_to_int(0.0)); print(double_to_int(4000000000.0));
    return 0;
}
