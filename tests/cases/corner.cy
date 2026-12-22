int main() {
    int m = to_int("-9223372036854775808");
    print(m);
    print(m / -1);
    print(m % -1);
    print(m + 1);
    print(-m);
    print(abs(m));
    print(m < 0);
    int z = 0;
    print(0 - z);
    return 0;
}
