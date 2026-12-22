int classify(int x) {
    switch (x) {
        case -1: return 100;
        case 0:
        case 1: return 200;
        case 2: return 300;
        default: return 999;
    }
}
int main() {
    int i;
    for (i = -2; i <= 3; i++) print(classify(i));
    switch (3) {
        case 1: print("a"); break;
        case 3: print("b");
        case 4: print("c"); break;
        default: print("d");
    }
    int acc = 0;
    for (i = 0; i < 5; i++) {
        switch (i) {
            case 0: acc += 1;
            case 1: acc += 10; break;
            default: acc += 100;
        }
    }
    print(acc);
    return 0;
}
