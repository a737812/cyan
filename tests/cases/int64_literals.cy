int g = 5000000000;
int h = -5000000000;
int main() {
    int a = 5000000000;
    int b = 0xFFFFFFFFFFFFFFFF;
    int c = 9223372036854775807;
    int d = -9223372036854775807;
    int e = 0x8000000000000000;
    print_int(a);
    print_int(a + a);
    print_int(g);
    print_int(h);
    print_int(b);
    print_int(c);
    print_int(d);
    print_int(e);
    switch (a) { case 5000000000: print("big"); break; default: print("no"); }
    return 0;
}
