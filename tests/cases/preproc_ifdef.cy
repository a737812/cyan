#define FEATURE_A
#ifdef FEATURE_A
int fa() { return 1; }
#else
int fa() { return 0; }
#endif
#ifndef FEATURE_B
int fb() { return 2; }
#else
int fb() { return 0; }
#endif
#ifdef FEATURE_B
int bad() { return 99; }
#endif
int main() {
    print_int(fa());
    print_int(fb());
    return 0;
}
