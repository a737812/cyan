int main() {
    srand(12345);
    int a = rand();
    int b = rand();
    srand(12345);
    print_int(a == rand());
    print_int(b == rand());
    srand(7);
    int c = rand();
    srand(999999);
    int d = rand();
    print_int(c != d);
    print_int(c >= 0);
    print_int(c <= 32767);
    print_int(time() > 1700000000);
    return 0;
}
