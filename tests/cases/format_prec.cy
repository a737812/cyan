int main() {
    print(format("[%8.2f]", 3.14159));
    print(format("[%-10s]", "hi"));
    print(format("[%05d] [%+d] [% d]", 42, 7, 9));
    print(format("[%.3g] [%e] [%g]", 12345.678, 1234.5, 0.5));
    print(format("[%.4s] [%x] [%X] [%o] [%u]", "abcdefgh", 255, 255, 8, 42));
    print(format("[%*d] [%.*f]", 5, 42, 2, 3.14159));
    print(format("[%%] [%10.3f] [%-8.1e]", 2.5, 1234.5));
    return 0;
}
