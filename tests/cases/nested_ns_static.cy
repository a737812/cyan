namespace a {
    namespace b {
        int inc(int x) { return x + 1; }
        const int K = 7;
    }
    int gv = 3;
    int get() { return gv; }
}
int counter() {
    static int c = 0;
    c++;
    return c;
}
int main() {
    print(a::b::inc(4));
    print(a::b::K);
    a::gv = 9;
    print(a::get());
    a::gv += 2;
    a::gv++;
    print(a::gv);
    print(counter()); print(counter()); print(counter());
    return 0;
}
