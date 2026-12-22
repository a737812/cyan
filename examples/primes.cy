bool is_prime(int n) {
    if (n < 2) return false;
    for (int d = 2; d * d <= n; d++)
        if (n % d == 0) return false;
    return true;
}

int main() {
    int count = 0;
    for (int i = 2; i < 200; i++) {
        if (is_prime(i)) {
            puts(to_str(i) + " ");
            count++;
        }
    }
    print("");
    print("primes below 200: " + to_str(count));
    return 0;
}
