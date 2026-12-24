// Cyan standard library — integer math helpers (namespace std_math)

namespace std_math {

int clamp(int x, int lo, int hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

int min3(int a, int b, int c) { return min(a, min(b, c)); }
int max3(int a, int b, int c) { return max(a, max(b, c)); }

int sign(int x) {
    if (x > 0) return 1;
    if (x < 0) return -1;
    return 0;
}

int avg(int a, int b) { return (a + b) / 2; }
int abs_diff(int a, int b) { return abs(a - b); }

int lcm(int a, int b) {
    if (a == 0 || b == 0) return 0;
    return abs(a / gcd(a, b) * b);
}

int is_prime(int n) {
    if (n < 2) return 0;
    for (int i = 2; i * i <= n; i++) {
        if (n % i == 0) return 0;
    }
    return 1;
}

int factorial(int n) {
    int r = 1;
    for (int i = 2; i <= n; i++) r *= i;
    return r;
}

int sum_range(int lo, int hi) {
    int s = 0;
    for (int i = lo; i <= hi; i++) s += i;
    return s;
}

}
