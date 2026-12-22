int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main() {
    for (int i = 0; i < 20; i++) print("fib(" + to_str(i) + ") = " + to_str(fib(i)));
    return 0;
}
