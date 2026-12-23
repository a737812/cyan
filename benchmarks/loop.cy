int main() {
    int s = 0;
    for (int i = 0; i < 20000000; i++) s += i % 7;
    print_int(s);
    return 0;
}
